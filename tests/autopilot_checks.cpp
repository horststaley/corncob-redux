#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include "flight/controls.h"
#include "game/session.h"
#include "resources/assets.h"
#include "tests/reference_reader.h"

namespace {

double bank(corncob::game::session const &sortie) {
  return std::abs(std::bit_cast<int16_t>(sortie.craft().attitude.roll) * 360.0 / 65'536.0);
}

void levelling_checks() {
  /// An engaged autopilot rolls the wings level, gradually, and a pilot holding the stick over can still bank against it
  corncob::resources::geometry_bank const geometry{corncob::resources::engine_data_asset()};
  auto banked{[&](bool const autopilot, corncob::flight::control_input const stick, double const seconds){
    corncob::world::theatre theatre;
    theatre.training = true;
    corncob::game::session sortie{geometry, theatre};
    sortie.begin_scripted_flight({0, 0, 300'000}, {.roll{static_cast<corncob::maths::angle>(40 * 65'536 / 360)}}, 9000, 160, false, 7);
    if(autopilot) sortie.press(corncob::game::action::toggle_autopilot);
    for(int frame{0}; frame != static_cast<int>(seconds * 60); ++frame) sortie.advance_time({.stick{stick}}, 1.0 / 60);
    if(sortie.autopilot_engaged() != autopilot) throw std::runtime_error{"the autopilot changed state during the flight"};
    return bank(sortie);
  }};
  if(banked(false, {}, 6) < 30) throw std::runtime_error{"without the autopilot the aircraft no longer keeps its bank"};
  if(banked(true, {}, 1) < 10) throw std::runtime_error{"the autopilot levels the wings abruptly"};
  if(banked(true, {}, 6) > 3) throw std::runtime_error{"the autopilot did not level the wings"};
  if(banked(true, {.roll{512}}, 1.5) < 60) throw std::runtime_error{"the autopilot overpowers the pilot's roll"};
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  /// Match original autopilot feedback, pitch-table interpolation and the unsigned altitude-capture quirk
  if(argc != 2) throw std::invalid_argument{"autopilot_checks requires its native fixture"};
  corncob::tests::reference_reader input{argv[1], "CORNAUT2"};
  auto const count{input.dword()};
  for(unsigned int i{0}; i != count; ++i) {
    corncob::flight::aircraft_state aircraft;
    aircraft.velocity = corncob::maths::fixed_vector{input.signed_word(), input.signed_word(), input.signed_word()};
    aircraft.body_velocity.z = input.signed_word();
    aircraft.attitude.pitch = input.word();
    corncob::flight::angular_response response;
    response.pitch = input.signed_dword();
    response.autopilot.engaged = input.word() != 0;
    response.autopilot.height_locked = input.word() != 0;
    aircraft.position.z = input.signed_dword();
    response.autopilot.height = input.signed_dword();
    response.autopilot.previous_vertical_airflow = input.signed_word();
    response.beginner_flight = input.word() != 0;
    aircraft.stalled = input.word() != 0;
    corncob::flight::advance_autopilot(aircraft, response);
    auto const expected_pitch{input.signed_dword()};
    bool const engaged{input.byte() != 0};
    bool const locked{input.byte() != 0};
    auto const height{input.signed_dword()};
    auto const previous{input.signed_word()};
    if(response.pitch != expected_pitch || response.autopilot.engaged != engaged || response.autopilot.height_locked != locked
      || response.autopilot.height != height || response.autopilot.previous_vertical_airflow != previous) {
      throw std::runtime_error{"autopilot mismatch in native case " + std::to_string(i)};
    }
  }
  levelling_checks();
  std::cout << count << " original autopilot feedback passes match, and the autopilot levels the wings" << std::endl;
  return EXIT_SUCCESS;
}
