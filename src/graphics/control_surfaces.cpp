#include "control_surfaces.h"
#include <algorithm>
#include <utility>

namespace corncob::graphics {

resources::control_positions held_controls(int const roll, int const pitch, int const rudder, bool const flaps) noexcept {
  auto travel{[](int const deflection){return std::clamp(deflection / 512.0, -1.0, 1.0);}};
  resources::control_positions result{};
  auto at{[&](resources::model_control const control)->double &{return result[std::to_underlying(control)];}};
  at(resources::model_control::aileron) = travel(roll);
  at(resources::model_control::elevator) = travel(pitch);
  at(resources::model_control::rudder) = travel(rudder);
  at(resources::model_control::flaps) = flaps ? 1.0 : 0.0;
  return result;
}

resources::control_positions const &surface_motion::follow(surface_demand const &demand, double const seconds) noexcept {
  /// Each surface closes on its control by its rate times the time since the last frame, never past it
  double const elapsed{seconds - time};
  if(!following || demand.object != object || elapsed < 0 || elapsed > longest_gap) {
    shown = demand.controls;
  } else {
    for(size_t control{0}; control != shown.size(); ++control) {
      double const rate{control == std::to_underlying(resources::model_control::flaps) ? flap_rate : stick_rate};
      shown[control] += std::clamp(demand.controls[control] - shown[control], -rate * elapsed, rate * elapsed);
    }
  }
  following = true;
  object = demand.object;
  time = seconds;
  return shown;
}

void surface_motion::reset() noexcept {
  following = false;
}

} // namespace corncob::graphics
