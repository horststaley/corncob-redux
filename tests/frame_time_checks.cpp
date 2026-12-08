#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include "game/flight_scene.h"
#include "game/session.h"
#include "graphics/frame_time_overlay.h"
#include "graphics/scene.h"
#include "render/frame_timing.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "resources/collection.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;
using namespace std::chrono_literals;

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}

bool near(double const a, double const b) {
  return std::abs(a - b) < 1e-9;
}

std::vector<std::string> split(std::string const &line, char const separator) {
  std::vector<std::string> fields;
  std::istringstream stream{line};
  for(std::string field; std::getline(stream, field, separator);) fields.push_back(field);
  return fields;
}

void timer_checks() {
  /// Each mark ends a part; the parts add up to the frame, and what follows the last mark is waiting
  render::frame_timer timer;
  render::frame_timer::clock::time_point const t0{};
  require(!timer.running(), "a new timer was timing");
  timer.mark(render::frame_part::draw, t0 + 5ms);
  require(!timer.running(), "a mark started a frame");
  // A menu's frame, begun and cancelled, moves neither the first frame's start nor its parts.
  timer.begin(t0);
  timer.mark(render::frame_part::input, t0 + 4ms);
  timer.cancel();
  timer.begin(t0 + 10ms);
  timer.mark(render::frame_part::input, t0 + 11ms);
  timer.mark(render::frame_part::simulation, t0 + 13ms);
  timer.mark(render::frame_part::draw, t0 + 20ms);
  timer.mark(render::frame_part::draw, t0 + 21ms);
  timer.mark(render::frame_part::swap, t0 + 25ms);
  auto const first{timer.end(t0 + 30ms)};
  require(!timer.running(), "an ended frame was still timing");
  require(near(first.start, 0) && near(first.total, 20), "the first frame's start or total was wrong");
  require(near(first.parts[static_cast<size_t>(render::frame_part::input)], 1) && near(first.parts[static_cast<size_t>(render::frame_part::simulation)], 2)
    && near(first.parts[static_cast<size_t>(render::frame_part::draw)], 8) && near(first.parts[static_cast<size_t>(render::frame_part::swap)], 4)
    && near(first.parts[static_cast<size_t>(render::frame_part::wait)], 5), "a part's time was wrong");
  double sum{0};
  for(double const part : first.parts) sum += part;
  require(near(sum, first.total), "the parts did not add up to the frame");
  timer.begin(t0 + 40ms);
  timer.mark(render::frame_part::scene, t0 + 45ms);
  timer.cancel();
  require(!timer.running(), "a cancelled frame was still timing");
  timer.begin(t0 + 50ms);
  auto const second{timer.end(t0 + 52ms)};
  require(near(second.start, 0.04), "a frame's start did not count from the first frame");
  require(near(second.parts[static_cast<size_t>(render::frame_part::scene)], 0) && near(second.parts[static_cast<size_t>(render::frame_part::wait)], 2),
          "a cancelled frame's time reached the next");
  // The global mark goes nowhere without a timer, and to the active one while it times.
  render::active_frame_timer = nullptr;
  render::mark_frame(render::frame_part::draw);
  render::active_frame_timer = &timer;
  timer.begin();
  render::mark_frame(render::frame_part::draw);
  require(timer.end().parts[static_cast<size_t>(render::frame_part::draw)] >= 0, "the active timer's mark was lost");
  render::active_frame_timer = nullptr;
}

void summary_checks() {
  /// The mean, the lows as the mean of the slowest 1% and 0.1%, the slowest, the stutters, after the warm-up
  std::vector<render::frame_record> records;
  auto add{[&](double const start, double const total){
    render::frame_record record{.start{start}, .total{total}};
    record.parts[static_cast<size_t>(render::frame_part::draw)] = total * 0.25;
    record.parts[static_cast<size_t>(render::frame_part::wait)] = total * 0.75;
    records.push_back(record);
  }};
  // A slow warm-up, then 990 frames of 10 ms, 9 of 40 ms and one of 100 ms.
  add(0, 500);
  add(0.5, 300);
  for(unsigned int i{0}; i != 1000; ++i) add(1 + i * 0.01, i == 500 ? 100 : i % 100 == 7 && i < 900 ? 40 : 10);
  auto const summary{render::summarise(records, 1.0)};
  require(summary.frames == 1000, "the warm-up was counted");
  require(near(summary.mean, (990 * 10.0 + 9 * 40.0 + 100.0) / 1000), "the mean was wrong");
  require(near(summary.low_1, (100 + 9 * 40.0) / 10), "the 1% low was wrong");
  require(near(summary.low_01, 100), "the 0.1% low was wrong");
  require(near(summary.worst, 100) && summary.over_33 == 10, "the slowest frame or the stutters were wrong");
  require(near(summary.parts[static_cast<size_t>(render::frame_part::draw)], summary.mean * 0.25), "a part's mean was wrong");
  // A few frames still give lows of at least one frame, and none give an empty summary.
  auto const few{render::summarise(std::vector<render::frame_record>(records.begin() + 12, records.begin() + 22), 0)};
  require(few.frames == 10 && near(few.low_1, 10) && near(few.low_01, 10), "a short log's lows were wrong");
  auto const none{render::summarise({}, 1.0)};
  require(none.frames == 0 && none.mean == 0, "an empty log's summary was not empty");
  require(render::summary_text(none, 1) == "# summary: 0 frames after the first 1 s\n", "an empty summary's text was wrong");
  auto const text{render::summary_text(summary, 1)};
  for(auto const &line : split(text, '\n')) require(line.starts_with("# "), "a summary line was not a comment: " + line);
  for(auto const *expected : {"# summary: 1000 frames after the first 1 s\n", "# mean: 10.36 ms (96.5 fps)\n", "# 1% low: 46.00 ms (21.7 fps)\n",
                              "# 0.1% low: 100.00 ms (10.0 fps)\n", "# worst: 100.00 ms\n", "# over 33 ms: 10 (1.00%)\n", "# mean parts (ms): input 0.000 "}) {
    require(text.contains(expected), std::string{"the summary did not say "} + expected);
  }
}

