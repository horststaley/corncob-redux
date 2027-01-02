#include "touch_game.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <fstream>
#include <iostream>
#include <numbers>
#include <utility>
#include <vector>
#include "audio/effects.h"
#include "audio/music.h"
#include "game/flight_scene.h"
#include "game/front_end.h"
#include "game/joystick.h"
#include "game/key_input.h"
#include "game/menu_touch.h"
#include "game/session.h"
#include "game/statistics.h"
#include "graphics/chase_hud.h"
#include "graphics/frame_time_overlay.h"
#include "graphics/interface.h"
#include "graphics/scene.h"
#include "made_up_tilt.h"
#include "pad_words.h"
#include "platform/audio_output.h"
#include "platform/storage.h"
#include "port_renderer.h"
#include "render/frame_timing.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "resources/geometry_bank.h"
#include "telemetry.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"
#include "world/world.h"

namespace corncob::ios {

namespace {

namespace keys = platform::key;
using platform::key_action;
using resolution_limits = render::resolution_limits;

// The frame-time summary leaves out the first second of flight, as the desktop's does.
double constexpr frame_warm_up{1.0};

// The menus' pages, by name, for the session's record.
auto constexpr page_names{std::to_array<std::string_view>({
  "title",
  "ending",
  "story",
  "menu",
  "campaigns",
  "demonstrations",
  "campaign_victory",
  "theatres",
  "missions",
  "mission",
  "more",
  "leaving",
  "new_theatre",
  "open_theatre",
  "theatre_records",
  "theatre_delete",
  "training",
  "training_counts",
  "training_wickedness",
  "training_value",
  "control_setup",
  "bindings",
  "mission_briefing",
  "starting_airfield",
  "no_aircraft",
  "no_objectives",
  "completed_theatre",
  "unavailable_pilot",
  "resurrect_activate",
  "career_announcement",
  "post_mission_report",
  "airfield_information",
  "roster",
  "pilots",
  "pilot_name",
  "pilot_delete",
  "records",
  "medals",
  "sortie_summary",
  "high_scores",
  "high_score_menu",
  "score_delete",
  "score_delete_confirmation",
  "menu_information",
  "documentation",
  "registration",
  "notice",
  "pilot_activate",
  "pilot_resurrect",
  "current_score",
  "boss",
  "radio",
  "briefing",
  "help",
  "quit_confirmation",
  "outcome",
  "flight",
})};
static_assert(page_names.size() == std::to_underlying(game::interface_page::flight) + 1, "every page has a name");

std::string_view page_name(game::interface_page const page) {
  auto const index{static_cast<std::size_t>(std::to_underlying(page))};
  return index < page_names.size() ? page_names[index] : "unknown";
}

std::string_view player_name(game::player_mode const mode) {
  switch(mode) {
  case game::player_mode::on_foot: return "walking";
  case game::player_mode::in_aircraft: return "flying";
  case game::player_mode::dead: return "dead";
  case game::player_mode::captured: return "captured";
  case game::player_mode::returned: return "returned";
  case game::player_mode::rescued: return "rescued";
  case game::player_mode::earth_saved: return "earth_saved";
  }
  return "unknown";
}

std::string_view aircraft_name(flight::aircraft_variant const variant) {
  switch(variant) {
  case flight::aircraft_variant::standard: return "standard";
  case flight::aircraft_variant::reserve: return "reserve";
  case flight::aircraft_variant::experimental: return "experimental";
  }
  return "unknown";
}

// The sortie's outcomes that happen once, by name, as the session's events and results name them.
std::array<std::pair<game::sortie_status, std::string_view>, 9> constexpr outcomes{{
  {game::sortie_status::landed, "landed"},
  {game::sortie_status::crashed_home, "crashed_home"},
  {game::sortie_status::crashed_away, "crashed_away"},
  {game::sortie_status::building_impact, "building_impact"},
  {game::sortie_status::ejected, "ejected"},
  {game::sortie_status::killed, "killed"},
  {game::sortie_status::captured, "captured"},
  {game::sortie_status::rescued, "rescued"},
  {game::sortie_status::earth_saved, "earth_saved"},
}};

std::string outcome_names(uint16_t const status) {
  std::string names;
  for(auto const &[flag, name] : outcomes) {
    if((status & std::to_underlying(flag)) != 0) names += (names.empty() ? "" : "+") + std::string{name};
  }
  if((status & std::to_underlying(game::sortie_status::home)) != 0) names += names.empty() ? "home" : "+home";
  if((status & std::to_underlying(game::sortie_status::aborted)) != 0) names += names.empty() ? "aborted" : "+aborted";
  return names.empty() ? "-" : names;
}

// An angle of the game's, in degrees: -180 to 180, or 0 to 360.
double signed_degrees(maths::angle const angle) {
  return std::bit_cast<int16_t>(angle) * 360.0 / 65'536.0;
}
double compass_degrees(maths::angle const angle) {
  return static_cast<uint16_t>(angle) * 360.0 / 65'536.0;
}

// Where the player is, as the session's record follows it: a change is a context line.
struct whereabouts {
  game::interface_page page{game::interface_page::title};
  game::player_mode player{game::player_mode::on_foot};
  bool remote{false};
  bool chasing{false};
  bool map{false};
  bool builder{false};
  bool paused{false};
  graphics::renderer_kind renderer{graphics::renderer_kind::cpu};
  bool gpu_drawing{false};
  flight::aircraft_variant aircraft{flight::aircraft_variant::standard};
  unsigned int launches{0};
  bool operator==(whereabouts const &) const = default;
};

} // anonymous namespace

struct touch_game::state {
  launch_options options;
  std::filesystem::path documents;
  void *device;
  void *queue;
  metal::chip_watch *watch;
  std::unique_ptr<game::campaign_store> campaign;
  std::string theatre_name;
  resources::cockpit_mask cockpit;
  resources::geometry_bank geometry;
  render::framebuffer frame;
  render::framebuffer flight_frame;
  render::video_mode video{render::video_mode::ega};
  std::unique_ptr<graphics::scene_renderer> renderer;
  std::unique_ptr<game::session> game;
  std::optional<game::scripted_flight> scripted;
  game::flight_scene const *scene{nullptr};
  resources::collection interface_assets;
  resources::collection expansion_assets;
  std::unique_ptr<game::front_end> front;
  bool sound_on;
  std::optional<game::key_state> keys;                                         // Made with the front end,
  std::optional<game::menu_touch> menu;                                        // as is this.
  std::bitset<keys::last + 1> held_keys{};
  bool keyboard{false};                                                        // One was connected in the last frame.
  audio::effects sound;
  audio::music music;
  struct audio_mix {
    audio::effects &effects;
    audio::music &music;
  } mix;
  bool audio_unavailable{false};
  bool audio_held{false};                                                      // By hold_sound().
  std::unique_ptr<platform::audio_output> audio_output;
  std::unique_ptr<port_renderer> gpu_renderer;
  std::string gpu_problem;
  std::string gpu_failure;                                                     // Why the GPU renderer failed, until it is taken.
  render::video_size view_size{1280, 720};
  double guide_from_top{0};
  bool reserve_aircraft{false};
  bool editing_session{false};
  bool demonstration_session{false};
  bool flight_frame_valid{false};
  bool flight_frame_kept{false};
  bool clock_was_flying{false};
  double previous_time{-1};
  double started{-1};
  double scene_fed{0};                                                         // The seconds given the scene to fly so far.
  graphics::camera observer;
  render::frame_timer frame_timer;
  std::vector<render::frame_record> frame_records;
  graphics::frame_time_overlay frame_overlay;
  render::framebuffer readout{.width{0}, .height{0}, .pixels{}};
  std::ofstream frame_log;
  double first_flight_frame{-1};
  double last_flight_frame{-1};
  bool timed_from_gpu{false};                                                  // Whether the frame being timed was shown from the GPU,
  double timed_at{0};                                                          // and when it began, in seconds of the steady clock.
  int16_t rudder_given{0};                                                     // The furthest since the record's last flight line, and whether the brakes were on.
  bool brakes_given{false};
  bool record_pending{false};                                                  // Whether a flight frame shown is still being timed.
  double tilt_reported{0};                                                     // When the made-up tilt was last reported.
  double pressed_until{-1};                                                    // The launch options' presses are made up to here, in seconds.
  bool flight_started{false};                                                  // Whether a flight began that no frame has told of.
  bool tilt_aloft{false};                                                      // Whether the made-up tilt has seen this flight start,
  double aloft_for{0};                                                         // and the seconds flown since, a late frame's
                                                                               // counted as a tenth at most.
  std::int64_t tilt_samples{0};                                                // The made-up tilt's samples taken so far.
  tilt_steady steady{};                                                        // And their steadying.
  tilt_angles tilt_deflection_now{};                                           // The last, as flown.
  std::optional<game::player_mode> player_before;                              // The player as the last frame left them, none before a flight's first.
  bool parked{false};                                                          // --parked's aircraft has been sat in.
  bool walking_session{false};                                                 // Whether the walking hand walks this session's pilot,
  double aboard{-1};                                                           // the seconds the pilot has sat in the aircraft it is
                                                                               // to step out of, negative before.
  double hand_time{0};                                                         // The made-up hand's clock: the seconds walked while it walks the
                                                                               // pilot, and otherwise each frame's, a late one's a tenth at most.
  double walked{-1};                                                           // The seconds the session has walked the walking hand's
                                                                               // pilot since first seen walking; negative before,
  double walking_reported{-1};                                                 // last reported,
  std::optional<maths::angle> walking_heading;                                 // the heading as last seen since,
  std::optional<maths::world_position> walking_place;                          // and the place,
  double walking_turned{0};                                                    // how far the pilot has turned since, positive right,
  double walking_strafed{0};                                                   // and moved sideways, in metres, positive right,
  walking_record walking;                                                      // and what the pilot did over each of its stretches.
  std::size_t shaky_measured{0};                                               // The shaky hand's stretches of flight measured so far,
  steadiness shaky_flight;                                                     // the one being measured,
  std::array<bool, std::size(shaky_windows)> shaky_paused{};                   // those a pause or time away from flight fell in,
  bool shaky_came_down{false};                                                 // and whether the aircraft came down in this one.
  // The play session's record, if one is kept, and what it has been told.
  telemetry::recorder *session_log{nullptr};
  std::string_view flight_kind;                                                // free_flight, sortie, training, builder, demonstration or scene.
  unsigned int launches{0};
  std::optional<whereabouts> last_seen;
  std::optional<bool> on_ground_seen;                                          // Whether the aircraft was on the ground, while flown.
  uint16_t outcomes_seen{0};
  uint16_t losses_seen{0};
  double sampled{-1};
  // What steered the pilot in the last frame in flight, for the record: a controller's stick or the tilt's as a stick,
  // or the tilt walking the pilot; or nothing.
  struct {
    std::optional<game::joystick_sample> stick;
    bool by_controller{false};
    std::optional<tilt_reading> walking;
  } steered;
  // How far the device swung about the vertical on foot since the record's last walk line, positive clockwise from above, and the
  // tilt turned the pilot by its lean and by what the swing added, positive right, in degrees.
  double swung{0};
  double lean_turned{0};
  double swing_turned{0};
  // How far a finger's drags turned the view since that line, in degrees, there and back taken off.
  view_drag dragged{};
  // A charge that waits to be set off, by its place among the world's objects; whether to look for one, and whether the pilot
  // carried one in the last frame, to plant.
  std::optional<unsigned int> planted;
  bool seek_charge{true};
  bool carried_charge{false};
  bool on_platform{false};                                                     // Whether the pilot has something to drop through.
  // Whether a key, a finger and the tilt have turned the pilot since that line.
  bool turned_by_key{false};
  bool turned_by_tilt{false};
  bool turned_by_drag{false};
  walking_steering steering;                                                   // The keys and the tilt together, on foot,
  walking_turn_notes turn_notes;                                               // and the record's lines of when the tilt turns the pilot.

