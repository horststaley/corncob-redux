// Optional developer capture tool: real session updates and the production scene renderer.
#ifdef NDEBUG
#error "The scene capture tool is for debug builds only"
#endif // NDEBUG
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include <boost/program_options.hpp>
#include <png.h>
#include "game/flight_scene.h"
#include "game/session.h"
#ifdef CORNCOB_HEADLESS_GPU
#include "gpu/egl_context.h"
#include "gpu/world_renderer.h"
#elif defined(CORNCOB_METAL_CAPTURE)
#include "metal/world_renderer.h"
#endif // CORNCOB_HEADLESS_GPU
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "world/theatre_catalog.h"
#include "world/training.h"

namespace corncob::game {
struct capture_access {
  static void setup(session &g, maths::world_position const &position, maths::angles attitude, bool flying,
                    bool experimental, int16_t speed, uint32_t seed, uint16_t throttle = 160, bool flaps = false) {
    if(flying) {
      g.begin_scripted_flight(position, attitude, speed, throttle, flaps, seed, experimental);
      return;
    }
    g.random = maths::random_source{seed};
    g.messages = false;
    g.set_invincible(true);
    g.set_experimental_clearance(true);
    g.person.position = position;
    g.person.attitude = attitude;
    g.person.surface_height = position.z - flight::landing_state::aircraft_height;
    g.person.standing = true;
    g.enemies.refresh_census(position);
  }
  static void advance(session &g, input_state const &input, double seconds, bool hold) {
    auto const mode{g.mode};
    auto const position{g.aircraft.position};
    auto const attitude{g.aircraft.attitude};
    auto const person{g.person};
    g.advance_time(input, seconds);
    if(hold && mode == g.mode) {
      if(g.mode == player_mode::in_aircraft) {
        g.aircraft.position = position;
        g.aircraft.attitude = attitude;
        g.aircraft.world_to_body = maths::make_rotation(attitude);
        g.aircraft.body_to_world = maths::make_inverse_rotation(attitude);
        g.retain_aircraft();
        g.continuous = {};
      } else {
        g.person = person;
        g.person_fraction = {};
      }
    }
  }
  static void destroy(session &g, unsigned int index) {
    if(index >= g.theatre.objects.size()) {
      throw std::runtime_error{"Object index out of range"};
    }
    world::placed_object bomb{
      .position{maths::world_position{g.theatre.objects[index].position}},
                              .attitude{},
                              .type{world::object_type::bomb},
                              .flags{0xc9}
    };
    g.weapons.damage(index, bomb, true);
  }
  static world::theatre display(session &g, bool external) {
    auto result{g.theatre};
    if(external && g.controlled_aircraft && g.mode == player_mode::in_aircraft) {
      auto &object{result.objects[*g.controlled_aircraft]};
      object.position = g.aircraft.position;
      object.attitude = g.aircraft.attitude;
      object.flags |= std::to_underlying(world::object_flag::present);
    }
    return result;
  }
};
} // namespace corncob::game

