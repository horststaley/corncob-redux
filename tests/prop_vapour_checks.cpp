#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/prop_vapour.h"
#include "graphics/scene.h"
#include "graphics/view_drawing.h"
#include "graphics/world_backend.h"
#include "render/palette.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"
#ifdef CORNCOB_HEADLESS_GPU
#include "gpu/egl_context.h"
#include "gpu/world_renderer.h"
#endif // CORNCOB_HEADLESS_GPU

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool same_colour(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

std::string file_text(std::filesystem::path const &path) {
  std::ifstream file{path};
  return {std::istreambuf_iterator<char>{file}, {}};
}

maths::angle angle(double const degrees) {
  return static_cast<maths::angle>(std::lround(std::remainder(degrees, 360.0) * 65536.0 / 360));
}

void settings_checks(std::filesystem::path const &scratch) {
  /// Propeller discs and vapour are a modern look of their own: off while the CPU draws, on while the GPU does unless
  /// chosen off, saved, flagged as --prop-vapour, and a row in Options after Time-of-day skies
  using game::look_id;
  auto const &entry{game::modern_looks[std::to_underlying(look_id::prop_vapour)]};
  require(entry.id == look_id::prop_vapour && entry.value == &graphics::scene_settings::prop_vapour && !entry.cpu_default, "the look's entry is wrong");
  require(game::look_flag(entry) == "prop-vapour", "the look's flag is not --prop-vapour");
  require(!game::preferences{}.scene.prop_vapour && !graphics::scene_settings{}.prop_vapour, "the look is not off by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nclouds on\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(!old.scene.prop_vapour && !old.chosen(look_id::prop_vapour), "an older settings file chose the look");
  old.scene.renderer = graphics::renderer_kind::gpu;
  old.gpu_drawing = true;
  old.resolve_looks();
  require(old.scene.prop_vapour && old.scene.clouds && !old.chosen(look_id::prop_vapour), "the look was not on by default while the gpu draws");
  old.choose(look_id::prop_vapour, false);
  old.resolve_looks();
  require(!old.scene.prop_vapour, "the look chosen off was drawn by the gpu");
  old.save(scratch / "off.cfg");
  require(file_text(scratch / "off.cfg").contains("\nprop_vapour off\n"), "the look chosen off was not saved");
  auto reloaded{game::preferences::load(scratch / "off.cfg")};
  reloaded.gpu_drawing = true;
  reloaded.resolve_looks();
  require(reloaded.chosen(look_id::prop_vapour) && !reloaded.scene.prop_vapour, "the look chosen off was not read back");
  // A settings file that turned the look on while it started off keeps it on as a choice.
  {
    std::ofstream on{scratch / "on.cfg"};
    on << "renderer gpu\nprop_vapour on\n";
  }
  auto chosen_on{game::preferences::load(scratch / "on.cfg")};
  require(chosen_on.chosen(look_id::prop_vapour) && chosen_on.scene.prop_vapour, "the look chosen on was not read back");
  chosen_on.gpu_drawing = true;
  chosen_on.resolve_looks();
  require(chosen_on.chosen(look_id::prop_vapour) && chosen_on.scene.prop_vapour, "the look chosen on was not drawn by the gpu");

  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 19; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.prop_vapour && front.options().chosen(look_id::prop_vapour) && game::preferences::load(scratch / "redux.cfg").scene.prop_vapour,
          "Options did not turn the look on and save it");
  auto const &scene{front.options().scene};
  require(!scene.clouds && !scene.living_people && !scene.haze && !scene.glow && !scene.aircraft_shadows && scene.renderer == graphics::renderer_kind::cpu,
          "the look's option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.prop_vapour && !game::preferences::load(scratch / "redux.cfg").scene.prop_vapour, "Options did not turn the look off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

// A fresh aircraft 600 m over White Sands, flying west at about 160 m/s, banked `bank` degrees.
struct flight {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  game::session session;

  explicit flight(double const bank, uint16_t const throttle = 200, bool const experimental = false, std::string_view const theatre = "white_sands") :
    session{geometry, world::load_theatre(theatre)} {
    session.begin_scripted_flight({-300'000, -8'000, 60'000}, {.heading{32'768}, .pitch{0}, .roll{angle(bank)}}, 9000, throttle, false, 7, experimental);
  }
  // Flies with the stick pulled `pitch` of 512 for one frame of `fps`.
  void frame(int16_t const pitch, unsigned int const fps) {
    for(unsigned int i{0}; i != 60 / fps; ++i) session.advance_time(game::input_state{.stick{.pitch{pitch}}}, 1.0 / 60);
  }
};

// The path's latest sample at each of `fps` frames a second for `seconds`, flown with the stick pulled `pitch`.
std::vector<graphics::wingtip_vapour::sample> fly(double const bank, int16_t const pitch, unsigned int const fps, double const seconds, bool const experimental = false) {
  flight plane{bank, 200, experimental};
  graphics::wingtip_vapour vapour;
  std::vector<graphics::wingtip_vapour::sample> seen;
  for(unsigned int n{0}; n != static_cast<unsigned int>(std::lround(seconds * fps)); ++n) {
    plane.frame(pitch, fps);
    auto const eye{plane.session.camera()};
    require(eye.flown.has_value(), "a flying session's camera has no aircraft");
    vapour.advance(*eye.flown, eye.elapsed);
    seen.push_back(vapour.path().back());
  }
  return seen;
}

void flight_checks() {
  /// The propeller turns with the throttle; the load comes from the path the frames saw, the same at any frame rate and
  /// on every run; level flight trails no vapour and a hard pull does; and the camera carries the flown aircraft
  require(graphics::engine_speed(0) == 0 && graphics::engine_speed(10) == 0 && std::abs(graphics::engine_speed(105) - 0.5) < 1e-12
          && graphics::engine_speed(200) == 1, "the propeller's speed does not follow the throttle from 10 to 200");
  require(graphics::vapour_strength(1) == 0 && graphics::vapour_strength(3.5) == 0 && graphics::vapour_strength(4.75) == 0.5
          && graphics::vapour_strength(6) == 1 && graphics::vapour_strength(9) == 1, "vapour does not form between 3.5 and 6 times gravity");
  // Unaccelerated: 1. Circling at v on a radius r, the wings vertical, the up axis towards the middle: v^2 / r / g.
  vec3<double> const up{0, 0, 1};
  require(std::abs(graphics::load_factor({{{0, 0, 0}, {100, 0, 0}, {200, 0, 0}}}, {0, 0.1, 0.2}, up, 1000) - 1) < 1e-9, "unaccelerated flight does not pull 1");
  double constexpr radius{50'000};
  double constexpr speed{10'000};
  double constexpr gravity{1'000};
  auto circling{[](double const t){return vec3<double>{radius * std::cos(speed * t / radius), radius * std::sin(speed * t / radius), 0};}};
  double const turning{graphics::load_factor({circling(0), circling(0.1), circling(0.2)}, {0, 0.1, 0.2}, circling(0.1) * (-1 / radius), gravity)};
  std::cout << std::fixed << std::setprecision(3) << "A circle pulling " << speed * speed / radius / gravity << " measures " << turning << '\n';
  require(std::abs(turning - speed * speed / radius / gravity) < 0.002, "a steady turn's load is mismeasured");

  // The path: a frame at the same time and place adds nothing; an earlier one, a gap of over half a second or a jump,
  // even at the same moment, starts it again.
  graphics::flown_aircraft craft{.position{0, 0, 100'000}, .attitude{}, .throttle{200}, .experimental{false}, .gravity{1273}};
  graphics::wingtip_vapour vapour;
  vapour.advance(craft, 1);
  vapour.advance(craft, 1);
  require(vapour.path().size() == 1, "a frame at the same time added to the path");
  auto const &first{vapour.path().front()};
  require(std::abs(first.tips[0].y - 2880) < 1 && std::abs(first.tips[1].y + 2880) < 1 && std::abs(first.tips[0].x - 200) < 1 && first.strength == 0,
          "the wingtips are not 28.8 m either side, left first");
  // The fixed-point rotation's unit is 32766/32768 of the world's.
  require(std::abs(first.up.z - 1) < 1e-4 && std::abs(first.up.x) < 1e-9 && std::abs(first.up.y) < 1e-9, "a level aircraft's up axis is not the world's");
  craft.position.x += 1'000;
  vapour.advance(craft, 1.1);
  require(vapour.path().size() == 2, "a later frame was not added");
  vapour.advance(craft, 1.05);
  require(vapour.path().size() == 1, "an earlier frame did not start the path again");
  vapour.advance(craft, 1.7);
  require(vapour.path().size() == 1, "a gap of over half a second did not start the path again");
  craft.position.x += 10'000'000;
  vapour.advance(craft, 1.75);
  require(vapour.path().size() == 1, "a jump of 100 km did not start the path again");
  vapour.advance(craft, 1.8);
  require(vapour.path().size() == 2, "a later frame was not added after a jump");
  craft.position.y += 5'000'000;
  vapour.advance(craft, 1.8);
  require(vapour.path().size() == 1 && vapour.path().back().position.y == craft.position.y,
          "a jump at the same moment, as a mission jump with the clock stopped, did not start the path again");
  for(unsigned int n{1}; n <= 120; ++n) vapour.advance(craft, 1.75 + n / 30.0);
  require(vapour.path().front().time >= vapour.path().back().time - graphics::wingtip_vapour::lifetime - 2 * graphics::wingtip_vapour::baseline - 1e-9,
          "the path kept samples older than its trails");
  // Two frames a second read half a second apart give or take a tick of the clock, and keep their path.
  for(double const time : {10.0, 10.500336, 10.999814}) {
    craft.position.x += 5'000;
    vapour.advance(craft, time);
  }
  require(vapour.path().size() == 3, "two frames a second, half a second apart by the clock's ticks, started the path again");
  // Turned at the same moment and place, as a mission jump may leave it, it starts again.
  vec3<double> const facing{vapour.path().back().tips[0]};
  craft.attitude.heading = 16'384;
  vapour.advance(craft, 10.999814);
  require(vapour.path().size() == 1 && (vapour.path().back().tips[0] - facing).length() > 1'000, "turning at the same moment did not start the path again");
  // Another aircraft nearby a moment later, or the jet in its place, starts it again too.
  craft.position.x += 1'000;
  vapour.advance(craft, 11.1);
  require(vapour.path().size() == 2, "a later frame was not added after a turn");
  craft.object = 1;
  craft.position.x += 1'000;
  vapour.advance(craft, 11.2);
  require(vapour.path().size() == 1, "another aircraft a moment later kept the last one's path");
  craft.experimental = true;
  craft.position.x += 1'000;
  vapour.advance(craft, 11.3);
  require(vapour.path().size() == 1, "the jet in the aircraft's place kept its path");
  craft.experimental = false;

  // Level flight trails no vapour; a pull from a steep bank does, within a second.
  auto const level{fly(0, 0, 30, 3)};
  auto const pulled{fly(-80, 512, 30, 3)};
  auto report{[](char const *const name, auto const &samples){
    std::cout << name << ":";
    for(size_t n{0}; n < samples.size(); n += 6) std::cout << ' ' << std::setprecision(2) << samples[n].load << '/' << samples[n].strength;
    std::cout << '\n';
  }};
  report("Level flight, load/strength every 0.2 s", level);
  report("A full pull from an 80 degree bank", pulled);
  require(std::ranges::all_of(level, [](auto const &sample){return sample.strength == 0;}), "level flight trailed vapour");
  require(std::ranges::any_of(pulled | std::views::take(30), [](auto const &sample){return sample.strength >= 0.5;}), "a hard pull trailed no vapour within a second");
  // The same flight seen 60 times a second measures the same loads at the same moments, and every run is the same.
  auto const faster{fly(-80, 512, 60, 3)};
  double worst{0};
  for(size_t n{0}; n != pulled.size(); ++n) {
    require(std::abs(faster[2 * n + 1].time - pulled[n].time) < 1e-9, "the frames at 60 a second are not at the same moments");
    worst = std::max(worst, std::abs(faster[2 * n + 1].strength - pulled[n].strength));
  }
  std::cout << "The most the vapour's strength differs at 60 frames a second from 30: " << worst << '\n';
  require(worst < 0.15, "the frame rate changed the vapour");
  auto const again{fly(-80, 512, 30, 3)};
  require(std::ranges::equal(pulled, again, [](auto const &a, auto const &b){return a.time == b.time && a.load == b.load && a.tips[0] == b.tips[0];}),
          "the same flight measured other loads");
  // The experimental aircraft pulls its own load too.
  auto const jet{fly(-80, 512, 30, 2, true)};
  report("The experimental aircraft's full pull", jet);
  require(std::ranges::all_of(jet, [](auto const &sample){return std::isfinite(sample.load);}), "the experimental aircraft's load is not finite");

  // The camera carries the flown aircraft, and nothing on foot.
  resources::geometry_bank geometry{resources::engine_data_asset()};
  game::session walking{geometry, world::load_theatre("white_sands")};
  require(!walking.camera().flown && !walking.render_camera().flown, "a pilot on foot flies an aircraft");
  // Ejected, the pilot no longer flies it; with the remote flight controls on, the pilot flies it from outside.
  {
    flight remote{0, 120};
    remote.session.press(game::action::eject);
    require(remote.session.player() == game::player_mode::on_foot && !remote.session.camera().flown, "an ejected pilot still flies the aircraft");
    remote.session.press(game::action::toggle_remote);
    auto const outside{remote.session.camera()};
    require(remote.session.remote_control() && outside.flown && outside.flown->position == remote.session.craft().position && outside.flown->throttle == 120,
            "the aircraft flown by remote control is not the camera's");
  }
  flight plane{0, 120};
  auto const eye{plane.session.camera()};
  require(eye.flown && eye.flown->throttle == plane.session.craft().throttle && eye.flown->position == plane.session.craft().position && !eye.flown->experimental,
          "the camera's aircraft is not the one flown");
  require(eye.flown->gravity > 1'200 && eye.flown->gravity < 1'350, "gravity is not about 12.7 m/s2 in world units");
  plane.session.press(game::action::third_person);
  require(plane.session.render_camera().flown && plane.session.render_camera().flown->position == eye.flown->position, "the chase camera lost the aircraft");
  flight experimental{0, 200, true};
  auto const fast{experimental.session.camera().flown};
  require(fast && fast->experimental && std::abs(fast->gravity - 4 * eye.flown->gravity) < 1e-6, "the experimental aircraft's gravity is not four times as far");

  // Night stays dark: dimmer, fainter vapour and a darker disc.
  graphics::prop_vapour_frame day;
  day.colour(world::load_theatre("white_sands"), graphics::palette_effect_tables([](graphics::colour_table &){}));
  graphics::prop_vapour_frame night;
  night.colour(world::load_theatre("other_worlds/midnight"), graphics::palette_effect_tables([](graphics::colour_table &){}));
  auto sum{[](render::rgba_pixel const &p){return p.red + p.green + p.blue;}};
  std::cout << "Vapour's levels by day " << sum(day.vapour) << ", by night " << sum(night.vapour) << '\n';
  require(sum(day.vapour) > 600 && sum(night.vapour) < 400 && night.opacity < day.opacity && sum(night.tips) < sum(day.tips), "the night's vapour is not dark");
}

struct drawn {
  render::framebuffer output;
  graphics::render_statistics statistics;
  uint32_t random{0};
};

graphics::scene_settings settings_for(graphics::world_backend *const backend, bool const on, bool const looks = false) {
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.renderer = backend ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
  settings.prop_vapour = on;
  settings.haze = looks;
  settings.sun_lighting = looks;
  settings.aircraft_shadows = looks;
  return settings;
}

drawn render_once(world::theatre const &theatre, graphics::camera const &eye, graphics::world_backend *const backend, bool const on, bool const looks = false) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
  renderer.configure(settings_for(backend, on, looks));
  renderer.attach(backend);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  drawn result;
  result.statistics = renderer.render(theatre, eye, 0, 0, random, result.output);
  result.random = random.next();
  return result;
}

bool same_counts(graphics::render_statistics const &a, graphics::render_statistics const &b) {
  return a.objects == b.objects && a.polygons == b.polygons && a.lines == b.lines && a.discs == b.discs;
}

// Notes the discs and vapour handed to it, drawing nothing.
class noting_backend final : public graphics::world_backend {
public:
  unsigned int frames{0};
  unsigned int handed{0};
  size_t discs{0};

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &, render::framebuffer &) override {
    ++frames;
    if(frame.prop_vapour) {
      ++handed;
      discs = static_cast<size_t>(std::ranges::count(frame.prop_vapour->triangles, graphics::prop_vapour_frame::part::disc, &graphics::prop_vapour_frame::vertex::kind));
    }
  }
};

void cpu_checks() {
  /// The CPU renderer never draws them: its frames, what it counts and the simulation's random numbers are the same with
  /// the look on; the GPU is handed a disc only where the flown aircraft shows with its engine turning
  for(auto const &[throttle, engine] : {std::pair{uint16_t{200}, true}, std::pair{uint16_t{10}, false}}) {
    flight plane{0, throttle};
    auto const &theatre{plane.session.world()};
    auto const cockpit{plane.session.camera()};
    plane.session.press(game::action::third_person);
    auto const chase{plane.session.render_camera()};
    for(auto const &eye : {cockpit, chase}) {
      for(bool const looks : {false, true}) {
        auto const off{render_once(theatre, eye, nullptr, false, looks)};
        auto const on{render_once(theatre, eye, nullptr, true, looks)};
        require(std::ranges::equal(off.output.pixels, on.output.pixels, same_colour), "the cpu renderer drew a disc or vapour");
        require(same_counts(off.statistics, on.statistics) && off.random == on.random, "the look changed what the cpu renderer drew or the simulation's numbers");
        noting_backend without;
        noting_backend with;
        auto const gpu_off{render_once(theatre, eye, &without, false, looks)};
        auto const gpu_on{render_once(theatre, eye, &with, true, looks)};
        require(without.frames == 1 && without.handed == 0, "the gpu was handed a disc or vapour while the look was off");
        require(with.frames == 1 && same_counts(gpu_off.statistics, gpu_on.statistics) && gpu_off.random == gpu_on.random,
                "the look changed what the scene recorded or the simulation's numbers");
        // From its own cockpit the aircraft is not drawn, nor its disc; from the chase camera its turning propeller is.
        bool const shown{eye.external && engine};
        require(with.handed == (shown ? 1u : 0u) && with.discs == (shown ? 6u : 0u), "the gpu was not handed the flown aircraft's disc alone");
      }
    }
  }
  {
    // The flown aircraft is known by which object it is, not by where it is: another aircraft just where it flies, facing
    // as it does, is drawn from its cockpit without a disc or vapour, and the chase camera shows one disc.
    flight plane{0, 200};
    auto const cockpit{plane.session.camera()};
    plane.session.press(game::action::third_person);
    auto const chase{plane.session.render_camera()};
    require(chase.subject.has_value(), "the chase camera has no subject");
    auto theatre{plane.session.world()};
    theatre.objects.push_back(*chase.subject);
    for(auto const &eye : {cockpit, chase}) {
      noting_backend with;
      render_once(theatre, eye, &with, true);
      require(with.frames == 1 && with.handed == (eye.external ? 1u : 0u) && with.discs == (eye.external ? 6u : 0u),
              "another aircraft at the flown one's place was taken for it");
    }
  }
  std::cout << "The cpu draws the same with the look on\n";
}

#ifdef CORNCOB_HEADLESS_GPU

struct changes {
  unsigned int pixels{0};
  long long brighter{0};                                                       // How much brighter the second is there, all channels.
};
changes compare(render::framebuffer const &a, render::framebuffer const &b) {
  changes result;
  for(size_t i{0}; i != a.pixels.size(); ++i) {
    auto const &p{a.pixels[i]};
    auto const &q{b.pixels[i]};
    if(same_colour(p, q)) continue;
    ++result.pixels;
    result.brighter += (q.red + q.green + q.blue) - (p.red + p.green + p.blue);
  }
  return result;
}

void depth_checks(corncob::gpu::world_renderer &gpu) {
  /// Drawn straight from a frame: a disc shows over the sky and over what is behind it, hides behind what is in front
  /// of it and is round; vapour is densest along its middle
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  std::array<graphics::perspective_view, 2> const views{{{
    .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{50},
    .rear{false},
  }, {
    .bounds{0, 0, 0, 0},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{50},
    .rear{true},
  }}};
  // Facing the eye `x` model units ahead, `size` across each way.
  auto square{[](graphics::prop_vapour_frame &frame, graphics::prop_vapour_frame::part const kind, double const x, double const size){
    std::array<std::pair<double, double>, 4> constexpr corners{{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
    for(auto const index : {0, 1, 2, 0, 2, 3}) {
      auto const [across, up]{corners[static_cast<size_t>(index)]};
      frame.triangles.push_back({graphics::view_point{x, across * size, up * size}, across, up, 0.6, kind});
    }
  }};
  graphics::prop_vapour_frame disc;
  square(disc, graphics::prop_vapour_frame::part::disc, 1'000, 400);
  graphics::prop_vapour_frame trail;
  square(trail, graphics::prop_vapour_frame::part::vapour, 1'000, 400);
  graphics::shown_colours const colours{render::ega_palette};
  auto draw{[&](graphics::prop_vapour_frame const *const details, std::optional<double> const wall){
    graphics::view_drawing drawing;
    drawing.begin(views);
    drawing.clear_depth_buffer();
    if(wall) {
      std::array const plane{graphics::view_point{*wall, *wall, *wall}, graphics::view_point{*wall, -*wall, *wall}, graphics::view_point{*wall, -*wall, -*wall},
                             graphics::view_point{*wall, *wall, -*wall}};
      drawing.in(views[0]).polygon(plane, 4);
    }
    graphics::world_frame const frame{{width, height}, views, maths::make_rotation({}), colours, 0, nullptr, {}, nullptr, {}, {}, nullptr, {}, nullptr, details};
    render::framebuffer output;
    output.width = width;
    output.height = height;
    output.pixels.assign(width * height, {});
    require(gpu.draw(frame, drawing, output), "the gpu renderer could not draw a disc");
    return output;
  }};
  auto at{[&](render::framebuffer const &output, unsigned int const x, unsigned int const y){return output.pixels[y * width + x];}};
  auto const sky{draw(nullptr, std::nullopt)};
  auto const over_sky{draw(&disc, std::nullopt)};
  // The disc spans 40 pixels either way from the middle: its middle and edge change, its square's corner does not.
  require(!same_colour(at(sky, 100, 50), at(over_sky, 100, 50)) && !same_colour(at(sky, 130, 50), at(over_sky, 130, 50)), "a disc did not show over the sky");
  require(same_colour(at(sky, 136, 86), at(over_sky, 136, 86)) && same_colour(at(sky, 0, 0), at(over_sky, 0, 0)), "a disc is not round");
  auto const near_wall{draw(nullptr, 500)};
  require(compare(near_wall, draw(&disc, 500)).pixels == 0, "a disc showed through something in front of it");
  auto const far_wall{draw(nullptr, 5'000)};
  require(compare(far_wall, draw(&disc, 5'000)).pixels > 2'500, "a disc did not show over something behind it");
  // Vapour fades to its sides: its middle changes the sky more than near its edge.
  auto const vapour{draw(&trail, std::nullopt)};
  auto difference{[&](unsigned int const x){
    auto const a{at(sky, x, 50)};
    auto const b{at(vapour, x, 50)};
    return std::abs(a.red - b.red) + std::abs(a.green - b.green) + std::abs(a.blue - b.blue);
  }};
  std::cout << "Vapour changes the sky by " << difference(100) << " levels at its middle and " << difference(136) << " near its side\n";
  require(difference(100) > 0 && difference(100) > difference(136), "vapour is not densest along its middle");
}

// A renderer drawing a run of frames on the GPU with the look on.
struct sequence {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  resources::cockpit_mask cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
  maths::random_source random{7};
  render::framebuffer output;

  sequence(corncob::gpu::world_renderer &gpu, bool const looks, graphics::camera const &eye) {
    renderer.configure(settings_for(&gpu, true, looks));
    renderer.attach(&gpu);
    renderer.initialise(eye.position, random);
  }
  graphics::render_statistics draw(world::theatre const &theatre, graphics::camera const &eye, unsigned int const frame) {
    return renderer.render(theatre, eye, frame, 0, random, output);
  }
};

void scene_checks(corncob::gpu::world_renderer &gpu) {
  /// On the GPU, the chase view shows the flown aircraft's disc, fainter at low throttle and none at throttle 10, drawing the
  /// same objects; its own cockpit shows nothing new; a hard turn leaves pale vapour behind it, and the same frames
  /// draw it alike
  for(bool const looks : {false, true}) {
    char const *const name{looks ? " with haze, sun lighting and aircraft shadows" : ""};
    std::array<changes, 3> disc{};
    for(auto const &[index, throttle] : {std::pair{0, uint16_t{200}}, std::pair{1, uint16_t{60}}, std::pair{2, uint16_t{10}}}) {
      flight plane{0, throttle};
      auto const cockpit{plane.session.camera()};
      plane.session.press(game::action::third_person);
      auto const chase{plane.session.render_camera()};
      auto const &theatre{plane.session.world()};
      auto const off{render_once(theatre, chase, &gpu, false, looks)};
      auto const on{render_once(theatre, chase, &gpu, true, looks)};
      require(same_counts(off.statistics, on.statistics) && off.random == on.random, "the disc changed what was drawn or the simulation's numbers");
      disc[static_cast<size_t>(index)] = compare(off.output, on.output);
      std::cout << "Chase view" << name << " at throttle " << throttle << ": the disc changes " << disc[static_cast<size_t>(index)].pixels << " pixels\n";
      require(compare(render_once(theatre, cockpit, &gpu, false, looks).output, render_once(theatre, cockpit, &gpu, true, looks).output).pixels == 0,
              "the look changed the view from the cockpit");
    }
    require(disc[0].pixels > 300 && disc[2].pixels == 0 && disc[1].pixels > 0 && disc[1].pixels <= disc[0].pixels,
            "the disc does not show, or does not follow the throttle");

    // Pulling hard from a steep bank, the frames drawn leave vapour behind the wingtips. A twin that drew the same
    // frames without seeing the aircraft until the last has no path behind it, and trails none: all else is the same.
    flight plane{-80, 200};
    plane.session.press(game::action::third_person);
    auto const start{plane.session.render_camera()};
    // A third renderer also draws a map frame before the last, which must leave the path as it is.
    sequence trailing{gpu, looks, start};
    sequence fresh{gpu, looks, start};
    sequence mapped{gpu, looks, start};
    std::array<graphics::render_statistics, 2> counts{};
    for(unsigned int n{0}; n != 30; ++n) {
      plane.frame(512, 30);
      auto const eye{plane.session.render_camera()};
      auto unseen{eye};
      if(n != 29) unseen.flown.reset();
      if(n == 29) {
        auto map{eye};
        map.map_mode = true;
        map.flown.reset();
        maths::random_source spare{7};
        render::framebuffer discarded;
        mapped.renderer.render(plane.session.world(), map, n, 0, spare, discarded);
      }
      counts[0] = trailing.draw(plane.session.world(), eye, n);
      counts[1] = fresh.draw(plane.session.world(), unseen, n);
      mapped.draw(plane.session.world(), eye, n);
    }
    require(same_counts(counts[0], counts[1]) && trailing.random.next() == fresh.random.next(), "vapour changed what was drawn or the simulation's numbers");
    require(compare(mapped.output, trailing.output).pixels == 0, "a frame of the map cleared the vapour");
    auto const vapour{compare(fresh.output, trailing.output)};
    std::cout << "A second's hard pull" << name << ": vapour changes " << vapour.pixels << " pixels, brightening them by " << vapour.brighter << " levels\n";
    require(vapour.pixels > 200 && vapour.brighter > 0, "a hard pull left no pale vapour");

    // A fade to black hides the disc and vapour with everything else: drawn once more at the same moment, faded,
    // the trailing renderer's vapour and the disc both renderers draw leave the frame as it is without them.
    auto dark{plane.session.render_camera()};
    dark.palette_brightness = 0;
    trailing.draw(plane.session.world(), dark, 30);
    fresh.draw(plane.session.world(), dark, 30);
    require(compare(fresh.output, trailing.output).pixels == 0, "a fade to black left vapour showing");
    require(compare(render_once(plane.session.world(), dark, &gpu, false, looks).output, render_once(plane.session.world(), dark, &gpu, true, looks).output).pixels == 0,
            "a fade to black left a disc showing");
  }
}

#endif // CORNCOB_HEADLESS_GPU

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc < 2) throw std::invalid_argument{"usage: prop_vapour_checks settings SCRATCH|flight|cpu|gpu"};
  std::string_view const mode{argv[1]};
  if(mode == "settings") {
    if(argc != 3) throw std::invalid_argument{"usage: prop_vapour_checks settings SCRATCH"};
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    settings_checks(scratch);
    std::filesystem::remove_all(scratch);
    std::cout << "Propeller and vapour settings checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "flight") {
    flight_checks();
    std::cout << "Propeller and vapour flight checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "cpu") {
    cpu_checks();
    std::cout << "Propeller and vapour cpu renderer checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode != "gpu") throw std::invalid_argument{"unknown mode"};
#ifdef CORNCOB_HEADLESS_GPU
  std::unique_ptr<corncob::gpu::gl_context> context;
  try {
    context = corncob::gpu::make_headless_context();
  } catch(std::exception const &error) {
    std::cout << "Skipped: no headless OpenGL 3.3 context: " << error.what() << '\n';
    return 77;
  }
  auto const gpu{std::make_unique<corncob::gpu::world_renderer>(*context)};
  std::cout << "GPU renderer: " << gpu->device() << '\n';
  depth_checks(*gpu);
  scene_checks(*gpu);
  std::cout << "Propeller and vapour gpu renderer checks passed\n";
  return EXIT_SUCCESS;
#else
  std::cout << "Skipped: built without EGL\n";
  return 77;
#endif // CORNCOB_HEADLESS_GPU
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