  state(launch_options chosen, std::filesystem::path const &documents, void *const device, void *const queue, metal::chip_watch *const watch);
  ~state();
  game::preferences &preferences() {return front->options();}
  void choose_renderer();
  void note_failure();
  void configure_renderer();
  void launch(game::launch_request const &launch);
  // Whether the GPU was too far behind for what it was last asked, so that there is nothing of it to show.
  bool gpu_dropped() noexcept;
  // Draws the flight's frame; false if the GPU dropped it.
  bool draw_flight(game::input_state const &input, bool preview);
  // Draws it without the GPU renderer, this once.
  void draw_on_processor(game::input_state const &input, bool preview);
  void finish_sortie(game::input_state const &input);
  void end_record();
  void write_summary();
  bool on_foot() const;
  bool halted() const;
  bool walking_live() const;
  std::bitset<game::control_count> actable_controls() const;
  void describe_controls(shown_frame &shown);
  bool charge_waits();
  tilt_reading made_up_tilt(double seconds, bool measuring);
  void report_walking(double seconds, tilt_reading const &tilt, double tilt_walked);
  void measure_shaky_flight(double seconds);
  void observe(double now, hands const &held);
  void note_outcomes(game::sortie_statistics const &result);
  void forget_turns();
  void forget_slides();
};

touch_game::state::state(launch_options chosen, std::filesystem::path const &documents, void *const device, void *const queue, metal::chip_watch *const watch) :
  options{std::move(chosen)},
  documents{documents},
  device{device},
  queue{queue},
  watch{watch},
  cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())},
  geometry{resources::engine_data_asset(), false},
  interface_assets{resources::front_end_asset()},
  expansion_assets{resources::other_worlds_asset(), &interface_assets},
  sound_on{!options.no_sound},
  sound{interface_assets},
  mix{sound, music} {
  scene = options.scene.empty() ? nullptr : game::find_flight_scene(options.scene);
  flight_kind = scene ? "scene" : options.theatre_chosen ? "free_flight" : "-";
  theatre_name = scene ? std::string{scene->world} : options.theatre;
  campaign = std::make_unique<game::campaign_store>(options.save_directory.value_or(platform::default_save_directory()));
  campaign->select_campaign(world::find_theatre(theatre_name).campaign);
  auto theatre{world::load_theatre(theatre_name)};
  if(auto saved{scene ? std::nullopt : campaign->load_world(theatre_name)}) {
    saved->sky = theatre.sky;
    saved->environment = theatre.environment;
    saved->briefing = std::move(theatre.briefing);
    saved->missions = std::move(theatre.missions);
    theatre = std::move(*saved);
  }
  renderer = std::make_unique<graphics::scene_renderer>(geometry, cockpit, video);
  game = std::make_unique<game::session>(geometry, std::move(theatre));
  if(scene) {
    scripted.emplace(*scene);
    scripted->start(*game);
  }
  // The free flight a --theatre launch starts walks by the walking hand, as one from the menus does (launch()).
  walking_session = options.tilt_walk && !scene && game->player() == game::player_mode::on_foot;
  renderer->initialise(game->camera().position, game->random_stream());
  front = std::make_unique<game::front_end>(interface_assets, *campaign, options.skip_intro, scene != nullptr || options.theatre_chosen, std::nullopt,
                                            options.no_music ? std::optional{false} : std::nullopt);
  front->tell_touch(pad_words());
  keys.emplace(game::key_state{.game{game}, .front{*front}, .sound_enabled{sound_on}});
  menu.emplace(*front);
  keys->scripted = scripted.has_value();
  auto &settings{preferences()};
  // The screen fills the device; the 3D view takes its size from it, as the desktop game's does from its window.
  settings.fullscreen = true;
  if(options.resolution) {
    settings.window_resolution = false;
    settings.scene.resolution = *options.resolution;
  } else {
    settings.window_resolution = true;
  }
  if(options.renderer) settings.scene.renderer = *options.renderer;
  renderer->configure(settings.scene);
  game->set_experimental_clearance(game->world().expansion || (campaign->active_pilot() && campaign->active_pilot()->awards(game::medal::combat_master) != 0));
  if(!scripted) game->set_beginner_flight(front->flight_controls().beginner_flight);
  observer = game->camera();
  renderer->preview(game->world(), observer, 0, 0, game->random_stream(), frame);
  if(!front->in_flight()) front->render(frame);
  clock_was_flying = flight_started = front->in_flight();
  sound.reset(campaign->current_campaign() == world::campaign_id::earth ? interface_assets : expansion_assets);
  if(!options.frame_times.empty()) {
    frame_log.open(documents / options.frame_times);
    if(!frame_log) throw std::runtime_error{"cannot write the --frame-times file " + (documents / options.frame_times).string()};
  }
  // The GPU renderer finishes each flight frame itself, and the screen shows it from there, as the desktop game does.
  renderer->finish_on_gpu(true);
}

touch_game::state::~state() {
  // The renderer forgets the backend before it goes.
  if(renderer) renderer->attach(nullptr);
}

void touch_game::state::choose_renderer() {
  auto &settings{preferences()};
  if(settings.scene.renderer == graphics::renderer_kind::gpu && !gpu_renderer && gpu_problem.empty()) {
    try {
      gpu_renderer = make_port_renderer(device, queue, watch);
      std::cout << "GPU renderer: " << gpu_renderer->device() << '\n';
      if(!gpu_renderer->finishing_failure().empty()) {
        std::cerr << "Frames are read back for the processor to finish, rather than shown from the GPU: " << gpu_renderer->finishing_failure() << '\n';
      }
    } catch(std::exception const &error) {
      gpu_renderer.reset();
      gpu_problem = error.what();
      std::cerr << "The GPU renderer is unavailable, so the CPU renderer draws instead: " << gpu_problem << '\n';
    }
  }
  note_failure();
  front->set_renderer_problem(settings.scene.renderer == graphics::renderer_kind::gpu ? gpu_problem : std::string{});
  renderer->attach(gpu_renderer.get());
}

void touch_game::state::note_failure() {
  if(!gpu_renderer || !gpu_problem.empty() || gpu_renderer->failure().empty()) return;
  gpu_problem = gpu_failure = gpu_renderer->failure();
  std::cerr << "The GPU renderer failed, so the CPU renderer draws instead: " << gpu_problem << '\n';
}

void touch_game::state::configure_renderer() {
  choose_renderer();
  auto &settings{preferences()};
  // Looks never chosen follow the renderer drawing, so they fall back to the CPU's defaults with it.
  settings.gpu_drawing = graphics::gpu_draws(settings.scene.renderer, gpu_renderer.get(), video);
  settings.resolve_looks();
  auto scene_settings{settings.scene};
  if(settings.window_resolution) {
    scene_settings.resolution = {std::clamp(view_size.width, resolution_limits::minimum_width, resolution_limits::maximum_width),
                                 std::clamp(view_size.height, resolution_limits::minimum_height, resolution_limits::maximum_height)};
  }
  renderer->configure(scene_settings);
  // A frame the GPU fails to draw is drawn on the CPU, with the looks the CPU's defaults give.
  if(settings.gpu_drawing) {
    settings.apply_looks(scene_settings, false);
    renderer->configure_fallback(scene_settings);
  }
}

