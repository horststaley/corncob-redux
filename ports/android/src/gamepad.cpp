#include "gamepad.h"
#include <algorithm>
#include <cmath>

namespace corncob::android {

namespace {

// Beyond the slack, from 0 at its edge to 1 at the end; nothing for a measure that isn't a number.
float past_slack(float const value) {
  float const size{std::abs(value)};
  if(!(size > gamepad::slack)) return 0;
  return std::copysign(std::min((size - gamepad::slack) / (1 - gamepad::slack), 1.0F), value);
}

} // anonymous namespace

void gamepad::connect(int const count) {
  if(count < connected) let_go();
  connected = count;
}

void gamepad::let_go() {
  buttons = {};
  moved = {};
}

bool gamepad::button(int const code, bool const down) {
  // Android's KeyEvent.KEYCODE_ numbers, which never change.
  switch(code) {
  case 19: buttons.up = down; return true;                                     // DPAD_UP
  case 20: buttons.down = down; return true;                                   // DPAD_DOWN
  case 21: buttons.left = down; return true;                                   // DPAD_LEFT
  case 22: buttons.right = down; return true;                                  // DPAD_RIGHT
  case 96: buttons.a = down; return true;                                      // BUTTON_A
  case 97: buttons.b = down; return true;                                      // BUTTON_B
  case 99: buttons.x = down; return true;                                      // BUTTON_X
  case 100: buttons.y = down; return true;                                     // BUTTON_Y
  case 104: buttons.throttle_down = down; return true;                         // BUTTON_L2
  case 105: buttons.throttle_up = down; return true;                           // BUTTON_R2
  case 108: buttons.menu = down; return true;                                  // BUTTON_START
  case 98:                                                                     // BUTTON_C,
  case 101:                                                                    // BUTTON_Z,
  case 102:                                                                    // BUTTON_L1,
  case 103:                                                                    // BUTTON_R1,
  case 106:                                                                    // BUTTON_THUMBL,
  case 107:                                                                    // BUTTON_THUMBR,
  case 109:                                                                    // BUTTON_SELECT and BUTTON_MODE: nothing here.
  case 110: return true;
  default: return false;
  }
}

void gamepad::move(axes const &now) {
  moved = now;
}

std::optional<ios::controller_state> gamepad::state() const {
  if(connected == 0) return std::nullopt;
  auto now{buttons};
  now.stick_x = past_slack(moved.x);
  now.stick_y = past_slack(moved.y);
  now.rudder = past_slack(moved.z);
  // A trigger may be a button, an axis or both, and the D-pad too.
  now.throttle_down = now.throttle_down || moved.left_trigger > 0.25F;
  now.throttle_up = now.throttle_up || moved.right_trigger > 0.25F;
  now.left = now.left || moved.hat_x < -0.5F;
  now.right = now.right || moved.hat_x > 0.5F;
  now.up = now.up || moved.hat_y < -0.5F;
  now.down = now.down || moved.hat_y > 0.5F;
  return now;
}

} // namespace corncob::android
