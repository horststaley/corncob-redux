#include "flight_scene.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace corncob::game {

namespace {

maths::angle angle(double const degrees) {
  return static_cast<maths::angle>(std::lround(std::remainder(degrees, 360.0) * 65536.0 / 360));
}

std::array constexpr scenes{
  // Westward onto White Sands' runway (centre line Y -80, threshold X -5898), starting 2 km out at 175 m; frame 0,
  // after the lead-in, is 1.5 km out at about 157 m. The runway on the horizon, the tower passing on the right, a
  // flare and touchdown just past the tower at about 29.4 s.
  flight_scene{
    .name{"white-sands-landing"},
    .world{"white_sands"},
    .start{-3925, -80, 175},
    .attitude{180, -2.6, 0},
    .speed{5200},
    .throttle{60},
    .flaps{true},
    .seed{7},
    .lead_in{300},
    .aim_x{-6900},
    .slope{.0565},
    .flare_height{12},
    .flare_time{2.5},
    .duration{32},
  },
  // COBWORKS' store, east down its main aisle at 150 m, the aisle's middle being Y 9700: from over the garden centre's
  // airstrip, in through the garden doors, past the departments' shelving, signs and cages to near the east wall.
  flight_scene{
    .name{"cobworks-aisle"},
    .world{"other_worlds/cobworks"},
    .start{7400, 9700, 150},
    .attitude{0, 0, 0},
    .speed{9000},
    .throttle{100},
    .flaps{false},
    .seed{7},
    .lead_in{60},
    .aim_x{0},
    .slope{0},
    .flare_height{0},
    .flare_time{1},
    .duration{31},
    .hold_height{150},
  },
  // Stanfrost Shopping Center, south down its long walk at 90 m, X 9268, under its canopies' roofs, in the falling snow: from over
  // the car park, in between the shops and past Santa's pavilion to short of the shops that close its far end.
  flight_scene{
    .name{"snowmall-walk"},
    .world{"other_worlds/snowmall"},
    .start{9268, 15300, 90},
    .attitude{270, 0, 0},
    .speed{9000},
    .throttle{100},
    .flaps{false},
    .seed{7},
    .lead_in{60},
    .aim_x{0},
    .slope{0},
    .flare_height{0},
    .flare_time{1},
    .duration{19},
    .hold_height{90},
  },
};

} // anonymous namespace

double metres_per_second(flight::aircraft_state const &craft) {
  double const divisor{craft.variant == flight::aircraft_variant::experimental ? 4.0 : 16.0};
  return 1 / divisor / 100 / timing::seconds_per_step;
}

maths::world_position flight_scene::start_position() const {
  maths::world_position result{};
  for(unsigned int i{0}; i < 3; ++i) result[i] = static_cast<int32_t>(std::lround(start[i] * 100));
  return result;
}

maths::angles flight_scene::start_attitude() const {
  return {
    .heading{angle(attitude.x)},
    .pitch{angle(attitude.y)},
    .roll{angle(attitude.z)},
  };
}

std::span<flight_scene const> flight_scenes() noexcept {
  return scenes;
}

flight_scene const *find_flight_scene(std::string_view const name) noexcept {
  auto const found{std::ranges::find(scenes, name, &flight_scene::name)};
  return found == scenes.end() ? nullptr : &*found;
}

flight::control_input approach_pilot::operator()(session &game, double const updates_per_second) {
  auto const &craft{game.craft()};
  double const climb{craft.velocity.z * metres_per_second(craft)};
  double const climb_rate{(climb - previous_climb) * updates_per_second};
  previous_climb = climb;
  flight::control_input stick{};
  // Once the player has left the aircraft, as after --eject-at, the pilot leaves the stick alone.
  if(craft.on_ground || game.player() != player_mode::in_aircraft) return stick;
  double const height{(craft.position.z - flight::landing_state::aircraft_height) / 100.0};
  if(!flaring && scene.hold_height == 0 && height <= scene.flare_height) {
    flaring = true;
    // Close the throttle; stop if a press changes nothing, as when the session has finished.
    for(auto throttle{game.craft().throttle}; throttle > 20; throttle = game.craft().throttle) {
      game.press(action::throttle_down);
      if(game.craft().throttle == throttle) break;
    }
  }
  double target;
  if(flaring) {
    // Close the height exponentially, keeping a gentle sink so the wheels do touch.
    target = -std::max(height, 0.0) / scene.flare_time - .4;
  } else if(scene.hold_height > 0) {
    target = .15 * (scene.hold_height - height);
  } else {
    double const ground_speed{std::hypot(craft.velocity.x, craft.velocity.y) * metres_per_second(craft)};
    double const path{scene.flare_height + scene.slope * (craft.position.x / 100.0 - scene.aim_x)};
    target = -ground_speed * scene.slope + .15 * (path - height);
  }
  // The stick sets a pitch rate; steer the climb rate towards its target, damped by its own change.
  stick.pitch = static_cast<int16_t>(std::lround(std::clamp(25 * (target - climb) - 12 * climb_rate, -512.0, 512.0)));
  return stick;
}

void scripted_flight::start(session &game) {
  game.begin_scripted_flight(scene.start_position(), scene.start_attitude(), scene.speed, scene.throttle, scene.flaps, scene.seed);
  for(unsigned int i{0}; i != scene.lead_in; ++i) {
    last = pilot(game);
    game.advance_time({.stick{last}}, update_seconds);
  }
}

double scripted_flight::advance(session &game, double const seconds) {
  if(game.is_paused()) return 0;
  owed += seconds;
  unsigned int flown{0};
  // A hair's tolerance keeps a frame of exactly 1/60 s from waiting a frame for its update.
  while(owed >= update_seconds - 1e-9 && !finished()) {
    last = pilot(game);
    game.advance_time({.stick{last}}, update_seconds);
    owed -= update_seconds;
    ++flown;
    ++updates;
  }
  owed = std::max(owed, 0.0);
  return flown * update_seconds;
}

bool scripted_flight::finished() const noexcept {
  return updates >= static_cast<unsigned int>(std::lround(scene.duration / update_seconds));
}

} // namespace corncob::game
