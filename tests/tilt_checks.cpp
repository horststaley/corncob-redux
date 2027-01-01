#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <format>
#include <functional>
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
#include "ports/ios/src/walking_tilt.h"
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

// The pilot on foot, walked by a tilt from the centre, as the iOS game walks by it, for frames at 60 a second: how far
// the heading has turned, positive right, and the view's pitch after them, positive up, in degrees, with each frame's.
struct walked {
  double turned;
  double pitch;
  double least_pitch;
  double most_pitch;
};

walked walk_for(game::session &walk, tilt_angles const deflection, int const frames, double const sensitivity = 1) {
  walked result{0, 0, 360, -360};
  for(int frame{0}; frame != frames; ++frame) {
    game::input_state input;
    ios::walk_by_tilt(input, {.deflection{deflection}, .sensitivity{sensitivity}, .walk{deflection.roll, deflection.roll}}, walk.pilot());
    auto const before{walk.pilot().attitude.heading};
    walk.advance_time(input, 1.0 / 60);
    result.turned -= degrees(static_cast<maths::angle>(walk.pilot().attitude.heading - before));
    result.pitch = -degrees(walk.pilot().attitude.pitch);
    result.least_pitch = std::min(result.least_pitch, result.pitch);
    result.most_pitch = std::max(result.most_pitch, result.pitch);
  }
  return result;
}

void walk_shape_checks() {
  /// On foot, side-to-side tilt beyond a zone of its own turns at a rate that rises quickly at first and then more slowly,
  /// never slower than in proportion to it, and forward or back tilt sets the view's pitch by how far it is held, and
  /// nothing for NaN
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  double const infinity{std::numeric_limits<double>::infinity()};
  auto const near{[](double const value, double const meant){return std::abs(value - meant) < 1e-9;}};
  for(double const sensitivity : {0.5, 1.0, 2.0}) {
    require(tilt_walk_turn(radians(4.5), sensitivity) == 0 && tilt_walk_turn(radians(-4.99), sensitivity) == 0 && tilt_walk_turn(nan, sensitivity) == 0, "the zone turns the pilot");
  }
  require(near(tilt_walk_turn(radians(7), 1), 17.1) && near(tilt_walk_turn(radians(9), 1), 32.4) && near(tilt_walk_turn(radians(15), 1), 67.5) &&
          near(tilt_walk_turn(radians(-7), 1), -17.1), "the turn isn't by its curve");
  std::string curve;
  double before{0};
  for(double const tilt : {4.5, 6.0, 7.0, 8.0, 10.0, 15.0, 20.0, 24.0, 26.0, 30.0}) {
    double const rate{tilt_walk_turn(radians(tilt), 1)};
    double const share{std::clamp((tilt - TILT_WALK_TURN_ZONE_DEGREES) / TILT_WALK_TURN_RANGE_DEGREES, 0.0, 1.0)};
    require(share == 0 ? rate == 0 : share == 1 ? rate == TILT_WALK_TURN_RATE : rate > before && rate > share * TILT_WALK_TURN_RATE,
            "more tilt doesn't turn faster, or no faster than in proportion");
    before = rate;
    // The curve from GEN-237 to GEN-273, from 6.5 degrees to 26.5.
    double const left{1 - std::clamp((tilt - 6.5) / 20, 0.0, 1.0)};
    curve += std::format("{}{:g}: {:.1f} ({:.1f})", curve.empty() ? "" : ", ", tilt, rate, 90 * (1 - left * left * left));
  }
  std::cout << "on foot, degrees a second turned for degrees of tilt, and as before GEN-273 in brackets: " << curve << '\n';
  require(tilt_walk_turn(radians(27), 1) == TILT_WALK_TURN_RATE && tilt_walk_turn(radians(80), 1) == TILT_WALK_TURN_RATE &&
          tilt_walk_turn(infinity, 1) == TILT_WALK_TURN_RATE && tilt_walk_turn(-infinity, 1) == -TILT_WALK_TURN_RATE, "the turn isn't full beyond full tilt");
  require(near(tilt_walk_turn(radians(7), 2), tilt_walk_turn(radians(9), 1)) && near(tilt_walk_turn(radians(9), 0.5), tilt_walk_turn(radians(7), 1)) &&
          near(tilt_walk_turn(radians(7), nan), tilt_walk_turn(radians(7), 1)),
          "sensitivity doesn't scale the turn");
  require(tilt_walk_look(radians(1.9), 1) == 0 && tilt_walk_look(radians(-2), 1) == 0 && tilt_walk_look(nan, 1) == 0, "the dead zone looks up or down");
  require(near(tilt_walk_look(radians(10), 1), 16) && near(tilt_walk_look(radians(-10), 1), -16) && near(tilt_walk_look(radians(10), 2), 32),
          "the view's pitch isn't in proportion to the tilt");
  require(tilt_walk_look(radians(60), 1) == TILT_WALK_LOOK_LIMIT_DEGREES && tilt_walk_look(-infinity, 1) == -TILT_WALK_LOOK_LIMIT_DEGREES,
          "the view's pitch goes beyond its limit");
}