void log_checks() {
  /// A version line, a description, a header naming every part, and a line a frame with every part
  std::ostringstream log;
  render::write_log_header(log, "renderer gpu");
  render::frame_record record{.start{1.5}, .total{16.6667}, .width{1280}, .height{700}, .gpu{true}};
  for(size_t part{0}; part != render::frame_part_count; ++part) record.parts[part] = static_cast<double>(part) * 0.5;
  render::write_log_record(log, 42, record);
  auto const lines{split(log.str(), '\n')};
  require(lines.size() == 4, "the log did not have four lines");
  require(lines[0] == "# corncob-frame-times 1" && lines[1] == "# renderer gpu", "the log's comment lines were wrong");
  require(lines[2] == "frame,start_s,width,height,renderer,total_ms,input_ms,simulation_ms,other_ms,scene_ms,geometry_ms,draw_ms,readback_ms,shadows_ms,glow_ms,"
                      "cockpit_ms,copy_ms,overlay_ms,upload_ms,swap_ms,wait_ms", "the log's header was wrong: " + lines[2]);
  require(lines[3] == "42,1.500000,1280,700,gpu,16.667,0.000,0.500,1.000,1.500,2.000,2.500,3.000,3.500,4.000,4.500,5.000,5.500,6.000,6.500,7.000",
          "a frame's line was wrong: " + lines[3]);
  require(split(lines[2], ',').size() == split(lines[3], ',').size(), "a frame's line did not match the header");
}

void overlay_checks() {
  /// The readout covers only its box in the top left, at a whole multiple of its pixels
  resources::collection const assets{resources::front_end_asset()};
  auto const font{assets.file("font8.bin")};
  graphics::frame_time_overlay overlay;
  for(unsigned int i{0}; i != 300; ++i) {
    render::frame_record record{.start{i / 60.0}, .total{i % 50 == 0 ? 40.0 : 16.0}, .width{1920}, .height{1080}, .gpu{true}};
    record.parts[static_cast<size_t>(render::frame_part::swap)] = record.total;
    overlay.add(record);
  }
  for(auto const &[width, height, scale] : {std::tuple{640u, 350u, 1u}, std::tuple{1920u, 1080u, 2u}, std::tuple{3840u, 2160u, 4u}, std::tuple{200u, 120u, 1u}}) {
    render::rgba_pixel constexpr fill{1, 2, 3};
    render::framebuffer frame{width, height, std::vector<render::rgba_pixel>(width * height, fill)};
    overlay.draw(frame, font);
    unsigned int right{0};
    unsigned int bottom{0};
    for(unsigned int y{0}; y != height; ++y) {
      for(unsigned int x{0}; x != width; ++x) {
        auto const &pixel{frame.pixels[y * width + x]};
        if(pixel.red != fill.red || pixel.green != fill.green || pixel.blue != fill.blue) {
          right = std::max(right, x + 1);
          bottom = std::max(bottom, y + 1);
        }
      }
    }
    require(right == std::min(width, 392 * scale) && bottom == std::min(height, 126 * scale), "the readout did not cover its box alone at " + std::to_string(width) + "x" + std::to_string(height));
  }
}

bool same_flight(game::session const &a, game::session const &b) {
  auto const &x{a.craft()};
  auto const &y{b.craft()};
  return x.position == y.position && x.attitude.heading == y.attitude.heading && x.attitude.pitch == y.attitude.pitch
    && x.attitude.roll == y.attitude.roll && x.velocity == y.velocity && x.throttle == y.throttle && x.on_ground == y.on_ground
    && a.timer() == b.timer();
}

