#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include "game/session.h"

namespace corncob::game {

// Two players in one game over White Sands: how it starts, a controller's part in it, and what each player's view reads.
inline std::string_view constexpr two_player_world{"white_sands"};

// A controller as it is held now, its buttons named as an Xbox controller's.
struct pad_sample {
  int device{-1};                                                              // Which controller; none at first.
  vec2<int16_t> stick{0, 0};                                                   // Right and back positive, 32,767 the farthest.
  bool a{false};
  bool b{false};
  bool x{false};
  bool y{false};
  bool left_bumper{false};
  bool right_bumper{false};
  bool left_trigger{false};
  bool right_trigger{false};
  bool left_stick{false};
  bool right_stick{false};
  bool back{false};
  bool start{false};
  bool up{false};
  bool down{false};
  bool left{false};
  bool right{false};
};

// The controllers the players fly with, of those connected: with two, one each; with one, the second player has it, as the
// first can fly with the keyboard.
std::array<std::optional<int>, 2> share_pads(std::span<int const> connected) noexcept;

// What is kept of a player's controller from one call of fly_with_pads to the next.
struct pad_history {
  pad_sample before;                                                           // As it counted at the last call.
  pad_sample stale;                                                            // What has been held since before it was the player's.
};

// Adds each connected controller's part to its player's controls, which hold the keyboard's for the first player: either's
// buttons, and the controller's stick when the keys leave it alone. Buttons newly pressed since the last call give the
// commands. Whatever is held on a controller that has just become the player's, the stick too, counts for nothing until
// let go:
//   stick: pitch and roll (on foot: walk and turn)  A: throttle up (on foot: jump)  B: throttle down
//   right trigger: guns  left trigger: missiles  X: bomb  Y: flaps  bumpers: rudder  left stick pressed: brakes
//   right stick pressed: eject, then parachute  D-pad: look around  Back: the next view  Start: pause
//
// True if a player leaves: Back does that once a dogfight is over, when Start begins another.
bool fly_with_pads(session &game, std::array<std::optional<pad_sample>, 2> const &now, std::array<pad_history, 2> &history,
                   std::array<input_state, 2> &inputs);

// Puts both players in standard aircraft at the two ends of White Sands' runway, each heading for the other's end but to
// one side of the other, with nothing over the view: no cockpit panel, and no rear-view mirror until turned on, as in half
// a screen it lies right under the aircraft seen from behind. Then they fight.
void begin_two_players(session &game);

// The selected player's readings, in place of the panel: wins, theirs first, speed, height, throttle, bombs, damage, and
// what needs saying.
std::string flight_line(session const &game);

} // namespace corncob::game
