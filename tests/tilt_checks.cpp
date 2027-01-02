#include <algorithm>
#include <array>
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
#include "game/key_input.h"
#include "game/session.h"
#include "graphics/depth_raster.h"
#include "maths/fixed.h"
#include "ports/ios/src/made_up_tilt.h"
#include "ports/ios/src/screen_turn.h"
#include "ports/ios/src/tilt.h"
#include "ports/ios/src/tilt_centre.h"
#include "ports/ios/src/walking_steering.h"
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
  /// A screen mounted quarter turns from the device's axes, as the unfolded iPhone Duo's is, tilts as any screen does
  using ios::screen_gravity;
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    auto const reference{tilt_default_reference(orientation)};
    for(int const quarters : {0, 1, 2, 3}) {
      for(double const roll : {-90.0, -40.0, 0.0, 15.0, 65.0}) {
        for(double const back : {10.0, 40.0, 60.0, 85.0}) {
          // What the device measures, its screen held so.
          auto const measured{screen_gravity(held(roll, back, orientation), -quarters)};
          auto const turned{tilt_to_axes(screen_gravity(measured, quarters), orientation, reference, 1)};
          auto const plain{tilt_to_axes(held(roll, back, orientation), orientation, reference, 1)};
          require(turned.x == plain.x && turned.y == plain.y, "a screen mounted quarter turns tilts otherwise");
        }
      }
    }
  }
  require(screen_gravity({1, 2, 3}, 5).x == screen_gravity({1, 2, 3}, 1).x && screen_gravity({1, 2, 3}, -1).y == screen_gravity({1, 2, 3}, 3).y,
          "quarter turns aren't counted round");
  // The turn's direction, by gravity as the unfolded Duo's body measures it, worked out from how the phone inside is held
  // rather than by the turn itself: upright for landscape left, so down its y, and upside down for landscape right. A
  // clockwise turn puts its lower right, or upside down its lower left, to the bottom.
  for(auto const orientation : {TILT_LANDSCAPE_LEFT, TILT_LANDSCAPE_RIGHT}) {
    double const foot{orientation == TILT_LANDSCAPE_LEFT ? -1.0 : 1.0};
    auto const deflection{[&](double const roll, double const back){
      double const down{std::cos(radians(back))};
      tilt_vec3 const body{-foot * std::sin(radians(roll)) * down, foot * std::cos(radians(roll)) * down, -std::sin(radians(back))};
      return tilt_deflection(screen_gravity(body, ios::duo_quarters), orientation, tilt_default_reference(orientation));
    }};
    auto const near{[](double const angle, double const wanted){return std::abs(angle - radians(wanted)) < 1e-9;}};
    require(near(deflection(0, 40).roll, 0) && near(deflection(0, 40).pitch, 0), "the unfolded Duo held level isn't level");
    require(near(deflection(0, 55).pitch, -15) && near(deflection(0, 25).pitch, 15), "the unfolded Duo's top tilted away doesn't push the nose down");
    require(near(deflection(20, 0).roll, 20) && near(deflection(-20, 0).roll, -20), "the unfolded Duo turned clockwise doesn't roll right");
  }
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

// A device in made-up hands: its screen, the way up it is and how it is mounted, and the app's frames 60 times a second.
struct made_up_device {
  ios::tilt_screen screen;
  int quarters{0};
  ios::tilt_centre centre{};
  double now{100};
  double step{1.0 / 60};                                                       // How long a frame takes, in seconds,
  double behind{0};                                                            // and how far the samples' clock is behind the game's.
  std::vector<std::string> notes{};

  std::optional<ios::tilt_reading> frame(tilt_vec3 const &held, ios::tilt_moment const &moment, double const sensitivity = 1) {
    now += step;
    auto const reading{centre.read(ios::motion_sample{ios::as_measured(held, screen.orientation, quarters), now - behind}, screen, sensitivity, now)};
    centre.shown(moment, now);
    for(auto const &note : centre.take_notes()) notes.push_back(note);
    return reading;
  }
  // The tilt in degrees after a second of flight held so.
  tilt_angles fly(double const roll, double const back) {
    std::optional<ios::tilt_reading> reading;
    for(int count{0}; count != 60; ++count) reading = frame(held(roll, back), {.flying{true}});
    require(reading && reading->measured, "a second into flight the tilt isn't measured");
    return {reading->deflection.roll * 180 / pi, reading->deflection.pitch * 180 / pi};
  }
  // A flight starts held so, and still is as the next frame takes the centre.
  void start(double const roll, double const back) {
    frame(held(roll, back), {.started{true}, .flying{true}});
    frame(held(roll, back), {.flying{true}});
  }
  void pause(double const seconds, bool const radio) {
    frame(held(0, 80), {.radio{radio}});
    now += seconds;
    frame(held(0, 80), {.flying{true}});
  }
  // How many centres were taken and how many times one was kept, and the last note.
  long taken() const {
    return std::ranges::count_if(notes, [](std::string const &note){return note.starts_with("event=centre");});
  }
  long kept() const {
    return std::ranges::count_if(notes, [](std::string const &note){return note.starts_with("event=kept");});
  }
  std::string last() const {
    return notes.empty() ? "" : notes.back();
  }
};

made_up_device duo(tilt_orientation const orientation) {
  // Its body measures gravity three quarter turns from its inner screen, as the owner's play sessions have it.
  return {.screen{.orientation{orientation}, .settled{true}, .quarters{ios::duo_quarters}, .width{2007}, .height{2853}}, .quarters{3}};
}

// A pilot on foot steered by keys and a finger together, 60 frames a second, as the iOS game does.
struct steered_walk {
  game::session walk;
  ios::walking_steering steering{};
  double turned{0};                                                            // In degrees, positive right.
  double clock{0};
  bool by_key{false};
  bool looking_around{false};                                                  // By Ctrl.
  double dragged_up{0};                                                        // By a finger, in degrees, as the steering tells it.
  ios::walking_drag drag{};                                                    // What is asked in the next frame.

  explicit steered_walk(resources::geometry_bank const &geometry) : walk{geometry, world::theatre{}} {
    walk.update_frame(clock, {});
  }
  double view() const {
    return -degrees(walk.pilot().attitude.pitch);
  }
  void level() {
    ++drag.levels;
  }
  // Seconds of real time with these keys held, and a stick's pitch: how far the pilot turned.
  double hold_for(double const seconds, game::walking_keys const &keys = {}, bool const fast = false, int16_t const stick = 0) {
    double const from{turned};
    by_key = false;
    for(int frame{0}; frame != std::lround(seconds * 60); ++frame) {
      game::input_state input{.stick{.pitch{stick}}, .view{.modifier{looking_around}}};
      input.accelerated_walking = fast;
      auto what{steering.steer(input, keys, walk.pilot(), looking_around, drag)};
      drag.by = {};
      auto const before{walk.pilot().attitude.heading};
      clock += 1.0 / 60;
      double const took{walk.update_frame(clock, input, fast)};
      what = steering.took(what, took, walk.walked_freely());
      by_key = by_key || what.by_key;
      dragged_up += what.dragged.up;
      turned -= degrees(static_cast<maths::angle>(walk.pilot().attitude.heading - before));
    }
    return turned - from;
  }
  // A frame that takes no time, as while paused.
  ios::walking_turned wait() {
    game::input_state input;
    auto const asked{steering.steer(input, {}, walk.pilot(), false, drag)};
    return steering.took(asked, walk.update_frame(clock, input), walk.walked_freely());
  }
  // Out of an aircraft two kilometres up that flies with its nose so far up, in degrees, which the tilt flew or not.
  void eject(double const nose, bool const flown_by_tilt) {
    walk.begin_scripted_flight({0, 0, 200'000}, {.heading{0}, .pitch{static_cast<maths::angle>(static_cast<int>(-nose * 65'536 / 360))}, .roll{0}}, 9000, 160, false, 7);
    walk.press(game::action::eject);
    steering = ios::walking_steering{flown_by_tilt};
  }
};

