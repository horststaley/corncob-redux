#include <bit>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "game/joystick.h"
#include "game/session.h"
#include "maths/fixed.h"
#include "ports/ios/src/made_up_tilt.h"
#include "ports/ios/src/screen_turn.h"
#include "ports/ios/src/tilt.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

// tilt_neither_landscape.c's.
extern "C" {
tilt_axes tilt_to_axes_neither_landscape(tilt_vec3 gravity, tilt_vec3 reference, double sensitivity);
tilt_angles tilt_deflection_neither_landscape(tilt_vec3 gravity, tilt_vec3 reference);
}

namespace {

using namespace corncob;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

double constexpr pi{3.14159265358979323846};

double radians(double const degrees) {
  return degrees * pi / 180.0;
}

// An angle in degrees, -180 to 180.
double degrees(maths::angle const angle) {
  return std::bit_cast<int16_t>(angle) * 360.0 / 65'536.0;
}

// Gravity in the device's frame for the screen held in landscape right, turned clockwise by roll and tilted back from
// upright by back, both in degrees: what Core Motion would measure, which the simulator cannot.
tilt_vec3 held(double const roll, double const back, tilt_orientation const orientation = TILT_LANDSCAPE_RIGHT) {
  // On the screen: x to its right, y to its top, z out of it.
  double const across{std::sin(radians(roll)) * std::cos(radians(back))};
  double const up{-std::cos(radians(roll)) * std::cos(radians(back))};
  double const out{-std::sin(radians(back))};
  // The screen's x is the device's -y and its y the device's x in landscape right; the other way about in landscape left.
  return orientation == TILT_LANDSCAPE_RIGHT ? tilt_vec3{up, -across, out} : tilt_vec3{-up, across, out};
}

void mapping_checks() {
  /// The stick follows the tilt from the reference, with a dead zone, in proportion to full deflection, and is centred
  /// by anything Core Motion could report that is no direction
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    auto const reference{tilt_default_reference(orientation)};
    auto stick{[&](double const roll, double const back, double const sensitivity = 1.0){
      return tilt_to_axes(held(roll, back, orientation), orientation, reference, sensitivity);
    }};
    auto const centred{stick(0, 40)};
    require(centred.x == 0 && centred.y == 0, "the default reference gives no deflection");
    require(stick(1.9, 40).x == 0 && stick(0, 41.9).y == 0 && stick(-1.9, 38.1).x == 0, "tilts within the dead zone move the stick");
    require(stick(10, 40).x > 0 && stick(-10, 40).x < 0, "turning the screen clockwise doesn't roll right");
    require(stick(0, 30).y > 0 && stick(0, 50).y < 0, "tilting the top towards the player doesn't pull back");
    // Roll is how far gravity leans out of the screen's upright plane, which a screen tilted back turns less than the
    // screen itself: at 40 degrees back, a quarter turn leans it about 50 degrees.
    require(stick(60, 40).x == 32'767 && stick(-50, 40).x == -32'767 && stick(0, 5).y == 32'767, "full tilt isn't full deflection");
    // Halfway from the dead zone to full deflection, 17 degrees, is the middle of the stick's travel.
    auto const half{stick(0, 23).y};
    require(std::abs(half - 16'384) <= 1, std::format("17 degrees of pitch gives {}, not half deflection", half));
    // At sensitivity 2, full deflection at 17 degrees; at 0.5, at 62 degrees, so 16 degrees is 14 of its 60 beyond the
    // dead zone.
    require(stick(0, 22, 2.0).y == 32'767 && std::abs(stick(0, 24, 0.5).y - 7'646) <= 1, "sensitivity doesn't scale the deflection");
    // Rolling with the screen held further back, once recentred there, reads as roll alone.
    auto const back{tilt_recentre(held(0, 60, orientation), reference)};
    auto const rolled{tilt_to_axes(held(20, 60, orientation), orientation, back, 1)};
    require(rolled.x > 0 && rolled.y == 0, "roll with the screen tilted back reads as pitch");
  }
  // The landscape the screen is in decides which way is which.
  auto const right_reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
  require(tilt_to_axes(held(15, 40, TILT_LANDSCAPE_LEFT), TILT_LANDSCAPE_RIGHT, right_reference, 1).x != 0, "both landscapes read alike");
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  double const infinity{std::numeric_limits<double>::infinity()};
  auto const reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
  for(auto const bad : {tilt_vec3{nan, 0, -1}, tilt_vec3{0, infinity, 0}, tilt_vec3{0, 0, 0}}) {
    auto const stick{tilt_to_axes(bad, TILT_LANDSCAPE_RIGHT, reference, 1)};
    require(stick.x == 0 && stick.y == 0, "gravity that is no direction moved the stick");
    auto const kept{tilt_recentre(bad, reference)};
    require(kept.x == reference.x && kept.y == reference.y && kept.z == reference.z, "recentring on gravity that is no direction moved the reference");
  }
  // Recentring makes the attitude held now the centre.
  auto const now{held(25, 70)};
  auto const recentred{tilt_recentre(now, reference)};
  auto const after{tilt_to_axes(now, TILT_LANDSCAPE_RIGHT, recentred, 1)};
  require(after.x == 0 && after.y == 0, "recentring didn't centre the stick");
  // A sensitivity that is no positive number counts as 1, and others are kept within 0.5 to 2.
  for(double const d : {0.1, 0.3, 0.6, 1.0, -0.3, infinity, -infinity}) {
    for(double const unusable : {nan, infinity, -1.0, 0.0, -0.0}) {
      require(tilt_shape_axis(d, unusable) == tilt_shape_axis(d, 1.0), "an unusable sensitivity doesn't count as 1");
    }
    require(tilt_shape_axis(d, 0.1) == tilt_shape_axis(d, 0.5) && tilt_shape_axis(d, 9) == tilt_shape_axis(d, 2), "sensitivity isn't kept within its range");
  }
  // One axis: none for NaN, full for infinity, the same either way, and never less for more tilt or more sensitivity.
  require(tilt_shape_axis(nan, 1) == 0 && tilt_shape_axis(-nan, 2) == 0, "a NaN deflection moved the stick");
  require(tilt_shape_axis(infinity, 1) == 32'767 && tilt_shape_axis(-infinity, 0.5) == -32'767, "an infinite deflection isn't full");
  require(tilt_shape_axis(radians(2.0), 2) == 0 && tilt_shape_axis(-radians(2.0), 2) == 0, "the dead zone's edge moved the stick");
  int16_t previous{-32'767};
  for(int step{-4000}; step <= 4000; ++step) {
    double const d{step * 0.0002};
    auto const shaped{tilt_shape_axis(d, 1.0)};
    require(shaped >= previous && tilt_shape_axis(-d, 1.0) == -shaped, "an axis isn't monotonic and odd");
    require(std::abs(tilt_shape_axis(d, 1.5)) >= std::abs(shaped), "more sensitivity gave less deflection");
    previous = shaped;
  }
  // The default reference is exactly 40 degrees back, and an orientation that is neither landscape centres the stick.
  auto const left_reference{tilt_default_reference(TILT_LANDSCAPE_LEFT)};
  require(reference.x == -0x1.8836fa2cf5039p-1 && reference.z == -0x1.491b7523c161dp-1 && left_reference.x == 0x1.8836fa2cf5039p-1 && reference.y == 0,
          "the default reference isn't 40 degrees back");
  auto const sideways{tilt_to_axes_neither_landscape(held(30, 10), reference, 1)};
  require(sideways.x == 0 && sideways.y == 0, "an orientation that is neither landscape moved the stick");
  // Gravity equal to the reference centres the stick, whichever sign its zeros have.
  auto const along{tilt_to_axes({0.0, -0.0, 1.0}, TILT_LANDSCAPE_RIGHT, {-0.0, 0.0, 1.0}, 1)};
  auto const across{tilt_to_axes({0.0, 1.0, 0.0}, TILT_LANDSCAPE_LEFT, {-0.0, 1.0, -0.0}, 1)};
  require(along.x == 0 && along.y == 0 && across.x == 0 && across.y == 0, "gravity equal to the reference moved the stick");
  // Tiny and huge gravity read the same as gravity of length 1.
  auto const tiny{tilt_to_axes({held(10, 40).x * 1e-300, held(10, 40).y * 1e-300, held(10, 40).z * 1e-300}, TILT_LANDSCAPE_RIGHT, reference, 1)};
  auto const huge{tilt_to_axes({held(10, 40).x * 1e300, held(10, 40).y * 1e300, held(10, 40).z * 1e300}, TILT_LANDSCAPE_RIGHT, reference, 1)};
  auto const plain{tilt_to_axes(held(10, 40), TILT_LANDSCAPE_RIGHT, reference, 1)};
  require(tiny.x == plain.x && tiny.y == plain.y && huge.x == plain.x && huge.y == plain.y, "gravity's length changed the stick");
  // A pitch component far smaller than one across the screen still counts: these lie 40 degrees forward of the reference,
  // and pull back fully, however small the component that says which way up the screen is.
  for(tilt_vec3 const gravity : {tilt_vec3{-1e-300, 1e30, 0.0}, tilt_vec3{-0x1p-1074, 2.0, 0.0}}) {
    require(tilt_to_axes(gravity, TILT_LANDSCAPE_RIGHT, reference, 1).y == 32'767, "a small component lost the pitch");
  }
  require(tilt_to_axes({0.0, 2.0, 0x1p-1074}, TILT_LANDSCAPE_RIGHT, reference, 1).y == 32'767, "a small component lost the pitch");
}

void turn_checks() {
  /// A screen mounted quarter turns from the device's axes, as the unfolded iPhone Duo's is, is found by recentring with
  /// it held in landscape, rolled less than 45 degrees, and then tilts as any screen does; gravity that can't say finds
  /// none. A screen that can't be turned has none, rolled on its side as by a player lying down.
  using ios::screen_gravity;
  using ios::screen_quarters;
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    auto const reference{tilt_default_reference(orientation)};
    for(int const quarters : {0, 1, 2, 3}) {
      for(double const roll : {-40.0, -25.0, 0.0, 15.0, 40.0}) {
        for(double const back : {10.0, 40.0, 60.0}) {
          // What the device measures, its screen held so.
          auto const measured{screen_gravity(held(roll, back, orientation), -quarters)};
          require(screen_quarters(measured, orientation, true) == quarters,
                  std::format("a screen mounted {} quarter turns, rolled {} and tilted back {}, isn't found", quarters, roll, back));
          auto const found{tilt_to_axes(screen_gravity(measured, quarters), orientation, reference, 1)};
          auto const plain{tilt_to_axes(held(roll, back, orientation), orientation, reference, 1)};
          require(found.x == plain.x && found.y == plain.y, "a screen mounted quarter turns tilts otherwise");
        }
      }
    }
    for(double const roll : {-90.0, -65.0, 50.0, 65.0, 90.0}) {
      require(screen_quarters(held(roll, 40, orientation), orientation, false) == 0, std::format("rolled {} on recentring, a screen that can't be turned was", roll));
    }
  }
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  for(auto const unsure : {tilt_vec3{0, 0, -1}, tilt_vec3{0.2, 0.1, -1}, tilt_vec3{nan, 0, -1}, tilt_vec3{0, 0, 0}}) {
    require(!screen_quarters(unsure, TILT_LANDSCAPE_RIGHT, true), "gravity that can't say turned the screen");
    require(screen_quarters(unsure, TILT_LANDSCAPE_RIGHT, false) == 0, "a screen that can't be turned was");
  }
  require(screen_gravity({1, 2, 3}, 5).x == screen_gravity({1, 2, 3}, 1).x && screen_gravity({1, 2, 3}, -1).y == screen_gravity({1, 2, 3}, 3).y,
          "quarter turns aren't counted round");
}

struct flown {
  double pitch;                                                                // Degrees, as the engine keeps it: positive nose down.
  double roll;
  int16_t stick_pitch;
  int16_t stick_roll;
};

flown fly(tilt_vec3 const gravity, game::input_state const keyboard = {}) {
  /// A second of level flight over White Sands, the stick set by the tilt as the iOS game sets it, through the
  /// original's joystick response, or by the keyboard
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  world::theatre theatre;
  theatre.training = true;
  game::session sortie{geometry, theatre};
  sortie.begin_scripted_flight({0, 0, 300'000}, {}, 9000, 160, false, 7);
  auto const reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
  auto const stick{tilt_to_axes(gravity, TILT_LANDSCAPE_RIGHT, reference, 1)};
  game::input_state input{keyboard};
  game::apply_joystick(input, {.axes{static_cast<int16_t>(stick.x), static_cast<int16_t>(stick.y)}}, false);
  for(int frame{0}; frame != 60; ++frame) sortie.advance_time(input, 1.0 / 60);
  return {degrees(sortie.craft().attitude.pitch), degrees(sortie.craft().attitude.roll), input.stick.pitch, input.stick.roll};
}

void flight_checks() {
  /// Tilting flies the aircraft as the stick does: back pitches the nose up, as the keyboard's pull back does, and a turn
  /// of the screen rolls it the way the keyboard's roll right does
  auto const level{fly(held(0, 40))};
  require(level.stick_pitch == 0 && level.stick_roll == 0, "the reference attitude moved the stick");
  auto const pulled{fly(held(0, 5))};
  auto const pushed{fly(held(0, 75))};
  auto const rolled{fly(held(25, 40))};
  auto const keyboard_up{fly(held(0, 40), {.stick{.pitch{512}}})};
  auto const keyboard_right{fly(held(0, 40), {.stick{.roll{512}}})};
  require(pulled.stick_pitch == 512 && pushed.stick_pitch == -512 && rolled.stick_roll > 0, "full tilt isn't full stick");
  auto const towards{[](double const value, double const from, double const like){
    return (value - from) * (like - from) > 0 && std::abs(value - from) > 1.0;
  }};
  require(towards(pulled.pitch, level.pitch, keyboard_up.pitch), std::format("tilting back pitched to {:.1f} degrees, from {:.1f}; pulling back pitches to {:.1f}",
                                                                              pulled.pitch, level.pitch, keyboard_up.pitch));
  require(!towards(pushed.pitch, level.pitch, keyboard_up.pitch) && std::abs(pushed.pitch - level.pitch) > 1.0,
          std::format("tilting forward pitched to {:.1f} degrees, from {:.1f}", pushed.pitch, level.pitch));
  require(towards(rolled.roll, level.roll, keyboard_right.roll), std::format("turning the screen rolled to {:.1f} degrees, from {:.1f}; rolling right rolls to {:.1f}",
                                                                              rolled.roll, level.roll, keyboard_right.roll));
  std::cout << std::format("after a second: level pitch {:.1f} roll {:.1f}; tilted back {:.1f}; tilted forward {:.1f}; screen turned 25 degrees roll {:.1f}\n",
                           level.pitch, level.roll, pulled.pitch, pushed.pitch, rolled.roll);
}

double looked(tilt_vec3 const gravity) {
  /// A second on foot, the stick set by the tilt as the iOS game sets it on foot, and the pilot's view's pitch after it
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  game::session walk{geometry, world::theatre{}};
  if(walk.player() != game::player_mode::on_foot) throw std::runtime_error{"a theatre without training doesn't start on foot"};
  auto const stick{tilt_to_axes(gravity, TILT_LANDSCAPE_RIGHT, tilt_default_reference(TILT_LANDSCAPE_RIGHT), 1)};
  double const before{degrees(walk.camera().attitude.pitch)};
  game::input_state input;
  input.stick.roll = game::joystick_axis(static_cast<int16_t>(stick.x));
  input.stick.pitch = game::joystick_axis(static_cast<int16_t>(stick.y));
  for(int frame{0}; frame != 60; ++frame) walk.advance_time(input, 1.0 / 60);
  return degrees(walk.camera().attitude.pitch) - before;
}

void walking_checks() {
  /// On foot, tilting back looks up as it raises an aircraft's nose: the view's pitch turns the way the aircraft's does
  auto const level{fly(held(0, 40))};
  auto const pulled{fly(held(0, 5))};
  double const up{looked(held(0, 5))};
  double const down{looked(held(0, 75))};
  require((up < 0) == (pulled.pitch < level.pitch) && std::abs(up) > 1.0 && (down < 0) != (up < 0) && std::abs(down) > 1.0,
          std::format("on foot, tilting back turned the view {:+.1f} degrees and forward {:+.1f}; the aircraft's nose turned {:+.1f}", up, down,
                      pulled.pitch - level.pitch));
  std::cout << std::format("on foot, after a second: tilted back {:+.1f} degrees, forward {:+.1f}\n", up, down);
}

void steady_checks() {
  /// Steadying takes the first sample as it is, holds for the same sample again, moves towards each new one without
  /// passing it, starts afresh after a gap, and keeps NaN and wild angles out
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  double const infinity{std::numeric_limits<double>::infinity()};
  tilt_steady steady{};
  auto const first{tilt_steady_step(&steady, {0.2, -0.1}, 1.0 / 60)};
  require(first.roll == 0.2 && first.pitch == -0.1, "the first sample isn't taken as it is");
  auto const again{tilt_steady_step(&steady, {0.5, 0.5}, 0.0)};
  require(again.roll == 0.2 && again.pitch == -0.1, "the same sample again moved the tilt");
  double previous{0.2};
  for(int sample{0}; sample != 600; ++sample) {
    auto const moved{tilt_steady_step(&steady, {0.4, -0.1}, 1.0 / 60)};
    require(moved.roll >= previous && moved.roll <= 0.4, "steadying passed the tilt it follows, or turned back");
    require(moved.pitch == -0.1, "a still angle moved, or the angles aren't steadied apart");
    previous = moved.roll;
  }
  require(std::abs(previous - 0.4) < 1e-9, "steadying never reaches a tilt held");
  auto const after_gap{tilt_steady_step(&steady, {-0.3, 0.3}, 0.5)};
  require(after_gap.roll == -0.3 && after_gap.pitch == 0.3, "a sample after a gap isn't taken as it is");
  for(double const seconds : {nan, -1.0, infinity}) {
    auto const odd{tilt_steady_step(&steady, {0.1, 0.1}, seconds)};
    require(odd.roll == 0.1 && odd.pitch == 0.1, "a sample at no usable time isn't taken as it is");
  }
  auto const wild{tilt_steady_step(&steady, {nan, infinity}, 0.5)};
  require(wild.roll == 0 && wild.pitch == pi, "a NaN or infinite sample isn't kept within half a turn");
  // However wild the samples and their times, what it gives stays within half a turn.
  tilt_steady_reset(&steady);
  double const odd_angles[]{nan, infinity, -infinity, 1e300, -1e300, 0.0, -0.0, 3.0, -3.0, 4e-320};
  double const odd_times[]{nan, infinity, 0.0, -0.0, 1e-300, 4e-320, 1e-4, 1.0 / 60, 0.2, 0.3, -1.0};
  for(double const roll : odd_angles) {
    for(double const seconds : odd_times) {
      auto const out{tilt_steady_step(&steady, {roll, -roll}, seconds)};
      require(std::isfinite(out.roll) && std::isfinite(out.pitch) && std::abs(out.roll) <= pi && std::abs(out.pitch) <= pi,
              "steadying gave an angle beyond half a turn, or none");
    }
  }
  // After a reset, the next sample is taken as it is.
  tilt_steady_reset(&steady);
  auto const fresh{tilt_steady_step(&steady, {0.05, 0.06}, 1.0 / 60)};
  require(fresh.roll == 0.05 && fresh.pitch == 0.06, "a reset didn't start the steadying afresh");
  // The stick from gravity is the deflection shaped, the one tilt_to_axes gives.
  auto const reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(auto const gravity : {held(12, 30, orientation), held(-40, 70, orientation), tilt_vec3{nan, 0, 1}, tilt_vec3{0, 0, 0}}) {
      for(double const sensitivity : {0.5, 1.0, 2.0}) {
        auto const whole{tilt_to_axes(gravity, orientation, reference, sensitivity)};
        auto const parts{tilt_shape(tilt_deflection(gravity, orientation, reference), sensitivity)};
        auto const whole_sideways{tilt_to_axes_neither_landscape(gravity, reference, sensitivity)};
        auto const parts_sideways{tilt_shape(tilt_deflection_neither_landscape(gravity, reference), sensitivity)};
        require(whole.x == parts.x && whole.y == parts.y && whole_sideways.x == parts_sideways.x && whole_sideways.y == parts_sideways.y,
                "the stick isn't the deflection shaped");
      }
    }
  }
  // A small steady tilt is followed closely; what it costs in lag is small.
  auto const lag{ios::measure_lag()};
  std::cout << ios::describe(lag) << '\n';
  for(double const trailing : {lag.step_half, lag.step_most, lag.move_half, lag.move_most, lag.drift}) {
    require(trailing >= 0, "the steadied tilt leads the tilt, or never gets there");
  }
  require(lag.step_half <= 17 && lag.step_most <= 50 && lag.move_half <= 25 && lag.move_most <= 25 && lag.drift <= 80,
          "the steadied tilt trails the tilt too far");
}

ios::steadiness::summary shaky_flight(bool const raw, ios::shaky_window const &window) {
  /// The shaky hand's flight over White Sands, as the simulator's run flies it, from 300 metres over the theatre's start
  /// along its runway with the game's default beginner flight: Core Motion's samples, one each frame, steadied or raw,
  /// through the original's joystick response
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  game::session sortie{geometry, world::load_theatre("white_sands")};
  maths::world_position aloft{sortie.world().start};
  aloft.z += 30'000;
  sortie.begin_scripted_flight(aloft, {.heading{static_cast<maths::angle>(-8000)}, .pitch{0}, .roll{0}}, 5000, 160, false, 7, false);
  auto const reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
  tilt_steady steady{};
  ios::steadiness measured;
  for(std::int64_t sample{0}; static_cast<double>(sample) / ios::samples_per_second < window.to; ++sample) {
    double const seconds{static_cast<double>(sample) / ios::samples_per_second};
    auto const deflection{tilt_deflection(ios::shaky_hand::gravity(sample), TILT_LANDSCAPE_RIGHT, reference)};
    auto const stick{tilt_shape(raw ? deflection : tilt_steady_step(&steady, deflection, 1.0 / ios::samples_per_second), 1.0)};
    game::input_state input;
    game::apply_joystick(input, {.axes{static_cast<int16_t>(stick.x), static_cast<int16_t>(stick.y)}}, false);
    sortie.set_beginner_flight(true);
    sortie.advance_time(input, 1.0 / ios::samples_per_second);
    if(seconds >= window.from) {
      require(ios::flying_clear(sortie),
              std::format("{}: the shaky hand's aircraft came down at {:.1f} s", window.name, seconds));
      measured.stick(seconds, stick);
      measured.aircraft(seconds, degrees(sortie.craft().attitude.roll), degrees(sortie.craft().attitude.pitch));
    }
  }
  auto const summary{measured.summarise()};
  require(summary.has_value(), "the shaky hand's flight had nothing to measure");
  std::cout << ios::describe(window, raw, *summary) << '\n';
  return *summary;
}

void shaky_checks() {
  /// The shaky hand flies steadier steadied than raw: the stick shakes a third as much or less, and what the engine
  /// takes from it turns back less often
  // Frames shown unevenly, as a simulator's are, don't count as shake: a steady roll and climb framed so has none.
  ios::steadiness framed;
  for(int frame{0}; frame != 300; ++frame) {
    double const at{frame / ios::samples_per_second + 0.002 * std::sin(frame * 1.7)};
    framed.stick(at, {});
    framed.aircraft(at, 14 * at, -3 * at);
  }
  auto const steady_roll{framed.summarise()};
  require(steady_roll && steady_roll->shake[0] < 1e-9 && steady_roll->shake[1] < 1e-9 && steady_roll->wander[0] < 1e-9 && steady_roll->wander[1] < 1e-9,
          "frames shown unevenly counted as shake");
  std::vector<std::pair<ios::steadiness::summary, ios::steadiness::summary>> flown;
  for(auto const &window : ios::shaky_windows) {
    auto const raw{shaky_flight(true, window)};
    flown.emplace_back(raw, shaky_flight(false, window));
  }
  std::cout << std::flush;
  for(std::size_t i{0}; i != flown.size(); ++i) {
    auto const &window{ios::shaky_windows[i]};
    auto const &[raw, steadied]{flown[i]};
    for(int axis{0}; axis != 2; ++axis) {
      require(steadied.stick_sd[axis] * 3 <= raw.stick_sd[axis], std::format("{}: the steadied stick shakes more than a third as much as the raw", window.name));
      require(steadied.engine_reversals[axis] < raw.engine_reversals[axis], std::format("{}: the steadied stick turns back as often as the raw", window.name));
      // The aircraft's own inertia already smooths a tremor this quick out of its attitude, raw or steadied: steadied,
      // it shakes no more, to within the attitude's own step of a 65536th of a turn.
      require(steadied.shake[axis] <= raw.shake[axis] + 360.0 / 65'536.0, std::format("{}: the aircraft shakes more steadied than raw", window.name));
    }
  }
}

} // anonymous namespace

int main() {
  /// The iOS game's tilt to fly, with gravity made up as Core Motion would measure it, since the simulator has none
  mapping_checks();
  turn_checks();
  steady_checks();
  shaky_checks();
  flight_checks();
  walking_checks();
  std::cout << "tilt maps to the stick and flies the aircraft" << std::endl;
  return EXIT_SUCCESS;
}
