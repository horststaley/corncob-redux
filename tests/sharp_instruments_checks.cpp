#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/instruments.h"
#include "graphics/scene.h"
#include "graphics/sharp_instruments.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

namespace flight = corncob::flight;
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

void preference_checks(std::filesystem::path const &scratch) {
  /// The setting is off by default, saves with the other display settings and toggles from Options
  require(!game::preferences{}.scene.sharp_instruments, "sharp instruments are not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrunway_detail 1\nhaze 1\naircraft_shadows 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.sharp_instruments, "an older settings file turned sharp instruments on");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 16; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.sharp_instruments && game::preferences::load(scratch / "redux.cfg").scene.sharp_instruments,
          "Options did not turn sharp instruments on and save them");
  auto const &scene{front.options().scene};
  require(!scene.living_people && !scene.haze && !scene.glow && !scene.aircraft_shadows && !scene.runway_detail && scene.renderer == graphics::renderer_kind::cpu,
          "the sharp instruments option changed another setting");
  require(front.options().fullscreen == game::preferences{}.fullscreen && !front.options().sustained_fire && !scene.building_shadows,
          "the sharp instruments option changed a row above it");
  front.command(game::interface_command::accept);
  require(!front.options().scene.sharp_instruments && !game::preferences::load(scratch / "redux.cfg").scene.sharp_instruments,
          "Options did not turn sharp instruments off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void mark_checks() {
  /// Exact marks read the same as the panel's: within the half pixel it rounds them to, and a pixel for the needle it hangs off
  // the pitch line's rounded end
  maths::random_source random{11};
  auto angle{[&]{return static_cast<maths::angle>(random.next());}};
  for(unsigned int n{0}; n != 20'000; ++n) {
    graphics::instrument_readings readings{
      .altitude{angle()},
      .altitude_tenths{angle()},
      .altitude_hundredths{angle()},
      .airspeed{angle()},
      .climb{angle()},
      .temperature{angle()},
      .compass{angle()},
      .roll{angle()},
      .pitch{angle()},
      .oil_pressure{angle()},
      .oil_colour{static_cast<uint8_t>(random.below(16))},
      .throttle{static_cast<int>(random.below(201))},
      .controls{
        .roll{static_cast<int16_t>(static_cast<int>(random.below(1025)) - 512)},
        .pitch{static_cast<int16_t>(static_cast<int>(random.below(1025)) - 512)},
        .rudder{static_cast<int16_t>(static_cast<int>(random.below(1025)) - 512)},
      },
    };
    auto const pixels{graphics::instrument_marks(readings, false)};
    auto const exact{graphics::instrument_marks(readings, true)};
    require(pixels.size() == 16 && exact.size() == pixels.size(), "the panel has sixteen needles and marks");
    for(size_t i{0}; i != pixels.size(); ++i) {
      auto const &p{pixels[i]};
      auto const &e{exact[i]};
      require(std::string{p.name} == e.name && p.shape == e.shape && p.operation == e.operation && p.colour == e.colour, "an exact mark is drawn differently");
      require(p.start.x == std::floor(p.start.x) && p.start.y == std::floor(p.start.y) && p.end.x == std::floor(p.end.x) && p.end.y == std::floor(p.end.y),
              "the panel's marks are not on whole pixels");
      double const tolerance{std::string{p.name} == "pitch-needle" ? 1.0 : 0.5};
      for(auto const &[a, b] : {std::pair{p.start.x, e.start.x}, std::pair{p.start.y, e.start.y}, std::pair{p.end.x, e.end.x}, std::pair{p.end.y, e.end.y}}) {
        require(std::abs(a - b) <= tolerance + 1e-9, "an exact mark reads differently from the panel's");
      }
    }
  }
  // Without its marks the panel draws everything else the same, and the readings are the same.
  flight::aircraft_state aircraft{};
  aircraft.position.z = 90'000;
  aircraft.throttle = 120;
  aircraft.engine_temperature = 20'000;
  aircraft.oil_pressure = 12'000;
  aircraft.attitude = {.heading{9000}, .pitch{2000}, .roll{3000}};
  aircraft.body_velocity.x = 4000;
  graphics::instrument_telemetry const telemetry{.aircraft{aircraft}, .controls{.roll{100}, .pitch{-50}, .rudder{30}}};
  graphics::instrument_panel with;
  graphics::instrument_panel without;
  graphics::indexed_framebuffer marked;
  graphics::indexed_framebuffer plain;
  maths::random_source first{3};
  maths::random_source second{3};
  for(unsigned int frame{0}; frame != 14; ++frame) {
    auto const a{with.draw(marked, first, telemetry, frame)};
    auto const b{without.draw(plain, second, telemetry, frame, false)};
    auto const ma{graphics::instrument_marks(a, true)};
    auto const mb{graphics::instrument_marks(b, true)};
    require(std::ranges::equal(ma, mb, [](auto const &x, auto const &y){
      return x.start.x == y.start.x && x.start.y == y.start.y && x.end.x == y.end.x && x.end.y == y.end.y;
    }), "the readings depend on whether the panel draws its marks");
  }
  unsigned int differing{0};
  for(size_t i{0}; i != marked.pixels.size(); ++i) {
    if(marked.pixels[i] == plain.pixels[i]) continue;
    ++differing;
    // High-plane marks light the high plane; the oil needle and the altimeter's short hands are solid, and so is the
    // throttle's knob, a disc of radius five around its place on the track.
    int const x{static_cast<int>(i % 640)};
    int const y{static_cast<int>(i / 640)};
    bool const knob{std::abs(x - (478 + aircraft.throttle * 148 / 200)) <= 5 && std::abs(y - 246) <= 5};
    require(marked.pixels[i] == (plain.pixels[i] | 8u) || marked.pixels[i] == 7 || marked.pixels[i] == 9 || marked.pixels[i] == 13
              || (knob && marked.pixels[i] == graphics::lit_indicator), "leaving out the marks changed more than the marks");
  }
  require(differing > 100, "the panel drew no marks");
  // Bombs still carried and the throttle's knob are white, as in the original, not the panel's dark grey.
  graphics::indexed_framebuffer lit;
  std::ranges::fill(lit.pixels, 7);
  std::ranges::fill_n(lit.pixels.begin() + 240 * 640, 640 * 12, 0);           // the throttle's black track, rows 240 to 251
  graphics::instrument_telemetry two_bombs{telemetry};
  two_bombs.bombs = 2;
  graphics::instrument_panel{}.draw(lit, first, two_bombs, 0);
  auto const lit_at{[&](int const x, int const y){return lit.pixels[static_cast<unsigned int>(y) * 640 + static_cast<unsigned int>(x)];}};
  require(lit_at(504, 213) == graphics::lit_indicator && lit_at(504, 223) == graphics::lit_indicator, "a bomb still carried is not white");
  require(lit_at(504, 233) == 7, "a bomb already dropped is not grey");
  require(lit_at(478 + aircraft.throttle * 148 / 200, 246) == graphics::lit_indicator, "the throttle's knob is not white");
  // Captures can leave the carried bombs unlit and the throttle's knob undrawn, in the panel and in its list of marks.
  graphics::indexed_framebuffer unlit;
  std::ranges::fill(unlit.pixels, 7);
  std::ranges::fill_n(unlit.pixels.begin() + 240 * 640, 640 * 12, 0);         // the throttle's black track, rows 240 to 251
  graphics::instrument_telemetry without_indicators{telemetry};
  without_indicators.indicators = false;
  auto const unlit_readings{graphics::instrument_panel{}.draw(unlit, first, without_indicators, 0)};
  auto const unlit_at{[&](int const x, int const y){return unlit.pixels[static_cast<unsigned int>(y) * 640 + static_cast<unsigned int>(x)];}};
  require(unlit_at(504, 213) == 7 && unlit_at(504, 223) == 7 && unlit_at(504, 233) == 7, "a carried bomb was lit without the panel's indicators");
  require(unlit_at(478 + aircraft.throttle * 148 / 200, 246) == 0, "the throttle's knob was drawn without the panel's indicators");
  auto const unlit_marks{graphics::instrument_marks(unlit_readings, false)};
  require(unlit_marks.size() == 15 && std::ranges::none_of(unlit_marks, [](auto const &mark){return std::string{mark.name} == "throttle";}),
          "the throttle's knob is still listed without the panel's indicators");
}

struct rendered {
  render::framebuffer output;
  std::array<render::rgba_pixel, 16> palette;
  std::vector<graphics::instrument_mark> marks;
};

rendered render_with(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, world::theatre const &theatre, graphics::camera const &eye,
                     graphics::scene_settings settings, render::video_size const size, render::video_mode const video = render::video_mode::ega,
                     int32_t const altitude = 60'000) {
  settings.resolution = size;
  graphics::scene_renderer renderer{geometry, cockpit, video};
  renderer.configure(settings);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  flight::aircraft_state aircraft{};
  aircraft.position.z = altitude;
  aircraft.attitude = {.heading{12'000}, .pitch{1500}, .roll{5000}};
  aircraft.throttle = 150;
  aircraft.engine_temperature = 24'000;
  aircraft.oil_pressure = 15'000;
  aircraft.velocity.z = 300;
  graphics::instrument_telemetry const telemetry{.aircraft{aircraft}, .controls{.roll{200}, .pitch{-120}, .rudder{60}}};
  rendered result;
  // Eight frames, in which each of the four damped gauges has moved.
  for(unsigned int frame{0}; frame != 8; ++frame) renderer.render(theatre, eye, frame, 0, random, result.output, &telemetry);
  auto const marks{renderer.instrument_marks()};
  result.marks.assign(marks.begin(), marks.end());
  result.palette = renderer.colours();
  return result;
}

graphics::panel_placement placement(render::video_size const size) {
  /// Where the scene puts the panel in a frame of this size
  double const available{std::min(size.width / 640.0, size.height / 350.0)};
  double const scale{available >= 1.0 ? std::floor(available) : available};
  return {(size.width - 640.0 * scale) * 0.5, size.height - 350.0 * scale, scale};
}

void rendering_checks() {
  /// Sharp instruments change only the panel's gauges and marks, in the panel's own colours, however many threads draw
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const theatre{world::load_theatre("white_sands")};
  graphics::camera const eye{
    .position{-460'000, -8'000, 12'000},
    .attitude{.heading{16'384}, .pitch{0}, .roll{0}},
  };
  // The panel at its own size, doubled, doubled and centred, with haze, and shrunk.
  for(auto const &[size, haze] : {std::pair{render::video_size{640, 350}, false}, std::pair{render::video_size{1280, 700}, false},
                                  std::pair{render::video_size{1366, 768}, false}, std::pair{render::video_size{1280, 700}, true},
                                  std::pair{render::video_size{500, 300}, false}}) {
    {
      graphics::scene_settings off;
      off.haze = haze;
      auto on{off};
      on.sharp_instruments = true;
      auto const plain{render_with(geometry, cockpit, theatre, eye, off, size)};
      auto const sharp{render_with(geometry, cockpit, theatre, eye, on, size)};
      require(plain.marks.size() == 16 && sharp.marks.size() == 16, "the panel did not report its marks");
      graphics::sharp_instruments const shapes{placement(size), size.width, size.height};
      auto reach{shapes.marks(sharp.marks, {})};
      reach.insert(reach.end(), shapes.dials().begin(), shapes.dials().end());
      std::set<std::tuple<uint8_t, uint8_t, uint8_t>> palette_colours;
      for(auto const &colour : sharp.palette) palette_colours.insert({colour.red, colour.green, colour.blue});
      std::vector<bool> reachable(size.width * size.height);
      for(auto const &shape : reach) {
        for(int y{std::max(shape.top, 0)}; y < std::min(shape.bottom, static_cast<int>(size.height)); ++y) {
          for(int x{std::max(shape.left, 0)}; x < std::min(shape.right, static_cast<int>(size.width)); ++x) reachable[static_cast<size_t>(y) * size.width + static_cast<size_t>(x)] = true;
        }
      }
      unsigned int changed{0};
      unsigned int inside{0};
      unsigned int exact{0};
      for(size_t i{0}; i != reachable.size(); ++i) {
        bool const same{same_colour(plain.output.pixels[i], sharp.output.pixels[i])};
        require(same || reachable[i], "sharp instruments changed a pixel outside the gauges and marks");
        if(!same) ++changed;
        if(!reachable[i]) continue;
        ++inside;
        auto const &p{sharp.output.pixels[i]};
        if(palette_colours.contains({p.red, p.green, p.blue})) ++exact;
      }
      std::cout << size.width << 'x' << size.height << (haze ? " with haze" : "") << ": " << changed << " pixels changed, " << exact * 100 / inside
                << "% of the gauges' pixels in the panel's colours\n";
      require(changed > 100, "sharp instruments drew nothing");
      // Blends lie only along edges: most of the gauges stay in the sixteen colours.
      require(exact * 10 > inside * 7, "sharp instruments blended more than their edges");
    }
  }
  // Every thread count draws the same picture.
  graphics::scene_settings settings;
  settings.sharp_instruments = true;
  settings.render_threads = 1;
  auto const one{render_with(geometry, cockpit, theatre, eye, settings, {1280, 700})};
  for(unsigned int const threads : {3u, 7u}) {
    settings.render_threads = threads;
    require(std::ranges::equal(one.output.pixels, render_with(geometry, cockpit, theatre, eye, settings, {1280, 700}).output.pixels, same_colour),
            "sharp instruments differ between thread counts");
  }
  // At twenty thousand feet the altimeter's 1 and 2 light up, as the panel's do.
  graphics::scene_settings plain_settings;
  for(int32_t const altitude : {60'000, 620'000}) {
    auto const plain{render_with(geometry, cockpit, theatre, eye, plain_settings, {1280, 700}, render::video_mode::ega, altitude)};
    auto const sharp{render_with(geometry, cockpit, theatre, eye, settings, {1280, 700}, render::video_mode::ega, altitude)};
    auto lit{[&](rendered const &picture){
      // Pixels at least a third of the way from the dial's black or grey to the lit colour, around the altimeter's 1 and 2
      // in the panel at twice its size: the sharp lettering blends its edges, so few of its pixels are exactly that colour.
      auto const channels{[](render::rgba_pixel const &p){return std::array<double, 3>{double(p.red), double(p.green), double(p.blue)};}};
      auto const target{channels(picture.palette[graphics::lit_lettering])};
      unsigned int count{0};
      for(unsigned int y{2 * 251}; y != 2 * 268; ++y) {
        for(unsigned int x{2 * 52}; x != 2 * 68; ++x) {
          auto const p{channels(picture.output.pixels[y * 1280 + x])};
          bool tinted{false};
          for(unsigned int const base_index : {0u, 7u}) {
            auto const base{channels(picture.palette[base_index])};
            double along{0};
            double span{0};
            for(unsigned int c{0}; c != 3; ++c) {
              along += (p[c] - base[c]) * (target[c] - base[c]);
              span += (target[c] - base[c]) * (target[c] - base[c]);
            }
            if(span == 0) continue;
            double const t{along / span};
            double off{0};
            for(unsigned int c{0}; c != 3; ++c) off = std::max(off, std::abs(p[c] - base[c] - t * (target[c] - base[c])));
            tinted = tinted || (t > 0.33 && off < 12);
          }
          if(tinted) ++count;
        }
      }
      return count;
    }};
    bool const high{altitude >= 20'000 * 30};
    require((lit(plain) > 20) == high, "the panel's altimeter lettering did not light up as expected");
    require((lit(sharp) > 20) == high, "the sharp altimeter's lettering did not light up as the panel's does");
  }
  // The monochrome display stays in greys.
  auto const mono{render_with(geometry, cockpit, theatre, eye, settings, {1280, 700}, render::video_mode::hercules)};
  require(std::ranges::all_of(mono.output.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed colour");
  // Without the panel there is nothing to draw.
  graphics::camera clear{eye};
  clear.cockpit = false;
  graphics::scene_settings off;
  off.sharp_instruments = false;
  require(std::ranges::equal(render_with(geometry, cockpit, theatre, clear, off, {1280, 700}).output.pixels,
                             render_with(geometry, cockpit, theatre, clear, settings, {1280, 700}).output.pixels, same_colour),
          "sharp instruments drew without the panel");
}

void flight_checks() {
  /// Across a descending approach, the sharp needles read as the panel's do, and drawing them leaves the flight alone
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::load_theatre("other_worlds/midnight")};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "Midnight has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session plain{geometry, theatre()};
  game::session sharp{geometry, theatre()};
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.sharp_instruments = true;
  graphics::scene_renderer sharp_renderer{geometry, cockpit};
  sharp_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  sharp_renderer.initialise(sharp.camera().position, sharp.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer sharp_frame;
  flight::control_input stick;
  auto draw{[&stick](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{stick},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_sharp{[&]{draw(sharp, sharp_renderer, sharp_frame);}};
  unsigned int compared{0};
  double furthest{0};
  auto step{[&](game::input_state const &input){
    stick = input.stick;
    plain.advance(input, std::function_ref<void()>{draw_plain});
    sharp.advance(input, std::function_ref<void()>{draw_sharp});
    auto const &a{plain.craft()};
    auto const &b{sharp.craft()};
    require(a.position == b.position && a.velocity == b.velocity && a.attitude.heading == b.attitude.heading && a.attitude.pitch == b.attitude.pitch
              && a.attitude.roll == b.attitude.roll && a.throttle == b.throttle && plain.timer() == sharp.timer()
              && plain.random_stream().seed() == sharp.random_stream().seed() && plain.player() == sharp.player(),
            "sharp instruments changed the flight");
    auto const pixels{plain_renderer.instrument_marks()};
    auto const exact{sharp_renderer.instrument_marks()};
    require(pixels.size() == exact.size(), "the renderers showed different marks");
    for(size_t i{0}; i != pixels.size(); ++i) {
      auto const &p{pixels[i]};
      auto const &e{exact[i]};
      double const tolerance{std::string{p.name} == "pitch-needle" ? 1.0 : 0.5};
      for(double const difference : {p.start.x - e.start.x, p.start.y - e.start.y, p.end.x - e.end.x, p.end.y - e.end.y}) {
        require(std::abs(difference) <= tolerance + 1e-9, "a sharp needle read differently from the panel's");
        if(std::string{p.name} != "pitch-needle") furthest = std::max(furthest, std::abs(difference));
      }
    }
    if(!pixels.empty()) ++compared;
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "the fixture pilot could not board");
  world::mission_start const approach{
    .title{"Midnight approach"},
    .position{maths::world_position{-500'000, -8'000, 8'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  sharp.relocate(approach);
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    sharp.press(game::action::throttle_down);
  }
  for(unsigned int n{0}; n != 450 && !plain.finished(); ++n) {
    int16_t const pitch{std::bit_cast<int16_t>(plain.craft().attitude.pitch)};
    step({
      .stick{
        .roll{static_cast<int16_t>(n > 200 && n < 260 ? 96 : n > 300 && n < 330 ? -160 : 0)},
        .pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))},
        .rudder{static_cast<int16_t>(n > 400 && n < 450 ? 300 : 0)},
        .brakes{plain.craft().on_ground},
      },
    });
  }
  std::cout << "Midnight approach: " << compared << " frames' needles compared, furthest " << furthest << " panel pixels from the panel's own\n";
  require(compared > 150, "the approach compared too few frames");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  // Three parts, each its own ctest entry so that none runs long on slow Debug builds.
  std::string const part{argc > 1 ? argv[1] : ""};
  if(part == "settings" && argc == 3) {
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    preference_checks(scratch);
    mark_checks();
    std::filesystem::remove_all(scratch);
    std::cout << "Sharp instruments settings and readings checks passed\n";
  } else if(part == "rendering" && argc == 2) {
    rendering_checks();
    std::cout << "Sharp instruments rendering checks passed\n";
  } else if(part == "flight" && argc == 2) {
    flight_checks();
    std::cout << "Sharp instruments flight checks passed\n";
  } else {
    throw std::invalid_argument{"usage: sharp_instruments_checks settings <scratch directory> | rendering | flight"};
  }
  return EXIT_SUCCESS;
}