void walking_checks() {
  /// On foot, the tilt turns the pilot the way it is held, at the rate it asks for, and holds the view at the pitch it
  /// is held at, which comes back level and stays there with the device, and looks up when tilted back, as tilting back
  /// raises an aircraft's nose
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  game::session walk{geometry, world::theatre{}};
  if(walk.player() != game::player_mode::on_foot) throw std::runtime_error{"a theatre without training doesn't start on foot"};
  std::string rates;
  for(double const tilt : {4.0, 8.0, 10.0, 20.0, 30.0}) {
    for(double const side : {1.0, -1.0}) {
      walk_for(walk, {radians(side * tilt), 0}, 1);
      double const rate{walk_for(walk, {radians(side * tilt), 0}, 120).turned / 2};
      double const meant{tilt_walk_turn(radians(side * tilt), 1)};
      require(std::abs(rate - meant) < 0.01 * std::abs(meant) + 0.05, std::format("{:+.0f} degrees of tilt turned {:+.2f} degrees a second, not {:+.2f}", side * tilt, rate, meant));
      if(side > 0) rates += std::format("{}{:.0f} degrees {:.1f}", rates.empty() ? "" : ", ", tilt, rate);
    }
  }
  auto const level{fly(held(0, 40))};
  auto const pulled{fly(held(0, 5))};
  auto const centre{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
  auto const back{walk_for(walk, tilt_deflection(held(0, 5), TILT_LANDSCAPE_RIGHT, centre), 30)};
  require(back.pitch > 0 && pulled.pitch < level.pitch && std::abs(back.turned) < 0.01, std::format("tilting back looked {:+.1f} degrees up", back.pitch));
  auto const up{walk_for(walk, {0, radians(10)}, 60)};
  auto const held_up{walk_for(walk, {0, radians(10)}, 300)};
  require(std::abs(up.pitch - 10) < 0.05 && held_up.most_pitch - held_up.least_pitch < 0.01,
          std::format("held 10 degrees back, the view looked up {:+.2f}, then {:+.2f} to {:+.2f}", up.pitch, held_up.least_pitch, held_up.most_pitch));
  auto const down{walk_for(walk, {0, radians(-15)}, 60)};
  require(std::abs(down.pitch + 20) < 0.05, std::format("held 15 degrees forward, the view looked {:+.2f}", down.pitch));
  auto const furthest{walk_for(walk, {0, radians(80)}, 60)};
  require(std::abs(furthest.pitch - ios::walking_look_limit * 360.0 / 65'536.0) < 0.01, std::format("held far back, the view looked up {:+.2f}, beyond or short of the limit", furthest.pitch));
  // A hand that holds it level by eye is several degrees out.
  auto const back_level{walk_for(walk, {0, radians(4.9)}, 1)};
  auto const stays{walk_for(walk, {radians(1.5), radians(-4.9)}, 600)};
  require(std::abs(back_level.pitch) < 0.01 && std::abs(stays.least_pitch) < 0.01 && std::abs(stays.most_pitch) < 0.01 && stays.turned == 0,
          std::format("held level, the view looked {:+.2f}, then {:+.2f} to {:+.2f} and turned {:+.2f}", back_level.pitch, stays.least_pitch, stays.most_pitch, stays.turned));
  std::cout << std::format("on foot, degrees a second turned for degrees of tilt: {}; held 10 degrees back the view looks up {:+.1f}, 15 forward {:+.1f}, "
                           "level {:+.2f} for ten seconds\n", rates, up.pitch, down.pitch, stays.most_pitch);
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
  bool between{false};                                                         // No newer sample than the last has come.
  double sampled{0};
  std::vector<std::string> notes{};

  std::optional<ios::tilt_reading> frame(tilt_vec3 const &held, ios::tilt_moment const &moment, double const sensitivity = 1, tilt_vec3 const &rotation = {}) {
    now += step;
    if(!between) sampled = now - behind;
    auto const reading{centre.read(ios::motion_sample{ios::as_measured(held, screen.orientation, quarters), sampled, ios::as_measured(rotation, screen.orientation, quarters)}, screen, sensitivity, now)};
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

// How a player holds the device, in degrees: facing to the right of where they began, tilted back from upright, the screen
// turned like a wheel, clockwise, and then its right side pushed away.
struct hold {
  double facing;
  double back;
  double roll;
  double push{0};
};

using axes = std::array<vec3<double>, 3>;

// The screen's axes in the room, x to the player's right as they began, y ahead and z up: its right, its top and out of it.
axes axes_of(hold const &held) {
  double const f{radians(held.facing)};
  double const b{radians(held.back)};
  double const r{radians(held.roll)};
  vec3<double> const across{std::cos(f), -std::sin(f), 0};
  vec3<double> const ahead{std::sin(f), std::cos(f), 0};
  vec3<double> const up{0, 0, 1};
  auto const top{up * std::cos(b) + ahead * std::sin(b)};
  auto const right{across * std::cos(r) - top * std::sin(r)};
  auto const out{up * std::sin(b) - ahead * std::cos(b)};
  double const p{radians(held.push)};
  return {right * std::cos(p) - out * std::sin(p), across * std::sin(r) + top * std::cos(r), out * std::cos(p) + right * std::sin(p)};
}

double dot(vec3<double> const &a, vec3<double> const &b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Where a hand holds the device, by the seconds since it began.
using motion = std::function<hold(double)>;

// The gravity and the rotation a device held so measures at a moment, in the axes held() gives them in, worked out from the
// screen's axes in the room alone, a moment either side.
std::pair<tilt_vec3, tilt_vec3> measured(motion const &hand, double const seconds) {
  double constexpr moment{1e-5};
  auto const start{axes_of(hand(seconds - moment))};
  auto const end{axes_of(hand(seconds + moment))};
  auto const now{axes_of(hand(seconds))};
  // How far each axis moved along another is the turn about the third.
  auto const about{[&](std::size_t const moving, std::size_t const towards){return dot(end[moving] - start[moving], now[towards]) / (2 * moment);}};
  auto const in_held{[](double const x, double const y, double const z){return tilt_vec3{y, -x, z};}};
  return {in_held(-now[0].z, -now[1].z, -now[2].z), in_held(about(1, 2), about(2, 0), about(0, 1))};
}

// A move by so much over seconds, starting and stopping gently, as a hand does, then held.
motion moving(hold const &from, hold const &change, double const over) {
  return [=](double const seconds){
    double const share{(1 - std::cos(pi * std::clamp(seconds / over, 0.0, 1.0))) / 2};
    return hold{from.facing + change.facing * share, from.back + change.back * share, from.roll + change.roll * share, from.push + change.push * share};
  };
}

// A pilot on foot turned by a device in a player's hands, 60 frames a second.
struct tilting {
  made_up_device device;
  game::session walk;
  double turned{0};                                                            // How far the pilot turned, in degrees, positive right,
  double swung{0};                                                             // and the device, as it measured.
  double furthest{0};                                                          // The furthest the pilot was turned from the start.
  tilt_walk_tilt last{};                                                       // The tilt last read.

  tilting(made_up_device made, hold const &start, resources::geometry_bank const &geometry) : device{std::move(made)}, walk{geometry, world::theatre{}} {
    auto const still{moving(start, {}, 1)};
    frame(still, 0, {.started{true}, .flying{true}});
    // Lying on their side, the player presses LEVEL.
    if(start.roll != 0) device.centre.level(device.now);
    frame(still, 0);
  }
  void frame(motion const &hand, double const seconds, ios::tilt_moment const &moment = {.flying{true}}, double const sensitivity = 1) {
    auto const [gravity, rotation]{measured(hand, seconds)};
    auto const reading{device.frame(gravity, moment, sensitivity, rotation)};
    if(!reading || !reading->measured) return;
    game::input_state input;
    ios::walk_by_tilt(input, *reading, walk.pilot());
    auto const before{walk.pilot().attitude.heading};
    walk.advance_time(input, std::min(device.step, 0.1));
    turned -= degrees(static_cast<maths::angle>(walk.pilot().attitude.heading - before));
    swung += reading->swung;
    last = reading->walk;
    furthest = std::max(furthest, std::abs(turned));
  }
  // How far the pilot turned as the hand moved so for seconds.
  double follow(motion const &hand, double const seconds, double const sensitivity = 1) {
    double const from{turned};
    for(int count{1}; count <= std::lround(seconds * 60); ++count) frame(hand, count / 60.0, {.flying{true}}, sensitivity);
    return turned - from;
  }
};

// A pilot on foot steered by keys and a tilt together, 60 frames a second, as the iOS game does.
struct steered_walk {
  made_up_device device;
  game::session walk;
  ios::walking_steering steering{};
  double turned{0};                                                            // In degrees, positive right.
  double clock{0};
  bool by_key{false};
  bool by_tilt{false};
  bool looking_around{false};                                                  // By Ctrl.
  double dragged_up{0};                                                        // By a finger, in degrees,
  double dragged_right{0};                                                     // as the steering tells it.
  ios::walking_drag drag{};                                                    // Of the next frame, and still held in those after it.

  steered_walk(made_up_device made, resources::geometry_bank const &geometry, world::theatre const &around = {}) : device{std::move(made)}, walk{geometry, around} {
    walk.update_frame(clock, {});
  }
  double view() const {
    return -degrees(walk.pilot().attitude.pitch);
  }
  void level() {
    device.centre.level(device.now);
  }
  // Seconds of real time held so, with these keys: how far the pilot turned.
  double hold_for(double const seconds, std::function<tilt_vec3(double)> const &hand, game::walking_keys const &keys = {}, bool const fast = false, double const round = 0,
                  double const sensitivity = 1) {
    double const from{turned};
    by_key = by_tilt = false;
    for(int frame{0}; frame != std::lround(seconds * 60); ++frame) {
      auto const gravity{hand(frame / 60.0)};
      double const rate{radians(round)};
      auto const tilt{device.frame(gravity, {.flying{true}}, sensitivity, {gravity.x * rate, gravity.y * rate, gravity.z * rate})};
      game::input_state input{.view{.modifier{looking_around}}};
      drag.levels = device.centre.levelled();
      auto what{steering.steer(input, keys, tilt, device.centre.taken(), walk.pilot(), clock, looking_around, drag)};
      drag.by = {};
      auto const before{walk.pilot().attitude.heading};
      clock += 1.0 / 60;
      double const seconds{walk.update_frame(clock, input, fast)};
      what = steering.took(what, seconds, walk.walked_freely());
      by_key = by_key || what.by_key;
      by_tilt = by_tilt || what.by_tilt;
      dragged_up += what.dragged.up;
      dragged_right += what.dragged.right;
      turned -= degrees(static_cast<maths::angle>(walk.pilot().attitude.heading - before));
    }
    return turned - from;
  }
  double hold_for(double const seconds, double const roll, double const back, game::walking_keys const &keys = {}, bool const fast = false) {
    return hold_for(seconds, [&](double){return held(roll, back);}, keys, fast);
  }
  // Out of an aircraft in a bank, held back so, as after an ejection.
  void step_out(double const bank, double const back, double const sensitivity = 1) {
    device.start(0, back);
    device.fly(bank, back);
    device.frame(held(bank, back), {.flying{true}, .stepped_out{true}}, sensitivity);
    // Until that is the view's middle.
    for(int frame{0}; frame != 60 * 6; ++frame) device.frame(held(bank, back), {.flying{true}}, sensitivity);
  }
};

// How far up the view looks with the device held back by so many degrees from its middle.
double looked(double const back) {
  return ios::look_by_tilt({.deflection{0, radians(back)}});
}

made_up_device phone(tilt_orientation const orientation) {
  return {.screen{.orientation{orientation}, .settled{true}, .width{1206}, .height{2622}}};
}

void resting_checks() {
  /// On foot after stepping out in a steep bank, a device held 3 or 4.5 degrees to a side for two minutes, still or in a hand
  /// that shakes, turns nothing, in fast forward too; a deliberate tilt turns for as long as it is held, no faster in fast
  /// forward; and so from the lean LEVEL took of a player lying down
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  // The roll of a screen held back so whose lean, by which it turns, is so many degrees.
  auto const roll_for{[](double const lean, double const back){return std::asin(std::sin(radians(lean)) / std::cos(radians(back))) * 180 / pi;}};
  double most{0};
  for(auto const &device : {phone(TILT_LANDSCAPE_RIGHT), duo(TILT_LANDSCAPE_LEFT)}) {
    for(double const side : {1.0, -1.0}) {
      for(bool const fast : {false, true}) {
        for(double const lean : {3.0, 4.5}) {
          for(double const shake : {0.0, 1.0}) {
            steered_walk pilot{device, geometry};
            pilot.step_out(-45 * side, 40);
            double const roll{side * roll_for(lean, 40)};
            double const drift{pilot.hold_for(120, [&](double const at){
              return held(roll + shake * (0.6 * std::sin(2 * pi * 8.7 * at) + 0.4 * std::sin(2 * pi * 11.3 * at + 1.9)), 40 + shake * 0.6 * std::sin(2 * pi * 9.4 * at));
            }, {}, fast)};
            most = std::max(most, std::abs(drift));
            require(std::abs(drift) < 1 && !pilot.by_key, std::format("held {} degrees to a side{}{} for two minutes, the pilot turned {:+.1f}", side * lean, shake > 0 ? ", shaking," : "",
                                                                      fast ? " in fast forward" : "", drift));
          }
        }
        // Deliberate, a minute long, and as fast at its end as at its start.
        for(double const lean : {8.0, 10.0, 20.0}) {
          steered_walk pilot{device, geometry};
          pilot.step_out(-45 * side, 40);
          double const roll{side * roll_for(lean, 40)};
          pilot.hold_for(1, roll, 40, {}, fast);
          double const first{pilot.hold_for(5, roll, 40, {}, fast)};
          pilot.hold_for(50, roll, 40, {}, fast);
          double const last{pilot.hold_for(5, roll, 40, {}, fast)};
          double const meant{5 * tilt_walk_turn(radians(side * lean), 1)};
          require(std::abs(first - meant) < 0.02 * std::abs(meant) + 0.2 && std::abs(last - first) < 0.2 && pilot.by_tilt,
                  std::format("tilted {} degrees{}, the pilot turned {:+.1f} in five seconds, then {:+.1f}, not {:+.1f}", side * lean, fast ? " in fast forward" : "", first, last, meant));
        }
        // Turning round with the device, held as level as they were, turns nothing.
        steered_walk pilot{device, geometry};
        pilot.step_out(0, 40);
        double const round{pilot.hold_for(1, [](double){return held(0, 40);}, {}, fast, side * 40)};
        require(round == 0 && !pilot.by_tilt, std::format("turning round by {} degrees turned the pilot {:+.1f}", side * 40, round));
      }
      // Lying on their side, LEVEL pressed: from there as from level.
      steered_walk lying{device, geometry};
      lying.step_out(0, 30);
      lying.device.centre.level(lying.device.now);
      lying.hold_for(1, side * roll_for(40, 30), 30);
      require(std::abs(lying.hold_for(20, side * roll_for(44, 30), 30)) < 1 && lying.hold_for(2, side * roll_for(52, 30), 30) * side > 60 && lying.hold_for(2, side * roll_for(28, 30), 30) * side < -60,
              "lying down, a rest off LEVEL's hold turns the pilot, or a tilt from it doesn't");
    }
  }
  std::cout << std::format("on foot, held 3 or 4.5 degrees to a side for two minutes, still or shaking, the pilot turned {:.2f} degrees at most\n", most);
}

void key_checks() {
  /// With a keyboard on the iPhone and iPad: a key turns the pilot at its own rate whatever the tilt asks, and for a moment
  /// after it the tilt doesn't; a view the keys raised stays so, and tilting moves it from there, until the
  /// next centre; and keys steer with no tilt
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  game::walking_keys const right{.right{true}};
  game::walking_keys const up{.up{true}};
  for(bool const fast : {false, true}) {
    steered_walk pilot{duo(TILT_LANDSCAPE_RIGHT), geometry};
    pilot.step_out(0, 40);
    pilot.hold_for(1, -20, 40, {}, fast);
    double const against{pilot.hold_for(1, [](double){return held(-20, 40);}, right, fast, -40)};
    require(std::abs(against - game::key_turn_rate) < 1 && pilot.by_key && !pilot.by_tilt, std::format("a key against a tilt turned {:+.1f} degrees in a second", against));
    double const after{pilot.hold_for(0.45, [](double){return held(-20, 40);}, {}, fast, -40)};
    require(std::abs(after) < 0.01 && !pilot.by_key && !pilot.by_tilt, std::format("just after a key, the tilt turned {:+.1f} degrees", after));
    pilot.hold_for(0.1, -20, 40, {}, fast);
    double const again{pilot.hold_for(1, -20, 40, {}, fast)};
    require(again < -60 && pilot.by_tilt, std::format("a moment after a key, the tilt turned only {:+.1f} degrees in a second", again));
    // Looking around, as with Ctrl held, neither a key nor the tilt turns the pilot, nor is said to.
    pilot.looking_around = true;
    double const aside{pilot.hold_for(1, [](double){return held(-20, 40);}, right, fast)};
    pilot.looking_around = false;
    require(std::abs(aside) < 0.01 && !pilot.by_key && !pilot.by_tilt, std::format("looking around, the pilot turned {:+.1f}, by key {}, by tilt {}", aside, pilot.by_key, pilot.by_tilt));
    // A vehicle beside the pilot captures them, and then neither a key nor the tilt turns them, nor is said to.
    world::theatre hostile;
    hostile.start = maths::world_position{0, 0, 720};
    hostile.objects.push_back({.position{3000, 0, 0}, .attitude{}, .type{world::object_type::ground_vehicle},
                               .flags{static_cast<uint16_t>(geometry.definition(world::object_type::ground_vehicle).flags | std::to_underlying(world::object_flag::present))}});
    double by_capture[2]{};
    for(bool const steered : {false, true}) {
      steered_walk taken{duo(TILT_LANDSCAPE_RIGHT), geometry, hostile};
      taken.step_out(0, 40);
      taken.hold_for(1 / 60.0, 0, 40);
      for(int frame{0}; frame != 60 * 60 && taken.walk.walked_freely(); ++frame) taken.hold_for(1 / 60.0, 0, 40);
      require(!taken.walk.walked_freely(), "no vehicle captured the pilot");
      by_capture[steered] = steered ? taken.hold_for(0.25, -20, 40, right, fast) : taken.hold_for(0.25, 0, 40, {}, fast);
      require(!taken.walk.walked_freely() && !taken.by_key && !taken.by_tilt, "a key or the tilt is said to turn a pilot being captured");
      // A finger still does, and is said to.
      double const height{taken.view()};
      taken.drag = {.by{.right{20}, .up{15}}, .held{true}};
      double const by_finger{taken.hold_for(1 / 60.0, 0, 40)};
      require(!taken.walk.walked_freely() && std::abs(by_finger - 20) < 1 && std::abs(taken.view() - height - 15) < 0.05 && taken.dragged_right == 20 && std::abs(taken.dragged_up - 15) < 0.05,
              std::format("captured, a drag of 20 right and 15 up turned the pilot {:+.2f} and looked {:+.2f}, and is told as {:+.2f} and {:+.2f}", by_finger, taken.view() - height,
                          taken.dragged_right, taken.dragged_up));
    }
    require(std::abs(by_capture[0] - by_capture[1]) < 0.01, std::format("captured, the pilot turned {:+.2f} degrees, and {:+.2f} with a key held", by_capture[0], by_capture[1]));
    // One who turns in the first of a long frame's steps, before the vehicle captures them in a later one, turned by the key.
    int until{0};
    for(steered_walk taken{duo(TILT_LANDSCAPE_RIGHT), geometry, hostile}; until != 60 * 60; ++until) {
      taken.hold_for(1 / 60.0, 0, 40);
      if(!taken.walk.walked_freely()) break;
    }
    maths::angle headings[2]{};
    for(bool const steered : {false, true}) {
      steered_walk caught{duo(TILT_LANDSCAPE_RIGHT), geometry, hostile};
      caught.hold_for((until - 3) / 60.0, 0, 40);
      game::input_state input;
      caught.steering.steer(input, steered ? right : game::walking_keys{}, std::nullopt, caught.device.centre.taken(), caught.walk.pilot(), caught.clock, false, {.levels{caught.device.centre.levelled()}});
      caught.walk.update_frame(caught.clock + 0.1, input);
      headings[steered] = caught.walk.pilot().attitude.heading;
      require(caught.walk.walked_freely(), "a turn before a capture in the same frame isn't told");
      caught.walk.update_frame(caught.clock + 0.2, input);
      require(!caught.walk.walked_freely(), "the pilot walks freely while captured");
    }
    double const before_capture{degrees(static_cast<maths::angle>(headings[0] - headings[1]))};
    require(before_capture > 1 && before_capture < 8, std::format("a key turned the pilot {:+.1f} degrees in the frame of a capture", before_capture));
    // Both keys together hold still, the tilt too.
    require(std::abs(pilot.hold_for(1, -20, 40, {.left{true}, .right{true}}, fast)) < 0.01 && !pilot.by_key, "left and right together turn the pilot");
    // The view, raised by a key, stays, and the tilt moves it from there.
    pilot.hold_for(1, 0, 40, {}, fast);
    require(std::abs(pilot.view()) < 0.01, "a level device doesn't look level");
    pilot.hold_for(0.5, 0, 40, up, fast);
    double const raised{pilot.view()};
    require(std::abs(raised - game::key_look_rate / 2) < 1, std::format("half a second of a key looked {:+.1f} degrees up", raised));
    pilot.hold_for(5, 0, 40, {}, fast);
    require(std::abs(pilot.view() - raised) < 0.05, std::format("the view a key raised to {:+.1f} went to {:+.1f}", raised, pilot.view()));
    pilot.hold_for(2, 0, 30, {}, fast);
    require(std::abs(pilot.view() - raised - looked(10)) < 0.1, "tilting doesn't move the view from where a key left it");
    // A key while tilted takes it from there without a jump.
    pilot.hold_for(1 / 60.0, 0, 30, {.down{true}}, fast);
    pilot.hold_for(1, 0, 30, {}, fast);
    require(std::abs(pilot.view() - raised - 9) < 0.3, std::format("a tap of a key moved the view to {:+.1f}", pilot.view()));
    pilot.device.centre.level(pilot.device.now);
    pilot.hold_for(1, 0, 30, {}, fast);
    require(std::abs(pilot.view()) < 0.05, std::format("LEVEL left the view at {:+.1f}", pilot.view()));
    // As far down or up as the view goes, a key that would move it further leaves it as it was, also raised by keys before.
    for(double const lift : {0.0, 0.5}) {
      for(double const side : {1.0, -1.0}) {
        game::walking_keys const further{.up{side > 0}, .down{side < 0}};
        if(lift != 0) pilot.hold_for(lift, 0, 30, further, fast);
        double const from{pilot.view()};
        pilot.hold_for(2, 0, 30 - side * 55, {}, fast);
        require(std::abs(pilot.view() - side * 87.89) < 0.01, std::format("tilted all the way the view was {:+.2f}", pilot.view()));
        pilot.hold_for(0.1, 0, 30 - side * 55, further, fast);
        pilot.hold_for(2, 0, 30, {}, fast);
        require(std::abs(pilot.view() - from) < 0.05, std::format("a key at the limit moved the view from {:+.2f} to {:+.2f}", from, pilot.view()));
        pilot.device.centre.level(pilot.device.now);
        pilot.hold_for(1, 0, 30, {}, fast);
      }
    }
    // Held there while the device tilts away, a key keeps the view there, from where the tilt then moves it without a jump.
    for(double const side : {1.0, -1.0}) {
      game::walking_keys const further{.up{side > 0}, .down{side < 0}};
      pilot.hold_for(3, 0, 30, further, fast);
      pilot.hold_for(1, 0, 30 + side * 10, further, fast);
      pilot.hold_for(1, 0, 30 + side * 10, {}, fast);
      require(std::abs(pilot.view() - side * 87.89) < 0.05, std::format("a key let go at the limit left the view at {:+.2f}", pilot.view()));
      pilot.hold_for(1, 0, 30 + side * 20, {}, fast);
      require(std::abs(pilot.view() - side * (87.89 - looked(20) + looked(10))) < 0.1, std::format("tilted from the limit the view was {:+.2f}", pilot.view()));
      pilot.device.centre.level(pilot.device.now);
      pilot.hold_for(1, 0, 30, {}, fast);
    }
    // LEVEL levels the view with a key held as it is taken too, which then looks on from level.
    pilot.hold_for(0.5, 0, 30, up, fast);
    pilot.device.centre.level(pilot.device.now);
    pilot.hold_for(1 / 60.0, 0, 30, up, fast);
    pilot.hold_for(1, 0, 30, {}, fast);
    require(pilot.view() > 0.5 && pilot.view() < 1.5, std::format("LEVEL with a key held left the view at {:+.1f}", pilot.view()));
    pilot.device.centre.level(pilot.device.now);
    pilot.hold_for(1, 0, 30, {}, fast);
    // With tilt off the keys steer alone, and once it is on again the view goes on from where they left it.
    double const alone{pilot.hold_for(1, [](double){return held(-20, 30);}, {.right{true}, .down{true}}, fast, 0, 0)};
    double const lowered{pilot.view()};
    require(std::abs(alone - game::key_turn_rate) < 1 && std::abs(lowered + game::key_look_rate) < 1 && pilot.by_key && !pilot.by_tilt, "keys don't steer with tilt off");
    pilot.hold_for(1, 0, 30, {}, fast);
    require(std::abs(pilot.view() - lowered) < 0.05, "tilt turned on again moved the view");
    // Time away from steering, as in a menu, counts towards the moment after a key.
    pilot.hold_for(0.5, -20, 40, right, fast);
    pilot.clock += 1;
    require(pilot.hold_for(0.4, -20, 40, {}, fast) < -20 && pilot.by_tilt, "the moment after a key outlasted a time away");
    // With tilt off, a key at the limit moves nothing either: after LEVEL, the tilt levels the view all the same.
    for(bool const tapped : {false, true}) {
      pilot.hold_for(4, [](double){return held(0, 30);}, up, fast, 0, 0);
      pilot.device.centre.level(pilot.device.now);
      pilot.hold_for(0.1, [](double){return held(0, 30);}, {}, fast, 0, 0);
      if(tapped) pilot.hold_for(0.1, [](double){return held(0, 30);}, up, fast, 0, 0);
      require(std::abs(pilot.view() - 87.89) < 0.01, std::format("with tilt off, LEVEL and a key left the view at {:+.2f}", pilot.view()));
      pilot.hold_for(1, 0, 30, {}, fast);
      require(std::abs(pilot.view()) < 0.05, std::format("turned on after LEVEL{}, the tilt held the view at {:+.2f}", tapped ? " and a key" : "", pilot.view()));
    }
    // LEVEL with a look key held levels the view though the frame it came in took no time, as while paused.
    for(int const still : {0, 1, 3}) {
      steered_walk paused{duo(TILT_LANDSCAPE_RIGHT), geometry};
      paused.step_out(0, 40);
      paused.hold_for(0.5, 0, 40, up, fast);
      paused.hold_for(0.5, 0, 40, {}, fast);
      require(paused.view() > 25, "a key didn't raise the view");
      paused.device.centre.level(paused.device.now);
      for(int frame{0}; frame != still; ++frame) {
        auto const tilt{paused.device.frame(held(0, 40), {.flying{true}}, 1)};
        game::input_state input;
        auto const asked{paused.steering.steer(input, up, tilt, paused.device.centre.taken(), paused.walk.pilot(), paused.clock, false, {.levels{paused.device.centre.levelled()}})};
        paused.steering.took(asked, paused.walk.update_frame(paused.clock, input, fast), paused.walk.walked_freely());
      }
      paused.hold_for(0.1, 0, 40, up, fast);
      paused.hold_for(0.5, 0, 40, {}, fast);
      require(std::abs(paused.view() - 6) < 1.1, std::format("LEVEL before {} frames that took no time left the view at {:+.2f}", still, paused.view()));
    }
    // It levels the view too where the key at first moves it just as far the other way.
    steered_walk even{duo(TILT_LANDSCAPE_RIGHT), geometry};
    even.step_out(0, 40);
    even.hold_for(1 / 60.0, 0, 40, up, fast);
    even.device.centre.level(even.device.now);
    even.hold_for(0.1, 0, 40, up, fast);
    require(std::abs(even.view() - 6) < 1.1, std::format("LEVEL with the view a frame's look up left it at {:+.2f}", even.view()));
    // In frames that take no time a key moves nothing, and the tilt meanwhile moves the view once they do.
    even.hold_for(0.5, 0, 40, {}, fast);
    double const before{even.view()};
    for(int frame{0}; frame != 60; ++frame) {
      auto const tilt{even.device.frame(held(0, 30), {.flying{true}}, 1)};
      game::input_state input;
      auto const asked{even.steering.steer(input, up, tilt, even.device.centre.taken(), even.walk.pilot(), even.clock, false, {.levels{even.device.centre.levelled()}})};
      even.steering.took(asked, even.walk.update_frame(even.clock, input, fast), even.walk.walked_freely());
    }
    // Nor does a key or the tilt turn the pilot in them, nor is said to.
    auto tilted{even.device.frame(held(0, 30), {.flying{true}}, 1)};
    tilted->walk = {radians(20), radians(15)};
    game::input_state idle;
    auto const asked{even.steering.steer(idle, {}, tilted, even.device.centre.taken(), even.walk.pilot(), even.clock, false, {.levels{even.device.centre.levelled()}})};
    auto const none{even.steering.took(asked, even.walk.update_frame(even.clock, idle, fast), even.walk.walked_freely())};
    require(asked.by_tilt && std::abs(asked.by_lean - tilt_walk_turn(radians(15), 1)) < 1e-9 && std::abs(asked.by_lean + asked.by_swing - tilt_walk_turn(radians(20), 1)) < 1e-9,
            "what turns the pilot isn't told by its parts");
    require(!none.by_tilt && !none.by_key && none.by_lean == 0 && none.by_swing == 0, "the tilt is said to turn the pilot while paused");
    even.hold_for(0.5, 0, 30, {}, fast);
    require(std::abs(even.view() - before - looked(10)) < 0.1, std::format("a key held while paused left the view at {:+.2f} from {:+.2f}", even.view(), before));
    // Thrown out high up, the pilot tumbles, and swings below a parachute, which moves the view meanwhile. What a key
    // does in that, once it is over, the tilt undoes, also when it is turned on only then, unless the key went on after it.
    for(bool const parachute : {false, true}) {
      for(double const seconds : {1 / 60.0, 1.0}) {
        for(bool const tilting : {true, false}) {
          steered_walk thrown{duo(TILT_LANDSCAPE_RIGHT), geometry};
          thrown.walk.start_in_aircraft({0, 0, 720}, {});
          thrown.walk.relocate({.title{}, .position{0, 0, 200'000}});
          thrown.walk.press(game::action::eject);
          if(parachute) thrown.walk.press(game::action::parachute);
          thrown.step_out(0, 40);
          auto const flat{[](double){return held(0, 40);}};
          thrown.hold_for(parachute ? 2 : 0.5, flat, {}, false, 0, tilting);
          auto const &pilot_now{thrown.walk.pilot()};
          require(parachute ? pilot_now.swing_frames > 0 : pilot_now.tumble.y != 0, std::format("the pilot of case {} neither tumbles nor swings", parachute));
          require(std::abs(thrown.view()) > 3, std::format("tumbling or swinging, the view was {:+.1f}", thrown.view()));
          thrown.hold_for(seconds, flat, up, fast, 0, tilting);
          // The rest of a key's second, once the swing it ends or in fast forward the tumble is over, raises the view from level.
          double const most{seconds > 0.5 ? game::key_look_rate + 1 : 1.1};
          for(int wait{0}; wait != 60 && (pilot_now.tumble.y != 0 || pilot_now.swing_frames > 0); ++wait) thrown.hold_for(1, flat, {}, false, 0, tilting);
          thrown.hold_for(0.5, 0, 40);
          if(tilting || seconds < 0.5) {
            require(thrown.view() > -0.05 && thrown.view() < (parachute || fast ? most : 0.05),
                    std::format("a key held {:.2f} s in a {} left the view at {:+.2f}", seconds, parachute ? "swing" : "tumble", thrown.view()));
          }
        }
      }
    }
    // A key pressed before the parachute opened raises the view after the swing as it did before.
    steered_walk falling{duo(TILT_LANDSCAPE_RIGHT), geometry};
    falling.walk.start_in_aircraft({0, 0, 720}, {});
    falling.walk.relocate({.title{}, .position{0, 0, 200'000}});
    falling.walk.press(game::action::eject);
    falling.step_out(0, 40);
    for(int wait{0}; wait != 100 && falling.walk.pilot().tumble.y != 0; ++wait) falling.hold_for(0.1, 0, 40);
    falling.hold_for(0.5, 0, 40, up, fast);
    falling.hold_for(0.1, 0, 40);
    double const high{falling.view()};
    require(std::abs(high - 30) < 1.1 && !falling.walk.pilot().standing, std::format("falling, half a second of a key looked {:+.1f} degrees up", high));
    falling.walk.press(game::action::parachute);
    falling.hold_for(1, 0, 40);
    require(falling.walk.pilot().swing_frames > 0 && std::abs(falling.view() - high) > 3, "the pilot doesn't swing");
    falling.hold_for(1 / 60.0, 0, 40, up);
    falling.hold_for(0.5, 0, 40);
    require(std::abs(falling.view() - high) < 1.1, std::format("a swing left a view raised by {:+.1f} degrees at {:+.1f}", high, falling.view()));
    // Before the hold has settled too, tipping the device past its zone ends the swing, and a hold within that doesn't. A finger
    // looks up or down only once the swing it ends, and what is left of the tumble, are over, and is told of so.
    for(double const back : {25.0, 37.0, 43.0, 55.0}) {
      steered_walk swinging{duo(TILT_LANDSCAPE_RIGHT), geometry};
      swinging.walk.start_in_aircraft({0, 0, 720}, {});
      swinging.walk.relocate({.title{}, .position{0, 0, 200'000}});
      swinging.walk.press(game::action::eject);
      swinging.walk.press(game::action::parachute);
      swinging.device.start(0, 40);
      swinging.device.frame(held(0, 40), {.flying{true}, .stepped_out{true}});
      swinging.hold_for(1, 0, 40);
      require(swinging.walk.pilot().swing_frames > 0, "the pilot doesn't swing below a parachute just opened");
      swinging.hold_for(0.5, 0, back);
      bool const tipped{std::abs(back - 40) > ios::look_zone};
      require((swinging.walk.pilot().swing_frames == 0) == tipped, std::format("held {:.0f} degrees back, 40 as the pilot stepped out, the swing {}", back, tipped ? "goes on" : "ends"));
      if(tipped) continue;
      swinging.drag = {.by{.up{30}}, .held{true}};
      swinging.hold_for(1.0 / 60, 0, back);
      require(swinging.walk.pilot().swing_frames == 0 && swinging.dragged_up == 0, std::format("a drag in a swing is said to look {:+.1f} up", swinging.dragged_up));
      for(int wait{0}; wait != 100 && swinging.walk.pilot().tumble.y != 0; ++wait) swinging.hold_for(0.1, 0, back);
      double const level{swinging.view()};
      swinging.drag = {.by{.up{10}}, .held{true}};
      swinging.hold_for(0.1, 0, back);
      require(std::abs(swinging.dragged_up - 10) < 0.01 && std::abs(swinging.view() - level - 10) < 0.05, std::format("after the swing a drag of 10 up looked {:+.1f}", swinging.view() - level));
    }
    // Once it has settled, it is from that middle that the device is tipped, not from how it was held as the pilot stepped out.
    for(double const back : {21.0, 29.0, 35.0, 40.0}) {
      steered_walk settled{duo(TILT_LANDSCAPE_RIGHT), geometry};
      settled.walk.start_in_aircraft({0, 0, 720}, {});
      settled.walk.relocate({.title{}, .position{0, 0, 200'000}});
      settled.walk.press(game::action::eject);
      settled.device.start(0, 40);
      settled.device.frame(held(0, 40), {.flying{true}, .stepped_out{true}});
      settled.hold_for(6, 0, 25);
      settled.walk.press(game::action::parachute);
      settled.hold_for(1, 0, 25);
      require(settled.walk.pilot().swing_frames > 0, "a hold that is the view's middle ends a swing");
      settled.hold_for(0.5, 0, back);
      bool const tipped{std::abs(back - 25) > ios::look_zone};
      require((settled.walk.pilot().swing_frames == 0) == tipped, std::format("held {:.0f} degrees back, its middle 25, the swing {}", back, tipped ? "goes on" : "ends"));
    }
    // With tilt off the swing brings that view level, where the tilt then leaves it rather than raise it at once, whether the
    // key raised it before tilt was turned off or after.
    auto const flat{[](double){return held(0, 40);}};
    for(bool const tilting : {false, true}) {
      steered_walk floating{duo(TILT_LANDSCAPE_RIGHT), geometry};
      floating.walk.start_in_aircraft({0, 0, 720}, {});
      floating.walk.relocate({.title{}, .position{0, 0, 200'000}});
      floating.walk.press(game::action::eject);
      floating.step_out(0, 40);
      for(int wait{0}; wait != 100 && floating.walk.pilot().tumble.y != 0; ++wait) floating.hold_for(0.1, 0, 40);
      floating.hold_for(0.5, flat, up, fast, 0, tilting);
      floating.hold_for(0.1, flat, {}, fast, 0, tilting);
      require(std::abs(floating.view() - 30) < 1.1, std::format("falling, half a second of a key looked {:+.1f} degrees up", floating.view()));
      floating.walk.press(game::action::parachute);
      for(int wait{0}; wait != 300 && floating.walk.pilot().swing_frames > 0; ++wait) floating.hold_for(0.1, flat, {}, fast, 0, 0);
      double const swung{floating.view()};
      require(floating.walk.pilot().swing_frames == 0 && std::abs(swung) < 1, std::format("with tilt off a swing left the view at {:+.1f}", swung));
      floating.hold_for(0.5, 0, 40);
      require(std::abs(floating.view()) < 1, std::format("after a swing with tilt off, the tilt moved the view from {:+.1f} to {:+.1f}", swung, floating.view()));
    }
    // Nor does it take a view that keys raised back from where a controller's stick has moved it since; LEVEL does.
    steered_walk pushed{duo(TILT_LANDSCAPE_RIGHT), geometry};
    pushed.step_out(0, 40);
    pushed.hold_for(0.5, 0, 40, up, fast);
    pushed.hold_for(0.1, 0, 40, {}, fast);
    for(int frame{0}; frame != 60; ++frame) {
      game::input_state input{.stick{.pitch{-300}}};
      auto const asked{pushed.steering.steer(input, {}, std::nullopt, pushed.device.centre.taken(), pushed.walk.pilot(), pushed.clock, false, {.levels{pushed.device.centre.levelled()}})};
      pushed.clock += 1.0 / 60;
      pushed.steering.took(asked, pushed.walk.update_frame(pushed.clock, input, fast), pushed.walk.walked_freely());
    }
    double const left_by_stick{pushed.view()};
    require(left_by_stick < 0, std::format("the stick lowered the view to {:+.1f}", left_by_stick));
    pushed.hold_for(0.5, 0, 40, {}, fast);
    require(std::abs(pushed.view() - left_by_stick) < 0.05, std::format("the tilt took the view from {:+.1f}, where the stick left it, to {:+.1f}", left_by_stick, pushed.view()));
    pushed.device.centre.level(pushed.device.now);
    pushed.hold_for(0.5, 0, 40, {}, fast);
    require(std::abs(pushed.view()) < 0.05, "LEVEL didn't level a view a stick had moved");
    // Stepping out with tilt off takes a centre too, which levels nothing the keys raise afterwards.
    steered_walk off{duo(TILT_LANDSCAPE_RIGHT), geometry};
    off.step_out(0, 40, 0);
    off.hold_for(0.5, [](double){return held(0, 40);}, up, fast, 0, 0);
    double const left_at{off.view()};
    off.hold_for(1, 0, 40, {}, fast);
    require(left_at > 25 && std::abs(off.view() - left_at) < 0.05, std::format("tilt turned on moved a view keys had raised from {:+.1f} to {:+.1f}", left_at, off.view()));
  }
}

void middle_checks() {
  /// The view's middle on foot: level until the hold has settled, then the median of it, reached without a jump
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  // One who has just stepped out with the device held back so.
  struct stepped_out : steered_walk {
    stepped_out(double const back, resources::geometry_bank const &shapes) : steered_walk{phone(TILT_LANDSCAPE_RIGHT), shapes} {
      device.start(0, 40);
      device.frame(held(0, back), {.flying{true}, .stepped_out{true}});
    }
  };
  // The furthest that the view was from a height over some seconds, and the most it moved in a frame.
  struct watched {
    double off{0};
    double jump{0};
  };
  auto const watch{[](steered_walk &pilot, double const seconds, std::function<double(double)> const &back, double const about = 0){
    watched seen;
    for(int frame{0}; frame != std::lround(seconds * 60); ++frame) {
      double const before{pilot.view()};
      pilot.hold_for(1.0 / 60, 0, back(frame / 60.0));
      seen.off = std::max(seen.off, std::abs(pilot.view() - about));
      seen.jump = std::max(seen.jump, std::abs(pilot.view() - before));
    }
    return seen;
  }};
  auto const steady{[](double const back){return [=](double){return back;};}};
  // Tilted far forward as the thumb pressed EJECT, and brought back within two seconds, with a moment's knock later: the middle
  // is where it was then held.
  for(double const settled : {25.0, 40.0, 60.0}) {
    stepped_out pilot{10, geometry};
    auto const first{watch(pilot, 5.2, [&](double const at){
      return at > 3 && at < 3.8 ? settled - 12 : 10 + (settled - 10) * std::clamp(at - 0.5, 0.0, 1.0);
    })};
    require(first.off < 0.01, std::format("the view moved by {:.2f} before the hold had settled", first.off));
    require(pilot.device.last().starts_with("event=middle pitch="), "the session isn't told of the middle: " + pilot.device.last());
    auto const about{watch(pilot, 5, [&](double const at){return settled + 4.5 * std::sin(3 * at);})};
    require(about.off < 0.01, std::format("a hold about its middle moved the view by {:.2f}", about.off));
    pilot.hold_for(1, 0, settled - 15);
    require(std::abs(pilot.view() - looked(15)) < 0.1 && std::abs(looked(15) - 20) < 0.01, std::format("tipped 15 degrees back from its middle the view was {:+.2f}", pilot.view()));
    pilot.hold_for(1, 0, settled + 15);
    require(std::abs(pilot.view() + looked(15)) < 0.1, std::format("tipped 15 degrees away the view was {:+.2f}", pilot.view()));
  }
  // The session is told of each middle by its pitch from the centre: held as at the centre, then further back, then away.
  {
    stepped_out pilot{40, geometry};
    pilot.hold_for(5.1, 0, 40);
    require(pilot.device.last() == "event=middle pitch=0.0" || pilot.device.last() == "event=middle pitch=-0.0", "the middle at the centre is told as " + pilot.device.last());
    for(double const back : {25.0, 55.0}) {
      stepped_out other{40, geometry};
      other.hold_for(1.5, 0, 40);
      other.hold_for(3.6, 0, back);
      double const pitch{std::stod(other.device.last().substr(std::string_view{"event=middle pitch="}.size()))};
      require(std::abs(pitch - (40 - back)) < 0.11, std::format("a middle held {} degrees back, from a centre at 40, is told as {}", back, other.device.last()));
    }
  }
  // Held elsewhere just as the middle is taken, the view waits for the device to come near, and then goes on from level.
  {
    stepped_out pilot{40, geometry};
    pilot.hold_for(4.9, 0, 40);
    auto const away{watch(pilot, 2, steady(20))};
    require(away.off < 0.01, std::format("away from its middle the device moved the view by {:.2f}", away.off));
    auto const nearing{watch(pilot, 1, [](double const at){return 20 + 20 * at;})};
    require(nearing.off < 0.01, std::format("coming to its middle the device moved the view by {:.2f}", nearing.off));
    auto const leaving{watch(pilot, 1, [](double const at){return 40 - 20 * at;})};
    require(leaving.off > 25 && leaving.jump < 1, std::format("from its middle on the view moved by {:.1f}, by {:.1f} at once", leaving.off, leaving.jump));
  }
  // Never near it again, as by a player who has sat up: a hold as steady for three seconds is the middle, one that wanders isn't.
  {
    stepped_out pilot{40, geometry};
    pilot.hold_for(4.9, 0, 40);
    auto const wandering{watch(pilot, 10, [](double const at){return 10 + 9 * std::sin(4 * at);})};
    require(wandering.off < 0.01 && std::ranges::count_if(pilot.device.notes, [](std::string const &note){return note.starts_with("event=middle");}) == 1,
            "a hold that wanders away from the middle moves the view, or is a new one");
    auto const sitting{watch(pilot, 3.2, steady(5))};
    require(sitting.off < 0.01 && std::ranges::count_if(pilot.device.notes, [](std::string const &note){return note.starts_with("event=middle");}) == 2,
            "a steady hold away from the middle isn't a new one, or moves the view");
    require(pilot.device.last().starts_with("event=middle pitch=35.") || pilot.device.last().starts_with("event=middle pitch=34.9"), "the new middle is told as " + pilot.device.last());
    pilot.hold_for(1, 0, -5);
    require(std::abs(pilot.view() - looked(10)) < 0.1, std::format("from the new middle the view was {:+.2f}", pilot.view()));
  }
  // LEVEL is the middle at once, before the hold has settled and long after.
  for(double const after : {0.5, 3.0, 8.0}) {
    stepped_out pilot{40, geometry};
    pilot.hold_for(after, 0, 40);
    pilot.device.centre.level(pilot.device.now);
    pilot.hold_for(1.0 / 30, 0, 20);
    require(std::abs(pilot.view()) < 0.01, std::format("LEVEL left the view at {:+.2f}", pilot.view()));
    pilot.hold_for(0.5, 0, 10);
    require(std::abs(pilot.view() - looked(10)) < 0.1, std::format("half a second after LEVEL, {} s after stepping out, the view was {:+.2f}", after, pilot.view()));
  }
  // A pause while it settles starts it again. Slow frames settle too.
  {
    stepped_out pilot{10, geometry};
    pilot.hold_for(4, 0, 10);
    pilot.device.pause(5, false);
    auto const settling{watch(pilot, 4.8, steady(40))};
    require(settling.off < 0.01 && !pilot.device.last().starts_with("event=middle"), "a pause counts towards the hold's settling");
    pilot.hold_for(0.5, 0, 40);
    pilot.hold_for(0.5, 0, 30);
    require(std::abs(pilot.view() - looked(10)) < 0.1, std::format("after a pause the view was {:+.2f}", pilot.view()));
    auto slow{phone(TILT_LANDSCAPE_RIGHT)};
    slow.step = 0.25;
    slow.start(0, 40);
    for(int frame{0}; frame != 24; ++frame) slow.frame(held(0, 40), {.flying{true}});
    require(slow.last().starts_with("event=middle"), "four frames a second never settle the view");
    auto slowest{phone(TILT_LANDSCAPE_RIGHT)};
    slowest.start(0, 40);
    slowest.step = 1;
    for(int frame{0}; frame != 9; ++frame) slowest.frame(held(0, 40), {.flying{true}});
    require(slowest.last().starts_with("event=middle"), "a frame a second never settles the view");
  }
  // Nor do seconds without readings count, whether there was one before or a second of them.
  for(double const before : {0.0, 1.0}) {
    stepped_out pilot{10, geometry};
    pilot.hold_for(before, 0, 10);
    pilot.device.now += 10;
    pilot.hold_for(1.0 / 30, 0, 40);                                           // A centre due by then levels the view as it is taken.
    auto const after{watch(pilot, 4.8, steady(40))};
    require(after.off < 0.01 && !pilot.device.last().starts_with("event=middle"), "a time without readings counts towards the hold's settling");
    pilot.hold_for(0.5, 0, 40);
    require(pilot.device.last().starts_with("event=middle"), "the hold after a time without readings never settles");
  }
  // Nor does a sensor that has stopped, and gives its last sample again, whatever comes after it.
  {
    stepped_out pilot{10, geometry};
    pilot.hold_for(1, 0, 40);
    ios::motion_sample const last{ios::as_measured(held(0, 40), pilot.device.screen.orientation, pilot.device.quarters), pilot.device.now - pilot.device.behind};
    for(int frame{0}; frame != 60 * 6; ++frame) {
      pilot.device.now += 1.0 / 60;
      static_cast<void>(pilot.device.centre.read(last, pilot.device.screen, 1, pilot.device.now));
      pilot.device.centre.shown({.flying{true}}, pilot.device.now);
      require(pilot.device.centre.take_notes().empty(), "the same sample over and over settles the view");
    }
    auto const after{watch(pilot, 4.8, steady(60))};
    require(after.off < 0.01 && !pilot.device.last().starts_with("event=middle"), "a sensor that had stopped counts towards the hold's settling");
    pilot.hold_for(0.5, 0, 60);
    require(pilot.device.last().starts_with("event=middle"), "the hold never settles after the sensor had stopped");
  }
  // In an aircraft there is no middle; and a phone that passes its middle while paused is no nearer it afterwards.
  {
    auto aboard{phone(TILT_LANDSCAPE_RIGHT)};
    aboard.start(0, 40);
    for(int frame{0}; frame != 60 * 8; ++frame) aboard.frame(held(0, 40), {.flying{true}, .aboard{true}});
    require(!std::ranges::any_of(aboard.notes, [](std::string const &note){return note.starts_with("event=middle");}), "a flight in an aircraft has a middle");
    stepped_out pilot{40, geometry};
    pilot.hold_for(4.9, 0, 40);
    pilot.hold_for(0.5, 0, 10);
    for(int frame{0}; frame != 60; ++frame) pilot.device.frame(held(0, 40), {});
    auto const back{watch(pilot, 2, steady(10))};
    require(back.off < 0.01, std::format("having passed its middle in a pause, the phone moved the view by {:.1f}", back.off));
  }
}

void drag_checks() {
  /// A finger on the picture turns and looks by as much as it asks, alone, with the tilt and with keys, the way it moves; the
  /// tilt holds the view still while it drags, and moves it on from there afterwards
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const flat{[](double){return held(0, 40);}};
  for(double const sensitivity : {0.0, 1.0}) {
    std::string const with{sensitivity == 0 ? "with tilt off" : "with tilt"};
    steered_walk pilot{phone(TILT_LANDSCAPE_RIGHT), geometry};
    pilot.step_out(0, 40);
    // Right is what the camera shows to the right going to the left in the picture, up is higher.
    for(double const side : {1.0, -1.0}) {
      pilot.drag = {.by{.right{side * 30}}, .held{true}};
      double const turned{pilot.hold_for(1, flat, {}, false, 0, sensitivity)};
      require(std::abs(turned - side * 30) < 0.02, std::format("{}, a drag of {:+.0f} turned the pilot {:+.2f}", with, side * 30, turned));
      double const before{pilot.view()};
      pilot.drag = {.by{.up{side * 25}}, .held{true}};
      pilot.hold_for(1, flat, {}, false, 0, sensitivity);
      require(std::abs(pilot.view() - before - side * 25) < 0.02, std::format("{}, a drag of {:+.0f} up moved the view {:+.2f}", with, side * 25, pilot.view() - before));
    }
    // It stays where the finger left it, and goes no further than the view does.
    pilot.drag = {.by{.up{20 - pilot.view()}}, .held{false}};
    pilot.hold_for(3, flat, {}, false, 0, sensitivity);
    require(std::abs(pilot.view() - 20) < 0.05, std::format("{}, the view a finger left at 20 is at {:+.2f}", with, pilot.view()));
    pilot.drag = {.by{.up{500}}, .held{true}};
    pilot.dragged_up = 0;
    pilot.hold_for(0.1, flat, {}, false, 0, sensitivity);
    require(std::abs(pilot.dragged_up - 67.89) < 0.06, std::format("{}, a drag from 20 past the limit is said to look {:+.2f} up", with, pilot.dragged_up));
    pilot.drag = {.by{.up{-10}}, .held{true}};
    pilot.hold_for(0.1, flat, {}, false, 0, sensitivity);
    require(std::abs(pilot.view() - 77.89) < 0.05, std::format("{}, a finger back from the limit left the view at {:+.2f}", with, pilot.view()));
    // LEVEL levels what it did, at once, also under a finger that is still there, which goes on from level; and so it stays.
    for(bool const still_there : {false, true}) {
      pilot.level();
      pilot.drag = {.held{still_there}};
      pilot.dragged_up = 0;
      pilot.hold_for(0.05, flat, {}, false, 0, sensitivity);
      require(std::abs(pilot.view()) < 0.05 && pilot.dragged_up == 0, std::format("{}, LEVEL left a dragged view at {:+.2f}, or says that a finger levelled it", with, pilot.view()));
      pilot.hold_for(0.5, flat, {}, false, 0, sensitivity);
      require(std::abs(pilot.view()) < 0.05, std::format("{}, a view levelled went to {:+.2f}", with, pilot.view()));
      pilot.drag = {.by{.up{-35}}, .held{still_there}};
      pilot.hold_for(0.1, flat, {}, false, 0, sensitivity);
      require(std::abs(pilot.view() + 35) < 0.05, std::format("{}, a finger 35 down from level left the view at {:+.2f}", with, pilot.view()));
    }
    // A drag that comes with it starts from level.
    pilot.level();
    pilot.drag = {.by{.up{12}}, .held{false}};
    pilot.hold_for(0.5, flat, {}, false, 0, sensitivity);
    require(std::abs(pilot.view() - 12) < 0.05, std::format("{}, LEVEL and 12 up together left the view at {:+.2f}", with, pilot.view()));
    pilot.level();
    pilot.hold_for(0.5, flat, {}, false, 0, sensitivity);
    // The tilt turned on finds it level.
    pilot.hold_for(sensitivity > 0 ? 0 : 0.5, flat);
    require(std::abs(pilot.view()) < 0.05, std::format("{}, LEVEL left the tilt a view at {:+.2f}", with, pilot.view()));
  }
  // With tilt off LEVEL leaves a view that only keys have moved, also after a finger's that it has levelled; and any other new
  // centre leaves a finger's too.
  {
    steered_walk off{phone(TILT_LANDSCAPE_RIGHT), geometry};
    off.step_out(0, 40, 0);
    auto hold{[&](double const seconds, game::walking_keys const &keys = {}){off.hold_for(seconds, flat, keys, false, 0, 0);}};
    for(bool const after_finger : {false, true}) {
      if(after_finger) {
        off.drag.by.up = 40;
        hold(0.1);
      }
      off.level();
      hold(0.1);
      double const from{off.view()};
      require(!after_finger || std::abs(from) < 0.05, std::format("with tilt off, LEVEL left a finger's view at {:+.2f}", from));
      hold(0.5, {.up{true}});
      hold(0.1);
      double const raised{off.view()};
      off.level();
      hold(0.5);
      require(raised - from > 25 && std::abs(off.view() - raised) < 0.05, std::format("with tilt off, LEVEL moved a view keys had raised from {:+.2f} to {:+.2f}", raised, off.view()));
    }
    // Nor has a finger moved one that keys have at its limit by asking for more: LEVEL leaves it, and the tilt, once on, levels it.
    hold(3, {.up{true}});
    off.drag.by.up = 10;
    off.dragged_up = 0;
    hold(0.1);
    double const highest{off.view()};
    off.level();
    hold(0.1);
    require(highest > 87 && off.dragged_up == 0 && std::abs(off.view() - highest) < 0.05, std::format("with tilt off, LEVEL moved a view keys had at its limit from {:+.2f} to {:+.2f}", highest, off.view()));
    off.drag.by.up = 10;
    hold(0.1);
    off.hold_for(0.5, flat);
    require(std::abs(off.view()) < 0.05, std::format("the tilt went on at {:+.2f} from a view at its limit that a finger only pushed at", off.view()));
    // Another screen leaves a finger's view as it is.
    off.drag.by.up = -50;
    hold(0.1);
    double const lowered{off.view()};
    auto const centres{off.device.centre.taken()};
    std::swap(off.device.screen.width, off.device.screen.height);
    hold(0.5);
    require(off.device.centre.taken() == centres + 1 && std::abs(off.view() - lowered) < 0.05, std::format("with tilt off, another screen moved a finger's view from {:+.2f} to {:+.2f}", lowered, off.view()));
    // It waits through frames that take no time.
    off.level();
    for(int frame{0}; frame != 3; ++frame) {
      game::input_state input;
      auto const asked{off.steering.steer(input, {}, std::nullopt, off.device.centre.taken(), off.walk.pilot(), off.clock, false, {.levels{off.device.centre.levelled()}})};
      off.steering.took(asked, off.walk.update_frame(off.clock, input), off.walk.walked_freely());
    }
    require(std::abs(off.view() - lowered) < 0.05, "LEVEL levels the view in no time");
    hold(0.1);
    require(std::abs(off.view()) < 0.05, std::format("LEVEL that waited left the view at {:+.2f}", off.view()));
    // It levels the view while Ctrl looks around too; and what a key raises after that another screen has the tilt level, once that is on.
    off.drag.by.up = 18;
    hold(0.1);
    off.looking_around = true;
    off.level();
    hold(0.2);
    require(std::abs(off.view()) < 0.05, std::format("LEVEL left the view at {:+.2f} while Ctrl looked around", off.view()));
    off.looking_around = false;
    hold(0.2, {.up{true}});
    hold(0.1);
    std::swap(off.device.screen.width, off.device.screen.height);
    hold(0.2);
    require(off.view() > 10, std::format("a key after Ctrl left the view at {:+.2f}", off.view()));
    off.hold_for(0.5, flat);
    require(std::abs(off.view()) < 0.05, std::format("after LEVEL with Ctrl and another screen, the tilt held the view at {:+.2f}", off.view()));
  }
  // Pressed between two samples, a frame or three before the centre it takes, LEVEL levels the view at once all the same, whatever
  // moved it, and what a finger does from there stays.
  for(double const sensitivity : {0.0, 1.0}) {
    for(int const late : {1, 3}) {
      for(std::string const by : {"a finger", "a key", "the tilt"}) {
        if(sensitivity == 0 && by != "a finger") continue;                     // LEVEL leaves those.
        std::string const with{std::format("sensitivity {}, {} frames early, a view moved by {}", sensitivity, late, by)};
        steered_walk tapped{phone(TILT_LANDSCAPE_RIGHT), geometry};
        tapped.step_out(0, 40, sensitivity);
        double const back{by == "the tilt" ? 25.0 : 40.0};
        auto hold{[&](double const seconds, game::walking_keys const &keys = {}){tapped.hold_for(seconds, [&](double){return held(0, back);}, keys, false, 0, sensitivity);}};
        if(by == "a finger") tapped.drag = {.by{.up{20}}, .held{true}};
        hold(0.5, {.up{by == "a key"}});
        hold(0.1);
        require(tapped.view() > 19, std::format("{}: it is at {:+.2f}", with, tapped.view()));
        auto const centres{tapped.device.taken()};
        tapped.device.between = true;
        tapped.level();
        tapped.drag = {.by{.up{6}}, .held{true}};
        hold(late / 60.0);
        require(tapped.device.taken() == centres && std::abs(tapped.view() - 6) < 0.05, std::format("{}: LEVEL and 6 up left it at {:+.2f}", with, tapped.view()));
        tapped.device.between = false;
        hold(1.0 / 60);
        require(tapped.device.taken() == centres + 1 && std::abs(tapped.view() - 6) < 0.05, std::format("{}: the centre took it from 6 to {:+.2f}", with, tapped.view()));
        tapped.drag.held = false;
        hold(0.5);
        require(std::abs(tapped.view() - 6) < 0.05, std::format("{}: 6 up from LEVEL went to {:+.2f}", with, tapped.view()));
        // The next centre levels it again with the tilt, and leaves it without.
        std::swap(tapped.device.screen.width, tapped.device.screen.height);
        hold(0.5);
        require(std::abs(tapped.view() - (sensitivity > 0 ? 0 : 6)) < 0.05, std::format("{}: another screen left it at {:+.2f}", with, tapped.view()));
        if(sensitivity == 0) continue;
        // That was the last of the finger's: with tilt off since, only a key has moved the view, and LEVEL leaves it.
        auto still{[&](double const seconds, game::walking_keys const &keys = {}){tapped.hold_for(seconds, flat, keys, false, 0, 0);}};
        still(0.5, {.up{true}});
        still(0.1);
        double const raised{tapped.view()};
        tapped.level();
        still(0.1);
        require(raised > 25 && std::abs(tapped.view() - raised) < 0.05, std::format("{}: with tilt turned off LEVEL moved what a key raised from {:+.2f} to {:+.2f}", with, raised, tapped.view()));
      }
    }
  }
  // Pressed again as the first press's centre is taken, it levels the view again, whatever moved it between the two; and a pause so
  // long that its centre is never taken levels it too.
  for(std::string const what : {"a finger", "a key", "a pause"}) {
    steered_walk twice{phone(TILT_LANDSCAPE_RIGHT), geometry};
    twice.step_out(0, 40);
    twice.device.between = true;
    twice.level();
    if(what != "a key") twice.drag = {.by{.up{6}}, .held{false}};
    twice.hold_for(0.1, flat, {.up{what == "a key"}});
    require(twice.view() > 4, std::format("{} after LEVEL left the view at {:+.2f}", what, twice.view()));
    twice.device.between = false;
    if(what == "a pause") {
      twice.device.now += 120;
    } else {
      twice.level();
    }
    twice.hold_for(0.5, flat);
    require(std::abs(twice.view()) < 0.05 && (what != "a pause" || twice.device.last().contains("cause=long_pause")), std::format("LEVEL, {}, and then the next centre left the view at {:+.2f}", what, twice.view()));
  }
  // Pressed with nothing else, a view that has been level stays so.
  {
    steered_walk tapped{phone(TILT_LANDSCAPE_RIGHT), geometry};
    tapped.step_out(0, 40);
    tapped.hold_for(0.5, 0, 25);
    tapped.device.between = true;
    tapped.level();
    tapped.hold_for(1.0 / 60, 0, 25);
    require(std::abs(tapped.view()) < 0.05, std::format("LEVEL between two samples left the view at {:+.2f}", tapped.view()));
    tapped.device.between = false;
    tapped.hold_for(0.5, 0, 25);
    require(std::abs(tapped.view()) < 0.05, std::format("the centre after LEVEL left the view at {:+.2f}", tapped.view()));
    tapped.hold_for(0.5, 0, 10);
    require(std::abs(tapped.view() - looked(15)) < 0.1, std::format("tipped 15 degrees back from there the view was {:+.2f}", tapped.view()));
  }
  steered_walk pilot{phone(TILT_LANDSCAPE_RIGHT), geometry};
  pilot.step_out(0, 40);
  // Turning adds up.
  pilot.hold_for(1, 20, 40);
  double const tilted{pilot.hold_for(1, 20, 40)};
  pilot.drag = {.by{.right{-50}}, .held{true}};
  double const both{pilot.hold_for(1, 20, 40)};
  require(tilted > 30 && std::abs(both - tilted + 50) < 0.5, std::format("a tilt that turns {:+.1f} and a drag of -50 together turned {:+.1f}", tilted, both));
  // Up and down the finger has it while it drags, however the device tips, and then the tilt adds its change since.
  pilot.drag = {.by{.up{10}}, .held{true}};
  pilot.hold_for(0.5, 0, 40);
  pilot.hold_for(1, 0, 20);
  require(std::abs(pilot.view() - 10) < 0.05, std::format("tipped back under a finger the view went to {:+.2f}", pilot.view()));
  pilot.drag.held = false;
  pilot.hold_for(1, 0, 20);
  require(std::abs(pilot.view() - 10) < 0.05, std::format("as the finger lifted the view went to {:+.2f}", pilot.view()));
  pilot.hold_for(1, 0, 10);
  require(std::abs(pilot.view() - 30) < 0.1, std::format("tipped 10 degrees further back the view was {:+.2f}, not 20 more", pilot.view()));
  // Before the hold has settled a drag looks too, from level.
  steered_walk fresh{phone(TILT_LANDSCAPE_RIGHT), geometry};
  fresh.device.start(0, 40);
  fresh.device.frame(held(0, 40), {.flying{true}, .stepped_out{true}});
  fresh.drag = {.by{.up{15}}, .held{false}};
  fresh.hold_for(8, 0, 40);
  require(std::abs(fresh.view() - 15) < 0.05, std::format("a view dragged as the hold settled went to {:+.2f}", fresh.view()));
  // A drag asked of frames that take no time, as the first of a flight does, moves the view once they do, by as much once.
  steered_walk waiting{phone(TILT_LANDSCAPE_RIGHT), geometry};
  waiting.step_out(0, 40);
  for(bool const centred : {true, false}) {
    double const height{centred ? 0 : waiting.view()};
    if(centred) waiting.device.centre.level(waiting.device.now);
    waiting.drag = {.by{.up{12}}, .held{true}};
    for(int frame{0}; frame != 5; ++frame) {
      waiting.drag.levels = waiting.device.centre.levelled();
      auto const tilt{waiting.device.frame(held(0, 40), {.flying{true}})};
      game::input_state input;
      auto const asked{waiting.steering.steer(input, {}, tilt, waiting.device.centre.taken(), waiting.walk.pilot(), waiting.clock, false, waiting.drag)};
      require(waiting.steering.took(asked, waiting.walk.update_frame(waiting.clock, input), waiting.walk.walked_freely()).dragged.up == 0, "a drag moves the view in no time");
    }
    waiting.hold_for(0.5, 0, 40);
    require(std::abs(waiting.view() - height - 12) < 0.05, std::format("a drag of 12 that waited moved the view from {:+.2f} to {:+.2f}", height, waiting.view()));
  }
  // More than half a turn at once, as after a frame that took long, still turns the pilot to where the finger asks.
  for(double const far : {170.0, 270.0, -270.0, 180.0}) {
    waiting.drag = {.by{.right{far}}, .held{false}};
    double const turned{waiting.hold_for(0.1, 0, 40)};
    require(std::abs(std::remainder(turned - far, 360.0)) < 0.02, std::format("a drag of {:+.0f} at once turned the pilot {:+.2f}", far, turned));
  }
  // A reading missed under a finger at rest leaves the view where the finger did.
  waiting.drag = {.by{.up{20 - waiting.view()}}, .held{true}};
  waiting.hold_for(0.2, 0, 40);
  waiting.hold_for(1.0 / 60, flat, {}, false, 0, 0);
  waiting.hold_for(0.2, 0, 40);
  require(std::abs(waiting.view() - 20) < 0.05, std::format("a reading missed under a finger took the view from 20 to {:+.2f}", waiting.view()));
  // So does one missed under a finger that only turns, the view level, however the device tips meanwhile.
  steered_walk turning{phone(TILT_LANDSCAPE_RIGHT), geometry};
  turning.step_out(0, 40);
  turning.drag = {.by{.right{5}}, .held{true}};
  turning.hold_for(0.2, 0, 40);
  turning.drag = {.held{true}};
  turning.hold_for(1.0 / 60, [](double){return held(0, 50);}, {}, false, 0, 0);
  turning.hold_for(0.5, 0, 50);
  require(std::abs(turning.view()) < 0.05, std::format("a reading missed under a finger that turned took the view from level to {:+.2f}", turning.view()));
  turning.drag = {};
  turning.hold_for(0.5, 0, 55);
  require(std::abs(turning.view() + 10) < 0.1, std::format("tipped 5 degrees forward after that the view was {:+.2f}, not 10 down", turning.view()));
  // LEVEL levels the view under a finger at rest while no tilt is measured too, and the tilt then finds it so.
  waiting.hold_for(0.2, flat, {}, false, 0, 0);
  waiting.level();
  waiting.hold_for(0.2, flat, {}, false, 0, 0);
  require(std::abs(waiting.view()) < 0.05, std::format("LEVEL with no tilt measured left the view under a finger at {:+.2f}", waiting.view()));
  waiting.hold_for(0.5, 0, 40);
  require(std::abs(waiting.view()) < 0.05, std::format("LEVEL under a finger at rest left the view at {:+.2f}", waiting.view()));
  // A key that looks goes before the finger, one that turns adds up with it, and Ctrl's looking around takes neither.
  double const looking{fresh.view()};
  fresh.drag = {.by{.right{10}, .up{40}}, .held{true}};
  double const with_key{fresh.hold_for(0.1, flat, {.up{true}})};
  fresh.drag = {};
  fresh.hold_for(0.5, flat);
  require(std::abs(with_key - 10) < 0.05 && std::abs(fresh.view() - looking - 6) < 1.1, std::format("a key and a finger moved the view by {:+.2f}", fresh.view() - looking));
  fresh.looking_around = true;
  fresh.drag = {.by{.right{10}, .up{10}}, .held{true}};
  double const from{fresh.view()};
  require(fresh.hold_for(0.1, flat) == 0 && std::abs(fresh.view() - from) < 0.01, "a finger turns the pilot while Ctrl looks around");
}

void no_time_checks() {
  /// A frame that takes no time leaves nothing behind, whatever was asked of it: what the menu or a fold then took back, too
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const flat{[](double){return held(0, 40);}};
  // A view dragged up in such a frame while no tilt was measured, and let go of: the tilt then finds the view as it was.
  steered_walk pilot{phone(TILT_LANDSCAPE_RIGHT), geometry};
  pilot.step_out(0, 40);
  pilot.hold_for(0.1, 0, 40);
  pilot.hold_for(0.1, flat, {}, false, 0, 0);
  game::input_state input;
  auto const asked{pilot.steering.steer(input, {}, std::nullopt, pilot.device.centre.taken(), pilot.walk.pilot(), pilot.clock, false, {.by{.up{12}}, .held{true}, .levels{pilot.device.centre.levelled()}})};
  double const seconds{pilot.walk.update_frame(pilot.clock, input)};
  require(asked.dragged.up == 12 && seconds == 0, "the drag wasn't one of a frame of no time");
  pilot.steering.took(asked, seconds, pilot.walk.walked_freely());
  pilot.hold_for(0.1, 0, 20);
  require(std::abs(pilot.view() - looked(20)) < 0.1, std::format("after a drag that was let go of the tilt looked to {:+.2f}, not {:+.2f}", pilot.view(), looked(20)));
  // Whatever is asked, made up at random but the same in every run: a pilot whose frames have such ones between them goes the
  // same way as one whose frames don't.
  std::uint64_t state{285};
  auto const random{[&](double const least, double const most){
    state = state * 6'364'136'223'846'793'005u + 1'442'695'040'888'963'407u;
    return least + (most - least) * static_cast<double>(state >> 11) / 9'007'199'254'740'992.0;
  }};
  auto const one_in{[&](int const many){return random(0, many) < 1;}};
  struct asking {
    std::optional<ios::tilt_reading> tilt;
    game::walking_keys keys;
    ios::walking_drag drag;
    unsigned int centres{0};
    bool looking_around{false};
  };
  auto const another{[&](asking next){
    if(one_in(20)) next.keys = {.left{one_in(4)}, .right{one_in(4)}, .up{one_in(4)}, .down{one_in(4)}};
    if(one_in(30)) next.looking_around = !next.looking_around;
    if(one_in(20)) next.drag.held = !next.drag.held;
    next.drag.by = one_in(3) ? ios::view_drag{.right{random(-20, 20)}, .up{random(-20, 20)}} : ios::view_drag{};
    if(one_in(40)) ++next.drag.levels;
    if(one_in(40)) ++next.centres;
    if(one_in(20)) {
      if(one_in(3)) next.tilt = one_in(2) ? std::nullopt : std::optional{ios::tilt_reading{.measured{false}}};
      else next.tilt = ios::tilt_reading{.looks{!one_in(3)}};
    }
    if(next.tilt && next.tilt->measured) {
      next.tilt->deflection.pitch = radians(random(-40, 40));
      next.tilt->walk.tilt = next.tilt->walk.lean = radians(random(-30, 30));
    }
    return next;
  }};
  for(int run{0}; run != 200; ++run) {
    ios::walking_steering plain;
    ios::walking_steering broken;
    game::person_state walker;
    asking now;
    for(int frame{0}; frame != 300; ++frame) {
      double const at{frame / 60.0};
      auto const next{another(now)};
      while(one_in(3)) {
        // Of a moment before the next, with anything asked but more centres and LEVELs than there have been by then.
        auto between{another(now)};
        between.drag.levels = std::min(between.drag.levels, next.drag.levels);
        between.centres = std::min(between.centres, next.centres);
        game::input_state idle;
        auto const none{broken.took(broken.steer(idle, between.keys, between.tilt, between.centres, walker, at, between.looking_around, between.drag), 0, true)};
        require(!none.by_key && !none.by_tilt && none.dragged.right == 0 && none.dragged.up == 0, "something turned the pilot in no time");
      }
      now = next;
      std::array<game::input_state, 2> asks;
      std::array<ios::walking_turned, 2> turned;
      for(auto const which : {0, 1}) {
        auto &steering{which == 0 ? plain : broken};
        auto &input{asks[static_cast<std::size_t>(which)]};
        turned[static_cast<std::size_t>(which)] = steering.took(steering.steer(input, now.keys, now.tilt, now.centres, walker, at, now.looking_around, now.drag), 1 / 60.0, true);
      }
      auto const &[one, other]{asks};
      require(one.look_pitch == other.look_pitch && one.look_yaw == other.look_yaw && one.stick.roll == other.stick.roll && one.stick.pitch == other.stick.pitch &&
              turned[0].dragged.up == turned[1].dragged.up && turned[0].by_tilt == turned[1].by_tilt,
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
  /// The hint shows until five walks have lasted, and on none once either way has turned the view far enough
  ios::walking_hint seen{0};
  require(!seen.shows(), "a hint shows before a walk");
  for(unsigned int walk{1}; walk <= 5; ++walk) {
    // One that ends at once, as beside an aircraft that the pilot climbs into, shows it but doesn't count.
    require(!seen.frame(0.1, true, 0, 0) && seen.shows() && !seen.frame(0.1, false, 0, 0) && seen.walks_seen() == walk - 1, "a walk that ended at once counts");
    require(!seen.frame(0, true, 0, 0) && seen.shows() && !seen.frame(1.9, false, 0, 0), std::format("the hint doesn't show on walk {}", walk));
    require(seen.frame(0.2, false, 0, 0) && seen.walks_seen() == walk, std::format("walk {} doesn't count", walk));
    for(int frame{0}; frame != 100; ++frame) require(!seen.frame(0.1, false, 0.07, 0.07) && seen.shows(), "half as far each way ends the hint");
  }
  require(!seen.frame(1, true, 0, 0) && !seen.shows() && !seen.frame(5, false, 0, 0) && seen.walks_seen() == 5, "the hint shows a sixth time");
  for(bool const by_tilt : {false, true}) {
    ios::walking_hint learnt{1};
    learnt.frame(0, true, 0, 0);
    require(!learnt.frame(1, false, by_tilt ? 0 : 14, by_tilt ? 14 : 0) && learnt.shows(), "a little turn ends the hint");
    require(learnt.frame(0.1, false, by_tilt ? 0 : 2, by_tilt ? 2 : 0) && !learnt.shows() && learnt.walks_seen() == ios::walking_hint::walks, "a turn doesn't end the hint for good");
    require(!learnt.frame(9, true, 0, 0) && !learnt.shows(), "the hint is back on the next walk");
  }
  ios::walking_hint last{4};
  last.frame(0, true, 0, 0);
  require(last.frame(3, false, 0, 0) && last.shows() && last.frame(1, false, 20, 0) && !last.shows(), "a turn on the last walk doesn't end the hint");
}

// How a hand tilts the device to the right, and comes back.
struct way {
  char const *name;
  hold change;
};

void two_ways_checks() {
  /// On foot, the screen turned like a wheel, its right side pushed away, or both turn the pilot right in every hold, upright,
  /// leaning back, nearly flat, over the face of a player lying down and lying on their side: at one rate for as long as they
  /// are held, half a turn and more, and not at all once the device is back where it began
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  hold const wheel{0, 0, 20};
  hold const push{0, 0, 0, 25};
  // As the owner's hands push, leaning the device by a tenth of it too.
  hold const pushed{0, 0, 2.5, 25};
  hold const mixed{0, 0, 10, 12};
  struct holding {
    hold start;
    std::vector<way> ways;
  };
  std::vector<holding> const holds{
    // Exactly upright a push alone doesn't lean the device, nor exactly flat does a wheel's turn alone: see below.
    {{0, 0, 0}, {{"wheel", wheel}, {"mixed", mixed}}},
    {{0, 4, 0}, {{"wheel", wheel}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 8, 0}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 24, 0}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 45, 0}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 60, 0}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 75, 0}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 90, 0}, {{"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    // Tipped past upright, towards the player.
    {{0, -10, 0}, {{"wheel", wheel}, {"mixed", mixed}}},
    // Lying on their back, the screen over their face.
    {{0, -45, 0}, {{"wheel", wheel}, {"push", push}}},
    {{0, -62, 0}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, -85, 0}, {{"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    // Lying on either side, LEVEL pressed.
    {{0, 0, 90}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 20, 85}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, 20, -85}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
    {{0, -20, -75}, {{"wheel", wheel}, {"push", push}, {"pushed", pushed}, {"mixed", mixed}}},
  };
  double slowest{90};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(bool const unfolded : {false, true}) {
      auto const device{unfolded ? duo(orientation) : phone(orientation)};
      for(auto const &[start, ways] : holds) {
        for(auto const &[name, change] : ways) {
          for(double const side : {1.0, -1.0}) {
            auto const what{std::format("held {:.0f} back and {:.0f} round, {}, {}, {} to the {}: ", start.back, start.roll, orientation == TILT_LANDSCAPE_LEFT ? "left" : "right", unfolded,
                                        name, side > 0 ? "right" : "left")};
            tilting hand{device, start, geometry};
            hold const there{0, 0, side * change.roll, side * change.push};
            hold const tilted{start.facing, start.back, start.roll + there.roll, there.push};
            hand.follow(moving(start, there, 0.4), 0.6);
            require(hand.turned * side >= 0, what + std::format("turned the pilot {:+.2f} at first", hand.turned));
            auto const still{moving(tilted, {}, 1)};
            double const first{hand.follow(still, 1) * side};
            hand.follow(still, 11);
            double const last{hand.follow(still, 1) * side};
            slowest = std::min(slowest, first);
            require(first > 14 && std::abs(last - first) < 0.2, what + std::format("turned the pilot {:+.2f} degrees in a second, and later {:+.2f}", first, last));
            require(hand.turned * side > 180, what + std::format("held, it turned the pilot only {:+.1f}", hand.turned));
            auto const back{moving(tilted, {0, 0, -there.roll, -there.push}, 0.4)};
            require(hand.follow(back, 0.6) * side >= 0, what + "it turned the pilot back as it was let go");
            double const after{hand.follow(moving(start, {}, 1), 5)};
            require(after == 0, what + std::format("back where it began, the device turned the pilot {:+.2f}", after));
          }
        }
      }
    }
  }
  std::cout << std::format("on foot, a tilt to a side held turns the pilot in every hold, {:.1f} degrees a second at the slowest\n", slowest);
  // Turned like a wheel within half a second, up to a quarter, however far back or over the face the screen is held, clockwise
  // never turns the pilot left, nor the other way round; and more than 10 degrees from flat, and as wide as 40 degrees, it
  // turns them.
  for(int back{-90}; back <= 90; back += 3) {
    for(int wheel_turn{10}; wheel_turn <= 90; wheel_turn += 10) {
      for(int const side : {1, -1}) {
        tilting hand{phone(TILT_LANDSCAPE_RIGHT), {0, static_cast<double>(back), 0}, geometry};
        double const turned{hand.follow(moving({0, static_cast<double>(back), 0}, {0, 0, static_cast<double>(side * wheel_turn)}, 0.5), 3) * side};
        require(turned >= 0 && (turned > 10 || wheel_turn < 40 || std::abs(back) > 80),
                std::format("held {} back, turned {:+} degrees like a wheel, the pilot turned {:+.1f} degrees that way", back, side * wheel_turn, turned));
      }
    }
  }
  // Nor does a side pushed away, however far, but from a few degrees past upright to where the screen is over the face.
  for(int back{-90}; back <= 90; back += 3) {
    if(back > -24 && back < 0) continue;
    for(int push{10}; push <= 80; push += 10) {
      for(int const side : {1, -1}) {
        tilting hand{phone(TILT_LANDSCAPE_RIGHT), {0, static_cast<double>(back), 0}, geometry};
        double const turned{hand.follow(moving({0, static_cast<double>(back), 0}, {0, 0, 0, static_cast<double>(side * push)}, 0.5), 3) * side};
        require(turned >= 0 && tilt_walk_turn(hand.last.tilt, 1) * side >= 0, std::format("held {} back, its side pushed {:+} degrees away, the pilot turned {:+.1f} degrees that way", back, side * push, turned));
      }
    }
  }
  // From 50 to 75 degrees past upright, a side pushed 25 degrees away and held doesn't turn the pilot the other way if the
  // player then turns round, either way, though it may stop; and back at its rest, the tilt starts afresh. Nearer upright a
  // wider push may, as the README says.
  for(double const back : {-50.0, -62.0, -75.0}) {
    for(double const side : {1.0, -1.0}) {
      for(double const round : {30.0, -30.0}) {
        tilting hand{phone(TILT_LANDSCAPE_RIGHT), {0, back, 0}, geometry};
        hold const pushed{0, back, 0, side * 25};
        hand.follow(moving({0, back, 0}, {0, 0, 0, pushed.push}, 0.4), 1);
        double const alone{hand.turned * side};
        double const along{hand.follow(moving(pushed, {round, 0, 0}, 0.5), 3) * side};
        require(alone > 10 && along >= 0, std::format("held {:.0f} back, pushed to one side the pilot turned {:+.1f} that way, and turning round by {:+.0f} then {:+.1f}", back, alone, round, along));
        hold const turned{round, back, 0, pushed.push};
        hand.follow(moving(turned, {0, 0, 0, -pushed.push}, 0.4), 12);
        double const other{hand.follow(moving({round, back, 0}, {0, 0, 0, -pushed.push}, 0.4), 1) * side};
        require(other < -10, std::format("held {:.0f} back, a push the other way after it turned the pilot {:+.1f}", back, other));
      }
    }
  }
  // The owner's hold and tilt of the play this is for, made up: nearly upright, pushing one side away and then the other, with
  // a tenth as much lean. In no frame do the lean and the swing work against each other, and the pilot goes the way of the push.
  for(double const back : {4.0, 8.0, 16.0, 24.0}) {
    tilting hand{duo(TILT_LANDSCAPE_RIGHT), {0, back, 0}, geometry};
    double right{0};
    double left{0};
    for(int frame{1}; frame <= 60 * 60; ++frame) {
      auto const swinging{[&](double const seconds){
        double const swing{std::sin(2 * pi * seconds / 5) * (30 + 20 * std::sin(2 * pi * seconds / 17))};
        return hold{0, back + 4 * std::sin(2 * pi * seconds / 7), 0.1 * swing, swing};
      }};
      double const seconds{frame / 60.0};
      double const before{hand.turned};
      hand.frame(swinging, seconds);
      double const step{hand.turned - before};
      (step > 0 ? right : left) += std::abs(step);
      require(hand.last.lean * (hand.last.tilt - hand.last.lean) >= 0, std::format("held {:.0f} back, the lean and the swing were against each other at {:.2f} s", back, seconds));
      double const pushed_to{swinging(seconds - 0.1).push};
      require(step * pushed_to >= 0 || std::abs(pushed_to) < 6, std::format("held {:.0f} back, pushed {:+.1f} the pilot turned {:+.2f}", back, pushed_to, step));
    }
    require(right > 300 && left > 300, std::format("held {:.0f} back, a minute of pushes turned the pilot {:.0f} right and {:.0f} left", back, right, left));
  }
}

void turning_round_checks() {
  /// A player who turns round with the device, sits in a car's bend or drifts turns nothing, in any hold, and tilts as well
  /// after it; nor does a hand that shakes; and a small lean gives at most a gentle turn, however far the device swung
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  hold const starts[]{{0, 0, 0}, {0, 5, 0}, {0, 12, 0}, {0, 40, 0}, {0, 75, 0}, {0, 90, 0}, {0, -10, 0}, {0, -60, 0}, {0, 20, 85}, {0, 5, 3}, {0, 12, -3}};
  double most_shaken{0};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    auto const device{duo(orientation)};
    for(auto const &start : starts) {
      auto const what{std::format("held {:.0f} back and {:.0f} round, {}: ", start.back, start.roll, orientation == TILT_LANDSCAPE_LEFT ? "left" : "right")};
      // Those a few degrees off level rest so, with no LEVEL.
      bool const leaning{std::abs(start.roll) > 0 && std::abs(start.roll) < 10};
      hold const first{0, start.back, leaning ? 0 : start.roll};
      auto const settle{[&](tilting &hand){
        if(leaning) hand.follow(moving(first, {0, 0, start.roll}, 0.5), 3);
      }};
      for(double const side : {1.0, -1.0}) {
        // In a chair, and in a car's bend.
        for(auto const &[turn, over] : {std::pair{20.0, 0.5}, {90.0, 1.0}, {180.0, 2.0}, {90.0, 6.0}, {270.0, 60.0}}) {
          tilting hand{device, first, geometry};
          settle(hand);
          double const swung{hand.swung};
          hand.follow(moving(start, {side * turn, 0, 0}, over), over + 5);
          require(hand.turned == 0, what + std::format("turned round by {:+.0f} over {} s, the pilot turned {:+.2f}", side * turn, over, hand.turned));
          require(std::abs(hand.swung - swung - side * turn) < 0.5, what + std::format("turned round by {:+.0f}, the device measured {:+.2f}", side * turn, hand.swung - swung));
          hold const now{side * turn, start.back, start.roll};
          hand.follow(moving(now, {0, 0, side * 15, side * 15}, 0.4), 3);
          require(hand.turned * side > 60, what + std::format("tilted after turning round, the pilot turned {:+.2f}", hand.turned));
        }
      }
      // Turned round and then held another way, with a lean that alone turns nothing.
      for(double const side : {1.0, -1.0}) {
        for(double const turn : {25.0, -25.0}) {
          if(start.back != 40) continue;
          tilting hand{device, start, geometry};
          hand.follow(moving(start, {turn, 0, 0}, 0.5), 1.5);
          hand.follow(moving({turn, start.back, 0}, {0, -30, side * 3.5}, 0.5), 4);
          require(hand.turned == 0, what + std::format("turned round by {:+.0f}, then held nearly upright leaning {:+.1f}, the pilot turned {:+.1f}", turn, side * 3.5, hand.turned));
        }
      }
      // Tremor of about a degree about every axis at once, as the shaky hand's, with drift under it, half a minute each.
      for(double const phase : {0.0, 0.9, 2.0, 3.7}) {
        tilting shaky{device, first, geometry};
        settle(shaky);
        auto const shake{[](double const seconds, double const hertz, double const at){
          return 0.6 * std::sin(2 * pi * hertz * seconds + at) + 0.5 * std::sin(2 * pi * (hertz + 2.1) * seconds + 2 * at);
        }};
        shaky.follow([&](double const seconds){
          return hold{start.facing + shake(seconds, 9.1, phase) + 0.3 * seconds, start.back + shake(seconds, 8.7, 1.2), start.roll + shake(seconds, 8.3, 2.1 * phase)};
        }, 30);
        most_shaken = std::max(most_shaken, shaky.furthest);
      }
    }
    // A side pushed away with less and more lean, upright: 2 degrees of lean turn nothing and 3 gently, however far it is pushed.
    for(double const side : {1.0, -1.0}) {
      for(double const push : {20.0, 32.0, 45.0, 57.0, 80.0}) {
        double before{-1};
        for(auto const &[lean, slowest, fastest] : {std::array{0.0, 0.0, 0.0}, {2.0, 0.0, 0.0}, {3.0, 24.0, 30.0}, {4.0, 47.0, 55.0}, {5.0, 66.0, 73.0}}) {
          tilting hand{device, {0, 0, 0}, geometry};
          hand.follow(moving({0, 0, 0}, {-side * push, 0, side * lean}, 0.5), 2);
          double const rate{hand.follow(moving({-side * push, 0, side * lean}, {}, 1), 1) * side};
          require(rate >= slowest && rate <= fastest && rate >= before, std::format("a lean of {:.0f} with a swing of {:.0f} turned the pilot {:+.1f} degrees a second", lean, push, rate));
          before = rate;
        }
      }
      // The same straight on to the other side, and back and forth, slowly or fast, turns the pilot there about as fast.
      for(double const push : {20.0, 32.0, 45.0, 57.0, 80.0}) {
        for(double const lean : {3.0, 4.0, 5.0}) {
          for(double const over : {0.25, 0.5, 0.8}) {
            tilting hand{device, {0, 0, 0}, geometry};
            hand.follow(moving({0, 0, 0}, {-side * push, 0, side * lean}, over), 3);
            double const one{hand.follow(moving({-side * push, 0, side * lean}, {}, 1), 1) * side};
            double at{side};
            for(double const held_for : {2.0, 0.4, 0.2, 0.3, 0.1, 0.3, 0.2, 0.4, 0.3, 0.2, 0.1, 0.3, 0.2, 0.4, 0.3, 2.0}) {
              hand.follow(moving({-at * push, 0, at * lean}, {2 * at * push, 0, -2 * at * lean}, over), over + held_for);
              at = -at;
              double const other{hand.follow(moving({-at * push, 0, at * lean}, {}, 1), 1) * at};
              require(one > 20 && std::abs(other - one) < 5,
                      std::format("a lean of {:.0f} with a swing of {:.0f} over {} s turned the pilot {:+.1f} degrees a second, and then to the other side {:+.1f}", lean, push, over, one, other));
            }
          }
        }
      }
      // A push that turned the pilot, brought back to level and a little past it, leaning the device 3 degrees to the other side, hardly turns them back.
      for(double const back : {5.0, 10.0, 20.0, 30.0}) {
        for(double const push : {15.0, 25.0, 40.0}) {
          for(double const leaning : {0.1, 0.15}) {
            for(double const over : {0.2, 0.35, 0.6, 1.0}) {
              for(double const held_for : {0.5, 2.0}) {
                for(double const past : {0.0, 5.0}) {
                  if(past > 0 && back < 10) continue;
                  tilting hand{device, {0, back, 0}, geometry};
                  hand.follow(moving({0, back, 0}, {0, 0, side * leaning * push, side * push}, 0.4), 0.4 + held_for);
                  if(hand.turned * side < 1) continue;
                  auto const home{moving({0, back, side * leaning * push, side * push}, {0, 0, side * (-3 - leaning * push), side * (-past - push)}, over)};
                  hand.follow(home, over);
                  auto const still{moving({0, back, side * -3, side * -past}, {}, 1)};
                  hand.follow(still, 1);
                  double const rate{hand.follow(still, 1) * -side};
                  require(std::abs(rate) < 10, std::format("held {:.0f} back, a push of {:.0f} leaning {:.2f} of that, held {} s and brought back over {} s to {:.0f} past level, turned the pilot {:.1f} degrees a second the other way", back, push, leaning, held_for, over, past, rate));
                }
              }
            }
          }
        }
      }
      // A wide push let part of the way back turns the pilot as a push that far does.
      for(double const push : {30.0, 40.0, 50.0}) {
        for(double const back_to : {15.0, 20.0, 25.0}) {
          auto const pushed{[&](double const first){
            tilting hand{device, {0, 10, 0}, geometry};
            hand.follow(moving({0, 10, 0}, {0, 0, side * 0.1 * first, side * first}, 0.5), 1.5);
            hand.follow(moving({0, 10, side * 0.1 * first, side * first}, {0, 0, side * 0.1 * (back_to - first), side * (back_to - first)}, 0.5), 2);
            return hand.follow(moving({0, 10, side * 0.1 * back_to, side * back_to}, {}, 1), 1) * side;
          }};
          double const straight{pushed(back_to)};
          double const eased{pushed(push)};
          require(straight > 45 && std::abs(eased - straight) < 5, std::format("pushed {:.0f} and let back to {:.0f}, the pilot turned {:+.1f} degrees a second, not {:+.1f}", push, back_to, eased, straight));
        }
      }
      // Turned round, by little or much, either way, and a second later held with a lean that alone turns nothing.
      for(double const turn : {-90.0, -40.0, -25.0, -19.0, -15.0, -10.0, 10.0, 15.0, 19.0, 25.0, 40.0, 90.0}) {
        for(double const lean : {2.5, 3.5, 4.5}) {
          tilting hand{device, {0, 10, 0}, geometry};
          hand.follow(moving({0, 10, 0}, {turn, 0, 0}, 0.5), 1.5);
          hand.follow(moving({turn, 10, 0}, {0, 0, side * lean}, 0.3), 4);
          require(hand.turned == 0, std::format("turned round by {:+.0f}, then leaning {:+.1f}, the pilot turned {:+.1f}", turn, side * lean, hand.turned));
        }
        // Nor does it after turning round with the phone already leaning a little, over the face or not.
        for(auto const &[back, more] : {std::pair{10.0, 2.5}, {-24.0, 6.8}, {-45.0, 6.8}, {-62.0, 6.8}}) {
          auto const leaned{[&](double const round){
            tilting hand{device, {0, back, 0}, geometry};
            hand.follow([&](double const seconds){return hold{round * std::clamp(seconds, 0.0, 1.0), back, side * 1.2 * std::clamp(seconds * 10, 0.0, 1.0)};}, back > 0 ? 2 : 4);
            return hand.follow(moving({round, back, side * 1.2}, {0, 0, side * more}, 0.3), 5);
          }};
          double const still{leaned(0)};
          double const after{leaned(turn)};
          require(std::abs(after - still) < 5, std::format("held {:.0f} back and leaning {:+.1f}, turning round by {:+.0f} first made {:+.1f} of a turn of {:+.1f}", back, side * (1.2 + more), turn, after, still));
        }
      }
    }
  }
  std::cout << std::format("a tremor of a degree with drift under it turns the pilot {:.2f} degrees at most", most_shaken) << std::endl;
  require(most_shaken < 0.5, "a tremor turned the pilot");
}

void slow_over_face_checks() {
  /// Over the face, where only the swing tells a wheel's turn from a push, a tilt of 30 degrees over up to a second, or of 45
  /// over up to 3, turns the pilot its way; and a slower one, over up to 6, hardly turns them the other
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(double const back : {-80.0, -70.0, -62.0, -50.0, -38.0, -34.0, -30.0, -24.0}) {
      for(bool const wheel : {true, false}) {
        for(double const side : {1.0, -1.0}) {
          for(auto const &[far, soon] : {std::pair{30.0, 1.0}, {45.0, 3.0}}) {
            for(double const over : {0.5, 1.0, 2.0, 3.0, 4.0, 6.0}) {
              hold const start{0, back, 0};
              hold const there{0, back, wheel ? side * far : 0, wheel ? 0 : side * far};
              tilting hand{phone(orientation), start, geometry};
              hand.follow(moving(start, {0, 0, there.roll, there.push}, over), over + 1);
              double const rate{hand.follow(moving(there, {}, 1), 1) * side};
              require(rate > (over <= soon ? 10 : -3), std::format("held {:.0f} back, {} by {:+.0f} over {} s turned the pilot {:+.1f} degrees a second", back, wheel ? "turned" : "pushed", side * far, over, rate));
            }
          }
        }
      }
    }
  }
}

void swing_checks() {
  /// The swing about the vertical is measured whichever way the device is held; a new centre, the screen turning over or a time
  /// without readings starts it afresh; and what isn't measured, or isn't a number, tilts nothing
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  double const infinity{std::numeric_limits<double>::infinity()};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    // Pushed away and held, the swing strengthens the lean until LEVEL and the like, from which the hold is straight, or its
    // lean alone counts; and letting go then turns nobody back.
    for(std::string const what : {"LEVEL", "stepping out", "the screen turning over", "a pause", "two seconds without readings"}) {
      hold const start{0, 8, 0};
      hold const there{0, 8, 2, 25};
      tilting hand{phone(orientation), start, geometry};
      hand.follow(moving(start, {0, 0, there.roll, there.push}, 0.4), 1);
      auto const still{moving(there, {}, 1)};
      require(hand.follow(still, 1) > 30 && hand.last.tilt > hand.last.lean + radians(5), "a push nearly upright doesn't turn the pilot before " + what);
      if(what == "LEVEL") hand.device.centre.level(hand.device.now);
      if(what == "stepping out") hand.frame(still, 0, {.flying{true}, .stepped_out{true}});
      if(what == "the screen turning over") hand.device.screen.orientation = orientation == TILT_LANDSCAPE_LEFT ? TILT_LANDSCAPE_RIGHT : TILT_LANDSCAPE_LEFT;
      if(what == "a pause") {
        hand.frame(still, 0, {});
        hand.device.now += 30;
      }
      if(what == "two seconds without readings") hand.device.now += 2;
      hand.frame(still, 0);
      hand.frame(still, 0);
      require(hand.last.tilt == hand.last.lean, "the swing went on after " + what);
      if(what == "the screen turning over") continue;
      hand.follow(still, 3);
      double const before{hand.turned};
      hand.follow(moving(there, {0, 0, -there.roll, -there.push}, 0.4), 3);
      if(what != "LEVEL") require(hand.turned - before >= 0 && hand.turned - before < 1, std::format("let go after {}, the pilot turned {:+.2f}", what, hand.turned - before));
    }
  }
  // Through a frame that comes late a push held goes on as it was, though its lean alone turns nothing.
  for(double const late : {0.3, 0.9}) {
    hold const start{0, 10, 0};
    hold const there{0, 10, 0, 25};
    tilting hand{phone(TILT_LANDSCAPE_RIGHT), start, geometry};
    hand.follow(moving(start, {0, 0, 0, 25}, 0.4), 1);
    auto const still{moving(there, {}, 1)};
    double const before{hand.follow(still, 1)};
    hand.device.now += late;
    hand.frame(still, 0);
    double const after{hand.follow(still, 1)};
    require(before > 30 && std::abs(hand.last.lean) < radians(TILT_WALK_TURN_ZONE_DEGREES) && std::abs(after - before) < 1,
            std::format("{} seconds without readings, a push held turned the pilot {:+.1f} degrees in a second, and {:+.1f} before", late, after, before));
    hand.follow(moving(there, {0, 0, 0, -25}, 0.4), 1);
    require(hand.follow(moving(start, {}, 1), 5) == 0, "let go after a late frame, the pilot goes on turning");
  }
  // A sample that measures no rotation or no gravity, or a phone exactly on its side, is no swing, nor is there one across it;
  // and the tilt held goes on.
  for(std::string const what : {"no rotation", "no gravity", "on its side"}) {
    auto device{phone(TILT_LANDSCAPE_RIGHT)};
    device.start(0, 0);
    tilt_vec3 const spin{held(0, 0).x * 4, 0, 0};
    for(int frame{0}; frame != 30; ++frame) device.frame(held(0, 0), {.flying{true}}, 1, spin);
    require(device.frame(held(0, 0), {.flying{true}}, 1, spin)->swung > 3, "the device wasn't swinging");
    auto const gravity{what == "on its side" ? tilt_vec3{0, -1, 0} : what == "no gravity" ? tilt_vec3{nan, 0, 0} : held(0, 0)};
    auto const gap{device.frame(gravity, {.flying{true}}, 1, what == "no rotation" ? tilt_vec3{nan, 0, 0} : spin)};
    require(gap->swung == 0, "a swing was made up of " + what);
    auto const after{device.frame(held(0, 0), {.flying{true}})};
    require(after->measured && after->swung == 0, "a swing was made up across " + what);
  }
  for(double const odd : {nan, infinity, -infinity}) {
    require(tilt_swing_rate({0, 0, -1}, {0, odd, 0}) == 0 && tilt_swing_rate({odd, 0, 0}, {1, 1, 1}) == 0, "a swing is made of no measurement");
    auto const upright{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};
    struct odd_step {
      tilt_angles deflection;
      tilt_vec3 reference;
      double swung;
      double seconds;
    };
    for(auto const &step : {odd_step{{odd, 0}, upright, 1, 0.01}, odd_step{{0.3, odd}, upright, 1, 0.01}, odd_step{{0.3, 0}, {odd, 0, 0}, 1, 0.01}, odd_step{{0.3, 0}, upright, odd, 0.01},
                            odd_step{{0.3, 0}, upright, 1, odd}, odd_step{{0.3, 0}, upright, 1, -0.01}, odd_step{{0.3, 0}, {0, 0, 0}, 1, 0.01}}) {
      tilt_swing swing{.swung{30}, .rest{0.1}, .rested{1}, .way{1}, .leant{1}};
      auto const none{tilt_walk_step(&swing, step.deflection, step.reference, TILT_LANDSCAPE_RIGHT, step.swung, step.seconds)};
      require(none.tilt == 0 && none.lean == 0 && swing.swung == 0 && swing.rest == 0 && swing.rested == 0 && swing.way == 0 && swing.leant == 0, "a tilt is made of no measurement");
    }
    tilt_swing broken{.swung{odd}, .rest{0}, .rested{1}, .way{0}, .leant{0}};
    require(tilt_walk_step(&broken, {0.3, 0}, upright, TILT_LANDSCAPE_RIGHT, 0, 0.01).tilt == 0 && broken.swung == 0, "a swing that is no number is kept");
  }
  require(tilt_swing_rate({0, 0, 0}, {1, 1, 1}) == 0, "a swing is made of no gravity");
  require(std::abs(tilt_swing_rate({-1, 0, 0}, {-1e300, 1e300, 1e300}) - TILT_SWING_FASTEST) < 1e-9, "the fastest swing isn't kept to");
  // Whatever the hold and the moves, made up at random but the same in every run: the tilt to the left is the mirror of the
  // tilt to the right, held still a tilt that turns the pilot doesn't fade, and all of it is finite.
  std::uint64_t state{273};
  auto const random{[&](double const least, double const most){
    state = state * 6'364'136'223'846'793'005u + 1'442'695'040'888'963'407u;
    return least + (most - least) * static_cast<double>(state >> 11) / 9'007'199'254'740'992.0;
  }};
  for(int run{0}; run != 2000; ++run) {
    double const lean{run % 4 == 0 ? random(-90, 90) : 0};
    double const back{random(-90, 90)};
    auto const reference{held(lean, back)};
    auto const mirrored{held(-lean, back)};
    tilt_swing swing{};
    tilt_swing mirror{};
    for(int move{0}; move != 20; ++move) {
      tilt_angles const to{radians(random(-40, 40)), radians(random(-40, 40))};
      double const swung{random(-60, 60)};
      auto const now{tilt_walk_step(&swing, to, reference, TILT_LANDSCAPE_RIGHT, swung, 0.1)};
      auto const other{tilt_walk_step(&mirror, {-to.roll, to.pitch}, mirrored, TILT_LANDSCAPE_RIGHT, -swung, 0.1)};
      require(std::isfinite(now.tilt) && std::isfinite(now.lean) && std::isfinite(swing.swung), "a tilt isn't finite");
      require(std::abs(now.tilt + other.tilt) < 1e-9 && std::abs(now.lean + other.lean) < 1e-9, std::format("{:+.3f} to the right is {:+.3f} to the left", now.tilt, other.tilt));
      // One that turns nothing lets go of its swing, after which only the lean alone may turn the pilot.
      auto held_on{swing};
      auto settled{now};
      for(int frame{0}; frame != 50; ++frame) {
        settled = tilt_walk_step(&held_on, to, reference, TILT_LANDSCAPE_RIGHT, 0, 0.1);
        require(std::abs(now.tilt) <= radians(TILT_WALK_TURN_ZONE_DEGREES) || std::abs(settled.tilt - now.tilt) < 1e-9, std::format("a tilt of {:+.3f} held became {:+.3f}", now.tilt, settled.tilt));
      }
      if(std::abs(settled.tilt) <= radians(TILT_WALK_TURN_ZONE_DEGREES)) continue;
      auto later{settled};
      for(int frame{0}; frame != 60; ++frame) later = tilt_walk_step(&held_on, to, reference, TILT_LANDSCAPE_RIGHT, 0, 1);
      require(std::abs(later.tilt - settled.tilt) < 1e-9, std::format("a tilt of {:+.3f} held for a minute became {:+.3f}", settled.tilt, later.tilt));
    }
  }
}

void centre_checks() {
  /// Left and right are from true level however the device was held as the centre was taken, but by LEVEL; the fore-and-aft
  /// centre is a flight's start's, kept through radio messages and short pauses, and taken again on stepping out, on climbing
  /// in, after a long pause or on another screen, each with why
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
      device.frame(held(-8.5, 45), {.flying{true}, .stepped_out{true}});
      device.frame(held(-8.5, 45), {.flying{true}});
      require(at(device.fly(0, 45), 0, 0) && device.taken() == 2 && device.last().starts_with("event=centre cause=stepped_out"),
              "stepping out held otherwise didn't centre on it, from true level: " + device.last());
      device.frame(held(-8.5, 25), {.flying{true}, .boarded{true}});
      device.frame(held(-8.5, 25), {.flying{true}});
      require(at(device.fly(0, 25), 0, 0) && device.taken() == 3 && device.last().starts_with("event=centre cause=boarded"),
              "climbing in held otherwise didn't centre on it, from true level: " + device.last());
      // Climbing in as a radio message comes up, the flight goes on from the hold then, not by the centre walked with.
      auto const kept{device.kept()};
      device.frame(held(0, 25), {.radio{true}, .boarded{true}});
      device.now += 2;
      auto const aboard{device.frame(held(-8.5, 50), {.flying{true}})};
      require(aboard && !aboard->measured, "climbing in as a radio message came, the old centre flew");
      device.frame(held(-8.5, 50), {.flying{true}});
      require(at(device.fly(0, 50), 0, 0) && device.taken() == 4 && device.last().starts_with("event=centre cause=boarded"),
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
      require(at(device.fly(0, 45), 0, 0) && device.taken() == 6 && device.last().starts_with("event=centre cause=long_pause"), "a suspension kept the centre: " + device.last());
      // LEVEL takes the whole hold, and a flight's start takes true level again.
      device.centre.level(device.now);
      device.frame(held(12, 50), {.flying{true}});
      require(at(device.fly(12, 50), 0, 0) && device.last().starts_with("event=centre cause=level"), "LEVEL didn't take the hold: " + device.last());
      device.pause(2, true);
      require(at(device.fly(12, 50), 0, 0), "a radio message moved LEVEL's centre");
      device.start(12, 50);
      auto const next{device.fly(12, 50)};
      require(near(next.pitch, 0) && next.roll > 5, "the next flight kept LEVEL's centre");
      // A lean of over 12 degrees that LEVEL took stays the level through a radio message, stepping out and climbing in.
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
        change(lying_back, 45, {.flying{true}, .stepped_out{true}});
        require(at(device.fly(lying_back, 45), 0, 0) && device.last().starts_with("event=centre cause=stepped_out") && device.last().contains(" lean="),
                "stepping out lost LEVEL's lean: " + device.last());
        // The lean carried is LEVEL's, not that of the moment.
        change(0, 20, {.flying{true}, .boarded{true}});
        auto const aboard{device.fly(0, 20)};
        require(near(aboard.pitch, 0) && aboard.roll * side < -20 && device.last().starts_with("event=centre cause=boarded") && device.last().contains(" lean="),
                "climbing in didn't keep LEVEL's lean: " + device.last());
        // A smaller lean, pressed for later, isn't carried, and ends the one that was.
        auto const slight{press(10.0 * side, 30)};
        require(at(slight, 0, 0) && !device.last().contains(" lean="), "a slight lean is told of as kept: " + device.last());
        change(0, 45, {.flying{true}, .stepped_out{true}});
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
        change(lying_back, 45, {.flying{true}, .stepped_out{true}});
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
        both({.flying{true}, .stepped_out{true}});
        same("stepped_out");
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
  for(change_made const change : {change_made{[](made_up_device &device) {device.centre.shown({.flying{true}, .stepped_out{true}}, device.now);}},
                                  change_made{[](made_up_device &device) {device.centre.shown({.flying{true}, .boarded{true}}, device.now);}},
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
  left.frame(held(0, 40), {.flying{true}, .stepped_out{true}});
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
  /// the right turns the pilot right and rolls the aircraft right, and the stick's strafes go the way it is pushed
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
    for(double const side : {1.0, -1.0}) {
      auto const way{side > 0 ? "right" : "left"};
      auto device{duo(orientation)};
      game::session walk{geometry, world::theatre{}};
      device.start(-8.5, 30);
      device.fly(0, 30);
      auto const ahead{place_from(walk.camera(), 100, 0)};
      require(std::abs(on_picture(walk.camera(), ahead).right) < 5 && on_picture(walk.camera(), place_from(walk.camera(), 100, 20)).right > 100,
              "a place to the right doesn't show there");
      for(int frame{0}; frame != 60; ++frame) {
        game::input_state input;
        ios::walk_by_tilt(input, *device.frame(held(side * 15, 30), {.flying{true}}), walk.pilot());
        walk.advance_time(input, 1.0 / 60);
      }
      // What was ahead has gone the other way across the picture.
      require(on_picture(walk.camera(), ahead).right * side < -100, std::format("tilting {} on foot didn't turn {}", way, way));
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
  /// The walking hand, as the simulator's runs walk it: stepping out of an aircraft on the ground with the unfolded screen
  /// held left side down and tilted back less than it flew, then level, the pilot walks straight, looking level, does as
  /// each stretch means, and climbs back in, which centres on the hold then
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
  ios::walking_steering steering;
  ios::walking_turn_notes turn_notes;
  std::vector<std::string> sides;
  double turned{0};
  double strafed{0};
  // The frame the pilot steps out in steers nothing, as in the game.
  device.frame(ios::walking_gravity(-1), {.flying{true}, .stepped_out{true}});
  double seconds{0};
  for(std::size_t frame{0}; seconds < 95 && walk.player() == game::player_mode::on_foot; ++frame) {
    // The session walks the pilot, and the hand, a tenth of a second at most in a frame.
    device.step = pace[frame % pace.size()];
    double const walked{std::min(device.step, 0.1)};
    device.behind += device.step - walked;
    seconds += walked;
    auto const tilt{device.frame(ios::walking_gravity(seconds), {.flying{true}}, 1, ios::walking_rotation(seconds))};
    game::input_state input;
    auto const *const hand{ios::walking_stretch_at(seconds)};
    int const key{hand ? hand->key : platform::key::unbound};
    auto const steered{steering.steer(input, {.left{key == platform::key::left}, .right{key == platform::key::right}}, tilt, device.centre.taken(), walk.pilot(), seconds)};
    if(auto const note{turn_notes.frame(device.now, steered.by_tilt ? steered.by_lean + steered.by_swing : 0, tilt.value_or(ios::tilt_reading{}))}) {
      sides.push_back(note->substr(0, note->find(' ')));
    }
    if(auto const *const stretch{ios::walking_stretch_at(seconds)}) {
      input.strafe = ios::walking_strafe(stretch->pushed == game::control_id::strafe_left, stretch->pushed == game::control_id::strafe_right);
    }
    auto const before{walk.pilot()};
    walk.advance_time(input, walked);
    if(walk.player() != game::player_mode::on_foot) break;
    turned -= degrees(static_cast<maths::angle>(walk.pilot().attitude.heading - before.attitude.heading));
    strafed += ios::moved_right(before.position, walk.pilot().position, walk.pilot().attitude.heading);
    for(auto const &line : record.frame(seconds, turned, strafed, -degrees(walk.pilot().attitude.pitch))) lines.push_back(line);
  }
  require(walk.player() == game::player_mode::in_aircraft, "the pilot didn't climb back in");
  require(lines.size() == std::size(ios::walking_stretches) - 1, "the walking hand's stretches before climbing in weren't all measured");
  // Not after one late frame upon another, whose samples are no hold to centre on.
  device.step = pace.front();
  device.frame(ios::walking_gravity(seconds), {.flying{true}, .boarded{true}});
  auto const aboard{device.frame(ios::walking_gravity(seconds), {.flying{true}})};
  require(aboard && aboard->measured && std::abs(aboard->deflection.pitch) < 0.01 && device.taken() == 3 && device.last().starts_with("event=centre cause=boarded") &&
          device.last().contains(" z=-0.7"), "climbing back in didn't centre on the hold then: " + device.last());
  for(auto const &line : lines) {
    std::cout << line << '\n';
    require(line.ends_with(": as meant"), line);
  }
  // The record says when the tilt turned the pilot, and to which side: first by the hold stepped out with.
  std::vector<std::string> const told{"side=left", "side=none", "side=left", "side=none", "side=right", "side=none", "side=right", "side=none", "side=left", "side=none"};
  require(sides == told, std::format("the record tells of {} starts and stops of turning", sides.size()));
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

void one_way_then_other_checks() {
  /// A tilt to one side and straight on to the other, as fast as the walking hand's, turns the pilot one way and then the other,
  /// in every hold it can be made in, and nobody once let go, however slowly the frames come and wherever in it a late one does
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  double constexpr over{ios::walking_push_seconds};
  auto const ramp{[](double const seconds, double const from){return std::clamp((seconds - from) / over, 0.0, 1.0);}};
  for(auto const &pace : paces) {
    for(auto const orientation : {TILT_LANDSCAPE_RIGHT, TILT_LANDSCAPE_LEFT}) {
      for(double const back : {-70.0, -55.0, -40.0, 10.0, 20.0, 45.0, 70.0}) {
        for(bool const wheel : {false, true}) {
          for(double const side : {1.0, -1.0}) {
            for(std::size_t first{0}; first != pace.size(); ++first) {
              tilting hand{phone(orientation), {0, back, 0}, geometry};
              double seconds{0};
              auto const walk_to{[&](double const to){
                double const before{hand.turned};
                for(std::size_t frame{first}; seconds < to; ++frame) {
                  hand.device.step = pace[frame % pace.size()];
                  double const walked{std::min(hand.device.step, 0.1)};
                  hand.device.behind += hand.device.step - walked;
                  seconds += walked;
                  hand.frame([&](double const at){
                    double const much{side * 25 * (ramp(at, 1) - 2 * ramp(at, 4) + ramp(at, 8))};
                    return wheel ? hold{0, back, much} : hold{0, back, 0, much};
                  }, seconds);
                }
                return (hand.turned - before) * side;
              }};
              walk_to(2);
              double const one{walk_to(4)};
              walk_to(5.5);
              double const other{-walk_to(8)};
              walk_to(9.5);
              double const none{walk_to(12)};
              require(one > 20 && other > 20 && std::abs(none) < 0.5,
                      std::format("held {:.0f} back, frames of {:.2f} s and on, {} to one side and then the other turned the pilot {:+.1f}, then {:+.1f}, and let go {:+.1f}", back,
                                  pace[first], wheel ? "turned like a wheel" : "pushed", one, other, none));
            }
          }
        }
      }
    }
  }
}

void nothing_carried_over_checks() {
  /// How the device moved before the pilot stepped out, before LEVEL and before a time away turns nobody after it, held level
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(std::string const what : {"stepping out", "LEVEL", "0.6 s away", "5 s away"}) {
    for(double const back : {-45.0, 10.0, 45.0, 75.0}) {
      for(double const side : {1.0, -1.0}) {
        for(double const round : {-90.0, 0.0, 90.0}) {
          tilting hand{phone(TILT_LANDSCAPE_RIGHT), {0, back, 0}, geometry};
          // Turned like a wheel, pushed and swung round, and level again just as it happens, but for the turning round.
          motion const before{[&](double const seconds){
            double const tilted{1 - std::clamp((seconds - 0.7) / 0.3, 0.0, 1.0)};
            return hold{round * seconds, back, side * 20 * tilted, side * 25 * tilted};
          }};
          bool const away{what.ends_with("away")};
          hand.follow(before, away ? 0.7 : 1);
          if(what == "stepping out") hand.frame(before, 1, {.flying{true}, .stepped_out{true}});
          if(what == "LEVEL") hand.device.centre.level(hand.device.now);
          if(away) hand.device.now += what.starts_with("5") ? 5 : 0.6;
          double const turned{hand.follow([&](double const seconds){return hold{round * std::min(1 + seconds, 1.3), back, 0};}, 4)};
          require(turned == 0, std::format("after {}, held level {:.0f} back, the pilot turned {:+.2f}, having turned round at {:+.0f} a second", what, back, turned, round));
        }
      }
    }
  }
}

void turn_note_checks() {
  /// The record hears of each start, stop and change of side of the tilt's turning, no more often than four times a second, and
  /// then of what is still so
  ios::walking_turn_notes notes;
  ios::tilt_reading const tilt{.walk{.tilt{radians(12)}, .lean{radians(3)}}, .kept{-14.5}};
  require(!notes.frame(10, 0, tilt), "a walk that begins without a turn is told of as one");
  require(notes.frame(10.1, 20, tilt) == "side=right rate=20.0 lean=3.0 swing=-14.5 peak=0.0", "a turn's start isn't told");
  require(!notes.frame(10.5, 51.9, tilt) && !notes.frame(11, 30, tilt), "a turn that goes on is told again");
  require(notes.frame(11.5, 0, tilt) == "side=none rate=0.0 lean=3.0 swing=-14.5 peak=51.9", "a turn's end isn't told with how fast it was");
  // Soon after a line, a flicker isn't told, and what lasts is, once it may be.
  require(!notes.frame(11.6, -5, tilt) && !notes.frame(11.65, 0, tilt) && !notes.frame(11.9, 0, tilt), "a flicker of a turn is told");
  require(notes.frame(12, -5, tilt)->starts_with("side=left ") && !notes.frame(12.1, 7, tilt), "a change of side is told too soon");
  require(notes.frame(12.3, 8, tilt)->starts_with("side=right rate=8.0 "), "a change of side isn't told");
  // How fast a turn was counts from its first frame, told yet or not.
  require(!notes.frame(12.4, -90, tilt) && notes.frame(12.6, -80, tilt)->ends_with(" peak=8.0") && notes.frame(13, 0, tilt)->ends_with(" peak=90.0"), "a turn's fastest is lost before it is told");
}

void slept_through_checks() {
  /// A time away in which the device slept, so that its samples' clock hardly moved on, forgets how it swung before: a small
  /// lean held after it turns nobody, even if the first readings after it are still from before
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(double const moved_on : {0.0, 0.05, 0.2, 0.9}) {
    for(int const old_readings : {0, 1, 3}) {
      for(double const round : {-100.0, 100.0}) {
        for(double const side : {1.0, -1.0}) {
          tilting hand{phone(TILT_LANDSCAPE_RIGHT), {0, 10, 0}, geometry};
          motion const before{[&](double const seconds){return hold{round * seconds, 10, 0};}};
          hand.follow(before, 1);
          hand.device.now += 5;
          hand.device.behind += 5 - moved_on;
          for(int count{0}; count != old_readings; ++count) {
            hand.device.behind += count == 0 ? moved_on + hand.device.step : hand.device.step;
            hand.frame(before, 1);
          }
          double const turned{hand.follow(moving({round, 10, 0}, {0, 0, side * 4}, 0.2), 3)};
          require(turned == 0, std::format("having slept, its samples {} s on and {} of them old, held 4 degrees to a side the pilot turned {:+.1f}", moved_on, old_readings, turned));
        }
      }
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
  walk_shape_checks();
  walking_checks();
  centre_checks();
  resting_checks();
  key_checks();
  middle_checks();
  drag_checks();
  no_time_checks();
  drop_checks();
  hint_checks();
  two_ways_checks();
  turning_round_checks();
  slow_over_face_checks();
  swing_checks();
  unfolded_sign_checks();
  for(auto const &pace : paces) walking_hand_checks(pace);
  one_way_then_other_checks();
  nothing_carried_over_checks();
  slept_through_checks();
  turn_note_checks();
  std::cout << "tilt maps to the stick and flies the aircraft" << std::endl;
  return EXIT_SUCCESS;
}
