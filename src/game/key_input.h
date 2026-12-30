#pragma once

#include <bitset>
#include <functional>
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
  std::bitset<platform::key::last + 1> bound_keys{};                           // Those that controls just took, which do nothing else until they are let go.
  int pressed_key{platform::key::unbound};                                     // The last pressed or repeated, whose letter comes next.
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

// The keys held that turn the pilot and look up and down, on foot.
struct walking_keys {
  bool left{false};
  bool right{false};
  bool up{false};
  bool down{false};
  bool turning() const noexcept {return left || right;}
  bool looking() const noexcept {return up || down;}
};
// How fast they do, in degrees a second.
inline double constexpr key_turn_rate{90.0};
inline double constexpr key_look_rate{60.0};
// The walking keys held, by whether each control is down.
walking_keys held_walking_keys(std::function_ref<bool(control_id)> down);
// Turns the pilot and looks up and down by the keys held, as the stick, each only if a key for it is; opposite keys
// together hold still. Holding Ctrl, which looks around instead, the session ignores it, as it does the stick.
void walk_by_keys(input_state &input, walking_keys const &held) noexcept;

// A key pressed, repeated or released, by its GLFW code, with GLFW's modifier bits.
void handle_key(key_state &state, int key, platform::key_action change, int modifiers);
// The letter that a key just pressed types: that of the last that handle_key had, where the platform doesn't tell which.
void handle_letter(key_state &state, uint32_t codepoint, int key);
// A mouse button pressed or released in flight, by its GLFW number.
void handle_button(key_state &state, int button, platform::key_action change);

} // namespace corncob::game
