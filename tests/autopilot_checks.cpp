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

// An angle in degrees, -180 to 180.
double degrees(maths::angle const angle) {
  return std::bit_cast<int16_t>(angle) * 360.0 / 65'536.0;
}

void roll_term_checks() {
  /// The original's roll term, word for word, on an aircraft at rest with no roll rate, so that it is all of the response.
  /// NEG leaves 0x8000 as it is, so exactly inverted pushes the same way as a large positive bank. The low word isn't
  /// sign-extended, so a push to the right is 409606 at the limit and a push to the left only -393223.
  struct roll_case {
    int16_t bank;
    int32_t expected;
  };
  for(auto const [bank, expected] : {roll_case{0, 0}, roll_case{10, -147'459}, roll_case{-10, 163'842}, roll_case{24, -376'838},
                                     roll_case{-24, 393'222}, roll_case{25, -393'223}, roll_case{-25, 409'606}, roll_case{26, -393'223},
                                     roll_case{-26, 409'606}, roll_case{32'767, -393'223}, roll_case{-32'768, -393'223}}) {
    for(bool const engaged : {false, true}) {
      flight::aircraft_state aircraft;
      aircraft.attitude.roll = std::bit_cast<maths::angle>(bank);
      flight::angular_response response;
      response.autopilot.engaged = engaged;
      flight::advance_controls(aircraft, response, {}, {}, {});
      int32_t const wanted{engaged ? expected : 0};
      require(response.roll == wanted, "the autopilot's roll term at a bank of " + std::to_string(bank) + " gives " + std::to_string(response.roll)
                                         + ", not " + std::to_string(wanted));
    }
  }
}

void levelling_checks() {
  /// An engaged autopilot rolls the wings level from either side, gradually (the original's roll term, about 5 degrees a
  /// second), and a pilot holding the stick over can still bank against it. Without the autopilot the bank stays.
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  struct flight_result {
    double bank;                                                                 // 0 to 180 either way, at the end.
    double steepest_dive;                                                        // The furthest the nose went down, in degrees.
    int32_t height_lost;
  };
  auto fly{[&](int const start, bool const autopilot, flight::control_input const stick, double const seconds){
    world::theatre theatre;
    theatre.training = true;
    game::session sortie{geometry, theatre};
    int32_t constexpr height{300'000};
    sortie.begin_scripted_flight({0, 0, height}, {.roll{static_cast<maths::angle>(start * 65'536 / 360)}}, 9000, 160, false, 7);
    if(autopilot) sortie.press(game::action::toggle_autopilot);
    unsigned int slowest{65'535};
    double steepest_dive{0};
    for(int frame{0}; frame != static_cast<int>(seconds * 60); ++frame) {
      sortie.advance_time({.stick{stick}}, 1.0 / 60);
      slowest = std::min<unsigned int>(slowest, maths::magnitude(sortie.craft().velocity));
      steepest_dive = std::max(steepest_dive, degrees(sortie.craft().attitude.pitch));
    }
    // pitch_locked disengages the autopilot below a speed magnitude of 3900; say so, rather than that it changed state.
    require(!autopilot || slowest >= 3900, "the aircraft slowed to " + std::to_string(slowest) + ", below the autopilot's disengage speed of 3900");
    require(sortie.autopilot_engaged() == autopilot, "the autopilot changed state during the flight");
    return flight_result{std::abs(degrees(sortie.craft().attitude.roll)), steepest_dive, height - sortie.craft().position.z};
  }};
  auto banked{[&](int const start, bool const autopilot, flight::control_input const stick, double const seconds){
    return fly(start, autopilot, stick, seconds).bank;
  }};
  require(banked(40, false, {}, 6) > 30, "without the autopilot the aircraft no longer keeps its bank");
  for(int const start : {40, -40}) {
    std::string const from{" from " + std::to_string(start) + " degrees"};
    require(banked(start, true, {}, 1) > 30, "the autopilot levels the wings abruptly" + from);
    require(banked(start, true, {}, 10) < 1, "the autopilot did not level the wings" + from);
  }
  // Inverted, the roll term alone would take over half a minute. The autopilot's pitch feedback gets there first: pulling
  // the nose up while upside down pulls it toward the ground, so the aircraft dives through the bottom of a half loop and
  // comes out upright, lower. Without the roll term, exactly 180 degrees (0x8000) still comes out level and +-170 comes out
  // about 5 degrees off; the term takes off the rest.
  for(int const start : {170, -170, 180}) {
    std::string const from{" from " + std::to_string(start) + " degrees"};
    auto const [bank, steepest_dive, height_lost]{fly(start, true, {}, 12)};
    require(bank < 1, "the autopilot did not roll upright" + from);
    require(steepest_dive > 45 && height_lost > 30'000, "the autopilot came upright" + from + " without diving: nose down at most "
                                                          + std::to_string(steepest_dive) + " degrees, height lost " + std::to_string(height_lost));
  }
  require(banked(40, true, {.roll{512}}, 1.5) > 60, "the autopilot overpowers the pilot's roll");
  // The levelling adds to a pilot rolling toward level at full stick, rather than holding them back. At 0.25 s the pilot
  // alone is still well short of level, so both runs are still rolling the same way.
  double const pilot_alone{banked(40, false, {.roll{-512}}, 0.25)};
  require(pilot_alone > 10, "full stick alone has nearly levelled the wings by 0.25 s, so the comparison with the autopilot no longer holds");
  require(banked(40, true, {.roll{-512}}, 0.25) < pilot_alone, "the autopilot slows a pilot rolling toward level");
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
  roll_term_checks();
  levelling_checks();
  std::cout << count << " original autopilot feedback passes match, and the autopilot rolls the wings level" << std::endl;
  return EXIT_SUCCESS;
}