void key_checks() {
  /// Keys turn the pilot and move the view at their rates, in fast forward too, for as long as they are held, and not while Ctrl
  /// looks around
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(bool const fast : {false, true}) {
    steered_walk pilot{geometry};
    double const start{pilot.view()};
    double const right{pilot.hold_for(1, {.right{true}}, fast)};
    require(std::abs(right - game::key_turn_rate) < 1.5 && pilot.by_key, std::format("the right key turned the pilot {:+.1f} in a second", right));
    double const left{pilot.hold_for(1, {.left{true}}, fast)};
    require(std::abs(left + game::key_turn_rate) < 1.5 && pilot.by_key, std::format("the left key turned the pilot {:+.1f} in a second", left));
    double const idle{pilot.hold_for(1, {}, fast)};
    require(idle == 0 && !pilot.by_key && pilot.view() == start, std::format("with no key held the pilot turned {:+.3f} and looked from {:+.3f} to {:+.3f}", idle, start, pilot.view()));
    pilot.hold_for(0.5, {.up{true}}, fast);
    double const raised{pilot.view()};
    require(std::abs(raised - start - game::key_look_rate / 2) < 1.5, std::format("half a second of the up key looked {:+.1f} up", raised - start));
    pilot.hold_for(2, {}, fast);
    require(pilot.view() == raised, std::format("a view a key raised to {:+.1f} went to {:+.1f}", raised, pilot.view()));
    pilot.looking_around = true;
    require(pilot.hold_for(0.5, {.right{true}, .up{true}}, fast) == 0 && pilot.view() == raised && !pilot.by_key, "keys turn the pilot while Ctrl looks around");
  }
}

void drag_checks() {
  /// A finger on the picture turns and looks by as much as it asks, alone and with keys, the way it moves, and the view stays
  /// where it left it; LEVEL levels what it did up or down, and nothing else
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  steered_walk pilot{geometry};
  auto const drag{[&](double const right, double const up, double const seconds = 0.1, game::walking_keys const &keys = {}){
    pilot.drag.by = {.right{right}, .up{up}};
    return pilot.hold_for(seconds, keys);
  }};
  auto const at{[&](double const height){return std::abs(pilot.view() - height) < 0.05;}};
  // Right is what the camera shows to the right going to the left in the picture, up is higher.
  for(double const side : {1.0, -1.0}) {
    double const turned{drag(side * 30, 0, 1)};
    require(std::abs(turned - side * 30) < 0.02, std::format("a drag of {:+.0f} turned the pilot {:+.2f}", side * 30, turned));
    double const before{pilot.view()};
    drag(0, side * 25, 1);
    require(std::abs(pilot.view() - before - side * 25) < 0.02, std::format("a drag of {:+.0f} up moved the view {:+.2f}", side * 25, pilot.view() - before));
  }
  // It stays where the finger left it, and goes no further than the view does.
  drag(0, 20 - pilot.view(), 3);
  require(at(20), std::format("the view a finger left at 20 is at {:+.2f}", pilot.view()));
  pilot.dragged_up = 0;
  drag(0, 500);
  require(std::abs(pilot.dragged_up - 67.89) < 0.06, std::format("a drag from 20 past the limit is said to look {:+.2f} up", pilot.dragged_up));
  drag(0, -10);
  require(at(77.89), std::format("a finger back from the limit left the view at {:+.2f}", pilot.view()));
  // LEVEL levels what it did, at once, and so it stays, and is no finger's.
  pilot.level();
  pilot.dragged_up = 0;
  pilot.hold_for(1.0 / 60);
  require(at(0) && pilot.dragged_up == 0, std::format("LEVEL left a dragged view at {:+.2f}, or says that a finger levelled it", pilot.view()));
  pilot.hold_for(0.5);
  require(at(0), std::format("a view levelled went to {:+.2f}", pilot.view()));
  // A drag that comes with it starts from level.
  drag(0, -35);
  pilot.level();
  drag(0, 12, 0.5);
  require(at(12), std::format("LEVEL and 12 up together left the view at {:+.2f}", pilot.view()));
  // It waits through frames that take no time, as a drag does.
  pilot.level();
  for(int frame{0}; frame != 3; ++frame) pilot.wait();
  require(at(12), "LEVEL levels the view in no time");
  pilot.hold_for(0.1);
  require(at(0), std::format("LEVEL that waited left the view at {:+.2f}", pilot.view()));
  pilot.drag.by.up = 12;
  for(int frame{0}; frame != 5; ++frame) require(pilot.wait().dragged.up == 0, "a drag moves the view in no time");
  pilot.hold_for(0.1);
  require(at(12), std::format("a drag of 12 that waited left the view at {:+.2f}", pilot.view()));
  // And it levels a dragged view while Ctrl looks around, when nothing else moves it.
  pilot.looking_around = true;
  require(drag(10, 10) == 0 && at(12), "a finger turns the pilot while Ctrl looks around");
  pilot.level();
  pilot.hold_for(0.1);
  require(at(0), std::format("LEVEL left the view at {:+.2f} while Ctrl looked around", pilot.view()));
  pilot.looking_around = false;
  // It leaves a view that only keys or a stick have moved, also after a finger's that it has levelled.
  for(bool const by_stick : {false, true}) {
    drag(0, 40);
    pilot.level();
    pilot.hold_for(0.1);
    require(at(0), std::format("LEVEL left a finger's view at {:+.2f}", pilot.view()));
    pilot.hold_for(0.5, {.up{!by_stick}}, false, by_stick ? 300 : 0);
    double const raised{pilot.view()};
    pilot.level();
    pilot.hold_for(0.5);
    require(raised > 10 && at(raised), std::format("LEVEL moved a view {} had raised from {:+.2f} to {:+.2f}", by_stick ? "a stick" : "keys", raised, pilot.view()));
  }
  // Nor has a finger moved one that keys have at its limit by asking for more.
  pilot.hold_for(3, {.up{true}});
  pilot.dragged_up = 0;
  drag(0, 10);
  double const highest{pilot.view()};
  pilot.level();
  pilot.hold_for(0.1);
  require(highest > 87 && pilot.dragged_up == 0 && at(highest), std::format("LEVEL moved a view keys had at its limit from {:+.2f} to {:+.2f}", highest, pilot.view()));
  // More than half a turn at once, as after a frame that took long, still turns the pilot to where the finger asks.
  for(double const far : {170.0, 270.0, -270.0, 180.0}) {
    double const turned{drag(far, 0)};
    require(std::abs(std::remainder(turned - far, 360.0)) < 0.02, std::format("a drag of {:+.0f} at once turned the pilot {:+.2f}", far, turned));
  }
  // A key that looks goes before the finger, and one that turns adds up with it.
  drag(0, -60);
  double const looking{pilot.view()};
  double const with_key{drag(10, 40, 0.1, {.up{true}})};
  require(std::abs(with_key - 10) < 0.05 && std::abs(pilot.view() - looking - 6) < 1.1, std::format("a key and a finger moved the view by {:+.2f}", pilot.view() - looking));
  steered_walk alone{geometry};
  double const by_key{alone.hold_for(0.5, {.right{true}})};
  double const both{drag(-50, 0, 0.5, {.right{true}})};
  require(by_key > 20 && std::abs(both - by_key + 50) < 0.1, std::format("a key that turns {:+.1f} and a drag of -50 together turned {:+.1f}", by_key, both));
}

