#include "joystick.h"
#include <algorithm>
#include <cmath>
#include <GLFW/glfw3.h>

namespace corncob::platform {

namespace {

int16_t axis(float const value) noexcept {
  return std::isfinite(value) ? static_cast<int16_t>(std::lround(std::clamp(value, -1.0f, 1.0f) * 32'767.0f)) : int16_t{0};
}

} // anonymous namespace

std::optional<game::joystick_sample> poll_joystick(int const requested) {
  /// Digital devices provide calibrated axes; retain the original response curve without analogue-port timing or recalibration
  if(requested < -1) return std::nullopt;
  for(int device{requested < 0 ? GLFW_JOYSTICK_1 : requested}; device <= (requested < 0 ? GLFW_JOYSTICK_LAST : requested); ++device) {
    if(!glfwJoystickPresent(device)) continue;
    int axis_count{0};
    int button_count{0};
    auto const *axes{glfwGetJoystickAxes(device, &axis_count)};
    auto const *buttons{glfwGetJoystickButtons(device, &button_count)};
    if(axes == nullptr || axis_count < 2) continue;
    return game::joystick_sample{
      .axes{axis(axes[0]), axis(axes[1])},
      .gun{button_count >= 1 && buttons[0] == GLFW_PRESS},
      .missile{button_count >= 2 && buttons[1] == GLFW_PRESS},
    };
  }
  return std::nullopt;
}
std::vector<int> connected_pads() {
  std::vector<int> pads;
  for(int device{GLFW_JOYSTICK_1}; device <= GLFW_JOYSTICK_LAST; ++device) {
    int axis_count{0};
    if(glfwJoystickPresent(device) && glfwGetJoystickAxes(device, &axis_count) != nullptr && axis_count >= 2) pads.push_back(device);
  }
  return pads;
}
game::pad_sample poll_pad(int const device) {
  /// GLFW knows most controllers' layouts; of one it doesn't, the first two axes fly and the first five buttons work
  GLFWgamepadstate state;
  if(glfwGetGamepadState(device, &state)) {
    auto held{[&](int const button){return state.buttons[button] == GLFW_PRESS;}};
    float constexpr pulled{0.0f};                                              // Past half of a trigger's way, from -1 to 1; one it lacks reads 0.
    return {
      .device{device},
      .stick{axis(state.axes[GLFW_GAMEPAD_AXIS_LEFT_X]), axis(state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y])},
      .a{held(GLFW_GAMEPAD_BUTTON_A)},
      .b{held(GLFW_GAMEPAD_BUTTON_B)},
      .x{held(GLFW_GAMEPAD_BUTTON_X)},
      .y{held(GLFW_GAMEPAD_BUTTON_Y)},
      .left_bumper{held(GLFW_GAMEPAD_BUTTON_LEFT_BUMPER)},
      .right_bumper{held(GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER)},
      .left_trigger{state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] > pulled},
      .right_trigger{state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > pulled},
      .left_stick{held(GLFW_GAMEPAD_BUTTON_LEFT_THUMB)},
      .right_stick{held(GLFW_GAMEPAD_BUTTON_RIGHT_THUMB)},
      .back{held(GLFW_GAMEPAD_BUTTON_BACK)},
      .start{held(GLFW_GAMEPAD_BUTTON_START)},
      .up{held(GLFW_GAMEPAD_BUTTON_DPAD_UP)},
      .down{held(GLFW_GAMEPAD_BUTTON_DPAD_DOWN)},
      .left{held(GLFW_GAMEPAD_BUTTON_DPAD_LEFT)},
      .right{held(GLFW_GAMEPAD_BUTTON_DPAD_RIGHT)},
    };
  }
  int axis_count{0};
  int button_count{0};
  auto const *axes{glfwGetJoystickAxes(device, &axis_count)};
  auto const *buttons{glfwGetJoystickButtons(device, &button_count)};
  if(axes == nullptr || axis_count < 2) return {};
  auto held{[&](int const button){return buttons != nullptr && button < button_count && buttons[button] == GLFW_PRESS;}};
  return {
    .device{device},
    .stick{axis(axes[0]), axis(axes[1])},
    .a{held(2)},
    .b{held(3)},
    .x{held(4)},
    .left_trigger{held(1)},
    .right_trigger{held(0)},
  };
}

} // namespace corncob::platform
