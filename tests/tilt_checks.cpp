#include <bit>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include "game/joystick.h"
#include "game/session.h"
#include "maths/fixed.h"
#include "ports/ios/src/tilt.h"
#include "resources/assets.h"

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
tilt_gravity held(double const roll, double const back, tilt_orientation const orientation = tilt_landscape_right) {
  // On the screen: x to its right, y to its top, z out of it.
  double const across{std::sin(radians(roll)) * std::cos(radians(back))};
  double const up{-std::cos(radians(roll)) * std::cos(radians(back))};
  double const out{-std::sin(radians(back))};
  // The screen's x is the device's -y and its y the device's x in landscape right; the other way about in landscape left.
  return orientation == tilt_landscape_right ? tilt_gravity{up, -across, out} : tilt_gravity{-up, across, out};
}

void mapping_checks() {
  /// The stick follows the tilt from the reference, with a dead zone, in proportion to full deflection, and is centred
  /// by anything Core Motion could report that is no direction
  for(auto const orientation : {tilt_landscape_right, tilt_landscape_left}) {
    auto const reference{tilt_default_reference(orientation)};
    auto stick{[&](double const roll, double const back, double const sensitivity = 1.0){
      return tilt_to_stick(held(roll, back, orientation), reference, orientation, sensitivity);
    }};
    auto const centred{stick(0, 40)};
    require(centred.x == 0 && centred.y == 0, "the default reference gives no deflection");
    require(stick(1.9, 40).x == 0 && stick(0, 41.9).y == 0 && stick(-1.9, 38.1).x == 0, "tilts within the dead zone move the stick");
    require(stick(10, 40).x > 0 && stick(-10, 40).x < 0, "turning the screen clockwise doesn't roll right");
    require(stick(0, 30).y > 0 && stick(0, 50).y < 0, "tilting the top towards the player doesn't pull back");
    // Roll is how far gravity leans out of the screen's upright plane, which a screen tilted back turns less than the
    // screen itself: at 40 degrees back, a quarter turn leans it about 50 degrees.
    require(stick(60, 40).x == 32'767 && stick(-45, 40).x == -32'767 && stick(0, 5).y == 32'767, "full tilt isn't full deflection");
    // Halfway from the dead zone to full deflection, 16 degrees, is the middle of the stick's travel.
    auto const half{stick(0, 24).y};
    require(std::abs(half - 16'384) <= 1, std::format("16 degrees of pitch gives {}, not half deflection", half));
    // At sensitivity 2, full deflection at 15 degrees; at 0.5, at 60 degrees, 14 of its 58 degrees beyond the dead zone.
    require(stick(0, 24, 2.0).y == 32'767 && std::abs(stick(0, 24, 0.5).y - 7'909) <= 1, "sensitivity doesn't scale the deflection");
    // Rolling with the screen held further back, once recentred there, reads as roll alone.
    auto const back{tilt_recentre(held(0, 60, orientation), reference)};
    auto const rolled{tilt_to_stick(held(20, 60, orientation), back, orientation, 1)};
    require(rolled.x > 0 && rolled.y == 0, "roll with the screen tilted back reads as pitch");
  }
  // The landscape the screen is in decides which way is which.
  auto const right_reference{tilt_default_reference(tilt_landscape_right)};
  require(tilt_to_stick(held(15, 40, tilt_landscape_left), right_reference, tilt_landscape_right, 1).x != 0, "both landscapes read alike");
  double const nan{std::numeric_limits<double>::quiet_NaN()};
  double const infinity{std::numeric_limits<double>::infinity()};
  auto const reference{tilt_default_reference(tilt_landscape_right)};
  for(auto const bad : {tilt_gravity{nan, 0, -1}, tilt_gravity{0, infinity, 0}, tilt_gravity{0, 0, 0}}) {
    auto const stick{tilt_to_stick(bad, reference, tilt_landscape_right, 1)};
    require(stick.x == 0 && stick.y == 0, "gravity that is no direction moved the stick");
    auto const kept{tilt_recentre(bad, reference)};
    require(kept.x == reference.x && kept.y == reference.y && kept.z == reference.z, "recentring on gravity that is no direction moved the reference");
  }
  // Recentring makes the attitude held now the centre.
  auto const now{held(25, 70)};
  auto const recentred{tilt_recentre(now, reference)};
  auto const after{tilt_to_stick(now, recentred, tilt_landscape_right, 1)};
  require(after.x == 0 && after.y == 0, "recentring didn't centre the stick");
  require(tilt_sensitivity(nan) == 1 && tilt_sensitivity(-1) == 1 && tilt_sensitivity(0) == 1 && tilt_sensitivity(0.1) == 0.5 && tilt_sensitivity(9) == 2
            && tilt_sensitivity(1.25) == 1.25, "sensitivity isn't kept within its range");
  // Tiny and huge gravity read the same as gravity of length 1.
  auto const tiny{tilt_to_stick({held(10, 40).x * 1e-300, held(10, 40).y * 1e-300, held(10, 40).z * 1e-300}, reference, tilt_landscape_right, 1)};
  auto const huge{tilt_to_stick({held(10, 40).x * 1e300, held(10, 40).y * 1e300, held(10, 40).z * 1e300}, reference, tilt_landscape_right, 1)};
  auto const plain{tilt_to_stick(held(10, 40), reference, tilt_landscape_right, 1)};
  require(tiny.x == plain.x && tiny.y == plain.y && huge.x == plain.x && huge.y == plain.y, "gravity's length changed the stick");
}

struct flown {
  double pitch;                                                                // Degrees, as the engine keeps it: positive nose down.
  double roll;
  int16_t stick_pitch;
  int16_t stick_roll;
};

flown fly(tilt_gravity const gravity, game::input_state const keyboard = {}) {
  /// A second of level flight over White Sands, the stick set by the tilt as the iOS game sets it, through the
  /// original's joystick response, or by the keyboard
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  world::theatre theatre;
  theatre.training = true;
  game::session sortie{geometry, theatre};
  sortie.begin_scripted_flight({0, 0, 300'000}, {}, 9000, 160, false, 7);
  auto const reference{tilt_default_reference(tilt_landscape_right)};
  auto const stick{tilt_to_stick(gravity, reference, tilt_landscape_right, 1)};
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

} // anonymous namespace

int main() {
  /// The iOS game's tilt to fly, with gravity made up as Core Motion would measure it, since the simulator has none
  mapping_checks();
  flight_checks();
  std::cout << "tilt maps to the stick and flies the aircraft" << std::endl;
  return EXIT_SUCCESS;
}