void stepping_out_checks() {
  /// Out of an aircraft that the tilt flew, the pilot looks level, however its nose was, as soon as they no longer tumble, and
  /// then a finger looks from there; out of one flown otherwise, the view stays as the session leaves it
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(double const nose : {-40.0, 0.0, 25.0}) {
    for(bool const by_tilt : {true, false}) {
      for(bool const chute : {false, true}) {
        std::string const how{std::format("out of an aircraft {:+.0f} up, flown by {}{}", nose, by_tilt ? "tilt" : "keys", chute ? ", the parachute open at once" : "")};
        steered_walk pilot{geometry};
        pilot.eject(nose, by_tilt);
        if(chute) pilot.walk.press(game::action::parachute);
        // The same pilot with nobody's hands on anything, as the session alone has them.
        steered_walk left{geometry};
        left.eject(nose, false);
        if(chute) left.walk.press(game::action::parachute);
        int frames{0};
        for(; frames != 1200 && (pilot.walk.pilot().tumble.y != 0 || pilot.walk.pilot().swing_frames > 0); ++frames) {
          // Nothing but the session moves the view meanwhile, as LEVEL and a finger don't.
          pilot.level();
          pilot.hold_for(1.0 / 60);
          left.hold_for(1.0 / 60);
        }
        require(frames > 10 && frames != 1200, how + ": the pilot doesn't tumble, or for ever");
        pilot.wait();
        pilot.hold_for(1.0 / 60);
        left.hold_for(1.0 / 60);
        require(by_tilt ? std::abs(pilot.view()) < 0.01 : pilot.view() == left.view(), std::format("{}: the view is at {:+.2f}, and {:+.2f} untouched", how, pilot.view(), left.view()));
        double const from{pilot.view()};
        pilot.drag.by.up = 15;
        pilot.hold_for(1);
        require(std::abs(pilot.view() - from - 15) < 0.05, std::format("{}: a finger 15 up took the view from {:+.2f} to {:+.2f}", how, from, pilot.view()));
      }
    }
  }
  // A drag in a swing ends it, and is told of as looking up only once it is over.
  steered_walk swinging{geometry};
  swinging.eject(0, true);
  swinging.walk.press(game::action::parachute);
  swinging.hold_for(1);
  require(swinging.walk.pilot().swing_frames > 0, "the pilot doesn't swing below a parachute just opened");
  swinging.drag.by.up = 30;
  swinging.hold_for(1.0 / 60);
  require(swinging.walk.pilot().swing_frames == 0 && swinging.dragged_up == 0, std::format("a drag in a swing doesn't end it, or is said to look {:+.1f} up", swinging.dragged_up));
}

void no_time_checks() {
  /// A frame that takes no time leaves nothing behind, whatever was asked of it: made up at random but the same in every run, a
  /// pilot whose frames have such ones between them goes the same way as one whose frames don't
  std::uint64_t state{285};
  auto const random{[&](double const least, double const most){
    state = state * 6'364'136'223'846'793'005u + 1'442'695'040'888'963'407u;
    return least + (most - least) * static_cast<double>(state >> 11) / 9'007'199'254'740'992.0;
  }};
  auto const one_in{[&](int const many){return random(0, many) < 1;}};
  struct asking {
    game::walking_keys keys;
    ios::walking_drag drag;
    bool looking_around{false};
  };
  auto const another{[&](asking next){
    if(one_in(20)) next.keys = {.left{one_in(4)}, .right{one_in(4)}, .up{one_in(4)}, .down{one_in(4)}};
    if(one_in(30)) next.looking_around = !next.looking_around;
    next.drag.by = one_in(3) ? ios::view_drag{.right{random(-20, 20)}, .up{random(-20, 20)}} : ios::view_drag{};
    if(one_in(40)) ++next.drag.levels;
    return next;
  }};
  for(int run{0}; run != 200; ++run) {
    ios::walking_steering plain{run % 2 == 0};
    ios::walking_steering broken{run % 2 == 0};
    game::person_state walker;
    walker.attitude.pitch = 2000;
    asking now;
    for(int frame{0}; frame != 300; ++frame) {
      auto const next{another(now)};
      while(one_in(3)) {
        // Of a moment before the next, with anything asked but more LEVELs than there have been by then.
        auto between{another(now)};
        between.drag.levels = std::min(between.drag.levels, next.drag.levels);
        game::input_state idle;
        auto const none{broken.took(broken.steer(idle, between.keys, walker, between.looking_around, between.drag), 0, true)};
        require(!none.by_key && none.dragged.right == 0 && none.dragged.up == 0, "something turned the pilot in no time");
      }
      now = next;
      game::input_state one;
      game::input_state other;
      auto const turned{plain.took(plain.steer(one, now.keys, walker, now.looking_around, now.drag), 1 / 60.0, true)};
      auto const also{broken.took(broken.steer(other, now.keys, walker, now.looking_around, now.drag), 1 / 60.0, true)};
      require(one.look_pitch == other.look_pitch && one.look_yaw == other.look_yaw && one.stick.roll == other.stick.roll && one.stick.pitch == other.stick.pitch &&
              turned.dragged.up == also.dragged.up && turned.by_key == also.by_key,
              std::format("run {}, frame {}: after frames of no time the view goes {} down rather than {}", run, frame, other.look_pitch, one.look_pitch));
      // As the session does: it tumbles and swings now and then, and otherwise looks as far as it is asked to.
      auto const pitch{std::bit_cast<std::int16_t>(walker.attitude.pitch) + one.look_pitch - (now.looking_around ? 0 : one.stick.pitch)};
      walker.attitude.pitch = static_cast<std::uint16_t>(std::clamp(pitch, -ios::walking_look_limit, ios::walking_look_limit));
      if(one_in(60)) walker.swing_frames = one_in(2) ? 1 : 0;
      if(one_in(60)) walker.tumble.y = one_in(3) ? 100 : 0;
    }
  }
}

void drop_checks() {
  /// DROP's button is there on a roof, and until it is let go of: under a low one the session lifts the pilot up again as soon as
  /// it is, so a button that went as they landed would have them bounce
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const &tower{geometry.definition(world::object_type::control_tower)};
  for(int32_t const roof : {600, 1600}) {
    // The tower sunk so far that its roof is 6 or 16 metres up, as a fall from all its height is fatal.
    int32_t const middle{roof - flight::raised_walking_height(0, tower.collision_extents.z)};
    world::theatre around;
    around.start = maths::world_position{0, 3000, roof + flight::landing_state::aircraft_height};  // The pilot begins 3000 south of it.
    around.objects.push_back({.position{0, 0, middle}, .attitude{}, .type{world::object_type::control_tower},
                              .flags{static_cast<uint16_t>(tower.flags | std::to_underlying(world::object_flag::present))}});
    game::session walk{geometry, around};
    double clock{0};
    bool drops{false};
    walk.update_frame(clock, {});
    // As a finger that holds the button for as long as it is there.
    auto hold{[&](bool const held, int const frames){
      for(int frame{0}; frame != frames; ++frame) {
        bool const drop{held && drops};
        walk.update_frame(clock += 1.0 / 60, {.drop_through{drop}});
        drops = ios::can_drop_through(walk.pilot(), drops, drop);
      }
    }};
    hold(false, 60);
    require(walk.pilot().standing && walk.pilot().surface_height == roof && drops, std::format("on a roof {} up the pilot, {} up, can't drop", roof, walk.pilot().surface_height));
    hold(true, 5);
    require(!walk.pilot().standing && drops, std::format("the pilot doesn't fall through a roof {} up, or DROP goes as they do", roof));
    hold(true, 300);
    for(int frame{0}; frame != 120; ++frame) {
      hold(true, 1);
      require(walk.pilot().standing && walk.pilot().surface_height == 0 && drops, std::format("with DROP held under a roof {} up the pilot doesn't stay on the ground", roof));
    }
    hold(false, 2);
    bool const lifted{walk.pilot().surface_height == roof};
    require(lifted == (roof == 600) && drops == lifted, std::format("DROP let go of under a roof {} up leaves the pilot {} up, and its button {}", roof, walk.pilot().surface_height, drops ? "there" : "gone"));
  }
}