// The made-up tilt at seconds from the start: Core Motion's samples, 60 a second, made up to then, each steadied as the
// device's are, unless the run flies it raw; the shaky hand's are measured while measuring says so.
tilt_reading touch_game::state::made_up_tilt(double const seconds, bool const measuring) {
  // After a pause of more than a second, as when the simulator is suspended, the samples missed are skipped rather than
  // made up, and the steadying starts afresh, as the device's does after a gap; a stretch of the shaky hand's flight the
  // pause falls in, however many, isn't measured.
  if(double const skipped_from{static_cast<double>(tilt_samples) / samples_per_second}; seconds - skipped_from > 1.0) {
    for(std::size_t window{0}; window < std::size(shaky_windows); ++window) {
      if(shaky_windows[window].from <= seconds && skipped_from < shaky_windows[window].to) shaky_paused[window] = true;
    }
    tilt_samples = static_cast<std::int64_t>(std::floor(seconds * samples_per_second));
    tilt_steady_reset(&steady);
  }
  for(; static_cast<double>(tilt_samples) / samples_per_second <= seconds; ++tilt_samples) {
    double const at{static_cast<double>(tilt_samples) / samples_per_second};
    tilt_vec3 const gravity{options.tilt_shaky ? shaky_hand::gravity(tilt_samples)
                            : held_at(25.0 * std::sin(2.0 * std::numbers::pi * at / 6.0), 40.0 + 15.0 * std::sin(2.0 * std::numbers::pi * at / 9.0))};
    tilt_angles const measured{tilt_deflection(gravity, TILT_LANDSCAPE_RIGHT, tilt_default_reference(TILT_LANDSCAPE_RIGHT))};
    tilt_deflection_now = options.raw_tilt ? measured : tilt_steady_step(&steady, measured, 1.0 / samples_per_second);
    if(options.tilt_shaky) {
      // A sample out of flight, as when the menus are up, leaves a gap in its stretch, which then isn't measured.
      for(std::size_t window{0}; window < std::size(shaky_windows); ++window) {
        if(!measuring && at >= shaky_windows[window].from && at < shaky_windows[window].to) shaky_paused[window] = true;
      }
      if(measuring && shaky_measured < std::size(shaky_windows)) {
        auto const &window{shaky_windows[shaky_measured]};
        if(at >= window.from && at < window.to) shaky_flight.stick(at, tilt_shape(tilt_deflection_now, 1.0));
      }
    }
  }
  return {.deflection{tilt_deflection_now}, .sensitivity{1.0}, .walk{tilt_deflection_now.roll, tilt_deflection_now.roll}};
}

