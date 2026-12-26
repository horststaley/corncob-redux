#include "two_players.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include "game/joystick.h"
#include "graphics/chase_hud.h"

namespace corncob::game {

namespace {

void add_input(input_state &input, input_state const &more, bool const look_mode) noexcept {
  // Keys that look around leave the stick to the controller, as they leave it to a joystick.
  bool const keys_look{input.view.modifier || look_mode};
  if(keys_look || (input.stick.roll == 0 && input.stick.pitch == 0)) {
    input.stick.roll = more.stick.roll;
    input.stick.pitch = more.stick.pitch;
    input.joystick_controlled = more.joystick_controlled;
  }
  if(input.stick.rudder == 0) input.stick.rudder = more.stick.rudder;
  input.stick.brakes = input.stick.brakes || more.stick.brakes;
  input.throttle_up = input.throttle_up || more.throttle_up;
  input.throttle_down = input.throttle_down || more.throttle_down;
  input.walk_forward = input.walk_forward || more.walk_forward;
  input.walk_backward = input.walk_backward || more.walk_backward;
  input.jump = input.jump || more.jump;
  input.weapons.gun = input.weapons.gun || more.weapons.gun;
  input.weapons.missile = input.weapons.missile || more.weapons.missile;
  if(!more.view.modifier) return;
  // The controller looks around: keys that don't look go on flying.
  auto const keys{keys_look ? input.view : view_input{.below{input.view.below}}};
  if(!keys_look) input.joystick_controlled = true;
  input.view = {
    .left{keys.left || more.view.left},
    .right{keys.right || more.view.right},
    .up{keys.up || more.view.up},
    .down{keys.down || more.view.down},
    .below{keys.below},
    .modifier{true},
  };
}

// The selected player's part of their controller, but for pausing, which is both players'.
input_state fly_with_pad(session &game, pad_sample const &now, pad_sample const &before) {
  auto pressed{[&](bool pad_sample::*const button){return (now.*button) && !(before.*button);}};
  if(pressed(&pad_sample::back)) {
    // From the open view to the one from behind, then its mirror too, then the cockpit's panel, and round again; on foot,
    // which has neither mirror nor panel, from behind and back, the aircraft's view staying as it was.
    if(game.viewing_on_foot() && game.chasing()) {
      bool const panel{game.cockpit_shown()};
      game.press(action::first_person);
      if(!panel) game.press(action::toggle_cockpit);
    } else if(game.viewing_on_foot()) {
      game.press(action::third_person);
    } else if(!game.chasing()) {
      if(game.cockpit_shown()) {
        game.press(action::toggle_cockpit);
        if(game.rear_mirror()) game.press(action::toggle_rear);
      } else {
        game.press(action::third_person);
      }
    } else if(!game.rear_mirror()) {
      game.press(action::toggle_rear);
    } else {
      game.press(action::first_person);
    }
  }
  if(pressed(&pad_sample::x)) game.press(action::drop_bomb);
  if(pressed(&pad_sample::y)) game.press(action::toggle_flaps);
  bool const on_foot{game.player() == player_mode::on_foot};
  if(pressed(&pad_sample::right_stick)) game.press(on_foot ? action::parachute : action::eject);
  bool const walking{on_foot && !game.remote_control()};
  input_state input;
  auto const roll{joystick_axis(now.stick.x)};
  auto const pitch{joystick_axis(now.stick.y)};
  if(walking) {
    int constexpr rest{128};                                                   // A quarter of the stick's reach, as it is read.
    input.stick.roll = roll;
    input.walk_forward = pitch < -rest;
    input.walk_backward = pitch > rest;
    input.jump = now.a;
  } else {
    input.stick.roll = roll;
    input.stick.pitch = pitch;
    input.stick.rudder = static_cast<int16_t>((now.left_bumper - now.right_bumper) * 512);
    input.stick.brakes = now.left_stick;
    input.joystick_controlled = true;
    input.throttle_up = now.a;
    input.throttle_down = now.b;
  }
  input.weapons.gun = now.right_trigger;
  input.weapons.missile = now.left_trigger;
  input.view = {
    .left{now.left},
    .right{now.right},
    .up{now.up},
    .down{now.down},
    .modifier{now.left || now.right || now.up || now.down},
  };
  return input;
}

// Takes out of the sample what has been held since before the controller was the player's, and forgets what is let go.
void leave_out_stale(pad_sample &sample, pad_sample &stale) noexcept {
  using pad_button = bool pad_sample::*;
  for(pad_button const button : {&pad_sample::a, &pad_sample::b, &pad_sample::x, &pad_sample::y, &pad_sample::left_bumper, &pad_sample::right_bumper,
                                  &pad_sample::left_trigger, &pad_sample::right_trigger, &pad_sample::left_stick, &pad_sample::right_stick,
                                  &pad_sample::back, &pad_sample::start, &pad_sample::up, &pad_sample::down, &pad_sample::left, &pad_sample::right}) {
    stale.*button = stale.*button && sample.*button;
    sample.*button = sample.*button && !(stale.*button);
  }
  // A stick seldom comes back to exactly the middle: within a quarter of its reach it is let go.
  auto held{[](vec2<int16_t> const &stick){return std::max(std::abs(int{stick.x}), std::abs(int{stick.y})) >= 8192;}};
  if(held(stale.stick) && held(sample.stick)) sample.stick = {0, 0};
  else stale.stick = {0, 0};
}

} // anonymous namespace

std::array<std::optional<int>, 2> share_pads(std::span<int const> const connected) noexcept {
  if(connected.empty()) return {};
  if(connected.size() == 1) return {std::nullopt, connected[0]};
  return {connected[0], connected[1]};
}

bool fly_with_pads(session &game, std::array<std::optional<pad_sample>, 2> const &now, std::array<pad_history, 2> &history,
                   std::array<input_state, 2> &inputs) {
  unsigned int const selected{game.selected_player()};
  // Both pressing Start at once pause the game once, rather than pause it and go on.
  bool pausing{false};
  bool leaving{false};
  bool const over{game.contest() && game.contest()->over()};
  for(unsigned int player{0}; player != now.size(); ++player) {
    auto sample{now[player].value_or(pad_sample{})};
    auto &[before, stale]{history[player]};
    if(sample.device != before.device) {
      before = {};
      stale = sample;
    }
    leave_out_stale(sample, stale);
    pausing = pausing || (sample.start && !before.start);
    game.select(player);
    leaving = leaving || (over && sample.back && !before.back);
    if(now[player] && !over) add_input(inputs[player], fly_with_pad(game, sample, before), game.look_mode_on());
    before = sample;
  }
  game.select(selected);
  if(pausing && !leaving) game.press(action::pause);
  return leaving;
}

void begin_two_players(session &game) {
  auto const &start{game.world().start};
  int32_t constexpr height{flight::landing_state::aircraft_height};
  // The runway lies along x, 8,000 south of the start and 4,000 to each side, from 117,689 west of it to 275,527 east.
  maths::world_position const west{start.x - 110'000, start.y - 6000, height};
  maths::world_position const east{start.x + 268'000, start.y - 10'000, height};
  std::array<start_place, 2> const places{start_place{maths::world_position{west}, {}}, start_place{maths::world_position{east}, {.heading{32'768}}}};
  game.start_in_aircraft(west, {});
  game.add_second_player(east, places[1].attitude);
  for(unsigned int const player : {1u, 0u}) {
    game.select(player);
    if(game.cockpit_shown()) game.press(action::toggle_cockpit);
    if(game.rear_mirror()) game.press(action::toggle_rear);
  }
  game.begin_dogfight(places);
}

std::string flight_line(session const &game) {
  std::string const paused{game.is_paused() ? "  PAUSED" : ""};
  std::string wins;
  if(auto const *const match{game.contest()}) {
    unsigned int const player{game.selected_player()};
    if(match->over()) {
      return std::format("YOU {} {}-{}   START OR P: PLAY AGAIN   BACK OR ESC: LEAVE", match->winner() == player ? "WIN" : "LOSE", match->wins(player), match->wins(1 - player));
    }
    wins = std::format("WINS {}-{}  ", match->wins(player), match->wins(1 - player));
    if(match->waiting(player) || game.player() != player_mode::in_aircraft) return wins + "AIRCRAFT LOST" + paused;
  }
  if(game.player() == player_mode::on_foot) return "ON FOOT" + paused;
  if(game.player() != player_mode::in_aircraft) return "OUT" + paused;
  auto const readings{graphics::read_hud(game.craft())};
  auto line{wins + std::format("{:3} MPH  {:5} FT  THROTTLE {:3}%  BOMBS {}  DAMAGE {}{}", std::lround(readings.airspeed), std::lround(readings.altitude),
                        game.craft().throttle / 2, game.bomb_supply(), game.aircraft_damage().total,
                        game.contest() ? std::format("/{}", dogfight::fatal_damage) : "")};
  if(game.craft().flaps) line += "  FLAPS";
  if(game.craft().stalled && !game.craft().on_ground) line += "  STALL";
  return line + paused;
}

} // namespace corncob::game