void hint_checks() {
  /// The hint shows until five walks have lasted, and on none once a finger has turned the view far enough
  ios::walking_hint seen{0};
  require(!seen.shows(), "a hint shows before a walk");
  for(unsigned int walk{1}; walk <= 5; ++walk) {
    // One that ends at once, as beside an aircraft that the pilot climbs into, shows it but doesn't count.
    require(!seen.frame(0.1, true, 0) && seen.shows() && !seen.frame(0.1, false, 0) && seen.walks_seen() == walk - 1, "a walk that ended at once counts");
    require(!seen.frame(0, true, 0) && seen.shows() && !seen.frame(1.9, false, 0), std::format("the hint doesn't show on walk {}", walk));
    require(seen.frame(0.2, false, 0) && seen.walks_seen() == walk, std::format("walk {} doesn't count", walk));
    for(int frame{0}; frame != 100; ++frame) require(!seen.frame(0.1, false, 0.14) && seen.shows(), "not quite far enough ends the hint");
  }
  require(!seen.frame(1, true, 0) && !seen.shows() && !seen.frame(5, false, 0) && seen.walks_seen() == 5, "the hint shows a sixth time");
  ios::walking_hint learnt{1};
  learnt.frame(0, true, 0);
  require(!learnt.frame(1, false, 14) && learnt.shows(), "a little turn ends the hint");
  require(learnt.frame(0.1, false, 2) && !learnt.shows() && learnt.walks_seen() == ios::walking_hint::walks, "a turn doesn't end the hint for good");
  require(!learnt.frame(9, true, 0) && !learnt.shows(), "the hint is back on the next walk");
  ios::walking_hint last{4};
  last.frame(0, true, 0);
  require(last.frame(3, false, 0) && last.shows() && last.frame(1, false, 20) && !last.shows(), "a turn on the last walk doesn't end the hint");
}

