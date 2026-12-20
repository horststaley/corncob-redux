#include "continuous.h"
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <tuple>
#include "game/timing.h"

namespace corncob::flight {

void controls_elapsed(aircraft_state &aircraft, angular_response &response, continuous_state &state,
                      control_input const &input, atmosphere const &environment, double const seconds,
                      maths::random_source *const random) {
  double const ratio{seconds / game::timing::seconds_per_step};
  restore_attack_reading(aircraft);
  // Evaluate the original torque/assistance laws at their reference interval.
  // Integrate their rates over actual elapsed time, including exponential inertia.
  auto evaluation{aircraft};
  auto next{response};
  if(state.previous_step > 0) {
    // These feedback laws predict a reference interval ahead, rather than one host callback. A whole-unit change over a
    // very short step is mostly rounding, so shorter steps are measured together and the last estimate holds meanwhile.
    double constexpr minimum_window{game::timing::seconds_per_step / 8};
    if(state.previous_step >= minimum_window) state.rate_window = 0;
    if(state.rate_window == 0) {
      state.window_airflow = response.autopilot.previous_vertical_airflow;
      state.window_angle = aircraft.previous_angle_of_attack;
    }
    state.rate_window += state.previous_step;
    if(state.rate_window >= minimum_window) {
      double const window_ratio{state.rate_window / game::timing::seconds_per_step};
      state.airflow_change = maths::word(aircraft.body_velocity.z - state.window_airflow) / window_ratio;
      state.angle_change = maths::word(aircraft.angle_of_attack - state.window_angle) / window_ratio;
      state.rate_window = 0;
    }
    next.autopilot.previous_vertical_airflow = maths::word(static_cast<int32_t>(aircraft.body_velocity.z)
      - static_cast<int32_t>(std::clamp(state.airflow_change, -150.0, 150.0)));
    evaluation.previous_angle_of_attack = maths::word(maths::dword(static_cast<int64_t>(aircraft.angle_of_attack)
      - static_cast<int64_t>(std::clamp(state.angle_change, -32768.0, 32767.0))));
  }
  // The stall protection decides once per reference interval, as the original's did; the steps between hold its decision.
  // Holding off, a zero forecast never protects; holding on, the original's own still-protecting test scales each target.
  bool const decide{state.protection_hold <= 1e-9};
  if(!decide && !response.stall_protection) evaluation.previous_angle_of_attack = maths::word(aircraft.angle_of_attack * 2);
  // Rolling with damage, the reference pass turns by rates its noise has already shaken: it is evaluated again below with
  // the same draws, which the rates then take as their impulse.
  auto const unshaken{aircraft.on_ground && random && response.stability_damage != 0
    ? std::optional{std::tuple{evaluation, next, *random}} : std::nullopt};
  advance_controls(evaluation, next, input, environment, {}, nullptr);
  if(decide) {
    // The phase carries over, so decisions keep to one per reference interval whatever the steps' lengths.
    state.protection_hold = std::fmod(state.protection_hold, game::timing::seconds_per_step) + game::timing::seconds_per_step;
  } else {
    next.stall_protection = response.stall_protection;
    next.last_protected_pitch_rate = response.last_protected_pitch_rate;
  }
  state.protection_hold -= seconds;
  vec3<double> impulse{0, 0, 0};
  if(random && response.stability_damage != 0) {
    int16_t const airflow{std::clamp<int16_t>(aircraft.scaled_body_velocity.x, -300, 300)};
    uint16_t const span{static_cast<uint16_t>(std::abs(static_cast<int>(maths::word(static_cast<int32_t>(response.stability_damage) * airflow / 300))) + 2)};
    // Damage jitter is one reference-clock impulse, rather than a force scaled by callback duration.
    for(unsigned int axis : {1u, 2u, 0u}) impulse[axis] = maths::word(random->below(span) - span / 2) * 65536.0;
  }
  std::array<int32_t *, 3> const output{&response.roll, &response.pitch, &response.yaw};
  std::array<int32_t, 3> const target{next.roll, next.pitch, next.yaw};
  std::array<double, 3> constexpr retained{0.8125, 0.9, 0.9};
  vec3<double> integrated{0, 0, 0};
  for(unsigned int axis{0}; axis < 3; ++axis) {
    double const before{std::clamp(*output[axis] + state.response[axis] + impulse[axis], -196608000.0, 196608000.0)};
    double const forcing{target[axis] - retained[axis] * *output[axis]};
    double const equilibrium{forcing / (1 - retained[axis])};
    double const attenuation{maths::decay(retained[axis], ratio)};
    double const after{std::clamp(equilibrium + (before - equilibrium) * attenuation, -196608000.0, 196608000.0)};
    integrated[axis] = (equilibrium * ratio + (before - equilibrium) * (attenuation - 1) / std::log(retained[axis])) / 65536.0;
    *output[axis] = static_cast<int32_t>(std::trunc(after));
    state.response[axis] = after - *output[axis];
  }
  response.almost_stall_angle = next.almost_stall_angle;
  response.last_protected_pitch_rate = next.last_protected_pitch_rate;
  response.stall_protection = next.stall_protection;
  response.autopilot = next.autopilot;
  state.previous_step = seconds;
  if(aircraft.on_ground) {
    // Rolling, the reference pass's own turn is spread over the step: its fixed-point rotation keeps the attitude where
    // a small rate can't move it.
    if(unshaken) {
      auto [shaken, rates, replay]{*unshaken};
      advance_controls(shaken, rates, input, environment, {}, &replay);
      evaluation.attitude = shaken.attitude;
    }
    maths::turn(aircraft.attitude.heading, maths::word(evaluation.attitude.heading - aircraft.attitude.heading) * ratio, state.motion.angles.x);
    maths::turn(aircraft.attitude.pitch, maths::word(evaluation.attitude.pitch - aircraft.attitude.pitch) * ratio, state.motion.angles.y);
    maths::turn(aircraft.attitude.roll, maths::word(evaluation.attitude.roll - aircraft.attitude.roll) * ratio, state.motion.angles.z);
    return;
  }
  maths::rotate_elapsed(aircraft.attitude, state.motion.angles, {integrated.z, -integrated.y, integrated.x});
}

void forces_elapsed(aircraft_state &aircraft, continuous_state &state, atmosphere const &environment, double const seconds) {
  double const ratio{seconds / game::timing::seconds_per_step};
  restore_attack_reading(aircraft);
  auto const rotation{maths::rotation_real(maths::real_angles(aircraft.attitude, state.motion.angles))};
  auto const velocity{vec3<double>{aircraft.velocity} + state.motion.velocity};
  auto const body{rotation.inverse(velocity)};
  auto evaluated{aircraft};
  // The reference routine supplies force laws and telemetry; its rounded integration is replaced below.
  advance_forces(evaluated, environment, {});
  int16_t const previous_rocket{aircraft.rocket_ticks};
  bool const rocket{aircraft.rocket};
  auto const start{aircraft};
  aircraft = evaluated;
  if(rocket) {
    double const remaining{previous_rocket + state.rocket_fraction - 5 * ratio};
    aircraft.rocket_ticks = static_cast<int16_t>(std::max(0.0, std::trunc(remaining)));
    state.rocket_fraction = std::max(0.0, remaining) - aircraft.rocket_ticks;
    aircraft.rocket = remaining > 0;
  }
  state.rolled = start.on_ground;
  if(start.on_ground) {
    // On the ground the reference pass's own velocity change is spread over the step, as landing_elapsed spreads its own:
    // its fixed-point rotations and whole-unit accelerations slow the roll and keep the suspension settled. The wheels
    // take any sideslip at once, as that pass's does. The airflow the controls read keeps that pass's own sample, taken
    // as the step began.
    auto body_start{maths::transform(start.world_to_body, start.velocity)};
    auto const slip{body_start.y != 0 ? rotation.apply({0, body.y, 0}) : vec3<double>{0, 0, 0}};
    body_start.y = 0;
    state.acceleration = vec3<double>{evaluated.acceleration};
    for(unsigned int axis{0}; axis < 3; ++axis) {
      // The slip goes at once and the rest over the step; over a whole reference interval this is the pass's own change.
      double const change{static_cast<double>(evaluated.velocity[axis]) - start.velocity[axis]};
      double const body_change{static_cast<double>(evaluated.body_velocity[axis]) - body_start[axis]};
      aircraft.velocity[axis] = maths::word(maths::dword(static_cast<int64_t>(start.velocity[axis]) + maths::accumulate(change * ratio + slip[axis] * (ratio - 1), state.motion.velocity[axis])));
      aircraft.body_velocity[axis] = maths::word(maths::dword(static_cast<int64_t>(body_start[axis]) + static_cast<int64_t>(std::trunc(body_change * ratio))));
      aircraft.acceleration[axis] = maths::word(maths::dword(static_cast<int64_t>(std::trunc((change + slip[axis]) * ratio))));
    }
    return;
  }
  vec3<double> acceleration{aircraft.body_force};
  acceleration /= 65536.0;
  auto next{body + acceleration * ratio};
  next.y = std::clamp(next.y, -9500.0, 9500.0);
  next.z = std::clamp(next.z, -9600.0, 9600.0);
  auto const world{rotation.apply(next)};
  state.acceleration = rotation.apply(acceleration);
  for(unsigned int axis{0}; axis < 3; ++axis) {
    aircraft.velocity[axis] = maths::word(maths::dword(static_cast<int64_t>(std::trunc(world[axis]))));
    state.motion.velocity[axis] = world[axis] - std::trunc(world[axis]);
    aircraft.body_velocity[axis] = maths::word(maths::dword(static_cast<int64_t>(std::trunc(next[axis]))));
    aircraft.scaled_body_velocity[axis] = static_cast<int16_t>(aircraft.body_velocity[axis] >> 4);
    aircraft.acceleration[axis] = maths::word(maths::dword(static_cast<int64_t>(std::trunc(state.acceleration[axis] * ratio))));
  }
}

landing_result landing_elapsed(aircraft_state &aircraft, angular_response &response, landing_state &landing,
                               continuous_state &state, control_input const &input, double const seconds) {
  double const ratio{seconds / game::timing::seconds_per_step};
  auto evaluated{aircraft};
  auto spring{response};
  // Rolling, the force pass has already taken the reference pass's own rounding; the wheels' change is measured from
  // their projection of the body's velocity, which the reference pass leaves as it is, so it isn't taken again each step.
  auto rolling{aircraft.body_velocity};
  rolling.y = 0;
  auto const reference{aircraft.on_ground ? maths::transform(aircraft.body_to_world, rolling) : maths::fixed_vector{aircraft.velocity}};
  auto const result{advance_landing(evaluated, spring, landing, input, {})};
  aircraft.on_ground = evaluated.on_ground;
  if(result == landing_result::airborne || result == landing_result::fatal || result == landing_result::crash_landing) return result;
  for(unsigned int axis{0}; axis < 3; ++axis) {
    double const delta{static_cast<double>(evaluated.velocity[axis]) - reference[axis]};
    aircraft.velocity[axis] = maths::word(maths::dword(static_cast<int64_t>(aircraft.velocity[axis]) + maths::accumulate(delta * ratio, state.motion.velocity[axis])));
  }
  response.roll = maths::dword(static_cast<int64_t>(response.roll) + maths::accumulate((static_cast<double>(spring.roll) - response.roll) * ratio, state.response.x));
  if(result == landing_result::stopped) {
    aircraft.velocity.x = aircraft.velocity.y = 0;
    state.motion.velocity.x = state.motion.velocity.y = 0;
  }
  if(result == landing_result::stopped) {
    // Brought to a stop, the aircraft runs no pass until the throttle rises, so whatever it shows now stays up. The
    // original showed no stall at a standstill: show level airflow until the next pass reads the angle.
    aircraft.ground_reading = attack_reading{aircraft.angle_of_attack, aircraft.previous_angle_of_attack, aircraft.stalled};
    aircraft.angle_of_attack = aircraft.previous_angle_of_attack = 0;
    aircraft.stalled = false;
  } else if(std::abs(static_cast<int>(aircraft.body_velocity.x)) < ground_attack_airspeed) {
    // Barely moving on the ground, the angle is short steps' rounding and suspension bounce: show still air, as the
    // reference routine reads a stationary aircraft, until the next pass reads the angle.
    aircraft.ground_reading = attack_reading{aircraft.angle_of_attack, aircraft.previous_angle_of_attack, aircraft.stalled};
    aircraft.angle_of_attack = aircraft.previous_angle_of_attack = std::bit_cast<int16_t>(maths::arctangent(0, 0));
    aircraft.stalled = stalled_at(aircraft.angle_of_attack, aircraft.flaps);
  }
  return result;
}

void position_elapsed(aircraft_state &aircraft, continuous_state &state, double const seconds) {
  double const ratio{seconds / game::timing::seconds_per_step};
  if(state.rolled) {
    // Rolling, the reference pass's own whole-unit move is spread over the step: its rounding down holds the wheels down.
    // The force pass decides, so the step that touches down or lifts off moves by the acceleration it took.
    unsigned int const shift{aircraft.variant == aircraft_variant::experimental ? 2u : 4u};
    vec3<double> distance{0, 0, 0};
    for(unsigned int axis{0}; axis < 3; ++axis) {
      auto const acceleration{static_cast<int16_t>(state.acceleration[axis])};
      int16_t const velocity{maths::word((acceleration >> 1) + aircraft.velocity[axis])};
      distance[axis] = (velocity >> shift) * ratio;
    }
    maths::move(aircraft.position, distance, state.motion.position);
    return;
  }
  double const divisor{aircraft.variant == aircraft_variant::experimental ? 4.0 : 16.0};
  auto const velocity{vec3<double>{aircraft.velocity} + state.motion.velocity};
  auto const distance{(velocity - state.acceleration * (0.5 * ratio)) * (ratio / divisor)};
  maths::move(aircraft.position, distance, state.motion.position);
}

} // namespace corncob::flight