void scene_checks() {
  /// The game's scene flies the capture tool's path in whole updates, however the frames' times fall
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const *const scene{game::find_flight_scene("white-sands-landing")};
  require(scene && !game::find_flight_scene("nowhere") && game::flight_scenes().size() == 1, "the scenes were not found by name");
  // As the capture tool flies it: the start, then the pilot before each update of 1/60 s.
  game::session steady{geometry, world::load_theatre(std::string{scene->world})};
  steady.begin_scripted_flight(scene->start_position(), scene->start_attitude(), scene->speed, scene->throttle, scene->flaps, scene->seed);
  game::approach_pilot pilot{*scene};
  corncob::flight::control_input stick{};
  for(unsigned int i{0}; i != scene->lead_in; ++i) {
    stick = pilot(steady);
    steady.advance_time({.stick{stick}}, 1.0 / 60);
  }
  game::session flown{geometry, world::load_theatre(std::string{scene->world})};
  game::scripted_flight scripted{*scene};
  scripted.start(flown);
  auto same_stick{[&]{
    auto const &shown{scripted.stick()};
    return shown.roll == stick.roll && shown.pitch == stick.pitch && shown.rudder == stick.rudder && shown.brakes == stick.brakes;
  }};
  require(same_flight(steady, flown) && same_stick(), "the scene's lead-in differed from the capture tool's");
  // Uneven frames: fast, slow and in between, never a whole number of updates.
  std::vector<double> const frames{0.004, 0.031, 0.0167, 0.1, 0.009, 0.05};
  unsigned int updates{0};
  double owed{0};
  for(unsigned int frame{0}; !scripted.finished(); ++frame) {
    double const seconds{frames[frame % frames.size()]};
    double const flown_seconds{scripted.advance(flown, seconds)};
    owed += seconds;
    while(owed >= 1.0 / 60 - 1e-9 && updates != static_cast<unsigned int>(std::lround(scene->duration * 60))) {
      stick = pilot(steady);
      steady.advance_time({.stick{stick}}, 1.0 / 60);
      owed -= 1.0 / 60;
      ++updates;
    }
    owed = std::max(owed, 0.0);
    require(near(flown_seconds * 60, std::round(flown_seconds * 60)), "a frame flew part of an update");
    require(same_flight(steady, flown) && same_stick(), "the scene left the capture tool's path at frame " + std::to_string(frame));
    require(frame < 10'000, "the scene did not finish");
  }
  require(updates == 32 * 60, "the scene did not fly for its duration");
  require(flown.craft().on_ground && flown.player() == game::player_mode::in_aircraft, "the scene did not land");
  require(scripted.advance(flown, 1.0) == 0, "a finished scene flew on");
}

void rendering_checks() {
  /// Timing a frame changes none of its pixels, and its parts are timed
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const *const scene{game::find_flight_scene("white-sands-landing")};
  auto draw{[&](bool const timed){
    game::session flight{geometry, world::load_theatre(std::string{scene->world})};
    game::scripted_flight scripted{*scene};
    scripted.start(flight);
    graphics::scene_settings settings;
    settings.resolution = {640, 360};
    settings.haze = settings.sun_lighting = settings.glow = settings.aircraft_shadows = settings.building_shadows = true;
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    renderer.initialise(flight.camera().position, flight.random_stream());
    render::framebuffer frame;
    render::frame_timer timer;
    render::active_frame_timer = timed ? &timer : nullptr;
    std::vector<render::frame_record> records;
    for(unsigned int i{0}; i != 4; ++i) {
      if(timed) timer.begin();
      renderer.render(flight.world(), flight.render_camera(), flight.frame_number(), static_cast<uint16_t>(flight.timer()), flight.random_stream(), frame,
                      nullptr);
      if(timed) records.push_back(timer.end());
      scripted.advance(flight, 0.1);
    }
    render::active_frame_timer = nullptr;
    return std::pair{frame, records};
  }};
  auto const plain{draw(false).first};
  auto const [timed, records]{draw(true)};
  require(plain.pixels.size() == timed.pixels.size() && std::memcmp(plain.pixels.data(), timed.pixels.data(), plain.pixels.size() * sizeof(render::rgba_pixel)) == 0,
          "timing changed the frame");
  for(auto const &record : records) {
    require(record.parts[static_cast<size_t>(render::frame_part::draw)] > 0, "the 3D view's drawing was not timed");
    require(record.parts[static_cast<size_t>(render::frame_part::geometry)] == 0 && record.parts[static_cast<size_t>(render::frame_part::readback)] == 0,
            "the CPU renderer timed the GPU's parts");
    require(record.parts[static_cast<size_t>(render::frame_part::wait)] < record.total, "the frame's parts were not timed");
  }
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  std::string const part{argc > 1 ? argv[1] : ""};
  if(part == "log" && argc == 2) {
    timer_checks();
    summary_checks();
    log_checks();
    overlay_checks();
    std::cout << "Frame time log and readout checks passed\n";
  } else if(part == "scene" && argc == 2) {
    scene_checks();
    rendering_checks();
    std::cout << "Frame time scene checks passed\n";
  } else {
    throw std::invalid_argument{"usage: frame_time_checks log | scene"};
  }
  return EXIT_SUCCESS;
}