void centre_checks() {
  /// Left and right are from true level however the device was held as the centre was taken, but by LEVEL, or on climbing in lying
  /// down; the fore-and-aft centre is a flight's start's, kept through radio messages and short pauses, and taken again on
  /// climbing in, after a long pause or on another screen, each with why
  // held()'s roll tilts the screen back a little too, by under a third of a degree at 8.5.
  auto const near{[](double const value, double const meant){return std::abs(value - meant) < 0.5;}};
  auto const at{[&](tilt_angles const &tilt, double const roll, double const pitch){return near(tilt.roll, roll) && near(tilt.pitch, pitch);}};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(bool const unfolded : {false, true}) {
      auto device{unfolded ? duo(orientation) : made_up_device{.screen{.orientation{orientation}, .settled{true}, .width{1206}, .height{2622}}}};
      auto const before{device.frame(held(0, 40), {})};
      require(before && !before->measured, "the tilt is measured before a flight has a centre");
      require(!device.centre.carried(device.screen, device.now), "a centre still due is told of as in force");
      device.start(-8.5, 30);
      auto const level{device.fly(0, 30)};
      require(at(level, 0, 0), std::format("started 8.5 degrees left side down, a level device reads {:.2f} {:.2f}", level.roll, level.pitch));
      require(device.taken() == 1 && device.last().starts_with("event=centre cause=flight"), "a flight's start isn't noted: " + device.last());
      // Roll reads as gravity's share across the screen: 10 degrees held level fore and aft is 10.
      require(device.fly(10, 0).roll > 9.9 && device.fly(-10, 0).roll < -9.9, "a tilt to a side isn't one to that side");
      device.pause(2, true);
      require(at(device.fly(0, 30), 0, 0) && device.last().starts_with("event=kept cause=radio away=2."), "a radio message moved the centre: " + device.last());
      device.pause(55, false);
      require(at(device.fly(0, 30), 0, 0) && device.last().starts_with("event=kept cause=menu away=55."), "a short pause moved the centre: " + device.last());
      require(device.taken() == 1, "a centre was taken that should have been kept");
      // A session begun since, as after a longer absence, is told the centre it goes on with.
      auto const carried{device.centre.carried(device.screen, device.now)};
      require(carried && carried->starts_with("event=carried cause=flight orientation=") && carried->contains(" y=0.000 "), "the centre in force isn't told of as it was taken");
      device.frame(held(-8.5, 25), {.flying{true}, .boarded{true}});
      device.frame(held(-8.5, 25), {.flying{true}});
      require(at(device.fly(0, 25), 0, 0) && device.taken() == 2 && device.last().starts_with("event=centre cause=boarded"),
              "climbing in held otherwise didn't centre on it, from true level: " + device.last());
      // Climbing in as a radio message comes up, the flight goes on from the hold then, not by the centre before.
      auto const kept{device.kept()};
      device.frame(held(0, 25), {.radio{true}, .boarded{true}});
      device.now += 2;
      auto const aboard{device.frame(held(-8.5, 50), {.flying{true}})};
      require(aboard && !aboard->measured, "climbing in as a radio message came, the old centre flew");
      device.frame(held(-8.5, 50), {.flying{true}});
      require(at(device.fly(0, 50), 0, 0) && device.taken() == 3 && device.last().starts_with("event=centre cause=boarded"),
              "climbing in as a radio message came kept the centre: " + device.last());
      require(device.kept() == kept, "a centre that was due is told of as kept");
      // Back from a long pause the first frame isn't flown by the old centre, and the next takes the hold as a start does.
      device.frame(held(5, 60), {});
      require(device.centre.carried(device.screen, device.now).has_value(), "a session begun early in a pause isn't told of the centre");
      device.now += ios::tilt_centre::long_pause;
      require(!device.centre.carried(device.screen, device.now), "a session begun after a long pause is told of a centre the pause ended");
      auto const back{device.frame(held(5, 60), {.flying{true}})};
      require(back && !back->measured, "back from a long pause, the old centre flew");
      device.frame(held(5, 60), {.flying{true}});
      require(at(device.fly(0, 60), 0, 0) && device.last().starts_with("event=centre cause=long_pause") && device.last().ends_with(" away=60.0"), "a long pause kept the centre: " + device.last());
      // So does one with no frame shown in it, as with the app suspended and flight gone on with at once.
      device.now += ios::tilt_centre::long_pause;
      auto const resumed{device.frame(held(5, 45), {.flying{true}})};
      require(resumed && !resumed->measured, "back from a suspension, the old centre flew");
      device.frame(held(5, 45), {.flying{true}});
      require(at(device.fly(0, 45), 0, 0) && device.taken() == 5 && device.last().starts_with("event=centre cause=long_pause"), "a suspension kept the centre: " + device.last());
      // LEVEL takes the whole hold, and a flight's start takes true level again.
      device.centre.level(device.now);
      device.frame(held(12, 50), {.flying{true}});
      require(at(device.fly(12, 50), 0, 0) && device.last().starts_with("event=centre cause=level"), "LEVEL didn't take the hold: " + device.last());
      device.pause(2, true);
      require(at(device.fly(12, 50), 0, 0), "a radio message moved LEVEL's centre");
      device.start(12, 50);
      auto const next{device.fly(12, 50)};
      require(near(next.pitch, 0) && next.roll > 5, "the next flight kept LEVEL's centre");
      // A lean of over 12 degrees that LEVEL took stays the level through a radio message, and climbing in with about it; one farther off takes the hold then.
      for(int const side : {1, -1}) {
        auto const press{[&](double const roll, double const back){
          device.centre.level(device.now);
          device.frame(held(roll, back), {.flying{true}});
          return device.fly(roll, back);
        }};
        auto const change{[&](double const roll, double const back, ios::tilt_moment const &moment){
          device.frame(held(roll, back), moment);
          device.frame(held(roll, back), {.flying{true}});
        }};
        // Holds with the same lean, gravity's share across the screen, which tilting back takes from: about 21.5 degrees.
        double const lying{25.0 * side};
        auto const as_lying{[&](double const back){
          return std::asin(std::sin(25 * pi / 180) * std::cos(30 * pi / 180) / std::cos(back * pi / 180)) * 180 / pi * side;
        }};
        double const lying_back{as_lying(45)};
        device.start(0, 30);
        require(at(press(lying, 30), 0, 0) && device.last().contains(side > 0 ? " lean=21." : " lean=-21."), "LEVEL's lean isn't told of: " + device.last());
        require(device.centre.carried(device.screen, device.now).value_or("").contains(side > 0 ? " lean=21." : " lean=-21."), "a session begun later isn't told of LEVEL's lean");
        device.pause(2, true);
        require(at(device.fly(lying, 30), 0, 0), "a radio message moved the centre LEVEL took lying down");
        change(lying_back, 45, {.flying{true}, .boarded{true}});
        require(at(device.fly(lying_back, 45), 0, 0) && device.last().starts_with("event=centre cause=boarded") && device.last().contains(" lean="),
                "climbing in lost LEVEL's lean: " + device.last());
        // Who sat up on foot, or lay down on the other side, isn't in a bank as they climb in.
        change(0, 20, {.flying{true}, .boarded{true}});
        require(at(device.fly(0, 20), 0, 0) && !device.last().contains(" lean="), "climbing in upright kept LEVEL's lean: " + device.last());
        change(-lying, 30, {.flying{true}, .boarded{true}});
        require(at(device.fly(-lying, 30), 0, 0) && device.last().contains(side > 0 ? " lean=-21." : " lean=21."), "climbing in lying down didn't take the lean: " + device.last());
        // A smaller lean, pressed for later, isn't carried, and ends the one that was.
        auto const slight{press(10.0 * side, 30)};
        require(at(slight, 0, 0) && !device.last().contains(" lean="), "a slight lean is told of as kept: " + device.last());
        change(0, 45, {.flying{true}, .boarded{true}});
        require(at(device.fly(0, 45), 0, 0) && device.last().contains(" y=0.000 "), "a slight lean of LEVEL's was carried: " + device.last());
        // Nor is one past a minute away, even one in which the centre was already due, or the next flight.
        press(lying, 30);
        device.frame(held(0, 30), {.radio{true}, .boarded{true}});
        device.now += ios::tilt_centre::long_pause;
        change(0, 30, {.flying{true}});
        require(at(device.fly(0, 30), 0, 0) && !device.last().contains(" lean="), "a long pause kept LEVEL's lean: " + device.last());
        require(device.last().starts_with("event=centre cause=long_pause"), "a centre due before a long pause was taken after it for its own cause: " + device.last());
        // Nor past one with no frame shown in it.
        press(lying, 30);
        device.now += ios::tilt_centre::long_pause;
        change(0, 30, {.flying{true}});
        require(at(device.fly(0, 30), 0, 0) && !device.last().contains(" lean="), "a suspension kept LEVEL's lean: " + device.last());
        press(lying, 30);
        device.start(0, 30);
        require(at(device.fly(0, 30), 0, 0) && !device.last().contains(" lean="), "the next flight kept LEVEL's lean: " + device.last());
        // Pressed in the map, however long it is open, it takes the hold then, not the one flown on with.
        for(double const paused : {2.0, 70.0}) {
          device.start(0, 30);
          device.fly(0, 30);
          device.frame(held(0, 30), {});
          device.now += paused;
          device.frame(held(0, 30), {});
          device.centre.level(device.now);
          device.frame(held(lying, 30), {});
          require(device.last().starts_with("event=centre cause=level") && device.last().contains(" lean="), "LEVEL waited for the pause to end: " + device.last());
          for(int frame{0}; frame != 60; ++frame) device.frame(held(0, 70), {});
          change(0, 70, {.flying{true}});
          require(at(device.fly(lying, 30), 0, 0) && device.last().starts_with("event=kept cause=menu away=1."), "flying on lost the hold LEVEL took in the pause: " + device.last());
        }
        // A minute after it, the pause is long.
        device.frame(held(0, 30), {});
        device.centre.level(device.now);
        device.frame(held(lying, 30), {});
        device.now += ios::tilt_centre::long_pause;
        change(0, 45, {.flying{true}});
        require(at(device.fly(0, 45), 0, 0) && device.last().starts_with("event=centre cause=long_pause"), "a minute after LEVEL in a pause, its hold was kept: " + device.last());
        // Nor does a press too late to be taken before it take the hold after it.
        device.centre.level(device.now);
        device.now += ios::tilt_centre::long_pause;
        change(lying, 45, {.flying{true}});
        require(near(device.fly(0, 45).roll, 0) && device.last().starts_with("event=centre cause=long_pause") && !device.last().contains(" lean="),
                "LEVEL pressed before a long pause took the hold after it: " + device.last());
        // Nor in the menus come back to after one, before flying on.
        device.centre.level(device.now);
        device.now += ios::tilt_centre::long_pause;
        auto const taken{device.taken()};
        for(int frame{0}; frame != 3; ++frame) device.frame(held(lying, 45), {});
        require(device.taken() == taken, "LEVEL pressed before a long pause took a hold in the menus after it: " + device.last());
        change(0, 45, {.flying{true}});
        require(device.last().starts_with("event=centre cause=long_pause"), "flying on from the menus after a long pause isn't told of as one: " + device.last());
        // Held exactly on its side it says nothing of fore and aft: that isn't flown by, and a centre due waits for more.
        tilt_vec3 const on_side{0, held(lying, 0).y < 0 ? -1.0 : 1.0, 0};
        device.start(0, 30);
        device.fly(0, 30);
        auto const passed{device.frame(on_side, {.flying{true}})};
        require(passed && !passed->measured, "a tilt with no fore and aft was flown by");
        auto const before{device.taken()};
        device.centre.level(device.now);
        auto const pressed{device.frame(on_side, {.flying{true}})};
        require(pressed && !pressed->measured && device.taken() == before, "a centre was taken with no fore and aft");
        require(at(device.fly(89 * side, 30), 0, 0) && device.last().contains(side > 0 ? " lean=60." : " lean=-60."), "LEVEL on the side didn't take the lean: " + device.last());
        // Turned over to the other landscape, the player lies as before.
        press(lying, 30);
        auto const upright{device.screen.orientation};
        device.screen.orientation = upright == TILT_LANDSCAPE_LEFT ? TILT_LANDSCAPE_RIGHT : TILT_LANDSCAPE_LEFT;
        change(lying_back, 45, {.flying{true}, .boarded{true}});
        require(at(device.fly(lying_back, 45), 0, 0) && device.last().contains(side > 0 ? " lean=21." : " lean=-21."), "turning the screen over lost LEVEL's lean: " + device.last());
        device.screen.orientation = upright;
      }
      // Turned over to the other landscape, the same hold keeps its centre.
      device.start(0, 35);
      device.fly(0, 35);
      device.screen.orientation = orientation == TILT_LANDSCAPE_LEFT ? TILT_LANDSCAPE_RIGHT : TILT_LANDSCAPE_LEFT;
      require(at(device.fly(0, 35), 0, 0) && device.last().starts_with("event=turn"), "turning the screen over moved the centre: " + device.last());
      // The tilt before turning it over doesn't linger after it.
      device.fly(20, 35);
      device.screen.orientation = orientation;
      auto const over{device.frame(held(0, 35), {.flying{true}})};
      require(over && over->measured && std::abs(over->deflection.roll) < 0.001, "the tilt before the screen was turned over lingers");
    }
  }
  // Folding is another screen, mounted as the body: centred on again, once the pause it was folded in is over.
  auto device{duo(TILT_LANDSCAPE_LEFT)};
  device.start(0, 30);
  device.fly(0, 30);
  device.frame(held(0, 30), {});
  device.screen.quarters = 0;
  device.screen.width = 1422;
  device.quarters = 0;
  require(!device.centre.carried(device.screen, device.now), "a session begun on another screen is told of a centre folding ended");
  auto const folded{device.frame(held(0, 70), {})};
  require(folded && !folded->measured && device.taken() == 1, "a centre was taken in the menus");
  device.frame(held(-8.5, 50), {.flying{true}});
  device.frame(held(-8.5, 50), {.flying{true}});
  require(at(device.fly(0, 50), 0, 0) && device.last().starts_with("event=centre cause=screen") && device.last().contains("quarters=0"), "folding kept the centre: " + device.last());
  // It keeps the lean LEVEL took, as the player lies no differently for it.
  device.centre.level(device.now);
  device.frame(held(-25, 30), {.flying{true}});
  device.frame(held(-25, 30), {});
  device.screen.width = 2007;
  device.screen.quarters = ios::duo_quarters;
  device.quarters = 3;
  device.frame(held(-25, 30), {.flying{true}});
  device.frame(held(-25, 30), {.flying{true}});
  require(at(device.fly(-25, 30), 0, 0) && device.last().starts_with("event=centre cause=screen") && device.last().contains(" lean=-21."), "unfolding lost LEVEL's lean: " + device.last());
  // Lying back, however hard the player banks as a centre is taken, the unfolded screen steers as one mounted as its body
  // does held the same: for each way a centre is taken, a flight's first included.
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(double const back : {55.0, 58.0, 62.0, 66.0, 85.0}) {
      for(double const lean : {-90.0, -35.0, -28.0, -20.0, 20.0, 28.0, 35.0, 90.0}) {
        auto turned{duo(orientation)};
        made_up_device plain{.screen{.orientation{orientation}, .settled{true}, .width{1206}, .height{2622}}};
        auto const same{[&](std::string_view const cause){
          // Then level, rolled right and tilted forward from there.
          for(auto const &[roll, tilted] : {std::pair{0.0, back}, {15.0, back}, {0.0, back - 15}}) {
            auto const steered{turned.fly(roll, tilted)};
            auto const meant{plain.fly(roll, tilted)};
            require(std::abs(steered.roll - meant.roll) < 1e-6 && std::abs(steered.pitch - meant.pitch) < 1e-6,
                    std::format("tilted back {} and leaning {}, {} crossed the unfolded screen's axes", back, lean, cause));
          }
          require(turned.last().contains(std::format("cause={} ", cause)) && turned.last().contains(" quarters=3 "), std::format("no centre for {}: {}", cause, turned.last()));
        }};
        auto const both{[&](ios::tilt_moment const &moment){
          for(auto *const device : {&turned, &plain}) {
            device->frame(held(lean, back), moment);
            device->frame(held(lean, back), {.flying{true}});
          }
        }};
        both({.started{true}, .flying{true}});
        same("flight");
        both({.flying{true}, .boarded{true}});
        same("boarded");
        turned.centre.level(turned.now);
        plain.centre.level(plain.now);
        both({.flying{true}});
        same("level");
        for(auto *const device : {&turned, &plain}) device->now += ios::tilt_centre::long_pause;
        both({.flying{true}});
        same("long_pause");
        // Folded and unfolded again, the other going to another screen and back.
        for(double const width : {1422.0, 2007.0}) {
          turned.screen.width = plain.screen.width = width;
          turned.screen.quarters = width > 2000 ? ios::duo_quarters : 0;
          turned.quarters = width > 2000 ? 3 : 0;
          both({.flying{true}});
          both({.flying{true}});
        }
        same("screen");
        // A session begun now is told the same turn.
        require(turned.centre.carried(turned.screen, turned.now).value_or("").contains(" quarters=3 "), "a session begun later is told another turn");
      }
    }
  }
  // Until the screen has settled into landscape, and without gravity, nothing is taken; with tilt off, nothing is read.
  auto unsettled{duo(TILT_LANDSCAPE_RIGHT)};
  unsettled.screen.settled = false;
  unsettled.start(0, 40);
  auto const waiting{unsettled.frame(held(0, 40), {.flying{true}})};
  require(waiting && !waiting->measured && unsettled.taken() == 0, "a centre was taken before the screen settled");
  require(!unsettled.centre.read(std::nullopt, unsettled.screen, 1, unsettled.now), "no gravity read as a tilt");
  unsettled.screen.settled = true;
  require(!unsettled.frame(held(0, 40), {.flying{true}}, 0) && unsettled.taken() == 1, "tilt off read as a tilt, or lost the flight's centre");
  // The tilt is steadied: it follows a sudden turn, but isn't there in a frame.
  auto shaken{duo(TILT_LANDSCAPE_LEFT)};
  shaken.start(0, 40);
  shaken.fly(0, 40);
  auto const followed{shaken.frame(held(5, 40), {.flying{true}})};
  require(followed && followed->measured && followed->deflection.roll > 0 && followed->deflection.roll < 3 * pi / 180, "the tilt isn't steadied");
  // LEVEL pressed with no newer tilt to take yet is what the next is taken for, whatever else comes first, and until then
  // no centre is in force, nor turned with the screen.
  using change_made = void (*)(made_up_device &);
  for(change_made const change : {change_made{[](made_up_device &device) {device.centre.shown({.flying{true}, .boarded{true}}, device.now);}},
                                  change_made{[](made_up_device &device) {device.screen.width = 1422;}},
                                  change_made{[](made_up_device &device) {device.screen.orientation = TILT_LANDSCAPE_RIGHT;}}}) {
    auto pressed{duo(TILT_LANDSCAPE_LEFT)};
    pressed.start(0, 40);
    pressed.fly(0, 40);
    pressed.centre.level(pressed.now);
    require(!pressed.centre.carried(pressed.screen, pressed.now), "a session begun as LEVEL is pressed is told of the centre before it");
    auto const noted{pressed.notes.size()};
    change(pressed);
    pressed.frame(held(-20, 40), {.flying{true}});
    require(pressed.notes.size() == noted + 1 && pressed.last().starts_with("event=centre cause=level"), "LEVEL was forgotten for another change: " + pressed.last());
  }
  // A screen whose way up isn't known isn't flown by, nor turned over.
  auto tumbled{duo(TILT_LANDSCAPE_LEFT)};
  tumbled.start(0, 40);
  tumbled.fly(0, 40);
  auto const told{tumbled.notes.size()};
  tumbled.screen.settled = false;
  tumbled.screen.orientation = TILT_LANDSCAPE_RIGHT;
  auto const lying_flat{tumbled.frame(held(0, 40), {.flying{true}})};
  require(lying_flat && !lying_flat->measured && tumbled.notes.size() == told, "a screen whose way up isn't known was flown by, or turned over");
  // A tilt before the screen's way up was lost for a moment, with no gravity measured in it, doesn't linger after it.
  auto lost{duo(TILT_LANDSCAPE_LEFT)};
  lost.start(0, 40);
  lost.fly(20, 40);
  lost.screen.settled = false;
  lost.now += 1.0 / 60;
  require(!lost.centre.read(std::nullopt, lost.screen, 1, lost.now), "a tilt was read without gravity");
  lost.screen.settled = true;
  auto const found{lost.frame(held(0, 40), {.flying{true}})};
  require(found && found->measured && std::abs(found->deflection.roll) < 0.001, "the tilt before the screen's way up was lost lingers");
  // Nor does one before tilt was turned off, with no gravity measured while it was.
  auto off{duo(TILT_LANDSCAPE_LEFT)};
  off.start(0, 40);
  off.fly(20, 40);
  off.now += 1.0 / 60;
  require(!off.centre.read(std::nullopt, off.screen, 0, off.now), "a tilt was read with tilt off");
  auto const on{off.frame(held(0, 40), {.flying{true}})};
  require(on && on->measured && std::abs(on->deflection.roll) < 0.001, "the tilt before tilt was turned off lingers");
  // Back from a long time away, the last tilt measured before it, still the latest there is, isn't taken for the hold, even
  // one measured since the last frame before it.
  auto returned{duo(TILT_LANDSCAPE_LEFT)};
  returned.start(0, 40);
  returned.fly(0, 40);
  ios::motion_sample const before{ios::as_measured(held(0, 40), returned.screen.orientation, returned.quarters), returned.now + 0.008};
  returned.now += ios::tilt_centre::long_pause;
  for(int count{0}; count != 5; ++count) {
    returned.now += 1.0 / 60;
    auto const still{returned.centre.read(before, returned.screen, 1, returned.now)};
    require(still && !still->measured, "back from a long time away, a tilt from before it flew");
    returned.centre.shown({.flying{true}}, returned.now);
  }
  // Another pause before a new one comes, a short one, isn't the one the centre is due for.
  returned.now += 1;
  returned.centre.shown({}, returned.now);
  returned.now += 1;
  returned.centre.shown({.flying{true}}, returned.now);
  returned.frame(held(0, 70), {.flying{true}});
  require(at(returned.fly(0, 70), 0, 0) && returned.taken() == 2, "back from a long time away, the centre is a hold from before it: " + returned.last());
  require(returned.last().ends_with(" away=60.0"), "a long pause is told of as another: " + returned.last());
  // Nor is one read before the frame that made the centre due, on a screen quicker than the samples come.
  auto quick{duo(TILT_LANDSCAPE_LEFT)};
  quick.frame(held(0, 40), {});
  quick.frame(held(0, 40), {.started{true}, .flying{true}});
  ios::motion_sample const same{ios::as_measured(held(0, 40), quick.screen.orientation, quick.quarters), quick.now};
  auto const again{quick.centre.read(same, quick.screen, 1, quick.now + 0.008)};
  require(again && !again->measured && quick.taken() == 0, "a centre was taken from a tilt read before it was due");
  // Nor when none came at first, or as LEVEL is pressed at once, back from a shorter one.
  for(bool const pressed : {false, true}) {
    auto late{duo(TILT_LANDSCAPE_LEFT)};
    late.start(0, 40);
    late.fly(0, 40);
    late.frame(held(0, 40), {});
    ios::motion_sample const unread{ios::as_measured(held(0, 40), late.screen.orientation, late.quarters), late.now + 0.008};
    late.now += pressed ? 5 : ios::tilt_centre::long_pause;
    if(pressed) {
      late.centre.level(late.now);
    } else {
      late.centre.read(std::nullopt, late.screen, 1, late.now);
    }
    late.centre.shown({.flying{true}}, late.now);
    late.now += 1.0 / 60;
    auto const old{late.centre.read(unread, late.screen, 1, late.now)};
    require(old && !old->measured, "back from a time away, a tilt from before it, first read late, was centred on");
    late.frame(held(0, 70), {.flying{true}});
    require(at(late.fly(0, 70), 0, 0), "back from a time away, the centre isn't the hold then: " + late.last());
  }
  // Nor is it with a centre already due as the time away began.
  auto left{duo(TILT_LANDSCAPE_LEFT)};
  left.start(0, 40);
  left.fly(0, 40);
  left.frame(held(0, 40), {.flying{true}, .boarded{true}});
  ios::motion_sample const last{ios::as_measured(held(0, 40), left.screen.orientation, left.quarters), left.now + 0.008};
  left.now += ios::tilt_centre::long_pause;
  auto const first{left.centre.read(last, left.screen, 1, left.now)};
  require(first && !first->measured && left.centre.take_notes().empty(), "a centre due before a long time away was taken from a tilt from before it");
  // Nor one before the device slept a while, which its samples' times leave out.
  auto slept{duo(TILT_LANDSCAPE_LEFT)};
  slept.start(0, 40);
  slept.fly(20, 40);
  double const sampled{slept.now + 1.0 / 60};
  slept.now += 30;
  auto const woken{slept.centre.read(ios::motion_sample{ios::as_measured(held(0, 40), slept.screen.orientation, slept.quarters), sampled}, slept.screen, 1, slept.now)};
  require(woken && woken->measured && std::abs(woken->deflection.roll) < 0.001, "the tilt before the device slept lingers");
}

