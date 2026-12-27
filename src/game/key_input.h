#pragma once

#include <bitset>
#include <memory>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "platform/key_codes.h"

namespace corncob::game {

// What the keyboard acts on, on every platform: the game, the front end and the few settings the keys themselves
// change. A key's release that its press already acted on is consumed, so that it reaches nothing else.
struct key_state {
  std::unique_ptr<session> &game;
  front_end &front;
  bool &sound_enabled;
  std::bitset<platform::key::last + 1> consumed_key_releases{};
  std::bitset<8> consumed_button_releases{};                                   // The same of the mouse's buttons, by GLFW's numbers.
  bool frame_times_shown{false};                                               // Alt+F's frame-time readout.
  bool scripted{false};                                                        // A scene flies: only Alt+F and Escape, which ends it, reach the game.
  bool close_requested{false};                                                 // Escape ended the scene.
};

// Whether two players' dogfight is won and waits: to play again or to leave, as its last line says.
bool match_over(key_state const &state) noexcept;
// Whether a binding acts while walking, or while flying.
bool applies(control_binding const &binding, bool walking);
// What a binding does when its key, button or touch is released in flight.
void activate_control(key_state &state, control_id id);
// A key pressed, repeated or released, by its GLFW code, with GLFW's modifier bits.
void handle_key(key_state &state, int key, platform::key_action change, int modifiers);
// A mouse button pressed or released in flight, by its GLFW number.
void handle_button(key_state &state, int button, platform::key_action change);

} // namespace corncob::game