namespace {
namespace m = corncob::maths;
namespace g = corncob::game;
namespace w = corncob::world;
namespace gr = corncob::graphics;
namespace po = boost::program_options;
vec3<double> triple(std::string text) {
  std::replace(text.begin(), text.end(), ',', ' ');
  std::istringstream stream{text};
  vec3<double> result{};
  std::string extra;
  if(!(stream >> result.x >> result.y >> result.z) || stream >> extra || !std::isfinite(result.x) ||
     !std::isfinite(result.y) || !std::isfinite(result.z)) {
    throw std::runtime_error{"Expected three finite numbers: " + text};
  }
  return result;
}
m::world_position position(vec3<double> const &value) {
  m::world_position result{};
  for(unsigned int i{0}; i < 3; ++i) {
    if(std::abs(value[i]) > 1e6) {
      throw std::runtime_error{"Position exceeds 1000 km"};
    }
    result[i] = static_cast<int32_t>(std::lround(value[i] * 100));
  }
  return result;
}
m::world_position position(std::string const &text) {
  return position(triple(text));
}
// The object types --without-types names, as --list-objects numbers them.
std::vector<bool> object_types(std::string const &text) {
  std::vector<bool> result(std::to_underlying(w::object_type::count));
  for(size_t start{0}; start <= text.size();) {
    size_t const end{std::min(text.find(',', start), text.size())};
    std::string_view const token{std::string_view{text}.substr(start, end - start)};
    unsigned int type{0};
    auto const [last, error]{std::from_chars(token.data(), token.data() + token.size(), type)};
    if(token.empty() || error != std::errc{} || last != token.data() + token.size()) {
      throw std::runtime_error{"--without-types needs object type numbers separated by commas: " + text};
    }
    if(type >= result.size()) throw std::runtime_error{"--without-types names a type above " + std::to_string(result.size() - 1)};
    result[type] = true;
    start = end + 1;
  }
  return result;
}
m::angle angle(double degrees) {
  if(!std::isfinite(degrees)) {
    throw std::runtime_error{"Angle must be finite"};
  }
  return static_cast<m::angle>(std::lround(std::remainder(degrees, 360.0) * 65536.0 / 360));
}
m::angles attitude(vec3<double> const &v) {
  return {
    .heading{angle(v.x)},
    .pitch{angle(v.y)},
    .roll{angle(v.z)}
  };
}
m::angles attitude(std::string const &text) {
  return attitude(triple(text));
}
m::angles towards(m::world_position const &eye, m::world_position const &target, double bank) {
  auto const delta{vec3<double>{target} - vec3<double>{eye}};
  double const degrees{180 / std::numbers::pi};
  return {
    .heading{angle(std::atan2(delta.y, delta.x) * degrees)},
          .pitch{angle(-std::atan2(delta.z, std::hypot(delta.x, delta.y)) * degrees)},
          .roll{angle(bank)}
  };
}
double degrees(m::angle const value) {
  return static_cast<int16_t>(value) * 360.0 / 65536;
}
double heading_degrees(m::angle const value) {
  return value * 360.0 / 65536;
}
// A sequence's file names: a pattern with one %d or %0Nd for the frame.
std::function<std::string(unsigned int)> output_pattern(std::string const &text) {
  auto const start{text.find('%')};
  auto const end{start == std::string::npos ? start : text.find('d', start)};
  std::string const width{end == std::string::npos ? "" : text.substr(start + 1, end - start - 1)};
  if(end == std::string::npos || text.find('%', end) != std::string::npos ||
     !std::ranges::all_of(width, [](char c){ return c >= '0' && c <= '9'; }) ||
     (!width.empty() && (width.front() != '0' || width.size() > 3))) {
    throw std::runtime_error{"--frames needs --output with one %d or %0Nd for the frame number, such as frames/%04d.png"};
  }
  unsigned int const digits{width.empty() ? 0u : static_cast<unsigned int>(std::stoul(width))};
  return [prefix = text.substr(0, start), suffix = text.substr(end + 1), digits](unsigned int const index){
    return std::format("{}{:0{}}{}", prefix, index, digits, suffix);
  };
}
void place_object(w::theatre &theatre, std::string const &text, bool copy) {
  auto const first{text.find(':')};
  if(first == std::string::npos) {
    throw std::runtime_error{"Object placement requires INDEX:X,Y,Z[:HEADING,PITCH,ROLL]"};
  }
  unsigned int index{0};
  std::string extra;
  std::istringstream number{text.substr(0, first)};
  if(!(number >> index) || number >> extra || index >= theatre.objects.size()) {
    throw std::runtime_error{"Object placement index out of range"};
  }
  auto object{theatre.objects[index]};
  auto const second{text.find(':', first + 1)};
  object.position = position(text.substr(first + 1, second == std::string::npos ? second : second - first - 1));
  if(second != std::string::npos) {
    object.attitude = attitude(text.substr(second + 1));
  }
  if(copy) {
    theatre.objects.push_back(std::move(object));
  } else {
    theatre.objects[index] = std::move(object);
  }
}
void png(std::string const &file, corncob::render::framebuffer const &frame) {
  png_image image{};
  image.version = PNG_IMAGE_VERSION;
  image.width = frame.width;
  image.height = frame.height;
  image.format = PNG_FORMAT_RGBA;
  if(!png_image_write_to_file(&image, file.c_str(), 0, frame.pixels.data(), 0, nullptr)) {
    throw std::runtime_error{image.message};
  }
  png_image_free(&image);
}
} // namespace
int main(int argc, char **argv) try {
  po::options_description options{
      "Debug scene capture (positions in metres, angles in degrees; positive pitch looks down)"};
  auto add{options.add_options()};
  add("help,h", "show options");
  add("list-theatres", "list embedded world identifiers");
  add("output", po::value<std::string>(), "write a PNG using the live Redux renderer; with --frames, a pattern such as frames/%04d.png");
  add("scene", po::value<std::string>(), "fly a named scene from the cockpit: white-sands-landing, cobworks-aisle or snowmall-walk");
  add("frames", po::value<unsigned int>(), "render N frames along the flight, at --fps, from the capture time on");
  add("fps", po::value<unsigned int>()->default_value(30), "frames per simulated second for --frames; divides 60");
  add("world", po::value<std::string>()->default_value("morning"), "embedded theatre identifier");
  add("slalom", "use the source-only slalom course");
  add("mission", po::value<unsigned int>(), "start at a zero-based mission index");
  add("eye", po::value<std::string>(), "camera X,Y,Z; defaults to the player after simulation");
  add("at", po::value<std::string>(), "camera looks at X,Y,Z");
  add("track", po::value<unsigned int>(), "move camera and aim with this object during simulation");
  add("list-objects", "print present actors after simulation for composing another capture");
  add("place-object", po::value<std::vector<std::string>>()->composing(), "move an actor: INDEX:X,Y,Z[:HEADING,PITCH,ROLL]; repeatable");
  add("copy-object", po::value<std::vector<std::string>>()->composing(), "copy an actor: INDEX:X,Y,Z[:HEADING,PITCH,ROLL]; repeatable");
  add("pilot", po::value<std::string>(), "player X,Y,Z; defaults to eye or mission start");
  add("attitude", po::value<std::string>()->default_value("0,0,0"), "player/camera heading,pitch,bank");
  add("bank", po::value<double>()->default_value(0), "camera bank when using --at");
  add("flight", "start in an aircraft instead of on foot");
  add("experimental", "use the experimental aircraft");
  add("external", "show the player's aircraft for an external camera");
  add("chase", "use the live F7 third-person camera and player model");
  add("cockpit", "include the live cockpit instruments");
  add("gunsight", "include the gunsight in a clear view");
  add("speed", po::value<int>()->default_value(5000), "initial original forward-airflow units");
  add("advance", po::value<double>()->default_value(0), "seconds of real simulation before capturing");
  add("hold", "hold player position/attitude while enemies and weapons advance");
  add("stick", po::value<std::string>(), "hold the stick at ROLL,PITCH, or the stick and pedals at ROLL,PITCH,RUDDER, throughout the simulation, each -512..512 as the game's full deflection");
  add("flaps", "start the flight with the flaps down");
  add("fire", po::value<std::string>()->default_value("none"), "none, pistol, cannon, missile, or both");
  add("rocket", "hold rocket boost during simulation");
  add("throttle-up", "hold the throttle-up control during simulation, opening the throttle as the game's key does");
  add("walk", "walk forward on foot during simulation");
  add("walk-fast", "walk forward with accelerated walking during simulation");
  add("destroy", po::value<std::string>(), "comma-separated object indices hit by the original damage handler");
  add("destroy-at", po::value<double>()->default_value(0), "time to apply --destroy");
  add("bomb-at", po::value<double>(), "time to drop a bomb");
  add("eject-at", po::value<double>(), "time to leave the aircraft");
  add("parachute-at", po::value<double>(), "time to open the parachute");
  add("rescue-at", po::value<double>(), "time to call the rescue van on foot");
  add("charge-at", po::value<double>(), "time to plant a demolition charge");
  add("detonate-at", po::value<double>(), "time to arm planted charges");
  add("fov", po::value<double>()->default_value(82), "horizontal field of view");
  add("detail", po::value<double>()->default_value(8), "ground density relative to DOS");
  add("range", po::value<double>()->default_value(8), "ground detail range");
  add("runway-detail", "draw the optional runway detail mode");
  add("haze", "draw the 3D view in full colour with distance haze and a sky gradient");
  add("sun-lighting", "shade polygon faces by the sun");
  add("smooth-edges", "anti-alias polygon, line and disc edges");
  add("glow", "a soft glow around the sun, explosions, flames and lights");
  add("living-people", "draw ground crew and the pilot on foot as the original's flat figures, jointed so that they walk, turn and wave");
  add("monochrome", "render for the monochrome (Hercules) display");
  add("renderer", po::value<std::string>()->default_value("cpu"), "cpu, or gpu to draw the 3D views with OpenGL in a headless EGL context, or with Metal on macOS");
  add("replacement-models", po::value<std::string>()->default_value("on"), "on or off: the GPU renderer's replacement models; the CPU renderer draws none");
  add("direct-present", po::value<std::string>()->default_value("on"), "on or off: whether the GPU renderer finishes each frame on the graphics card, shadows, glow and cockpit and all, as the game does to present it from there, and the capture reads that back; off reads the views back for the processor to finish, as the game does with --direct-present off");
  add("brightness", po::value<unsigned int>(), "fade the palette to this brightness, 0..255, as the game's fades do");
  add("palette-phase", po::value<std::string>(), "cycle the palette by this red,green,blue phase, as the mindbender does");
  add("aircraft-shadows", "draw the optional aircraft shadows");
  add("building-shadows", "draw the optional shadows of buildings and other static objects");
  add("sharp-instruments", "draw the optional sharp instruments in the cockpit panel");
  add("chase-hud", "draw the optional HUD over --chase's view of the aircraft flown, as the game does by default");
  add("clouds", "draw the optional clouds; the GPU renderer draws them, the CPU renderer never does");
  add("time-of-day-skies", "draw the optional time-of-day skies over haze's sky gradient; the GPU renderer draws them, the CPU renderer never does");
  add("prop-vapour", "draw the optional propeller discs and wingtip vapour; the GPU renderer draws them, the CPU renderer never does");
  add("ground-texture", "draw the optional ground texture; the GPU renderer draws it, the CPU renderer never does");
  add("without-panel-indicators", "leave the carried bombs unlit and the throttle's knob undrawn in the cockpit panel, for comparing captures across a change to them");
  add("dust-smoke", "draw the optional dust and smoke; the GPU renderer draws them, the CPU renderer never does");
  add("damage", po::value<unsigned int>(), "draw the aircraft's smoke as if it had taken N hits, 0..200; the simulation's damage is unchanged");
  add("without-types", po::value<std::string>(), "leave objects of these comma-separated types, numbered as --list-objects prints them, undrawn, the camera's own aircraft or walker and their radar dots included, for comparing captures across a change to how they are drawn");
  add("instrument-readings", "print each frame's needles and control marks as the panel draws them");
  add("time-frames", po::value<unsigned int>(), "after capturing, or after the last of --frames, render the same scene N more times and report frame times");
  add("render-threads", po::value<unsigned int>()->default_value(0), "threads drawing each frame; 0 picks by the machine's cores and the frame's size");
  add("size", po::value<std::string>()->default_value("3840x2160"), "WIDTHxHEIGHT");
  add("seed", po::value<uint32_t>()->default_value(2949243), "deterministic simulation seed");
  po::variables_map args;
  po::store(po::parse_command_line(argc, argv, options), args);
  po::notify(args);
  if(args.contains("help")) {
    std::cout << options << '\n';
    return EXIT_SUCCESS;
  }
  if(args.contains("list-theatres")) {
    for(auto const group : {w::theatre_group::earth, w::theatre_group::other_worlds, w::theatre_group::practice}) {
      for(auto const &t : w::theatres(group)) {
        std::cout << t.name << "  " << t.title << '\n';
      }
    }
    return EXIT_SUCCESS;
  }
  if(!args.contains("output")) {
    throw std::runtime_error{"--output is required"};
  }
  auto finite{[&](char const *key, double low, double high){
    double v = args[key].as<double>();
    if(!std::isfinite(v) || v < low || v > high) {
      throw std::runtime_error{std::string{"Out of range: "} + key};
    }
    return v;
  }};
  double const duration{finite("advance", 0, 600)};
  auto settings{gr::scene_settings{}};
  settings.horizontal_fov = finite("fov", 30, 150);
  settings.ground_points = static_cast<unsigned int>(finite("detail", 0, 250) * 80);
  settings.ground_range = finite("range", .25, 64);
  settings.runway_detail = args.contains("runway-detail");
  settings.haze = args.contains("haze");
  settings.sun_lighting = args.contains("sun-lighting");
  settings.smooth_edges = args.contains("smooth-edges");
  settings.glow = args.contains("glow");
  settings.render_threads = args["render-threads"].as<unsigned int>();
  if(settings.render_threads > gr::scene_settings::maximum_render_threads) {
    throw std::runtime_error{"--render-threads must be between 0 and 64"};
  }
  settings.living_people = args.contains("living-people");
  auto const &renderer_name{args["renderer"].as<std::string>()};
  if(renderer_name != "cpu" && renderer_name != "gpu") {
    throw std::runtime_error{"--renderer must be cpu or gpu"};
  }
  settings.renderer = renderer_name == "gpu" ? gr::renderer_kind::gpu : gr::renderer_kind::cpu;
  settings.aircraft_shadows = args.contains("aircraft-shadows");
  settings.building_shadows = args.contains("building-shadows");
  settings.sharp_instruments = args.contains("sharp-instruments");
  settings.chase_hud = args.contains("chase-hud");
  settings.clouds = args.contains("clouds");
  settings.time_of_day_skies = args.contains("time-of-day-skies");
  settings.prop_vapour = args.contains("prop-vapour");
  settings.dust_smoke = args.contains("dust-smoke");
  settings.ground_texture = args.contains("ground-texture");
  auto const &replacements{args["replacement-models"].as<std::string>()};
  if(replacements != "on" && replacements != "off") {
    throw std::runtime_error{"--replacement-models must be on or off"};
  }
  settings.replacement_models = replacements == "on";
  if(auto const &direct{args["direct-present"].as<std::string>()}; direct != "on" && direct != "off") {
    throw std::runtime_error{"--direct-present must be on or off"};
  }
  auto size{args["size"].as<std::string>()};
  std::replace(size.begin(), size.end(), 'x', ' ');
  std::istringstream dimensions{size};
  std::string trailing;
  if(!(dimensions >> settings.resolution.width >> settings.resolution.height) || dimensions >> trailing ||
     settings.resolution.width < 160 || settings.resolution.height < 100 || settings.resolution.width > 7680 ||
     settings.resolution.height > 4320) {
    throw std::runtime_error{"Invalid resolution"};
  }
  if(args.contains("time-frames") && (args["time-frames"].as<unsigned int>() == 0 || args["time-frames"].as<unsigned int>() > 100'000)) {
    throw std::runtime_error{"--time-frames must be between 1 and 100000"};
  }
  g::flight_scene const *scene{nullptr};
  if(args.contains("scene")) {
    auto const name{args["scene"].as<std::string>()};
    scene = g::find_flight_scene(name);
    if(!scene) {
      throw std::runtime_error{"Unknown scene: " + name};
    }
    for(auto const *key : {"world", "slalom", "mission", "pilot", "attitude", "speed", "seed", "experimental", "hold", "stick", "flaps", "throttle-up"}) {
      if(args.contains(key) && !args[key].defaulted()) {
        throw std::runtime_error{std::string{"--scene sets its own flight; remove --"} + key};
      }
    }
  }
  std::optional<unsigned int> frames;
  unsigned int const fps{args["fps"].as<unsigned int>()};
  if(fps == 0 || 60 % fps != 0) {
    throw std::runtime_error{"--fps must divide 60"};
  }
  if(args.contains("frames")) {
    frames = args["frames"].as<unsigned int>();
    if(*frames == 0 || *frames > 100'000) {
      throw std::runtime_error{"--frames must be between 1 and 100000"};
    }
  }
  auto const output{frames ? output_pattern(args["output"].as<std::string>()) : nullptr};
  int const speed{args["speed"].as<int>()};
  if(speed < 0 || speed > 32767) {
    throw std::runtime_error{"Invalid speed"};
  }
  bool const slalom{args.contains("slalom")};
  corncob::resources::geometry_bank geometry{corncob::resources::engine_data_asset(), slalom};
  auto const world_name{scene ? std::string{scene->world} : args["world"].as<std::string>()};
  auto theatre{slalom ? w::generate_slalom(geometry) : w::load_theatre(world_name)};
  for(auto const &[name, copy] : {std::pair{"place-object", false}, {"copy-object", true}}) {
    if(args.contains(name)) {
      for(auto const &placement : args[name].as<std::vector<std::string>>()) {
        place_object(theatre, placement, copy);
      }
    }
  }
  auto start{theatre.start};
  auto pose{attitude(args["attitude"].as<std::string>())};
  if(args.contains("mission")) {
    auto const &mission{theatre.missions.at(args["mission"].as<unsigned int>())};
    start = mission.position;
    if(args["attitude"].defaulted()) {
      pose.heading = mission.heading;
    }
  }
  if(args.contains("eye")) {
    start = position(args["eye"].as<std::string>());
  }
  if(args.contains("pilot")) {
    start = position(args["pilot"].as<std::string>());
  }
  if(args.contains("at") && !args.contains("pilot")) {
    pose = towards(start, position(args["at"].as<std::string>()), args["bank"].as<double>());
  }
  if(scene) {
    // The scene's aircraft starts where the scene says; --eye and --at only move the camera.
    start = scene->start_position();
    pose = scene->start_attitude();
  }
  auto const tracked_start{args.contains("track")
                               ? m::world_position{theatre.objects.at(args["track"].as<unsigned int>()).position}
                               : m::world_position{0, 0, 0}};
  g::session game{geometry, std::move(theatre)};
  std::optional<g::approach_pilot> pilot;
  if(scene) {
    g::capture_access::setup(game, start, pose, true, false, scene->speed, scene->seed, scene->throttle, scene->flaps);
    pilot.emplace(*scene);
  } else {
    if(args.contains("flaps") && !args.contains("flight")) {
      throw std::runtime_error{"--flaps needs --flight"};
    }
    // A mission on foot begins as its briefing's start begins it, whether or not --pilot then puts the player elsewhere.
    if(args.contains("mission") && !args.contains("flight")) {
      if(auto const mission{game.world().missions.at(args["mission"].as<unsigned int>())}; mission.sends_on != w::errand::none) game.relocate(mission);
    }
    g::capture_access::setup(game, start, pose, args.contains("flight"), args.contains("experimental"),
                             static_cast<int16_t>(speed), args["seed"].as<uint32_t>(), 160, args.contains("flaps"));
  }
  if(args.contains("damage") && args["damage"].as<unsigned int>() > 200) throw std::runtime_error{"--damage must be between 0 and 200"};
  auto const fire{args["fire"].as<std::string>()};
  if(fire != "none" && fire != "pistol" && fire != "cannon" && fire != "missile" && fire != "both") {
    throw std::runtime_error{"Invalid --fire"};
  }
  g::input_state const input{.throttle_up{args.contains("throttle-up")},
                             .walk_forward{args.contains("walk") || args.contains("walk-fast")},
                             .accelerated_walking{args.contains("walk-fast")},
                             .weapons{
    .gun{fire == "pistol"},
                                      .cannon{fire == "cannon" || fire == "both"},
                                      .missile{fire == "missile" || fire == "both"}
  }};
  std::vector<unsigned int> destroyed;
  if(args.contains("destroy")) {
    auto s = args["destroy"].as<std::string>();
    std::replace(s.begin(), s.end(), ',', ' ');
    std::istringstream list{s};
    unsigned int id;
    while(list >> id) {
      destroyed.push_back(id);
    }
    if(!list.eof()) {
      throw std::runtime_error{"Invalid object indices"};
    }
  }
  // Scheduled actions fall within the capture: by the capture time, or by the last frame of a sequence, which
  // bounds the destruction time too.
  double const last_time{frames ? duration + (*frames - 1.0) / fps : duration};
  double const damage_time{finite("destroy-at", 0, frames ? last_time : 600)};
  std::vector<std::pair<double, g::action>> actions;
  for(auto const &[name, command] : {std::pair{"bomb-at", g::action::drop_bomb},
                                     {"eject-at", g::action::eject},
                                     {"parachute-at", g::action::parachute},
                                     {"rescue-at", g::action::call_rescue},
                                     {"charge-at", g::action::plant_charge},
                                     {"detonate-at", g::action::arm_charges}}) {
    if(args.contains(name)) {
      actions.emplace_back(finite(name, 0, last_time), command);
    }
  }
  std::ranges::sort(actions, {}, &std::pair<double, g::action>::first);
  bool const hold{args.contains("hold")};
  corncob::flight::control_input stick{};
  std::optional<corncob::flight::control_input> held;
  if(args.contains("stick")) {
    auto text{args["stick"].as<std::string>()};
    std::replace(text.begin(), text.end(), ',', ' ');
    std::istringstream stream{text};
    std::vector<long long> values;
    std::string word;
    bool whole{true};
    while(stream >> word) {
      long long value{0};
      auto const [end, error]{std::from_chars(word.data(), word.data() + word.size(), value)};
      whole = whole && error == std::errc{} && end == word.data() + word.size() && value >= -512 && value <= 512;
      values.push_back(value);
    }
    if(!whole || values.size() < 2 || values.size() > 3) {
      throw std::runtime_error{"--stick needs ROLL,PITCH or ROLL,PITCH,RUDDER, each a whole number from -512 to 512"};
    }
    held = corncob::flight::control_input{
      .roll{static_cast<int16_t>(values[0])},
      .pitch{static_cast<int16_t>(values[1])},
      .rudder{static_cast<int16_t>(values.size() == 3 ? values[2] : 0)},
    };
    stick = *held;
  }
  // One update of 1/60 s or less; a scene's pilot sets the stick from the aircraft's state before each one, or --stick
  // holds it.
  auto update{[&](g::input_state controls, double const seconds){
    if(pilot) {
      stick = (*pilot)(game);
      controls.stick = stick;
    } else if(held) {
      controls.stick = *held;
    }
    g::capture_access::advance(game, controls, seconds, hold);
  }};
  // One update of the capture itself, with the weapons and rocket the options ask for.
  auto step{[&](double const seconds){
    if(args.contains("rocket")) {
      game.press(g::action::rocket);
    }
    update(input, seconds);
  }};
  if(scene) {
    for(unsigned int i{0}; i != scene->lead_in; ++i) {
      update({}, 1.0 / 60);
    }
  }
  unsigned int action_index{0};
  bool hit{false};
  // The destruction and scheduled actions due by this time on the capture clock.
  auto dispatch{[&](double const time){
    if(!hit && time >= damage_time) {
      for(auto const id : destroyed) {
        g::capture_access::destroy(game, id);
      }
      hit = true;
    }
    while(action_index < actions.size() && time >= actions[action_index].first) {
      game.press(actions[action_index++].second);
    }
  }};
  for(unsigned int frame{0}; frame <= static_cast<unsigned int>(std::ceil(duration * 60)); ++frame) {
    double const time{frame / 60.0};
    // A sequence's frame 0 is at the capture time, so its later events wait for the frames even when the last
    // tick here passes a fractional --advance; a single capture keeps master's timing.
    dispatch(frames ? std::min(time, duration) : time);
    if(time >= duration) {
      break;
    }
    step(std::min(1.0 / 60, duration - time));
  }
  if(args.contains("chase")) game.press(g::action::third_person);
  bool const external{args.contains("external") && !args.contains("chase")};
  if(args.contains("list-objects")) {
    auto const display{g::capture_access::display(game, external)};
    for(unsigned int i{0}; i < display.objects.size(); ++i) {
      auto const &o{display.objects[i]};
      if(o.has(w::object_flag::present)) {
        std::cout << i << " type=" << std::to_underlying(o.type) << " position=" << o.position.x / 100.0 << ','
                  << o.position.y / 100.0 << ',' << o.position.z / 100.0 << '\n';
      }
    }
  }
  auto const left_out{args.contains("without-types") ? object_types(args["without-types"].as<std::string>()) : std::vector<bool>{}};
  // The world and camera to draw for the session's current state.
  auto view{[&]{
    auto display{g::capture_access::display(game, external)};
    // Only the drawing leaves them out: the session simulates them as ever.
    for(auto &object : display.objects) {
      if(!left_out.empty() && left_out[std::to_underlying(object.type)]) object.flags = static_cast<uint16_t>(object.flags & ~std::to_underlying(w::object_flag::present));
    }
    auto const tracked_delta{args.contains("track")
                                 ? display.objects.at(args["track"].as<unsigned int>()).position - tracked_start
                                 : m::world_position{0, 0, 0}};
    auto eye{game.render_camera(settings.renderer == gr::renderer_kind::gpu && settings.replacement_models)};
    if(args.contains("eye")) {
      eye.position = position(args["eye"].as<std::string>());
    }
    eye.position += tracked_delta;
    if(args.contains("at")) {
      eye.attitude =
          towards(eye.position, position(args["at"].as<std::string>()) + tracked_delta, args["bank"].as<double>());
    }
    if(!args.contains("chase")) {
      // A scene views from the cockpit while the player is in the aircraft, and from the player after ejecting.
      eye.cockpit = args.contains("cockpit") || (scene && game.player() == g::player_mode::in_aircraft);
      eye.gunsight = eye.cockpit || args.contains("gunsight");
      // An external camera shows the aircraft as an ordinary object, with its own shadow.
      if(args.contains("external") && eye.body && eye.body->type == w::object_type::aircraft) eye.body.reset();
    }
    // The camera keeps its own copies of the player's aircraft or walker, drawn and shadowed whatever the world's say.
    if(!left_out.empty()) {
      auto const left{[&](w::object_type const type){return left_out[std::to_underlying(type)];}};
      if(eye.subject && left(eye.subject->type)) eye.subject.reset();
      if(eye.body && left(eye.body->type)) eye.body.reset();
      if(eye.flown && left(display.objects.at(eye.flown->object).type)) eye.flown.reset();
    }
    // The hits the aircraft's smoke shows, on the camera alone: the session's own damage, which collisions read, is untouched.
    if(args.contains("damage") && eye.wake) eye.wake->damage = args["damage"].as<unsigned int>();
    if(args.contains("brightness")) {
      if(args["brightness"].as<unsigned int>() > 255) {
        throw std::runtime_error{"--brightness must be between 0 and 255"};
      }
      eye.palette_brightness = static_cast<uint8_t>(args["brightness"].as<unsigned int>());
    }
    if(args.contains("palette-phase")) {
      auto const phase{triple(args["palette-phase"].as<std::string>())};
      for(unsigned int i{0}; i < 3; ++i) {
        if(phase[i] < 0 || phase[i] > 65535 || phase[i] != std::floor(phase[i])) {
          throw std::runtime_error{"--palette-phase needs three whole numbers from 0 to 65535"};
        }
        eye.palette_phase[i] = static_cast<uint16_t>(phase[i]);
      }
    }
    return std::pair{std::move(display), eye};
  }};
  auto [display, eye]{view()};
  auto const mask{corncob::resources::decode_cockpit_mask(corncob::resources::cockpit_asset())};
  gr::scene_renderer renderer{geometry, mask, args.contains("monochrome") ? corncob::render::video_mode::hercules : corncob::render::video_mode::ega};
  renderer.configure(settings);
  // A capture asked for the GPU renderer fails rather than falling back, so that its pictures are what they say.
#ifdef CORNCOB_HEADLESS_GPU
  std::unique_ptr<corncob::gpu::gl_context> gpu_context;
  std::unique_ptr<corncob::gpu::world_renderer> gpu_renderer;
  if(settings.renderer == gr::renderer_kind::gpu) {
    gpu_context = corncob::gpu::make_headless_context();
    gpu_renderer = std::make_unique<corncob::gpu::world_renderer>(*gpu_context);
    std::cerr << "GPU renderer: " << gpu_renderer->device() << '\n';
    renderer.attach(gpu_renderer.get());
    renderer.finish_on_gpu(args["direct-present"].as<std::string>() == "on");
    if(!renderer.gpu_active(eye)) throw std::runtime_error{"the GPU renderer does not draw the monochrome display, which keeps the CPU renderer"};
  }
  bool const finishing{gpu_renderer && args["direct-present"].as<std::string>() == "on"};
  // The scene redraws a frame on the CPU when the GPU renderer fails while drawing it, which a capture must not do; nor
  // may a capture asked to finish its frames on the card read the views back for the processor to finish instead.
  auto const confirm_gpu{[&]{
    if(gpu_renderer && !gpu_renderer->failure().empty()) throw std::runtime_error{"the GPU renderer failed: " + gpu_renderer->failure()};
    if(finishing && !gpu_renderer->finishes_frames()) throw std::runtime_error{"the GPU renderer cannot finish frames on the card: " + gpu_renderer->finishing_failure()};
  }};
  confirm_gpu();
#elif defined(CORNCOB_METAL_CAPTURE)
  // On macOS, which has no EGL, the GPU renderer is the iOS game's: Metal.
  std::unique_ptr<corncob::metal::world_renderer> gpu_renderer;
  if(settings.renderer == gr::renderer_kind::gpu) {
    gpu_renderer = std::make_unique<corncob::metal::world_renderer>();
    std::cerr << "GPU renderer: " << gpu_renderer->device() << '\n';
    renderer.attach(gpu_renderer.get());
    renderer.finish_on_gpu(args["direct-present"].as<std::string>() == "on");
    if(!renderer.gpu_active(eye)) throw std::runtime_error{"the GPU renderer does not draw the monochrome display, which keeps the CPU renderer"};
  }
  bool const finishing{gpu_renderer && args["direct-present"].as<std::string>() == "on"};
  auto const confirm_gpu{[&]{
    if(gpu_renderer && !gpu_renderer->failure().empty()) throw std::runtime_error{"the GPU renderer failed: " + gpu_renderer->failure()};
    if(finishing && !gpu_renderer->finishes_frames()) throw std::runtime_error{"the GPU renderer cannot finish frames on the card: " + gpu_renderer->finishing_failure()};
  }};
  confirm_gpu();
#else
  if(settings.renderer == gr::renderer_kind::gpu) {
    throw std::runtime_error{"this capture tool was built without EGL, so it has no GPU renderer"};
  }
  auto const confirm_gpu{[]{}};
#endif // CORNCOB_HEADLESS_GPU
  renderer.initialise(eye.position, game.random_stream());
  corncob::render::framebuffer frame;
  // Scenes and sequences show the panel as the game does, with the stick position and the warning lights.
  bool const live_panel{scene || frames};
  auto panel{[&]{
    return gr::instrument_telemetry{
      .aircraft{game.craft()},
      .controls{stick},
      .completed{game.statistics().objectives_completed != 0},
      .autopilot{live_panel && game.autopilot_engaged()},
      .low_altitude{live_panel && game.low_altitude_warning()},
      .timer{static_cast<uint16_t>(game.timer())},
      .bombs{game.bomb_supply()},
      .rocket_colour{game.rocket_indicator_colour()},
      .damage{&game.aircraft_damage()},
      .slalom{slalom},
      .indicators{!args.contains("without-panel-indicators")}
    };
  }};
  // The aircraft's readings reach the view that shows them: the cockpit's panel, or the HUD over --chase's view of the
  // aircraft flown, to which the game hands them whenever the player flies.
  auto const shows_readings{[&]{
    return eye.cockpit || (settings.chase_hud && args.contains("chase") && game.player() == g::player_mode::in_aircraft);
  }};
  // Each needle and control mark as the panel drew it: on its pixels, or exactly with sharp instruments.
  auto const readings{[&](std::string_view const prefix){
    if(!args.contains("instrument-readings")) return;
    std::cout << prefix << "instruments";
    for(auto const &mark : renderer.instrument_marks()) {
      std::cout << std::format(" {}={:.4f},{:.4f},{:.4f},{:.4f}", mark.name, mark.start.x, mark.start.y, mark.end.x, mark.end.y);
    }
    std::cout << '\n';
  }};
  // With --time-frames, the frame just captured is the warm-up; time repeated renders of the same simulation state.
  auto const time_frames{[&](gr::instrument_telemetry const &telemetry){
    if(!args.contains("time-frames")) return;
    unsigned int const count{args["time-frames"].as<unsigned int>()};
    std::vector<double> milliseconds;
    milliseconds.reserve(count);
    for(unsigned int i{0}; i != count; ++i) {
      auto const begin{std::chrono::steady_clock::now()};
      renderer.render(display, eye, game.frame_number(), static_cast<uint16_t>(game.timer()), game.random_stream(), frame,
                      shows_readings() ? &telemetry : nullptr);
      milliseconds.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
    }
    confirm_gpu();
    double const mean{std::ranges::fold_left(milliseconds, 0.0, std::plus{}) / count};
    std::ranges::sort(milliseconds);
    auto percentile{[&](double const fraction){
      // Nearest-rank percentile of the sorted samples.
      auto const rank{static_cast<size_t>(std::ceil(fraction * static_cast<double>(milliseconds.size())))};
      return milliseconds[std::clamp<size_t>(rank, 1, milliseconds.size()) - 1];
    }};
    std::cout << std::fixed << std::setprecision(3) << "frames=" << count << " mean_ms=" << mean
              << " p50_ms=" << percentile(.5) << " p90_ms=" << percentile(.9) << " p99_ms=" << percentile(.99)
              << " min_ms=" << milliseconds.front() << " max_ms=" << milliseconds.back() << '\n';
  }};
  if(frames) {
    // Frame N shows the session N/fps seconds after the capture time; every frame steps the simulation alike.
    unsigned int const updates{60 / fps};
    unsigned int tick{0};
    for(unsigned int index{0}; index != *frames; ++index) {
      if(index != 0) {
        for(unsigned int i{0}; i != updates; ++i) {
          step(1.0 / 60);
          dispatch(duration + ++tick / 60.0);
        }
        std::tie(display, eye) = view();
      }
      auto const telemetry{panel()};
      auto const stats{renderer.render(display, eye, game.frame_number(), static_cast<uint16_t>(game.timer()),
                                       game.random_stream(), frame, shows_readings() ? &telemetry : nullptr)};
      // Each frame of a sequence asked of the GPU must be the GPU's, or the sequence stops.
      confirm_gpu();
      png(output(index), frame);
      auto const &craft{game.craft()};
      std::cout << std::format("frame={} position={:.2f},{:.2f},{:.2f} attitude={:.3f},{:.3f},{:.3f} speed={:.2f} "
                               "climb={:.2f} ground={:d} objects={} polygons={}\n",
                               index, eye.position.x / 100.0, eye.position.y / 100.0, eye.position.z / 100.0,
                               heading_degrees(eye.attitude.heading), degrees(eye.attitude.pitch),
                               degrees(eye.attitude.roll),
                               std::hypot(craft.velocity.x, craft.velocity.y, craft.velocity.z) * g::metres_per_second(craft),
                               craft.velocity.z * g::metres_per_second(craft), craft.on_ground, stats.objects, stats.polygons);
      readings(std::format("frame={} ", index));
    }
    time_frames(panel());
    return EXIT_SUCCESS;
  }
  auto const telemetry{panel()};
  auto stats{renderer.render(display, eye, game.frame_number(), static_cast<uint16_t>(game.timer()),
                             game.random_stream(), frame, shows_readings() ? &telemetry : nullptr)};
  confirm_gpu();
  png(args["output"].as<std::string>(), frame);
  std::cout << frame.width << 'x' << frame.height << " objects=" << stats.objects << " polygons=" << stats.polygons
            << " explosions=" << game.sounds().explosions << " shots=" << game.sounds().gunshots
            << " missiles=" << game.sounds().missiles << '\n';
  readings("");
  time_frames(telemetry);
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
