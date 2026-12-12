#pragma once

#include <optional>
#include "maths/continuous.h"
#include "flight/landing.h"

namespace corncob::flight {

struct attack_reading {
  int16_t angle{0};
  int16_t previous{0};
  bool stalled{false};
};

struct continuous_state {
  maths::motion_fraction motion;
  vec3<double> response{0, 0, 0};
  vec3<double> acceleration{0, 0, 0};
  double rocket_fraction{0};
  double previous_step{0};
  // The control laws' rate estimates, measured over steps that together last at least a minimum window.
  double rate_window{0};
  double airflow_change{0};
  double angle_change{0};
  int16_t window_airflow{0};
  int16_t window_angle{0};
  double pressure_fraction{0};
  double temperature_fraction{0};
  // The force pass's own reading while a crawl on the ground shows still air; every flight law reads this one.
  std::optional<attack_reading> ground_reading;
};
void controls_elapsed(aircraft_state &aircraft, angular_response &response, continuous_state &state,
                      control_input const &input, atmosphere const &environment, double seconds,
                      maths::random_source *random);
void forces_elapsed(aircraft_state &aircraft, continuous_state &state, atmosphere const &environment, double seconds);
landing_result landing_elapsed(aircraft_state &aircraft, angular_response &response, landing_state &landing,
                               continuous_state &state, control_input const &input, double seconds);
void position_elapsed(aircraft_state &aircraft, continuous_state &state, double seconds);
// Below this forward airspeed on the ground, elapsed flight shows the angle of attack of still air between steps.
inline double constexpr ground_attack_airspeed{32};

} // namespace corncob::flight
