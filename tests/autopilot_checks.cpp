#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include "flight/controls.h"
#include "game/front_end.h"
#include "game/preferences.h"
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
  /// With the option on, an engaged autopilot rolls the wings level from either side and from inverted, gradually, and a
  /// pilot holding the stick over can still bank against it. With the option off, or the autopilot off, the bank stays.
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto banked{[&](int const start, bool const autopilot, bool const levels, flight::control_input const stick, double const seconds){
    world::theatre theatre;
    theatre.training = true;
    game::session sortie{geometry, theatre};
    sortie.begin_scripted_flight({0, 0, 300'000}, {.roll{static_cast<maths::angle>(start * 65'536 / 360)}}, 9000, 160, false, 7);
    if(autopilot) sortie.press(game::action::toggle_autopilot);
    unsigned int slowest{65'535};
    for(int frame{0}; frame != static_cast<int>(seconds * 60); ++frame) {
      sortie.advance_time({.stick{stick}, .autopilot_levels{levels}}, 1.0 / 60);
      slowest = std::min<unsigned int>(slowest, maths::magnitude(sortie.craft().velocity));
    }
    // pitch_locked disengages the autopilot below a speed magnitude of 3900; say so, rather than that it changed state.
    require(!autopilot || slowest >= 3900, "the aircraft slowed to " + std::to_string(slowest) + ", below the autopilot's disengage speed of 3900");
    require(sortie.autopilot_engaged() == autopilot, "the autopilot changed state during the flight");
    return bank(sortie);
  }};
  require(banked(40, false, true, {}, 6) > 30, "without the autopilot the aircraft no longer keeps its bank");
  require(banked(40, true, false, {}, 6) > 30, "with the option off the autopilot rolled the wings");
  for(int const start : {40, -40}) {
    std::string const from{" from " + std::to_string(start) + " degrees"};
    require(banked(start, true, true, {}, 1) > 10, "the autopilot levels the wings abruptly" + from);
    require(banked(start, true, true, {}, 6) < 3, "the autopilot did not level the wings" + from);
  }
  // Inverted, including exactly 180 degrees (0x8000), where the signed bank has no positive counterpart.
  for(int const start : {170, -170, 180}) {
    require(banked(start, true, true, {}, 12) < 3, "the autopilot did not roll upright from " + std::to_string(start) + " degrees");
  }
  require(banked(40, true, true, {.roll{512}}, 1.5) > 60, "the autopilot overpowers the pilot's roll");
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The option is off by default, older settings files leave it off, and the Options row below Sustained gunfire turns it
  /// on and saves it
  require(!game::preferences{}.autopilot_levels, "autopilot levelling is not off by default");
  std::filesystem::create_directories(scratch);
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nsustained_fire 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").autopilot_levels, "an older settings file turned autopilot levelling on");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 15; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().autopilot_levels && game::preferences::load(scratch / "redux.cfg").autopilot_levels,
          "Options did not turn autopilot levelling on and save it");
  require(!front.options().sustained_fire && !front.options().chosen(game::look_id::building_shadows), "the autopilot option changed the rows around it");
  front.command(game::interface_command::accept);
  require(!front.options().autopilot_levels && !game::preferences::load(scratch / "redux.cfg").autopilot_levels,
          "Options did not turn autopilot levelling off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  /// Match original autopilot feedback, pitch-table interpolation and the unsigned altitude-capture quirk
  if(argc != 3) throw std::invalid_argument{"usage: autopilot_checks <native fixture> <scratch directory>"};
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
  preference_checks(argv[2]);
  std::cout << count << " original autopilot feedback passes match, and the optional autopilot levelling rolls the wings level" << std::endl;
  return EXIT_SUCCESS;
}