// The walking hand's pilot at seconds from the start, for the simulator's log: once a second, the tilt, the turn it asks
// for, the heading and the view's pitch; and once each of the hand's stretches ends, by the seconds walked, whether the
// pilot did as it meant.
void touch_game::state::report_walking(double const seconds, tilt_reading const &tilt, double const tilt_walked) {
  auto const &pilot{game->pilot()};
  if(walking_heading) walking_turned -= std::bit_cast<int16_t>(static_cast<maths::angle>(pilot.attitude.heading - *walking_heading)) * 360.0 / 65'536.0;
  walking_heading = pilot.attitude.heading;
  if(walking_place) walking_strafed += moved_right(*walking_place, pilot.position, pilot.attitude.heading);
  walking_place = pilot.position;
  double const view{-std::bit_cast<int16_t>(pilot.attitude.pitch) * 360.0 / 65'536.0};
  for(auto const &line : walking.frame(walked, walking_turned, walking_strafed, view)) std::cout << line << '\n';
  if(seconds - walking_reported >= 1.0) {
    walking_reported = seconds;
    // The tilt is the hand's as it was held at the start of the frame, before it walked the frame's seconds: its line
    // goes by those, in the stretch they fall in.
    auto const *const stretch{walking_stretch_at(tilt_walked)};
    std::cout << std::format("on foot at {:.0f} s, {:.1f} s walking ({}): tilt roll {:+5.1f} pitch {:+5.1f} degrees, turning {:+5.1f} degrees a second (positive right); "
                             "heading {:5.1f}, turned {:+7.1f} since walking began; view pitch {:+5.1f} degrees (positive up)\n",
                             seconds, tilt_walked, stretch ? stretch->name : "after the stretches", tilt.deflection.roll * 180.0 / std::numbers::pi,
                             tilt.deflection.pitch * 180.0 / std::numbers::pi, tilt_walk_turn(tilt.walk.tilt, tilt.sensitivity),
                             static_cast<maths::angle>(-pilot.attitude.heading) * 360.0 / 65'536.0, walking_turned, view);
  }
  std::cout << std::flush;
}

// The aircraft flown by the shaky hand, at seconds from the start, measured over each of its stretches, and what each
// did printed once it ends, unless the aircraft came down in it; and how far the steadying trails the tilt, once, first.
void touch_game::state::measure_shaky_flight(double const seconds) {
  if(shaky_measured >= std::size(shaky_windows)) return;
  auto const &window{shaky_windows[shaky_measured]};
  if(seconds < window.from) return;
  if(seconds < window.to) {
    if(!flying_clear(*game)) {
      shaky_came_down = true;
      return;
    }
    auto const &attitude{game->craft().attitude};
    shaky_flight.aircraft(seconds, std::bit_cast<int16_t>(attitude.roll) * 360.0 / 65'536.0, std::bit_cast<int16_t>(attitude.pitch) * 360.0 / 65'536.0);
    return;
  }
  if(shaky_measured == 0) std::cout << describe(measure_lag()) << '\n';
  auto const summary{shaky_flight.summarise()};
  if(shaky_paused[shaky_measured]) {
    std::cout << "shaky hand, " << window.name << ": a pause, or time out of flight, fell in it, so it isn't measured" << std::endl;
  } else if(shaky_came_down) {
    std::cout << "shaky hand, " << window.name << ": the aircraft came down in it, so it isn't measured" << std::endl;
  } else if(summary) {
    std::cout << describe(window, options.raw_tilt, *summary) << std::endl;
  } else {
    std::cout << "shaky hand, " << window.name << ": too few frames to measure" << std::endl;
  }
  shaky_flight = {};
  shaky_came_down = false;
  ++shaky_measured;
}

void touch_game::state::launch(game::launch_request const &launch) {
  sound.reset(campaign->current_campaign() == world::campaign_id::earth ? interface_assets : expansion_assets);
  theatre_name = launch.theatre;
  reserve_aircraft = launch.reserve_aircraft;
  player_before.reset();
  flight_started = true;
  aboard = -1;
  tilt_aloft = false;                                                          // Each free flight with a made-up tilt starts in the air,
  walked = -1;                                                                 // but the walking hand's, which starts on the ground.
  walking_reported = -1;
  walking_heading.reset();
  walking_place.reset();
  walking_turned = 0;
  walking_strafed = 0;
  walking = {};
  planted.reset();
  seek_charge = true;
  carried_charge = on_platform = false;
  steering = {};                                                               // The last flight's keys don't hold off the tilt in this one.
  editing_session = launch.editing;
  demonstration_session = !launch.recording.empty();
  flight_kind = launch.training ? "training" : editing_session ? "builder" : demonstration_session ? "demonstration" : "sortie";
  parked = launch.training || editing_session || demonstration_session;        // Only a free flight begins in the aircraft.
  ++launches;
  on_ground_seen.reset();
  outcomes_seen = 0;
  losses_seen = 0;
  auto world{launch.training ? world::generate_training(geometry, *launch.training) : world::load_theatre(theatre_name)};
  if(auto saved{launch.training || demonstration_session || editing_session ? std::nullopt : campaign->load_world(theatre_name)}) {
    saved->sky = world.sky;
    saved->environment = world.environment;
    saved->briefing = std::move(world.briefing);
    saved->missions = std::move(world.missions);
    world = std::move(*saved);
  }
  world.expansion = campaign->current_campaign() == world::campaign_id::other_worlds;
  world::select_airfield(world, launch.airfield);
  game = std::make_unique<game::session>(geometry, std::move(world), reserve_aircraft);
  game->set_experimental_clearance(game->world().expansion || (campaign->active_pilot() && campaign->active_pilot()->awards(game::medal::combat_master) != 0));
  // A frame the last flight left drawing is never finished, and the GPU renderer is told so before the scene goes.
  renderer->attach(nullptr);
  renderer = std::make_unique<graphics::scene_renderer>(geometry, cockpit, video);
  renderer->configure(preferences().scene);
  renderer->finish_on_gpu(true);
  renderer->initialise(game->camera().position, game->random_stream());
  game->set_invincible(launch.invincible);
  if(launch.editing) game->begin_builder();
  if(demonstration_session) game->begin_recording(expansion_assets.file("dmo/" + launch.recording + ".dmo"));
  // The walking hand walks a free flight, which starts on foot; not training, a demonstration, the builder or a flight
  // from the reserve's aircraft.
  walking_session = options.tilt_walk && !launch.training && !demonstration_session && !launch.editing &&
                    game->player() == game::player_mode::on_foot;
  if(!launch.comments) game->press(game::action::toggle_messages);
  game->set_beginner_flight(front->flight_controls().beginner_flight);
  front->begin_flight();
  // A menu shortcut can launch on its press; its later release belongs to that menu, not the new flight or editor.
  for(int code{keys::space}; code <= keys::last; ++code) {
    if(held_keys.test(static_cast<unsigned int>(code))) keys->consumed_key_releases.set(static_cast<unsigned int>(code));
  }
  observer = game->camera();
  flight_frame_valid = false;
  clock_was_flying = true;
}

bool touch_game::state::gpu_dropped() noexcept {
  return gpu_renderer && gpu_renderer->take_dropped();
}

void touch_game::state::draw_on_processor(game::input_state const &input, bool const preview) {
  renderer->attach(nullptr);
  renderer->fall_back();
  static_cast<void>(draw_flight(input, preview));
  renderer->attach(gpu_renderer.get());
}

bool touch_game::state::draw_flight(game::input_state const &input, bool const preview) {
  auto &settings{preferences()};
  observer = game->render_camera(settings.gpu_drawing && settings.scene.replacement_models);
  if(observer.guide) observer.guide->from_top = guide_from_top;
  graphics::instrument_telemetry const telemetry{
    .aircraft{game->craft()},
    .controls{input.stick},
    .paused{game->is_paused()},
    .completed{game->statistics().objectives_completed != 0},
    .autopilot{game->autopilot_engaged()},
    .low_altitude{game->low_altitude_warning()},
    .timer{static_cast<uint16_t>(game->timer())},
    .bombs{game->bomb_supply()},
    .rocket_colour{game->rocket_indicator_colour()},
    .damage{&game->aircraft_damage()},
    .slalom{false},
    .slalom_progress{game->slalom_progress()},
  };
  auto const *const panel{!game->in_map() && game->player() == game::player_mode::in_aircraft ? &telemetry : nullptr};
  flight_frame_kept = false;
  if(preview) {
    renderer->preview(game->world(), observer, game->frame_number(), static_cast<uint16_t>(game->timer()), game->random_stream(), flight_frame, panel);
  } else if(!game->in_builder()) {
    // Nothing of it comes back unless something on the processor needs it, such as a radio message's backdrop.
    flight_frame_kept = renderer->render_kept(game->world(), observer, game->frame_number(), static_cast<uint16_t>(game->timer()), game->random_stream(), flight_frame, panel);
  } else {
    renderer->render(game->world(), observer, game->frame_number(), static_cast<uint16_t>(game->timer()), game->random_stream(), flight_frame, panel);
  }
  if(gpu_dropped()) {
    flight_frame_valid = flight_frame_kept = false;
    return false;
  }
  if(game->in_builder()) {
    // The mission builder's keys and its message across the top, as the desktop game draws them.
    render::framebuffer builder_overlay;
    graphics::interface_canvas overlay{builder_overlay, interface_assets.file("font8.bin"), 8};
    overlay.rectangle(0, 0, 640, 34, {0, 0, 0});
    overlay.text(4, 2, "MISSION BUILDER  Shift: cursor/commit  Ctrl: hide  C: create  Space: select", {255, 255, 85});
    overlay.text(4, 10, "Alt+arrows/PgUp/PgDn: move  A+arrows: rotate  +/-: type  []: quality  D: delete", {255, 255, 85});
    overlay.text(4, 18, "F9: special  F10: complete  H/Alt+H: height  B: map  F5: save and return", {255, 255, 85});
    overlay.text(4, 26, game->message(), {255, 255, 255});
    double const ui_scale{flight_frame.height / 350.0};
    for(unsigned int y{0}; y < std::min(flight_frame.height, static_cast<unsigned int>(34 * ui_scale)); ++y) {
      for(unsigned int x{0}; x < flight_frame.width; ++x) {
        auto const source_x{static_cast<unsigned int>(x / ui_scale)};
        auto const source_y{static_cast<unsigned int>(y / ui_scale)};
        flight_frame.pixels[y * flight_frame.width + x] = source_x < 640 ? builder_overlay.pixels[source_y * 640 + source_x] : render::rgba_pixel{0, 0, 0};
      }
    }
  }
  flight_frame_valid = true;
  if(!flight_frame_kept) frame = flight_frame;
  return true;
}

void touch_game::state::finish_sortie(game::input_state const &input) {
  auto const result{game->results(front->take_abort())};
  // An outcome that ends the flight ends it in the frame it happens, before a frame in flight could tell of it.
  note_outcomes(result);
  if(session_log) {
    session_log->line("result", "kind={} world={} status={} score={} objectives={} aircraft_lost={} damage={} seconds={}", flight_kind, telemetry::token(theatre_name),
                      outcome_names(result.status), game::calculate_score(result, game::score_context::campaign), result.objectives_completed, result.aircraft_lost, result.maximum_damage,
                      result.elapsed_seconds);
  }
  auto const previous{campaign->active_pilot() ? std::optional{*campaign->active_pilot()} : std::nullopt};
  auto const active_theatre{campaign->active_theatre()};
  auto const theatres{campaign->theatres()};
  auto const previous_theatre{theatre_name != "training" && active_theatre && *active_theatre < theatres.size() ? std::optional{theatres[*active_theatre].pilot} : std::nullopt};
  if(!demonstration_session) campaign->finish_sortie(theatre_name, game->snapshot(), result, reserve_aircraft);
  if(demonstration_session) {
    front->finish_editing();
    demonstration_session = false;
  } else if(editing_session) {
    auto const path{campaign->save_directory() / "custom_worlds" / (std::string{world::find_theatre(theatre_name).dos_name}
      + "_" + std::to_string(active_theatre && *active_theatre < theatres.size() ? theatres[*active_theatre].number : 0) + ".def")};
    auto exported{game->snapshot()};
    exported.expansion = true;
    platform::write_binary(path, world::encode_theatre(exported));
    auto briefing_path{path};
    briefing_path.replace_extension(".twr");
    platform::write_binary(briefing_path, world::theatre_briefing(theatre_name));
    front->finish_editing();
    editing_session = false;
  } else {
    front->finish_sortie(result, previous ? &*previous : nullptr, previous_theatre ? &*previous_theatre : nullptr);
  }
  if(result.has(game::sortie_status::earth_saved)) {
    // The ending starts from the last indexed flight page, which only the CPU renderer draws in full.
    if(renderer->gpu_active(observer)) {
      draw_on_processor(input, false);
    }
    front->begin_ending(renderer->indexed_frame(), renderer->colours());
  }
}

void touch_game::state::end_record() {
  if(!record_pending) return;
  record_pending = false;
  if(!frame_timer.running()) return;
  auto &settings{preferences()};
  auto record{frame_timer.end()};
  record.width = timed_from_gpu ? gpu_renderer->finished_size().width : frame.width;
  record.height = timed_from_gpu ? gpu_renderer->finished_size().height : frame.height;
  record.gpu = renderer->gpu_active(observer);
  frame_overlay.add(record);
  if(frame_log.is_open()) {
    if(frame_records.empty()) {
      std::string description{std::format("{}, renderer {}", port_name, settings.scene.renderer == graphics::renderer_kind::gpu ? "gpu" : "cpu")};
      if(gpu_renderer) description += " (" + gpu_renderer->device() + ")";
      if(!gpu_problem.empty()) description += ", the GPU renderer unavailable: " + gpu_problem;
      if(gpu_renderer && !gpu_renderer->finishing_failure().empty()) description += ", frames read back: " + gpu_renderer->finishing_failure();
      if(scene) description += std::format(", scene {}", scene->name);
      description += std::format(", render threads {}, looks:", settings.scene.render_threads == 0 ? std::string{"auto"} : std::to_string(settings.scene.render_threads));
      for(auto const &look : game::modern_looks) description += std::format(" {} {}", game::look_flag(look), settings.scene.*look.value ? "on" : "off");
      render::write_log_header(frame_log, description);
      first_flight_frame = timed_at;
    }
    render::write_log_record(frame_log, frame_records.size(), record);
    frame_records.push_back(record);
    last_flight_frame = timed_at;
  }
}

void touch_game::state::write_summary() {
  if(!frame_log.is_open()) return;
  if(frame_records.empty()) render::write_log_header(frame_log, "no flight frames were timed");
  auto const summary{render::summary_text(render::summarise(frame_records, frame_warm_up), frame_warm_up)};
  frame_log << summary;
  // The frames shown a second, by the display's refresh, which the frames' own times above leave out.
  if(last_flight_frame > first_flight_frame && frame_records.size() > 1) {
    frame_log << std::format("# shown: {:.1f} frames a second over {:.1f} s of flight\n", static_cast<double>(frame_records.size() - 1) / (last_flight_frame - first_flight_frame),
                             last_flight_frame - first_flight_frame);
  }
  frame_log.flush();
  std::cout << summary;
}

bool touch_game::state::on_foot() const {
  /// Walking, with the walking controls, rather than flying an aircraft, from inside it or by remote
  return game->player() == game::player_mode::on_foot && !game->remote_control();
}

bool touch_game::state::halted() const {
  /// In flight, the session stands still while paused or in its map
  return game->is_paused() || game->in_map();
}

bool touch_game::state::walking_live() const {
  /// The walking hand's free flight, on foot in flight, the session walking the pilot: not paused, as for a radio message,
  /// nor in the map or the builder
  return walking_session && front->in_flight() && !scripted && on_foot() && !halted() && !game->in_builder();
}

std::bitset<game::control_count> touch_game::state::actable_controls() const {
  /// The controls a bound key's release acts on now: none in a scene's scripted flight or the mission builder, in the map
  /// only the map's own, which closes it, and otherwise those whose binding applies, on foot or in flight as the player is
  /// now
  std::bitset<game::control_count> actable;
  if(keys->scripted || game->in_builder()) return actable;
  bool const mapping{game->in_map()};
  bool const walking{on_foot()};
  for(auto const &binding : front->options().bindings) {
    if((!mapping || binding.id == game::control_id::map) && game::applies(binding, walking)) actable.set(static_cast<std::size_t>(binding.id));
  }
  return actable;
}

bool touch_game::state::charge_waits() {
  /// Whether a charge the pilot planted is there to set off, as combat::arm_charges finds it: looked for among all the world's
  /// objects only as a flight starts, as one is planted and as one is gone. Whose it is needn't be asked, as nobody else plays
  /// here
  auto const &objects{game->world().objects};
  auto waits{[&](unsigned int const index){
    auto const &object{objects[index]};
    return object.type == world::object_type::bomb && object.has(world::object_flag::present) && (object.flags & 4u) != 0;
  }};
  if(planted && (*planted >= objects.size() || !waits(*planted))) {
    planted.reset();
    seek_charge = true;                                                        // There may be another.
  }
  bool const carries{game->supply().charge_available};
  if(std::exchange(carried_charge, carries) && !carries) seek_charge = true;
  if(!planted && std::exchange(seek_charge, false)) {
    for(unsigned int index{0}; index < objects.size() && !planted; ++index) {
      if(waits(index)) planted = index;
    }
  }
  return planted.has_value();
}

void touch_game::state::describe_controls(shown_frame &shown) {
  /// The controls that can act now, which of them are on, and, where the cockpit's panel is drawn, where its gauges are:
  /// as the scene renderer places the 640x350 panel, at the foot of the frame, scaled by whole steps where it can be, its
  /// gauges its lowest 150 rows
  bool const mapping{game->in_map()};
  shown.available = actable_controls();
  if(shown.walking) {
    // Only while they can do something.
    if(!charge_waits()) shown.available.reset(static_cast<std::size_t>(game::control_id::detonate));
    if(!on_platform) shown.available.reset(static_cast<std::size_t>(game::control_id::drop_through));
  }
  auto light{[&](game::control_id const id, bool const on){
    shown.lit.set(static_cast<std::size_t>(id), on);
  }};
  bool const in_aircraft{game->player() == game::player_mode::in_aircraft};
  using control = game::control_id;
  light(control::flaps, (in_aircraft || game->remote_control()) && game->craft().flaps);
  light(control::autopilot, game->autopilot_engaged());
  light(control::map, mapping);
  light(control::messages, game->messages_enabled());
  light(control::remote, game->remote_control());
  light(control::look, game->look_mode_on());
  light(control::rear, game->rear_mirror());
  light(control::cockpit, game->cockpit_shown());
  light(control::ground, game->ground_detail_shown());
  light(control::sound, sound_on);
  light(control::parachute, game->player() == game::player_mode::on_foot && game->pilot().parachute);
  shown.chasing = game->chasing();
  auto const &supply{game->supply()};
  shown.readings = {
    .throttle{game->craft().throttle},
    .most{game->aircraft_damage().maximum_throttle},
    .missiles{missiles_ready(supply.missile_average)},
    .rounds{front->options().sustained_fire ? std::nullopt : std::optional{rounds_ready(supply.gun_average)}},
    .bombs{supply.bombs},
    .charges{supply.charge_available ? 1u : 0u},
  };
  // The panel is drawn in the cockpit's view only, and not over the map.
  if(in_aircraft && !mapping && observer.cockpit && shown.size.width != 0 && shown.size.height != 0) {
    double const width{static_cast<double>(shown.size.width)};
    double const height{static_cast<double>(shown.size.height)};
    double const available{std::min(width / 640.0, height / 350.0)};
    double const scale{available >= 1.0 ? std::floor(available) : available};
    shown.gauges = frame_area{.left{(width - 640.0 * scale) * 0.5}, .top{height - 150.0 * scale}, .width{640.0 * scale}, .height{150.0 * scale}};
  }
}

void touch_game::state::observe(double const now, hands const &held) {
  /// Where the player is, when it changes; what happens to the aircraft as it happens; and the aircraft's state, the
  /// stick the tilt or a controller gives, or on foot the turn and the look the tilt gives, and the sortie's outcomes so
  /// far, once a second
  if(!session_log) return;
  auto &log{*session_log};
  auto const &settings{preferences()};
  bool const flying{front->in_flight()};
  whereabouts const here{
    .page{front->current_page()},
    .player{game->player()},
    .remote{game->remote_control()},
    .chasing{game->chasing()},
    .map{game->in_map()},
    .builder{game->in_builder()},
    .paused{game->is_paused()},
    .renderer{settings.scene.renderer},
    .gpu_drawing{settings.gpu_drawing},
    .aircraft{game->craft().variant},
    .launches{launches},
  };
  bool const player_changed{last_seen && last_seen->launches == here.launches && last_seen->player != here.player};
  if(player_changed) log.line("event", "name=player from={} to={}", player_name(last_seen->player), player_name(here.player));
  if(!last_seen || *last_seen != here) {
    std::string_view const view{here.builder ? "builder" : here.map ? "map" : here.chasing ? "chase" : "cockpit"};
    std::string_view const drawing{here.gpu_drawing ? "gpu" : "cpu"};
    log.set_scene(flying ? std::format("{}:{}:{}:{}{}", theatre_name, here.remote ? "remote" : player_name(here.player), view, drawing, here.paused ? ":paused" : "")
                         : std::format("menu:{}", page_name(here.page)));
    log.line("context", "scene={} page={} kind={} world={} aircraft={} player={} remote={:d} view={} paused={:d} renderer={} drawing={}", log.scene(),
             page_name(here.page), flight_kind, telemetry::token(theatre_name), aircraft_name(here.aircraft), player_name(here.player), here.remote, view,
             here.paused, here.renderer == graphics::renderer_kind::gpu ? "gpu" : "cpu", drawing);
    last_seen = here;
  }
  if(!flying) return;
  auto const &craft{game->craft()};
  bool const flown{here.player == game::player_mode::in_aircraft || here.remote};
  auto const readings{graphics::read_hud(craft)};
  if(flown && on_ground_seen && *on_ground_seen != craft.on_ground) {
    log.line("event", "name={} speed={:.0f}", craft.on_ground ? "touchdown" : "liftoff", readings.airspeed);
  }
  on_ground_seen = flown ? std::optional{craft.on_ground} : std::nullopt;
  if(!player_changed && now - sampled < 1.0) return;
  // The outcomes so far, which the session works out from the whole world: once a second, or as the player changes.
  note_outcomes(game->results());
  if(now - sampled < 1.0) return;
  sampled = now;
  // What has turned the pilot. A finger may have looked up or down alone, which is no turn.
  std::string turned_by;
  for(auto const &[name, did] : {std::pair{"key", turned_by_key}, {"drag", turned_by_drag}, {"tilt", turned_by_tilt}}) {
    if(did) turned_by += (turned_by.empty() ? "" : "+") + std::string{name};
  }
  bool const by_finger{turned_by_drag || dragged.up != 0};
  auto const drags{by_finger ? std::format(" drag_turn={:.1f} drag_look={:.1f}", dragged.right, dragged.up) : std::string{}};
  // A key or a finger did without the tilt walking, as with tilt off or a controller connected.
  if(!steered.walking && (turned_by_key || by_finger)) {
    log.line("walk", "source=none{} by={}", drags, turned_by_key && turned_by_drag ? "key+drag" : turned_by_drag ? "drag" : turned_by_key ? "key" : "none");
    turned_by_key = turned_by_drag = false;
    dragged = {};
  }
  // What the last frame steered by.
  std::string_view const source{options.made_up_tilt() ? "made_up" : "tilt"};
  if(steered.by_controller) {
    log.line("stick", "source=controller x={:.3f} y={:.3f} rudder={:.3f}", held.stick_x, held.stick_y, held.rudder);
  } else if(steered.walking) {
    // On foot the tilt, steadied as it always is, held to the side and forward or back of its centre in degrees, the
    // tilt to the side that makes, with the part of it that is lean, and the turn it asks for in degrees a second, positive
    // right, and the view's pitch it holds in degrees, positive up; and since the last such line, how far the device swung
    // about the vertical, positive clockwise from above, and how far the pilot turned by the lean and by what the swing added
    // to it, positive right, in degrees; how far a finger turned the view, if one did, positive right and up; and which of a
    // key, a finger and the tilt has.
    auto const &tilt{*steered.walking};
    log.line("walk", "source={} roll={:.1f} pitch={:.1f} tilt={:.1f} lean={:.1f} turn={:.1f} look={:.1f} swing={:.1f} lean_turn={:.1f} swing_turn={:.1f}{} by={}", source,
             tilt.deflection.roll * 180.0 / std::numbers::pi, tilt.deflection.pitch * 180.0 / std::numbers::pi, tilt.walk.tilt * 180.0 / std::numbers::pi,
             tilt.walk.lean * 180.0 / std::numbers::pi, tilt_walk_turn(tilt.walk.tilt, tilt.sensitivity), look_by_tilt(tilt), swung,
             lean_turned, swing_turned, drags, turned_by.empty() ? "none" : turned_by);
    forget_turns();
  } else if(steered.stick) {
    // The stick as flown: steadied, as the device's tilt always is, unless the made-up tilt is flown raw.
    log.line("stick", "source={} x={} y={} steadied={:d}", source, steered.stick->axes.x, steered.stick->axes.y, !options.raw_tilt);
  } else {
    log.line("stick", "source=none");
  }
  if(flown) {
    log.line("flight", "speed={:.0f} alt={:.0f} heading={:.0f} pitch={:.1f} roll={:.1f} throttle={} flaps={:d} ground={:d} stalled={:d} autopilot={:d} brakes={:d} rudder={}", readings.airspeed,
             readings.altitude, compass_degrees(craft.attitude.heading), signed_degrees(craft.attitude.pitch), signed_degrees(craft.attitude.roll), craft.throttle,
             craft.flaps, craft.on_ground, craft.stalled, game->autopilot_engaged(), brakes_given, rudder_given);
    forget_slides();
  } else if(here.player == game::player_mode::on_foot) {
    // Where the pilot faces, by the compass, which grows turning right.
    log.line("pilot", "heading={:.1f}", compass_degrees(static_cast<maths::angle>(-game->pilot().attitude.heading)));
  }
}

void touch_game::state::forget_turns() {
  /// The sums for the record's next walk line start afresh
  swung = lean_turned = swing_turned = 0;
  turned_by_key = turned_by_tilt = turned_by_drag = false;
  dragged = {};
}

void touch_game::state::forget_slides() {
  /// What the record's next flight line says of the rudder and the brakes starts afresh
  rudder_given = 0;
  brakes_given = false;
}

void touch_game::state::note_outcomes(game::sortie_statistics const &result) {
  /// Each outcome the sortie hasn't told the session of, and each aircraft lost
  if(!session_log) return;
  for(auto const &[flag, name] : outcomes) {
    if((result.status & std::to_underlying(flag)) != 0 && (outcomes_seen & std::to_underlying(flag)) == 0) session_log->line("event", "name={}", name);
  }
  outcomes_seen = static_cast<uint16_t>(outcomes_seen | result.status);
  if(result.aircraft_lost > losses_seen) session_log->line("event", "name=aircraft_lost count={}", result.aircraft_lost);
  losses_seen = result.aircraft_lost;
}

touch_game::touch_game(launch_options options, std::filesystem::path const &documents, void *const device, void *const queue, metal::chip_watch *const watch) :
  self{std::make_unique<state>(std::move(options), documents, device, queue, watch)} {}

touch_game::~touch_game() {
  self->end_record();
  render::active_frame_timer = nullptr;
  self->write_summary();
}

bool touch_game::renew_graphics(void *const queue, bool const on_processor) {
  auto &s{*self};
  drop_frame_timing();
  s.timed_from_gpu = false;
  // A frame kept on the old chip's side is lost.
  if(s.flight_frame_kept) s.flight_frame_valid = s.flight_frame_kept = false;
  // Not the settings' word, from before the last frame, in which it may have failed.
  bool const drew{graphics::gpu_draws(s.preferences().scene.renderer, s.gpu_renderer.get(), s.video)};
  s.renderer->attach(nullptr);
  static_cast<void>(s.gpu_renderer.release());
  s.queue = queue;
  if(on_processor && s.gpu_problem.empty()) s.gpu_problem = "the graphics chip stopped answering";
  // Made now rather than for the next frame, to tell of one that can't be.
  s.choose_renderer();
  return drew && !graphics::gpu_draws(s.preferences().scene.renderer, s.gpu_renderer.get(), s.video);
}

std::string touch_game::take_gpu_failure() {
  // Looked for now, not with the next frame: there may be none before the graphics are set up again.
  self->note_failure();
  return std::exchange(self->gpu_failure, {});
}

bool touch_game::without_gpu() const {
  return !self->gpu_problem.empty();
}

void touch_game::set_view_size(render::video_size const pixels, double const guide_from_top) {
  self->view_size = pixels;
  self->guide_from_top = guide_from_top;
}

void touch_game::set_menu_screen(graphics::menu_screen const &screen) {
  auto const acts{self->front->acts()};
  self->front->use_screen(screen);
  if(self->front->acts() != acts) self->menu->resized();
}

void touch_game::key(int const code, key_action const change, int const modifiers) {
  auto &s{*self};
  if(code < 0 || code > keys::last) return;
  s.held_keys.set(static_cast<unsigned int>(code), change != key_action::release);
  game::handle_key(*s.keys, code, change, modifiers);
}

void touch_game::character(uint32_t const codepoint, int const key) {
  game::handle_letter(*self->keys, codepoint, key);
}

bool touch_game::chasing() const noexcept {
  /// The session's own view, which the keyboard's view keys change too
  return self->game && self->game->chasing();
}

std::optional<bool> touch_game::walking() const {
  return self->game && self->front->in_flight() ? std::optional{self->on_foot()} : std::nullopt;
}

void touch_game::control(game::control_id const id) {
  /// As a bound key's release does, where it would act
  auto &s{*self};
  if(!s.front->in_flight() || !s.actable_controls().test(static_cast<std::size_t>(id))) return;
  game::activate_control(*s.keys, id);
}

void touch_game::touch_menu(render::frame_point const at, double const now) {
  auto &s{*self};
  if(!s.keys->scripted) s.menu->press(at, now);
}

void touch_game::move_on_menu(render::frame_point const at) {
  self->menu->move(at);
}

void touch_game::lift_from_menu(render::frame_point const at, double const held, double const now) {
  /// Taps are recorded beside the pad's buttons, which the same presses are counted with
  auto &s{*self};
  auto const gesture{s.menu->release(at, now)};
  if(!gesture || !s.session_log) return;
  if(gesture->item) {
    s.session_log->line("touch", "control=item held={:.3f} page={} item={}", held, page_name(gesture->page), *gesture->item);
  } else {
    s.session_log->line("scroll", "page={} rows={}", page_name(gesture->page), gesture->rows);
  }
}

void touch_game::cancel_menu_touch() {
  self->menu->cancel();
}

std::vector<touch_game::menu_item> touch_game::to_tap() const {
  std::vector<menu_item> items;
  if(self->front->in_flight()) return items;
  for(auto const &spot : self->front->tappable()) {
    items.push_back({.name{name_of(spot)}, .middle{.x{(spot.left + spot.right) / 2.0}, .y{(spot.top + spot.bottom) / 2.0}}});
  }
  return items;
}

std::string_view touch_game::page() const {
  return page_name(self->front->current_page());
}

void touch_game::frame_seen(double const now) {
  self->menu->frame(now);
}

void touch_game::menu_unseen() {
  self->menu->unseen();
}

bool touch_game::page_seen() const {
  return self->menu->seen();
}

void touch_game::end_frame_timing() {
  /// The record closes now rather than when the next frame begins
  self->end_record();
}

void touch_game::drop_frame_timing() {
  /// A frame the screen never showed leaves no record
  auto &s{*self};
  if(!s.record_pending) return;
  s.record_pending = false;
  s.frame_timer.cancel();
}

void touch_game::leave() {
  auto &s{*self};
  // The time away isn't the last frame's.
  s.end_record();
  s.held_keys.reset();
  s.keys->bound_keys.reset();
  s.menu->cancel();
  if(s.front->in_flight() && !s.keys->scripted) s.front->show_menu(&s.game->world(), s.game->results());
  s.game->suspend_clock();
  // The session hears of the menu now, not once the app is back, so that the time away is the menu's.
  if(!s.front->in_flight()) s.observe(s.previous_time, hands{});
}

void touch_game::hold_sound(bool const held) {
  auto &s{*self};
  s.audio_held = held;
  if(held) s.audio_output.reset();
}

bool touch_game::ready_to_capture(double const seconds) const noexcept {
  auto const &s{*self};
  // The walking hand's stills are taken by the seconds the pilot has walked, which a pause or a slow frame holds back
  // and fast forward speeds up, of the pilot walking; in a session it doesn't walk, as training, by the clock.
  if(s.options.tilt_walk && s.walking_session) return s.walked >= s.options.capture_at && s.walking_live();
  if(seconds < s.options.capture_at) return false;
  return s.options.hold_at < 0 || (s.scripted && s.scene_fed >= s.options.hold_at && s.front->in_flight());
}

void touch_game::record(telemetry::recorder *const session) {
  /// A new session hears where the player is from the start, and of what happens from then on
  auto &s{*self};
  s.session_log = session;
  s.last_seen.reset();
  s.sampled = -1;
  s.forget_turns();
  s.turn_notes = {};
  s.forget_slides();
  // What happened before it isn't its to tell.
  s.on_ground_seen.reset();
  auto const result{s.game->results()};
  s.outcomes_seen = result.status;
  s.losses_seen = result.aircraft_lost;
}

std::optional<tilt_vec3> touch_game::hand_gravity() const {
  /// The walking hand goes by the seconds the session has walked the pilot, so that a pause or a slow frame holds it too. A
  /// set hold begins at the default centre, which the flight's centre is taken from, and is made half a second in
  auto const &s{*self};
  if(s.options.tilt_walk) return walking_gravity(s.walked);
  if(!s.options.tilt_roll) return std::nullopt;
  bool const made{s.tilt_aloft && s.aloft_for >= 0.5};
  return made ? held_at(*s.options.tilt_roll, *s.options.tilt_back) : held_at(0.0, 40.0);
}

tilt_vec3 touch_game::hand_rotation() const {
  /// None while a pause holds the walking hand
  return self->options.tilt_walk && self->walking_live() ? walking_rotation(self->walked) : tilt_vec3{};
}

double touch_game::hand_time() const noexcept {
  return self->hand_time;
}

std::optional<game::control_id> touch_game::hand_push() const {
  auto const &s{*self};
  auto const *const stretch{s.walking_live() ? walking_stretch_at(s.walked) : nullptr};
  return stretch ? stretch->pushed : std::nullopt;
}

render::framebuffer const *touch_game::captured() {
  /// A frame kept on the GPU that can't be read back is no capture, rather than an older frame
  auto &s{*self};
  if(s.flight_frame_kept && s.front->in_flight()) return s.renderer->read_kept(s.flight_frame) && !s.gpu_dropped() ? &s.flight_frame : nullptr;
  return &s.frame;
}

bool touch_game::frame(double const now, hands const &held, shown_frame &shown) {
  auto &s{*self};
  auto &front{*s.front};
  auto &settings{s.preferences()};
  if(s.started < 0) s.started = now;
  if(s.previous_time < 0) s.previous_time = now;
  s.end_record();
  render::active_frame_timer = s.frame_log.is_open() || s.keys->frame_times_shown ? &s.frame_timer : nullptr;
  if(render::active_frame_timer) s.frame_timer.begin();
  if(s.keys->close_requested) return false;
  if(std::exchange(s.keyboard, held.keyboard) && !held.keyboard) {
    // Keys held as their keyboard went are let go of, as no release may come.
    s.held_keys.reset();
    s.keys->bound_keys.reset();
    s.keys->consumed_key_releases.reset();
  }
  // Keys the launch options press, each once its time has come.
  for(auto const &timed : s.options.presses) {
    if(timed.at <= now - s.started && timed.at > s.pressed_until) {
      key(timed.code, key_action::press, 0);
      key(timed.code, key_action::release, 0);
    }
  }
  s.pressed_until = now - s.started;
  if(s.options.seconds > 0 && now - s.started >= s.options.seconds) return false;
  s.sound.volume(static_cast<float>(settings.effects_volume));
  s.music.volume(static_cast<float>(settings.music_volume));
  if(s.clock_was_flying && !front.in_flight()) s.game->suspend_clock();
  s.clock_was_flying = front.in_flight();
  if(front.quitting()) return false;
  if(!s.audio_unavailable && !s.audio_held && (s.sound_on || front.music() != audio::music_cue::silent) && !s.audio_output) {
    try {
      s.audio_output = std::make_unique<platform::audio_output>([](void *const userdata, std::span<float> const samples) noexcept {
        auto &mix{*static_cast<state::audio_mix *>(userdata)};
        mix.effects.render(samples);
        mix.music.mix(samples);
      }, &s.mix);
    } catch(std::exception const &error) {
      std::cerr << "WARNING: audio unavailable: " << error.what() << std::endl;
      s.sound_on = false;
      s.audio_unavailable = true;
    }
  }
  if(auto const launch{front.take_launch()}) s.launch(*launch);
  if(front.in_flight()) s.game->resume_from_tower();
  // Free flight starts on foot, as the original's does; a made-up tilt has nobody to walk the pilot to an aircraft, so it
  // flies one from 300 metres over the theatre's start, along its runway, as a scripted flight starts.
  // A flight that starts in an aircraft is left alone, and so is the pilot who later leaves one.
  if(s.options.made_up_tilt() && !s.options.tilt_walk && !s.scripted && !s.tilt_aloft && front.in_flight()) {
    if(s.game->player() == game::player_mode::on_foot) {
      maths::world_position aloft{s.game->world().start};
      aloft.z += 30'000;
      s.game->begin_scripted_flight(aloft, {.heading{static_cast<maths::angle>(-8000)}, .pitch{0}, .roll{0}}, 5000, 160, false, 7, false);
    }
    s.tilt_aloft = true;
    s.aloft_for = 0;
  }
  auto sit_on_the_ground{[&s]{
    maths::world_position grounded{s.game->world().start};
    grounded.z = flight::landing_state::aircraft_height;
    s.game->begin_scripted_flight(grounded, {.heading{static_cast<maths::angle>(-8000)}, .pitch{0}, .roll{0}}, 0, 20, false, 7, false);
  }};
  if(s.options.parked && !s.parked && front.in_flight()) {
    if(s.game->player() == game::player_mode::on_foot) sit_on_the_ground();
    s.parked = true;
  }
  // The walking hand's pilot first sits a second in an aircraft on the ground there, its engine idling, to step out of it.
  if(s.walking_session && s.aboard < 0 && front.in_flight()) {
    sit_on_the_ground();
    s.aboard = 0;
  } else if(s.walked < 0 && s.aboard >= 1.0 && front.in_flight() && s.game->player() == game::player_mode::in_aircraft) {
    s.game->press(game::action::eject);
  }
  if(s.walked < 0 && s.walking_live()) s.walked = 0;
  if(front.take_map()) s.game->press(game::action::toggle_map);
  if(auto const relocation{front.take_relocation()}; relocation && s.game->may_start_at(*relocation)) s.game->relocate(*relocation);
  double const elapsed{std::min(now - s.previous_time, 0.1)};
  s.previous_time = now;
  s.hand_time += elapsed;
  if(s.tilt_aloft && front.in_flight() && !s.halted()) s.aloft_for += elapsed;
  front.advance(elapsed);
  game::input_state input;
  bool fast_forwarding{false};
  s.configure_renderer();
  if(!s.scripted) s.game->set_beginner_flight(front.flight_controls().beginner_flight);
  // A made-up tilt for the simulator, which measures none. The app reads the walking hand's and a set hold's as the
  // device's, from hand_gravity(); the walking hand steers only a free flight, not training, a demonstration or the builder.
  // A flight's first frame has no centre yet, nor has the frame the pilot leaves an aircraft: the app takes it once the
  // frame tells of either. The wave and the shaky hand are measured from a centre of their own, which is always there.
  bool const flight_started{front.in_flight() && std::exchange(s.flight_started, false)};
  std::optional<tilt_reading> tilt{held.tilt};
  bool const leaving{front.in_flight() && s.player_before == game::player_mode::in_aircraft && s.on_foot()};
  if(leaving) s.steering = {};                                                 // This walk has nothing of the last one's.
  if(tilt && (flight_started || leaving || (s.options.tilt_walk && !s.walking_session))) {
    tilt = tilt_reading{.sensitivity{tilt->sensitivity}, .measured{false}};
  } else if(s.options.tilt_wave || s.options.tilt_shaky) {
    bool const live{front.in_flight() && !s.scripted};
    tilt = s.made_up_tilt(now - s.started, live && s.game->player() == game::player_mode::in_aircraft);
  }
  s.steered = {};
  view_drag undone{};
  double drag_shown{0};
  double tilt_shown{0};
  double walk_shown{0};
  if(front.in_flight()) {
    // The walking hand holds keys too.
    auto const *const hand{s.walking_live() ? walking_stretch_at(s.walked) : nullptr};
    auto key_down{[&](int const code){
      return code >= 0 && code <= keys::last && (s.held_keys.test(static_cast<unsigned int>(code)) || (hand && hand->key == code));
    }};
    bool const walking{s.on_foot()};
    auto down{[&](game::control_id const id){
      auto const found{std::ranges::find(settings.bindings, id, &game::control_binding::id)};
      if(found == settings.bindings.end() || !game::applies(*found, walking)) return false;
      return key_down(found->key) || key_down(found->alternate) || held.touched.test(static_cast<std::size_t>(id));
    }};
    using enum game::control_id;
    fast_forwarding = down(fast_forward) && !s.game->in_builder() && !s.game->in_map() && !s.game->is_paused();
    input.accelerated_walking = walking && fast_forwarding;
    input.stick.roll = static_cast<int16_t>((down(roll_right) - down(roll_left)) * 512);
    input.stick.pitch = static_cast<int16_t>((down(pitch_up) - down(pitch_down)) * 512);
    input.stick.rudder = static_cast<int16_t>((down(rudder_left) - down(rudder_right)) * 512);
    // A key before a finger, and a finger before the controller's stick.
    if(input.stick.rudder == 0) input.stick.rudder = static_cast<int16_t>(std::lround(std::clamp(-held.slid_rudder, -1.0, 1.0) * 512.0));
    if(held.controller && input.stick.rudder == 0) input.stick.rudder = static_cast<int16_t>(std::lround(std::clamp(-held.rudder, -1.0f, 1.0f) * 512.0f));
    input.stick.brakes = down(brakes) || held.brakes;
    input.throttle_up = down(throttle_up) || held.throttle_up || now - s.started < s.options.throttle_seconds;
    input.throttle_down = down(throttle_down) || held.throttle_down;
    input.walk_forward = down(forward) || (walking && held.throttle_up);
    input.walk_backward = down(backward) || (walking && held.throttle_down);
    input.strafe = walking_strafe(down(strafe_left), down(strafe_right));
    input.jump = down(jump);
    input.drop_through = down(drop_through);
    input.weapons.gun = down(gun) || down(pistol);
    input.weapons.cannon = down(cannon);
    input.weapons.missile = down(missile);
    input.weapons.sustained = settings.sustained_fire;
    input.view = {
      .left{key_down(keys::left)},
      .right{key_down(keys::right)},
      .up{key_down(keys::up)},
      .down{key_down(keys::down)},
      .below{key_down(keys::keypad_5)},
      .modifier{key_down(keys::left_control) || key_down(keys::right_control)}
    };
    input.map = {
      .higher{key_down(keys::page_down) || key_down(keys::keypad_3)},
      .lower{key_down(keys::page_up) || key_down(keys::keypad_9)},
      .home{key_down(keys::home)},
      .rotate{key_down(keys::left_shift)},
      .slow{key_down(keys::letter('S'))},
      .move_object{key_down(keys::left_alt)},
      .rotate_object{key_down(keys::letter('A'))}
    };
    if(s.game->in_builder() || s.game->in_map()) {
      input.stick.roll = static_cast<int16_t>((key_down(keys::right) - key_down(keys::left)) * 512);
      input.stick.pitch = static_cast<int16_t>((key_down(keys::down) - key_down(keys::up)) * 512);
      input.walk_forward = key_down(keys::keypad_5);
      input.walk_backward = key_down(keys::keypad_0);
    }
    // The controller's stick, or else the tilt, flies as a joystick does, through the original's response.
    std::optional<game::joystick_sample> stick;
    auto axis{[](float const value){
      return static_cast<int16_t>(std::lround(std::clamp(value, -1.0f, 1.0f) * 32'767.0f));
    }};
    // A made-up tilt is the run's to fly by, whatever controller the simulator reports, but the walking hand's in a
    // session it doesn't walk, which holds no tilt that steers.
    bool const by_controller{held.controller && (!s.options.made_up_tilt() || (s.options.tilt_walk && !s.walking_session))};
    // On foot, but for the map and the builder, the tilt walks rather than flies, and keys turn the pilot; on foot, a
    // reading not measured steers nothing.
    bool const afoot{walking && !s.game->in_builder() && !s.game->in_map()};
    bool const walking_by_tilt{afoot && tilt && tilt->measured && !by_controller};
    walking_turned turned;
    if(by_controller) {
      stick = game::joystick_sample{.axes{axis(held.stick_x), axis(held.stick_y)}};
    } else if(tilt && !walking_by_tilt && (!walking || tilt->measured)) {
      auto const shaped{tilt_shape(tilt->deflection, tilt->sensitivity)};
      stick = game::joystick_sample{.axes{shaped.x, shaped.y}};
    }
    s.steered = {.stick{stick}, .by_controller{by_controller}, .walking{walking_by_tilt ? tilt : std::nullopt}};
    if(stick && !walking) {
      stick->gun = held.gun;
      stick->missile = held.missile;
      game::apply_joystick(input, *stick, input.view.modifier || s.game->looking_around());
    } else {
      // On foot the controller's stick turns the pilot and looks up and down, as the desktop's mouse does, each where no key
      // does: pulled back, it looks up, as it raises an aircraft's nose, the session turning the pilot against the stick's
      // pitch. The tilt turns the pilot as it is held to the side, and looks up or down as far as it is held forward or
      // back, coming back level with the device. While Ctrl is held the arrow keys look around, and no key turns the pilot.
      if(stick && input.stick.roll == 0 && input.stick.pitch == 0) {
        input.stick.roll = game::joystick_axis(stick->axes.x);
        input.stick.pitch = game::joystick_axis(stick->axes.y);
      }
      if(afoot) {
        // As the session's step to come has it, rather than its last.
        bool const looking_around{input.view.modifier || s.game->look_mode_on()};
        // A tilt that is on but gives no reading is one not measured, which LEVEL knows from none.
        auto const walks_by{by_controller ? std::nullopt : tilt || !held.tilts ? tilt : tilt_reading{.measured{false}}};
        turned = s.steering.steer(input, game::held_walking_keys(down), walks_by, held.centres, s.game->pilot(), now, looking_around, held.drag);
        if(walking_by_tilt && !s.halted()) s.swung += tilt->swung;
      }
      input.weapons.gun = input.weapons.gun || held.gun;
      input.weapons.missile = input.weapons.missile || held.missile;
    }
    render::mark_frame(render::frame_part::input);
    double const tilt_walked{s.walked};                                        // The seconds walked the tilt was held at.
    if(s.scripted) {
      // A hold stops the scene after exactly the seconds asked, as the capture tool's --advance does, however the
      // frames came: the scene flies whole updates of what it is given, so the same seconds fly the same updates.
      double const given{s.options.hold_at >= 0 ? std::max(std::min(elapsed, s.options.hold_at - s.scene_fed), 0.0) : elapsed};
      s.scene_fed += given;
      if(given > 0) s.scripted->advance(*s.game, given);
      input = {.stick{s.scripted->stick()}};
    } else {
      // The walking hand's seconds walked: those of each frame it began walking. A frame in which the pilot goes into a
      // tower counts whole, though the session stops it there, so the hand can run ahead by at most that frame's seconds:
      // timing::maximum_frame_time, 0.1 s, which its stretches' second of lead-in allows for, or ten times that while
      // fast-forward is held, which the simulator's runs never do.
      bool const walked_live{s.walked >= 0 && s.walking_live()};
      // The slider sets the engine outright, before the keys that step it.
      if(held.throttle && !walking && !s.demonstration_session) s.game->set_throttle(*held.throttle);
      double const simulated{s.game->update_frame(now, input, fast_forwarding)};
      if(simulated <= 0 && !s.halted()) undone = turned.heeded;
      // A demonstration goes by its recording alone, whatever the hands do.
      if(afoot) turned = s.steering.took(turned, s.demonstration_session ? 0 : simulated, s.game->walked_freely());
      s.dragged.right += turned.dragged.right;
      s.dragged.up += turned.dragged.up;
      s.turned_by_drag = s.turned_by_drag || turned.dragged.right != 0;
      drag_shown = std::abs(turned.dragged.right) + std::abs(turned.dragged.up);
      tilt_shown = std::abs(turned.by_lean + turned.by_swing) * elapsed;
      if(afoot && simulated > 0) walk_shown = elapsed;
      s.on_platform = afoot && can_drop_through(s.game->pilot(), s.on_platform, input.drop_through);
      s.turned_by_key = s.turned_by_key || turned.by_key;
      s.turned_by_tilt = s.turned_by_tilt || turned.by_tilt;
      s.lean_turned += turned.by_lean * elapsed;
      s.swing_turned += turned.by_swing * elapsed;
      if(afoot && s.session_log) {
        auto const line{s.turn_notes.frame(now, turned.by_tilt ? turned.by_lean + turned.by_swing : 0, s.steered.walking.value_or(tilt_reading{}))};
        if(line) s.session_log->write("turn", *line);
      }
      if(walked_live) {
        s.walked += simulated;
        s.hand_time += simulated - elapsed;                                    // As fast as the hand moves, fast forward too.
      }
      if(s.aboard >= 0) s.aboard += simulated;
    }
    render::mark_frame(render::frame_part::simulation);
    if(s.scripted && s.scripted->finished() && s.options.hold_at < 0) return false;
    if(s.options.tilt_shaky && !s.scripted && s.tilt_aloft) s.measure_shaky_flight(now - s.started);
    // The made-up tilt and what the aircraft does with it, once a second, for the simulator's log.
    // A frame not walking, as in an aircraft, forgets the heading last seen, which stepping out replaces, as a frame off
    // the flight page does below: the turn counted is only the pilot's own.
    if(tilt && s.walked >= 0 && s.walking_live()) {
      s.report_walking(now - s.started, *tilt, tilt_walked);
    } else {
      s.walking_heading.reset();
      s.walking_place.reset();
    }
    if(s.options.made_up_tilt() && tilt && !s.scripted && now - s.tilt_reported >= 1.0 && s.game->player() == game::player_mode::in_aircraft) {
      s.tilt_reported = now;
      auto const shaped{tilt_shape(tilt->deflection, tilt->sensitivity)};
      auto const &attitude{s.game->craft().attitude};
      std::cout << std::format("tilt at {:.0f} s: stick {:+6} {:+6} of 32767, to the engine {:+4} {:+4} of 512{}, aircraft pitch {:+6.1f} (positive nose down) "
                               "roll {:+6.1f} degrees\n",
                               now - s.started, shaped.x, shaped.y, input.stick.roll, input.stick.pitch, held.controller ? ", a controller connected" : "",
                               std::bit_cast<int16_t>(attitude.pitch) * 360.0 / 65'536.0,
                               std::bit_cast<int16_t>(attitude.roll) * 360.0 / 65'536.0) << std::flush;
    }
    if(!walking && !s.demonstration_session && !s.halted() && !s.game->in_builder()) {
      if(std::abs(input.stick.rudder) > std::abs(s.rudder_given)) s.rudder_given = input.stick.rudder;
      s.brakes_given = s.brakes_given || input.stick.brakes;
    }
    s.observer = s.game->camera();
  }
  // Another time on foot starts its own sums; a moment without a measured tilt in this one leaves them.
  if(!front.in_flight() || !s.on_foot()) {
    s.forget_turns();
    s.turn_notes = {};
  }
  if(!front.in_flight() || s.on_foot()) s.forget_slides();
  // Audio.
  s.music.select(s.audio_unavailable ? audio::music_cue::silent : front.music());
  auto audio_frame{audio::observe(*s.game)};
  audio_frame.active = s.sound_on && !s.game->in_builder() && front.in_flight() && !s.game->is_paused() && !s.game->in_map();
  audio_frame.dead = audio_frame.dead && s.sound_on && (front.in_flight() || front.current_page() == game::interface_page::outcome);
  s.sound.update(audio_frame);
  if(front.take_finish() || (front.in_flight() && s.game->finished())) {
    if(s.scripted) return false;                                               // Scenes never write into a named pilot's campaign.
    s.finish_sortie(input);
  }
  if(front.in_flight() && s.game->take_tower()) front.show_intelligence(s.game->world(), world::nearest_airfield(s.game->world(), s.game->camera().position), s.game->player() == game::player_mode::in_aircraft);
  if(front.in_flight()) {
    if(auto const notice{s.game->take_radio()}) {
      // The message shows over the last frame, which the processor needs: read back, if it stayed on the GPU.
      if(s.flight_frame_valid && s.flight_frame_kept) s.flight_frame_valid = s.renderer->read_kept(s.flight_frame) && !s.gpu_dropped();
      s.flight_frame_kept = false;
      if(!s.flight_frame_valid && !s.draw_flight(input, true)) s.draw_on_processor(input, true);
      front.show_radio(*notice, s.flight_frame);
    }
  }
  bool const in_aircraft{s.game->player() == game::player_mode::in_aircraft};
  // Told of at once, even in a frame that a radio message ends: the flight must not go on from the centre before.
  bool const stepped_out{s.player_before == game::player_mode::in_aircraft && s.game->player() == game::player_mode::on_foot};
  bool const boarded{s.player_before == game::player_mode::on_foot && in_aircraft};
  s.player_before = s.game->player();
  front.set_walking(s.on_foot());
  shown = {};
  shown.flying = front.in_flight();
  shown.halted = front.in_flight() && s.halted();
  shown.walking = front.in_flight() && s.on_foot();                            // Told of a dropped frame too, as what follows: the tilt and the hint go by it.
  shown.pages = front.in_flight() && !s.keys->scripted && !s.game->in_builder() && !s.game->in_map();
  shown.walked = walk_shown;
  shown.dragged = drag_shown;
  shown.undone = undone;
  shown.tilted = tilt_shown;
  shown.flight_started = flight_started;
  shown.radio = !front.in_flight() && front.current_page() == game::interface_page::radio;
  shown.stepped_out = stepped_out;
  shown.boarded = boarded;
  if(!front.in_flight()) {
    s.walking_heading.reset();                                                 // Coming back from a tower replaces them.
    s.walking_place.reset();
    if(s.clock_was_flying) s.game->suspend_clock();
    s.clock_was_flying = false;
    front.set_joystick_found(held.controller || tilt.has_value());
    front.set_keyboard_found(held.keyboard);
    front.render(s.frame);
    shown.pixels = &s.frame;
    shown.size = {s.frame.width, s.frame.height};
    shown.fills = front.fills_screen();
    shown.places = front.page_size();
    shown.naming = front.editing_name();
    shown.picture = front.shows_picture();
    shown.report = front.current_page() == game::interface_page::sortie_summary;
    shown.message = shown.radio ? front.current_part() : front.current_page() == game::interface_page::outcome ? shown_frame::outcome : 0;
    shown.back = shown.picture ? front.skips() : front.goes_back();
    shown.settings = front.current_page() == game::interface_page::menu;
    shown.asks_typing = front.take_typing();
    shown.menu_text = shown.naming || front.asking_number() || (front.current_page() == game::interface_page::briefing && !shown.fills);
    s.frame_timer.cancel();
    s.observe(now, held);
    return true;
  }
  render::mark_frame(render::frame_part::other);
  if(!s.draw_flight(input, s.game->is_paused())) {
    s.frame_timer.cancel();
    shown.dropped = true;
    s.observe(now, held);
    return true;
  }
  render::mark_frame(render::frame_part::copy);
  // A frame finished on the GPU is shown from there, with the readout drawn beside it and put over it.
  bool const from_gpu{s.flight_frame_kept && s.gpu_renderer && s.gpu_renderer->finished_texture() != nullptr};
  s.readout = {.width{0}, .height{0}, .pixels{}};
  if(s.keys->frame_times_shown) {
    if(from_gpu) {
      s.readout = s.frame_overlay.image(s.gpu_renderer->finished_size().width, s.gpu_renderer->finished_size().height, s.interface_assets.file("font8.bin"));
      shown.readout = &s.readout;
    } else {
      s.frame_overlay.draw(s.frame, s.interface_assets.file("font8.bin"));
    }
    render::mark_frame(render::frame_part::overlay);
  }
  if(from_gpu) {
    shown.texture = s.gpu_renderer->finished_texture();
    shown.texture_size = s.gpu_renderer->finished_size();
    shown.size = shown.texture_size;
  } else {
    shown.pixels = &s.frame;
    shown.size = {s.frame.width, s.frame.height};
  }
  s.describe_controls(shown);
  // The frame's record ends as the next begins, once the frame has been presented and its display waited for, as the
  // desktop's ends after its swap and wait.
  s.timed_from_gpu = from_gpu;
  s.timed_at = now;
  s.record_pending = true;
  s.observe(now, held);
  return true;
}

} // namespace corncob::ios