void boarding_checks() {
  /// Climbing in, held within 12 degrees to a side of the level in force, true level or a lean that LEVEL kept, leaves that level
  /// and takes fore and aft alone, to the bit as a flight's start or another screen does; held farther off but within 12 of true
  /// level, as by who has sat up, it is true level again, to the bit as at a flight's start; and farther off both, as when lying
  /// on a side, it takes the whole hold, and the stick is in the middle from the first frame aboard
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(bool const unfolded : {false, true}) {
      for(double const level : {0.0, 40.0, -40.0, 75.0, -75.0}) {
        std::vector<double> leans{-11.9, -5, 0, 5, 11.9};                      // Near true level, and then off the level before.
        for(double const off : {0.0, 3.0, 8.0, 11.9, 12.1, 30.0, 60.0, 90.0, 130.0}) leans.insert(leans.end(), {level + off, level - off});
        for(double const lean : leans) {
          double const off{std::abs(lean - level)};
          for(double const back : {-60.0, -10.0, 15.0, 45.0, 80.0}) {
            // Held so that gravity's share across the screen is that of this lean, which tilting back would take from.
            if(std::abs(lean) > 90) continue;
            auto const exactly{[&](double const to){
              auto const upright{held(0, back)};
              double const along{std::cos(to * pi / 180)};
              return tilt_vec3{upright.x * along, -std::sin(to * pi / 180), upright.z * along};
            }};
            auto const ready{[&]{
              auto device{unfolded ? duo(orientation) : made_up_device{.screen{.orientation{orientation}, .settled{true}, .width{1206}, .height{2622}}}};
              device.start(0, 20);
              if(level != 0) device.centre.level(device.now);
              for(int frame{0}; frame != 20; ++frame) device.frame(exactly(level), {.flying{true}});
              return device;
            }};
            auto const how{std::format("climbing in held {} to the side and {} back, {} the level before", lean, back, level)};
            auto device{ready()};
            // On foot, held otherwise.
            for(int frame{0}; frame != 30; ++frame) device.frame(held(20, 60), {.flying{true}});
            device.frame(exactly(lean), {.flying{true}, .boarded{true}});
            auto const first{device.frame(exactly(lean), {.flying{true}})};
            require(first && first->measured && device.last().starts_with("event=centre cause=boarded"), how + ": no centre was taken");
            if(off > ios::tilt_centre::least_lean && std::abs(lean) > ios::tilt_centre::least_lean) {
              for(int frame{0}; frame != 60; ++frame) {
                auto const stick{tilt_shape(device.frame(exactly(lean), {.flying{true}})->deflection, 1)};
                require(stick.x == 0 && stick.y == 0, std::format("{}: the stick went to {} {}", how, stick.x, stick.y));
              }
              require(device.last().contains(" lean="), how + ": its lean isn't kept as LEVEL's is: " + device.last());
              continue;
            }
            // The same hold taken by another screen, which keeps the level too, or as a flight starts, by true level.
            auto other{ready()};
            bool const sat_up{off > ios::tilt_centre::least_lean};
            if(sat_up) other.frame(exactly(lean), {.started{true}, .flying{true}});
            else other.screen.width += 1;
            auto const kept{other.frame(exactly(lean), {.flying{true}})};
            require(other.last().starts_with(sat_up ? "event=centre cause=flight" : "event=centre cause=screen") && kept && kept->measured, how + ": another screen or flight takes no centre");
            require(first->deflection.roll == kept->deflection.roll && first->deflection.pitch == kept->deflection.pitch,
                    std::format("{}: the tilt is {} {}, and not {} {}", how, first->deflection.roll, first->deflection.pitch, kept->deflection.roll, kept->deflection.pitch));
            require(std::abs(first->deflection.roll * 180 / pi - (sat_up ? lean : lean - level)) < 0.01 && std::abs(first->deflection.pitch) < 1e-9,
                    std::format("{}: the level moved, or fore and aft isn't the hold's", how));
          }
        }
      }
    }
  }
}

