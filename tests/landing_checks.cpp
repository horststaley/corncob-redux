#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include "flight/continuous.h"
#include "flight/landing.h"
#include "tests/reference_reader.h"

namespace {

template<typename value_type>
void check(value_type const actual, value_type const expected, char const *const field, unsigned int const index) {
  /// Identify the first differing native suspension or contact result
  if(actual != expected) {
    throw std::runtime_error{std::string{field} + " case " + std::to_string(index)
      + ": expected " + std::to_string(expected) + ", got " + std::to_string(actual)};
  }
}
corncob::maths::angles angles(corncob::tests::reference_reader &input) {
  /// Read an original attitude independent of native structure packing
  return {
    .heading{input.word()},
    .pitch{input.word()},
    .roll{input.word()},
  };
}

unsigned int barely_moving_checks() {
  /// Held on the brakes with the engine above idle, steps of 1/60 second leave the angle of attack and stall flag steady
  namespace flight = corncob::flight;
  namespace maths = corncob::maths;
  double constexpr step{1.0 / 60};
  unsigned int steady{0};
  for(uint16_t const throttle : {uint16_t{60}, uint16_t{80}, uint16_t{120}, uint16_t{200}}) {
    for(int16_t const pitch : {int16_t{0}, int16_t{-1500}, int16_t{1500}}) {
      flight::aircraft_state aircraft;
      aircraft.attitude.pitch = std::bit_cast<maths::angle>(pitch);
      aircraft.throttle = throttle;
      aircraft.on_ground = true;
      flight::angular_response response;
      flight::landing_state landing{
        .runway{true},
        .stopped{false},
      };
      flight::continuous_state state;
      flight::atmosphere const environment;
      flight::control_input const controls{
        .brakes{true},
      };
      bool counted{false};
      auto shown{aircraft};
      for(unsigned int i{0}; i != 600; ++i) {
        // the elapsed-time order of session::update_aircraft
        aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
        aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
        flight::controls_elapsed(aircraft, response, state, controls, environment, step, nullptr);
        aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
        aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
        flight::forces_elapsed(aircraft, state, environment, step);
        if(!flight::find_wheel_height(aircraft, landing)
           || flight::landing_elapsed(aircraft, response, landing, state, controls, step) != flight::landing_result::contact) break;
        flight::position_elapsed(aircraft, state, step);
        // the reading instruments and sound get between steps, well inside the band as the pass measures it unrounded
        bool const barely_moving{shown.on_ground && std::abs(static_cast<int>(shown.body_velocity.x)) < flight::ground_attack_airspeed / 2};
        if(barely_moving && counted && (aircraft.angle_of_attack != shown.angle_of_attack || aircraft.stalled != shown.stalled)) {
          throw std::runtime_error{"angle of attack or stall flag changed on the ground at near-zero airspeed, step " + std::to_string(i)};
        }
        if(barely_moving) ++steady;
        counted = barely_moving;
        shown = aircraft;
      }
    }
  }
  // Touching down at a crawl shows still air at once; every later flight law gets the force pass's own reading back.
  flight::atmosphere const environment;
  flight::aircraft_state touching;
  touching.throttle = 60;
  touching.velocity = touching.body_velocity = maths::fixed_vector{10, 0, -1};
  auto own{touching};
  flight::advance_forces(own, environment, {});
  flight::angular_response response;
  flight::landing_state landing{
    .stopped{false},
  };
  flight::continuous_state state;
  flight::forces_elapsed(touching, state, environment, step);
  if(flight::landing_elapsed(touching, response, landing, state, {}, step) != flight::landing_result::contact
     || touching.angle_of_attack != std::bit_cast<int16_t>(maths::arctangent(0, 0)) || !touching.stalled) {
    throw std::runtime_error{"touching down at a crawl did not show still air"};
  }
  auto same_reading{[](flight::aircraft_state const &a, flight::aircraft_state const &b){
    return a.angle_of_attack == b.angle_of_attack && a.previous_angle_of_attack == b.previous_angle_of_attack && a.stalled == b.stalled;
  }};
  // an elapsed pass after the session reset its elapsed-flight state (boarding again, a portal), and a reference pass
  auto elapsed{touching};
  auto elapsed_response{response};
  flight::continuous_state fresh;
  flight::controls_elapsed(elapsed, elapsed_response, fresh, {}, environment, step, nullptr);
  auto reference{touching};
  auto reference_response{response};
  flight::advance_controls(reference, reference_response, {}, environment, {});
  // and leaving the ground, which keeps the pass's own reading
  auto lifting{touching};
  lifting.position.z = 1000;
  auto lifting_own{lifting};
  flight::advance_forces(lifting_own, environment, {});
  flight::forces_elapsed(lifting, state, environment, step);
  if(flight::landing_elapsed(lifting, response, landing, state, {}, step) != flight::landing_result::airborne) {
    throw std::runtime_error{"the lift-off case did not leave the ground"};
  }
  if(!same_reading(elapsed, own) || !same_reading(reference, own) || !same_reading(lifting, lifting_own) || lifting.ground_reading) {
    throw std::runtime_error{"the still-air reading reached a flight law"};
  }
  return steady;
}

unsigned int standstill_checks() {
  /// Rolled to a stop on the brakes, the aircraft shows level airflow and no stall until a flight pass runs again
  namespace flight = corncob::flight;
  namespace maths = corncob::maths;
  double constexpr step{1.0 / 60};
  unsigned int stops{0};
  for(int16_t const speed : {int16_t{150}, int16_t{400}, int16_t{1200}}) {
    for(int16_t const pitch : {int16_t{0}, int16_t{-1500}, int16_t{1500}}) {
      flight::aircraft_state aircraft;
      aircraft.attitude.pitch = std::bit_cast<maths::angle>(pitch);
      aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
      aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
      aircraft.body_velocity = maths::fixed_vector{speed, 0, 0};
      aircraft.velocity = maths::transform(aircraft.body_to_world, aircraft.body_velocity);
      aircraft.on_ground = true;
      flight::angular_response response;
      flight::landing_state landing{
        .runway{true},
        .stopped{false},
      };
      flight::continuous_state state;
      flight::atmosphere const environment;
      flight::control_input const controls{
        .brakes{true},
      };
      auto result{flight::landing_result::contact};
      for(unsigned int i{0}; i != 6000 && result == flight::landing_result::contact; ++i) {
        aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
        aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
        flight::controls_elapsed(aircraft, response, state, controls, environment, step, nullptr);
        aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
        aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
        flight::forces_elapsed(aircraft, state, environment, step);
        if(!flight::find_wheel_height(aircraft, landing)) break;
        result = flight::landing_elapsed(aircraft, response, landing, state, controls, step);
        if(result == flight::landing_result::contact) flight::position_elapsed(aircraft, state, step);
      }
      if(result != flight::landing_result::stopped) {
        throw std::runtime_error{"rolling on the brakes from " + std::to_string(speed) + " did not come to a stop"};
      }
      if(aircraft.stalled || aircraft.angle_of_attack != 0 || !aircraft.ground_reading) {
        throw std::runtime_error{"the stall light showed at a standstill after rolling from " + std::to_string(speed)};
      }
      // opening the throttle runs a flight pass again, which gets the force pass's own reading back
      auto const own{*aircraft.ground_reading};
      flight::restore_attack_reading(aircraft);
      if(aircraft.ground_reading || aircraft.angle_of_attack != own.angle || aircraft.stalled != own.stalled) {
        throw std::runtime_error{"the standstill reading reached a flight law"};
      }
      ++stops;
    }
  }
  return stops;
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  /// Compare wheel geometry and actual 3.42 suspension with original machine code
  if(argc != 3) throw std::invalid_argument{"landing_checks requires landing and recovery fixture paths"};
  corncob::tests::reference_reader input{argv[1], "CORNLD01"};
  auto const magnitudes{input.dword()};
  auto const wheels{input.dword()};
  auto const contacts{input.dword()};
  for(unsigned int i{0}; i != magnitudes; ++i) {
    corncob::maths::fixed_vector const value{input.signed_word(), input.signed_word(), input.signed_word()};
    check(corncob::maths::magnitude(value), input.word(), "velocity magnitude", i);
  }
  for(unsigned int i{0}; i != wheels; ++i) {
    corncob::flight::aircraft_state aircraft;
    aircraft.attitude = angles(input);
    aircraft.body_to_world = corncob::maths::make_inverse_rotation(aircraft.attitude);
    corncob::flight::landing_state landing;
    bool const expected{input.byte() != 0};
    check(corncob::flight::find_wheel_height(aircraft, landing), expected, "wheel envelope", i);
    if(expected) {
      check(landing.wheel_heights.x, input.signed_word(), "left wheel", i);
      check(landing.wheel_heights.y, input.signed_word(), "right wheel", i);
      check(landing.clearance, input.signed_word(), "wheel clearance", i);
    }
  }
  for(unsigned int i{0}; i != contacts; ++i) {
    corncob::flight::aircraft_state aircraft;
    aircraft.attitude = angles(input);
    aircraft.body_to_world = corncob::maths::make_inverse_rotation(aircraft.attitude);
    corncob::flight::landing_state landing;
    landing.stopped = false;
    if(!corncob::flight::find_wheel_height(aircraft, landing)) throw std::runtime_error{"invalid native ground fixture attitude"};
    for(unsigned int axis{0}; axis != 3; ++axis) aircraft.body_velocity[axis] = input.signed_word();
    for(unsigned int axis{0}; axis != 3; ++axis) aircraft.velocity[axis] = input.signed_word();
    landing.surface_height = input.signed_dword();
    aircraft.position.z = input.signed_dword();
    corncob::flight::angular_response response{
      .roll{input.signed_dword()},
    };
    aircraft.throttle = input.word();
    corncob::flight::time_step const step{
      .elapsed{input.signed_word()},
      .normal{5},
    };
    landing.runway = input.word() != 0;
    corncob::flight::control_input const controls{
      .brakes{input.word() != 0},
    };
    aircraft.on_ground = input.word() != 0;
    auto const result{corncob::flight::advance_landing(aircraft, response, landing, controls, step)};
    check(result == corncob::flight::landing_result::fatal, input.byte() != 0, "fatal suspension", i);
    for(unsigned int axis{0}; axis != 3; ++axis) check(aircraft.velocity[axis], input.signed_word(), "contact velocity", i);
    for(unsigned int axis{0}; axis != 3; ++axis) check(aircraft.body_velocity[axis], input.signed_word(), "contact body velocity", i);
    check(response.roll, input.signed_dword(), "wheel roll impulse", i);
    check(landing.spring_compression, input.signed_word(), "spring compression", i);
    check(landing.previous_vertical_speed, input.signed_word(), "vertical history", i);
    check(aircraft.on_ground, input.byte() != 0, "contact flag", i);
    check(landing.crash_landing, input.byte() != 0, "crash landing", i);
    check(landing.stopped, input.byte() != 0, "stopped", i);
  }
  corncob::tests::reference_reader recovery{argv[2], "CORNRCV1"};
  auto const recoveries{recovery.dword()};
  for(unsigned int i{0}; i != recoveries; ++i) {
    corncob::flight::aircraft_state aircraft;
    aircraft.position.z = -1000;
    aircraft.attitude.pitch = aircraft.attitude.roll = 16'384;
    for(unsigned int axis{0}; axis != 3; ++axis) aircraft.velocity[axis] = recovery.signed_word();
    aircraft.body_velocity.x = recovery.signed_word();
    corncob::flight::landing_state landing{
      .crash_landing{true},
    };
    corncob::flight::recover_invulnerable_aircraft(aircraft, landing);
    for(unsigned int axis{0}; axis != 3; ++axis) check(aircraft.velocity[axis], recovery.signed_word(), "invulnerable bounce", i);
    check(aircraft.position.z, int32_t{720}, "invulnerable reset height", i);
    check(aircraft.attitude.pitch, uint16_t{0}, "invulnerable reset pitch", i);
    check(aircraft.attitude.roll, uint16_t{0}, "invulnerable reset roll", i);
    check(landing.crash_landing || landing.stopped, false, "invulnerable crash state", i);
  }
  auto const steady{barely_moving_checks()};
  if(steady < 1000) throw std::runtime_error{"brake hold spent too little time at near-zero airspeed to test it"};
  auto const stops{standstill_checks()};
  std::cout << magnitudes << " native magnitudes, " << wheels << " wheel tests and " << contacts << " landing passes match; "
    << steady << " elapsed steps at near-zero ground airspeed keep a steady angle of attack; "
    << stops << " stops on the brakes show no stall" << std::endl;
  return EXIT_SUCCESS;
}
