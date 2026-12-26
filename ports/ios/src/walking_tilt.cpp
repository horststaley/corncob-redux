#include "walking_tilt.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include "game/session.h"

namespace corncob::ios {

namespace {

double constexpr units_per_degree{65'536.0 / 360.0};
// The least deflection of the stick, its roll and pitch together, that ends the swing under a parachute in the session.
int constexpr swing_ending{33};

} // anonymous namespace

int16_t walking_turn(double const degrees_per_second) {
  double const per_step{degrees_per_second * units_per_degree * game::timing::seconds_per_step};
  return static_cast<int16_t>(std::lround(std::clamp(per_step, -32'767.0, 32'767.0)));
}

int walking_pitch(double const degrees_up) {
  return static_cast<int>(std::lround(std::clamp(-degrees_up * units_per_degree, -static_cast<double>(walking_look_limit), static_cast<double>(walking_look_limit))));
}

int16_t walking_strafe(bool const left, bool const right) {
  return static_cast<int16_t>(left - right);
}

void walk_by_tilt(game::input_state &input, tilt_reading const &tilt, game::person_state const &pilot) {
  input.stick.roll = walking_turn(tilt_walk_turn(tilt.deflection.roll, tilt.sensitivity));
  // The session's yaw is positive left, as its headings are, and like them goes round: more than half a turn is the rest of
  // one the other way.
  input.look_yaw = static_cast<int16_t>(std::lround(-tilt.swivel * units_per_degree));
  double const look{tilt_walk_look(tilt.deflection.pitch, tilt.sensitivity)};
  if(pilot.swing_frames > 0) {
    // Tilted forward or back past the dead zone, the stick moves enough to end the swing, as the original's does.
    if(look != 0 && std::abs(input.stick.roll) < swing_ending) input.stick.pitch = static_cast<int16_t>(look > 0 ? swing_ending : -swing_ending);
    return;
  }
  // Ejected, the pilot tumbles until it dies away, as the original's does.
  if(pilot.tumble.y != 0) return;
  input.look_pitch = static_cast<int16_t>(walking_pitch(look) - std::bit_cast<int16_t>(pilot.attitude.pitch));
}

} // namespace corncob::ios