// Where a place shows on the screen of a camera there: how far right of the middle and above it, by the renderer's own
// projection.
struct shown_at {
  double right;
  double up;
};
shown_at on_picture(graphics::camera const &camera, maths::world_position const &place) {
  auto const turn{maths::make_rotation(camera.attitude)};
  vec3<double> const away{static_cast<double>(place.x) - camera.position.x, static_cast<double>(place.y) - camera.position.y, static_cast<double>(place.z) - camera.position.z};
  // The renderer's rotation takes 16-bit vectors: a direction is enough.
  double const longest{std::max({std::abs(away.x), std::abs(away.y), std::abs(away.z)})};
  auto const scaled{[&](double const value){return static_cast<int16_t>(std::lround(value / longest * 16'000));}};
  auto const eye{maths::transform(turn, {scaled(away.x), scaled(away.y), scaled(away.z)})};
  graphics::perspective_view const view{.bounds{}, .focal_x{1000}, .focal_y{1000}, .centre_x{0}, .centre_y{0}, .rear{false}};
  auto const point{graphics::project(view, {static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z)})};
  return {point.x, -point.y};
}

// A place forward metres ahead of a camera's heading, and right metres to its right, as the picture has right, at its height.
maths::world_position place_from(graphics::camera const &camera, double const forward, double const right) {
  auto const heading{maths::rotation_real({static_cast<double>(camera.attitude.heading), 0, 0})};
  auto const away{heading.apply({forward * 100, -right * 100, 0})};
  return {camera.position.x + static_cast<int32_t>(away.x), camera.position.y + static_cast<int32_t>(away.y), camera.position.z};
}

void unfolded_sign_checks() {
  /// On the unfolded iPhone Duo, whose screen is a quarter turn from its body, in the picture the player sees: tilting to
  /// the right rolls the aircraft right, and on foot the stick's strafes go the way it is pushed
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(double const side : {1.0, -1.0}) {
      auto const way{side > 0 ? "right" : "left"};
      auto device{duo(orientation)};
      game::session walk{geometry, world::theatre{}};
      device.start(-8.5, 30);
      device.fly(0, 30);
      require(std::abs(on_picture(walk.camera(), place_from(walk.camera(), 100, 0)).right) < 5 && on_picture(walk.camera(), place_from(walk.camera(), 100, 20)).right > 100,
              "a place to the right doesn't show there");
      // The strafe as the game takes it from the pad's stick pushed to a side, or a key held.
      auto const from{walk.camera()};
      auto const to_side{place_from(from, 100, 0)};
      auto const place{walk.pilot().position};
      game::input_state strafe;
      strafe.strafe = ios::walking_strafe(side < 0, side > 0);
      for(int frame{0}; frame != 60; ++frame) walk.advance_time(strafe, 1.0 / 60);
      require(on_picture(walk.camera(), to_side).right * side < 0 && ios::moved_right(place, walk.pilot().position, from.attitude.heading) * side > 1,
              std::format("strafing {} didn't go {}", way, way));

      world::theatre theatre;
      theatre.training = true;
      game::session sortie{geometry, theatre};
      sortie.begin_scripted_flight({0, 0, 300'000}, {}, 9000, 160, false, 7);
      for(int frame{0}; frame != 60; ++frame) {
        auto const stick{tilt_shape(device.frame(held(side * 25, 30), {.flying{true}})->deflection, 1)};
        game::input_state input;
        game::apply_joystick(input, {.axes{stick.x, stick.y}}, false);
        sortie.advance_time(input, 1.0 / 60);
      }
      // Rolled to a side, that end of the horizon stands higher in the picture.
      auto const cockpit{sortie.camera()};
      require((on_picture(cockpit, place_from(cockpit, 100, 50 * side)).up - on_picture(cockpit, place_from(cockpit, 100, -50 * side)).up) > 20,
              std::format("tilting {} in flight didn't roll {}", way, way));
      require(degrees(cockpit.attitude.roll) * side > 0, "the simulator's runs take a roll to the right as positive");
    }
  }
}

// How long frames take, in seconds, one after another and over again: as they should, slowly, and as slowly as a busy simulator's.
std::vector<double> const paces[]{{1.0 / 60}, {1.0 / 30}, {0.1}, {0.02, 0.02, 0.02, 0.02, 0.02, 0.02, 0.3}, {0.12, 0.15, 0.11, 0.27, 0.13, 0.2, 0.17}};

void walking_hand_checks(std::vector<double> const &pace) {
  /// The walking hand, as the simulator's runs walk it: out of an aircraft on the ground, the pilot stands still and looks level
  /// however the screen is held, turns by keys and strafes, and climbs back in, which centres on the hold then, lying down
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  game::session walk{geometry, world::load_theatre("white_sands")};
  maths::world_position grounded{walk.world().start};
  grounded.z = flight::landing_state::aircraft_height;
  walk.begin_scripted_flight(grounded, {.heading{static_cast<maths::angle>(-8000)}, .pitch{0}, .roll{0}}, 0, 20, false, 7, false);
  auto device{duo(TILT_LANDSCAPE_LEFT)};
  for(int frame{0}; frame != 60; ++frame) {
    device.frame(ios::walking_gravity(-1), {.started{frame == 0}, .flying{true}});
    walk.advance_time({}, 1.0 / 60);
  }
  walk.press(game::action::eject);
  require(walk.player() == game::player_mode::on_foot && walk.pilot().standing, "the pilot didn't step out onto the ground");
  ios::walking_record record;
  std::vector<std::string> lines;
  ios::walking_steering steering{true};
  double turned{0};
  double strafed{0};
  double seconds{0};
  for(std::size_t frame{0}; seconds < 60 && walk.player() == game::player_mode::on_foot; ++frame) {
    // The session walks the pilot, and the hand, a tenth of a second at most in a frame.
    device.step = pace[frame % pace.size()];
    double const walked{std::min(device.step, 0.1)};
    device.behind += device.step - walked;
    seconds += walked;
    device.frame(ios::walking_gravity(seconds), {.flying{true}});
    game::input_state input;
    auto const *const hand{ios::walking_stretch_at(seconds)};
    int const key{hand ? hand->key : platform::key::unbound};
    steering.took(steering.steer(input, {.left{key == platform::key::left}, .right{key == platform::key::right}}, walk.pilot()), walked, true);
    if(hand) input.strafe = ios::walking_strafe(hand->pushed == game::control_id::strafe_left, hand->pushed == game::control_id::strafe_right);
    auto const before{walk.pilot()};
    walk.advance_time(input, walked);
    if(walk.player() != game::player_mode::on_foot) break;
    turned -= degrees(static_cast<maths::angle>(walk.pilot().attitude.heading - before.attitude.heading));
    strafed += ios::moved_right(before.position, walk.pilot().position, walk.pilot().attitude.heading);
    for(auto const &line : record.frame(seconds, turned, strafed, -degrees(walk.pilot().attitude.pitch))) lines.push_back(line);
  }
  for(auto const &line : lines) std::cout << line << '\n';
  require(walk.player() == game::player_mode::in_aircraft, "the pilot didn't climb back in");
  require(lines.size() == std::size(ios::walking_stretches) - 1, "the walking hand's stretches before climbing in weren't all measured");
  for(auto const &line : lines) require(line.ends_with(": as meant"), line);
  // Not after one late frame upon another, whose samples are no hold to centre on.
  device.step = pace.front();
  device.frame(ios::walking_gravity(seconds), {.flying{true}, .boarded{true}});
  auto const aboard{device.frame(ios::walking_gravity(seconds), {.flying{true}})};
  require(aboard && aboard->measured && std::abs(aboard->deflection.pitch) < 1e-9 && std::abs(aboard->deflection.roll) < 1e-9 && device.taken() == 2 &&
          device.last().starts_with("event=centre cause=boarded") && device.last().contains(" z=-0.7") && device.last().contains(" lean=4"),
          "climbing back in didn't centre on the hold then: " + device.last());
  // A turn that also carries the pilot sideways isn't as meant.
  for(auto const &stretch : ios::walking_stretches) {
    bool const left{stretch.what == ios::walking_stretch::meant::left};
    if(!left && stretch.what != ios::walking_stretch::meant::right) continue;
    for(double const drift : {0.0, 12.0}) {
      ios::walking_record turning;
      turning.frame(stretch.from + 1, 0, 0, 0);
      turning.frame(stretch.to - 0.1, left ? -45 : 45, drift, 0);
      auto const closed{turning.frame(stretch.to, 0, 0, 0)};
      require(!closed.empty() && closed.back().ends_with(": as meant") == (drift == 0), "a turn is judged wrongly for going sideways: " + (closed.empty() ? "" : closed.back()));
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
  centre_checks();
  boarding_checks();
  key_checks();
  drag_checks();
  stepping_out_checks();
  no_time_checks();
  drop_checks();
  hint_checks();
  unfolded_sign_checks();
  for(auto const &pace : paces) walking_hand_checks(pace);
  std::cout << "tilt maps to the stick and flies the aircraft" << std::endl;
  return EXIT_SUCCESS;
}
