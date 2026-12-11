#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include "flight/controls.h"
#include "game/session.h"
#include "maths/fixed.h"
#include "resources/assets.h"
#include "tests/reference_reader.h"

namespace {

using namespace corncob;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

// The bank in degrees, 0 to 180 either way.
double bank(game::session const &sortie) {
  return std::abs(std::bit_cast<int16_t>(sortie.craft().attitude.roll) * 360.0 / 65'536.0);
}

void levelling_checks() {
  /// An engaged autopilot rolls the wings level from either side and from inverted, gradually, and a pilot holding the
  /// stick over can still bank against it. Without the autopilot the bank stays.
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto banked{[&](int const start, bool const autopilot, flight::control_input const stick, double const seconds){
    world::theatre theatre;
    theatre.training = true;
    game::session sortie{geometry, theatre};
    sortie.begin_scripted_flight({0, 0, 300'000}, {.roll{static_cast<maths::angle>(start * 65'536 / 360)}}, 9000, 160, false, 7);
    if(autopilot) sortie.press(game::action::toggle_autopilot);
    unsigned int slowest{65'535};
    for(int frame{0}; frame != static_cast<int>(seconds * 60); ++frame) {
      sortie.advance_time({.stick{stick}}, 1.0 / 60);
      slowest = std::min<unsigned int>(slowest, maths::magnitude(sortie.craft().velocity));
    }
    // pitch_locked disengages the autopilot below a speed magnitude of 3900; say so, rather than that it changed state.
    require(!autopilot || slowest >= 3900, "the aircraft slowed to " + std::to_string(slowest) + ", below the autopilot's disengage speed of 3900");
    require(sortie.autopilot_engaged() == autopilot, "the autopilot changed state during the flight");
    return bank(sortie);
  }};
  require(banked(40, false, {}, 6) > 30, "without the autopilot the aircraft no longer keeps its bank");
  for(int const start : {40, -40}) {
    std::string const from{" from " + std::to_string(start) + " degrees"};
    require(banked(start, true, {}, 1) > 10, "the autopilot levels the wings abruptly" + from);
    require(banked(start, true, {}, 6) < 3, "the autopilot did not level the wings" + from);
  }
  // Inverted, including exactly 180 degrees (0x8000), where the signed bank has no positive counterpart.
  for(int const start : {170, -170, 180}) {
    require(banked(start, true, {}, 12) < 3, "the autopilot did not roll upright from " + std::to_string(start) + " degrees");
  }
  require(banked(40, true, {.roll{512}}, 1.5) > 60, "the autopilot overpowers the pilot's roll");
  // Full stick toward level saturates the pilot's input and the levelling together at full stick: no slower than the
  // stick alone.
  for(double const seconds : {0.25, 0.5}) {
    double const assisted{banked(40, true, {.roll{-512}}, seconds)};
    double const alone{banked(40, false, {.roll{-512}}, seconds)};
    require(assisted <= alone + 0.5, "the autopilot slows a pilot rolling toward level at full stick");
  }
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
  std::cout << count << " original autopilot feedback passes match, and the autopilot rolls the wings level" << std::endl;
  return EXIT_SUCCESS;
}
