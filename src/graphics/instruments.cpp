#include "instruments.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>
#include "graphics/radar.h"

namespace corncob::graphics {

namespace {

screen_point needle(screen_point const &centre, screen_point const &diameter, maths::angle const angle) noexcept {
  /// ANGTOCORD rounds the high product word; the stored gauge sizes are diameters rather than radii
  auto rounded{[](int const value){return (value + 0x8000) >> 16;}};
  return {centre.x + rounded(maths::sine(angle) * diameter.x), centre.y + rounded(maths::negate(maths::cosine(angle)) * diameter.y)};
}

panel_point exact_needle(panel_point const &centre, screen_point const &diameter, maths::angle const angle) noexcept {
  /// needle's tables and sizes, without its rounding to whole pixels
  return {centre.x + maths::sine(angle) * diameter.x / 65'536.0, centre.y + maths::negate(maths::cosine(angle)) * diameter.y / 65'536.0};
}

} // anonymous namespace

std::vector<instrument_mark> instrument_marks(instrument_readings const &readings, bool const exact) {
  /// INST's needles, horizon lines and control marks, in its drawing order
  std::vector<instrument_mark> marks;
  marks.reserve(16);
  auto constexpr line{instrument_mark::form::line};
  auto constexpr high{pixel_operation::high_plane};
  auto constexpr solid{pixel_operation::replace};
  auto tip{[exact](panel_point const &centre, screen_point const &diameter, maths::angle const angle){
    if(exact) return exact_needle(centre, diameter, angle);
    auto const end{needle({static_cast<int>(centre.x), static_cast<int>(centre.y)}, diameter, angle)};
    return panel_point{static_cast<double>(end.x), static_cast<double>(end.y)};
  }};
  auto gauge{[&](char const *name, panel_point const &centre, screen_point const &diameter, maths::angle const angle, pixel_operation const operation,
                 colour_index const colour){
    marks.push_back({name, line, centre, tip(centre, diameter, angle), operation, colour});
  }};
  gauge("altitude", {43, 267}, {46, 32}, readings.altitude, high, 8);
  gauge("airspeed", {116, 267}, {46, 32}, readings.airspeed, high, 8);
  gauge("climb", {43, 318}, {46, 32}, readings.climb, high, 8);
  gauge("temperature", {32, 232}, {40, 28}, readings.temperature, high, 8);
  gauge("compass", {127, 224}, {20, 14}, readings.compass, high, 8);
  gauge("roll", {116, 318}, {10, 7}, readings.roll, high, 8);
  auto horizon{[&](char const *name, panel_point const &centre, screen_point const &diameter, maths::angle const angle){
    auto const end{tip(centre, diameter, static_cast<maths::angle>(angle + 16'384))};
    marks.push_back({name, line, {centre.x * 2 - end.x, centre.y * 2 - end.y}, end, high, 8});
  }};
  horizon("horizon", {116, 318}, {46, 32}, readings.roll);
  horizon("pitch", {174, 224}, {30, 21}, readings.pitch);
  auto const pitch_end{marks.back().end};
  gauge("pitch-needle", pitch_end, {10, 7}, readings.pitch, high, 8);
  gauge("oil-pressure", {79, 224}, {20, 14}, readings.oil_pressure, solid, readings.oil_colour);
  gauge("altitude-tenths", {43, 267}, {28, 20}, readings.altitude_tenths, solid, 9);
  gauge("altitude-hundredths", {43, 267}, {24, 16}, readings.altitude_hundredths, solid, 7);
  // The panel rounds these down to a pixel, whose middle an exact position lies within half a pixel of.
  auto across{[exact](int const numerator, int const denominator){
    return exact ? static_cast<double>(numerator) / denominator - 0.5 : static_cast<double>(numerator / denominator);
  }};
  double const throttle{478 + across(readings.throttle * 148, 200)};
  if(readings.throttle_knob) marks.push_back({"throttle", instrument_mark::form::knob, {throttle, 246}, {throttle, 246}, solid, lit_indicator});
  double const roll{385 + across((readings.controls.roll + 512) * 44, 1024)};
  marks.push_back({"stick-roll", line, {roll, 230}, {roll, 234}, high, 8});
  double const rudder{385 + across((-readings.controls.rudder + 512) * 44, 1024)};
  marks.push_back({"rudder", line, {rudder, 214}, {rudder, 218}, high, 8});
  double const stick_pitch{212 + across((-readings.controls.pitch + 512) * 25, 1024)};
  marks.push_back({"stick-pitch", line, {365, stick_pitch}, {371, stick_pitch}, high, 8});
  return marks;
}

void draw_gunsight(indexed_framebuffer &target, random_source &random, clip_rectangle const &bounds, screen_point const &centre, double const scale) {
  /// DRAWGS uses four double-width grey strokes in both cockpit and on-foot views
  raster sight{target, bounds, random};
  int const x{centre.x};
  int const y{centre.y};
  if(scale != 1.0) {
    // Scale the four authored solid strokes, including their thickness and central gap.
    for(auto const &stroke : std::array<clip_rectangle, 4>{{{-12, 0, -3, 2}, {5, 0, 14, 2}, {0, -8, 2, -2}, {0, 4, 2, 10}}}) {
      int const left{x + static_cast<int>(std::lround(stroke.left * scale))};
      int const top{y + static_cast<int>(std::lround(stroke.top * scale))};
      int const right{std::max(left + 1, x + static_cast<int>(std::lround(stroke.right * scale)))};
      int const bottom{std::max(top + 1, y + static_cast<int>(std::lround(stroke.bottom * scale)))};
      for(int row{std::max(top, bounds.top)}; row < std::min(bottom, bounds.bottom); ++row) {
        sight.line({left, row}, {right - 1, row}, 7);
      }
    }
    return;
  }
  for(int offset{0}; offset != 2; ++offset) {
    sight.line({x - 12, y + offset}, {x - 4, y + offset}, 7);
    sight.line({x + 13, y + offset}, {x + 5, y + offset}, 7);
    sight.line({x + offset, y - 8}, {x + offset, y - 3}, 7);
    sight.line({x + offset, y + 9}, {x + offset, y + 4}, 7);
  }
}

std::vector<clip_rectangle> gunsight_strokes(clip_rectangle const &bounds, screen_point const &centre, double const scale) {
  /// draw_gunsight's strokes, which come to the same rectangles at its own size as scaled
  std::vector<clip_rectangle> strokes;
  for(auto const &stroke : std::array<clip_rectangle, 4>{{{-12, 0, -3, 2}, {5, 0, 14, 2}, {0, -8, 2, -2}, {0, 4, 2, 10}}}) {
    int const left{centre.x + static_cast<int>(std::lround(stroke.left * scale))};
    int const top{centre.y + static_cast<int>(std::lround(stroke.top * scale))};
    int const right{std::max(left + 1, centre.x + static_cast<int>(std::lround(stroke.right * scale)))};
    int const bottom{std::max(top + 1, centre.y + static_cast<int>(std::lround(stroke.bottom * scale)))};
    clip_rectangle const lit{std::max(left, bounds.left), std::max(top, bounds.top), std::min(right, bounds.right), std::min(bottom, bounds.bottom)};
    if(lit.left < lit.right && lit.top < lit.bottom) strokes.push_back(lit);
  }
  return strokes;
}

void recolour_button(indexed_framebuffer &target, cockpit_button const button, colour_index const source, colour_index const destination) {
  /// DRAWBUTTON searches all four colour planes, with an exclusive right edge and inclusive final row
  static std::array<clip_rectangle, 14> constexpr regions{
    clip_rectangle{
      .left{205},
      .top{209},
      .right{248},
      .bottom{218},
    },
    clip_rectangle{
      .left{205},
      .top{219},
      .right{248},
      .bottom{228},
    },
    clip_rectangle{
      .left{205},
      .top{229},
      .right{248},
      .bottom{241},
    },
    clip_rectangle{
      .left{443},
      .top{209},
      .right{484},
      .bottom{219},
    },
    clip_rectangle{
      .left{443},
      .top{220},
      .right{484},
      .bottom{230},
    },
    clip_rectangle{
      .left{443},
      .top{231},
      .right{484},
      .bottom{241},
    },
    clip_rectangle{
      .left{492},
      .top{209},
      .right{517},
      .bottom{218},
    },
    clip_rectangle{
      .left{492},
      .top{219},
      .right{517},
      .bottom{228},
    },
    clip_rectangle{
      .left{492},
      .top{229},
      .right{517},
      .bottom{238},
    },
    clip_rectangle{
      .left{279},
      .top{216},
      .right{324},
      .bottom{229},
    },
    clip_rectangle{
      .left{52},
      .top{251},
      .right{61},
      .bottom{262},
    },
    clip_rectangle{
      .left{59},
      .top{256},
      .right{68},
      .bottom{267},
    },
    clip_rectangle{
      .left{267},
      .top{231},
      .right{336},
      .bottom{241},
    },
    clip_rectangle{
      .left{524},
      .top{208},
      .right{629},
      .bottom{238},
    },
  };
  auto const &region{regions.at(std::to_underlying(button))};
  // A colour recoloured to itself leaves the button as it was.
  if(source == destination) return;
  // Each pixel recoloured is drawn in: a row's blocks, as drawn_rows::add marks them pixel by pixel, are marked at once.
  uint8_t *const pixels{target.pixels.data()};
  drawn_rows *const written{target.written};
  unsigned int const shift{written ? written->shift : 0};
  for(int y{region.top}; y <= region.bottom; ++y) {
    uint8_t *const row{pixels + static_cast<unsigned int>(y) * 640};
    uint32_t drawn{0};
    for(int x{region.left}; x < region.right; ++x) {
      if(row[x] != source) continue;
      row[x] = destination;
      if(written) drawn |= 1u << (static_cast<unsigned int>(x) >> shift);
    }
    if(written) written->blocks[static_cast<size_t>(y)] |= drawn;
  }
}

instrument_readings instrument_panel::draw(indexed_framebuffer &target, random_source &random, instrument_telemetry const &telemetry, unsigned int const frame,
                                           bool const marks) {
  /// Recreate INST's gauges and control marks while preserving the lower three planes of the cockpit artwork
  clip_rectangle constexpr screen{
    .left{0},
    .top{0},
    .right{640},
    .bottom{350},
  };
  raster high{target, screen, random, pixel_operation::high_plane};
  raster solid{target, screen, random};
  auto const &aircraft{telemetry.aircraft};
  // the original spreads these four instruments over fourteen alternating video-page frames
  switch(frame % 14) {
  case 0:
  case 1:
    temperature = static_cast<maths::angle>(aircraft.engine_temperature / 3 - 5400);
    break;
  case 2:
  case 3:
  case 8:
  case 9:
    pitch = static_cast<maths::angle>(-aircraft.attitude.pitch);
    if(maths::word(aircraft.attitude.roll + 16'384) < 0) pitch = static_cast<maths::angle>(-pitch + 32'768);
    break;
  case 4:
  case 5:
  case 10:
  case 11:
    compass = static_cast<maths::angle>(-aircraft.attitude.heading);
    break;
  default:
    {
    unsigned int const speed{static_cast<uint16_t>(aircraft.body_velocity.x) * (aircraft.variant == flight::aircraft_variant::experimental ? 4u : 1u)};
    airspeed = static_cast<maths::angle>((speed % 19'648) * 65'536 / 19'648);
  }
    break;
  }
  int32_t const height{std::max(0, aircraft.position.z - 720)};
  uint64_t const altitude_phase{static_cast<uint64_t>(height) * 65'536 / 3050};
  int const climb{std::clamp(static_cast<int>(aircraft.velocity.z) + 804, 0, 1607)};
  int32_t constexpr centimetres_per_foot{30};                                  // original coarse scale for the ten/twenty-thousand-foot annunciators
  instrument_readings const readings{
    .altitude{static_cast<maths::angle>(altitude_phase)},
    .altitude_tenths{static_cast<maths::angle>(altitude_phase / 10)},
    .altitude_hundredths{static_cast<maths::angle>(altitude_phase / 100)},
    .airspeed{airspeed},
    .climb{static_cast<maths::angle>(static_cast<unsigned int>(climb) * 65'536 / 2414 + 27'306)},
    .temperature{temperature},
    .compass{compass},
    .roll{aircraft.attitude.roll},
    .pitch{pitch},
    .oil_pressure{static_cast<maths::angle>((aircraft.oil_pressure / 3) * 4 - (32'767 - 5400))},
    .oil_colour{telemetry.rocket_colour},
    .throttle{static_cast<int>(aircraft.throttle)},
    .controls{telemetry.controls},
    .ten_thousand_feet{aircraft.position.z >= 10'000 * centimetres_per_foot},
    .twenty_thousand_feet{aircraft.position.z >= 20'000 * centimetres_per_foot},
    .throttle_knob{telemetry.indicators},
  };
  if(marks) {
    for(auto const &mark : instrument_marks(readings, false)) {
      auto &pen{mark.operation == pixel_operation::high_plane ? high : solid};
      screen_point const start{static_cast<int>(mark.start.x), static_cast<int>(mark.start.y)};
      if(mark.shape == instrument_mark::form::knob) {
        pen.disc(start, 5, mark.colour);
      } else {
        pen.line(screen_point{start}, {static_cast<int>(mark.end.x), static_cast<int>(mark.end.y)}, mark.colour);
      }
    }
  }
  int const flow_pitch{std::clamp(-static_cast<int>(std::bit_cast<int16_t>(maths::arctangent(aircraft.body_velocity.x, aircraft.body_velocity.z))) + 5400, 0, 10'799)};
  int const flow_yaw{std::clamp(static_cast<int>(std::bit_cast<int16_t>(maths::arctangent(aircraft.body_velocity.x, aircraft.body_velocity.y))) + 5400, 0, 10'799)};
  // DRAWMDS shares the radar window; an airflow angle outside it must not draw over neighbouring instruments.
  raster{target, radar_bounds, random}.disc({559 + flow_yaw * 160 / 10'800 - 80, 298 + flow_pitch * 110 / 10'800 - 55}, 6,
             aircraft.variant == flight::aircraft_variant::reserve ? 9 : 12);
  if(telemetry.damage != nullptr) {
    std::array<uint8_t, 13> constexpr colours{10, 10, 9, 9, 9, 9, 14, 14, 14, 14, 12, 12, 8};
    std::array<int, 4> constexpr rows{213, 219, 226, 233};
    for(unsigned int channel{0}; channel != rows.size(); ++channel) {
      auto const hits{telemetry.damage->indicator_hits[channel]};
      for(unsigned int bar{0}; bar < std::min<unsigned int>(hits, 13); ++bar) {
        uint8_t colour{colours[bar]};
        if(bar == 12 && ((frame * 40 / (hits > 14 ? 128 : hits > 13 ? 256 : 512)) & 1u) != 0) colour = 0;
        int const x{536 + static_cast<int>(bar) * 6};
        solid.line({x, rows[channel]}, {x + 5, rows[channel]}, colour);
      }
    }
  }
  auto button{[&](cockpit_button const control, uint8_t const foreground, uint8_t const background){
    recolour_button(target, control, 7, foreground);
    recolour_button(target, control, 0, background);
  }};
  button(cockpit_button::autopilot, telemetry.autopilot ? 15 : 7, telemetry.autopilot ? 1 : 0);
  button(cockpit_button::hold, telemetry.paused ? 15 : 7, telemetry.paused ? 5 : 0);
  button(cockpit_button::flaps, aircraft.flaps ? 15 : 7, aircraft.flaps ? 6 : 0);
  button(cockpit_button::stall, aircraft.stalled ? 14 : 7, aircraft.stalled ? 12 : 0);
  button(cockpit_button::complete, telemetry.completed ? 15 : 7, telemetry.completed ? 9 : 0);
  if(telemetry.damage && telemetry.damage->total >= 50) {
    bool const flash{(telemetry.timer & 512u) != 0};
    button(cockpit_button::eject, flash ? 15 : 7, flash ? 0 : 4);
  }
  bool const low_flash{telemetry.low_altitude && (telemetry.timer & 128u) != 0};
  button(cockpit_button::low_altitude, low_flash ? 14 : 7, telemetry.low_altitude && !low_flash ? 15 : 0);
  for(unsigned int bomb{0}; bomb != (telemetry.indicators ? std::min(telemetry.bombs, 3u) : 0u); ++bomb) {
    recolour_button(target, static_cast<cockpit_button>(std::to_underlying(cockpit_button::first_bomb) + bomb), 7, lit_indicator);
  }
  if(readings.ten_thousand_feet) recolour_button(target, cockpit_button::ten_thousand_feet, 7, lit_lettering);
  if(readings.twenty_thousand_feet) recolour_button(target, cockpit_button::twenty_thousand_feet, 7, lit_lettering);
  if(telemetry.damage && telemetry.damage->invincible) recolour_button(target, cockpit_button::damage, 0, 7);
  return readings;
}

} // namespace corncob::graphics
