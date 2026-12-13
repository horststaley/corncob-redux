#pragma once

#include <optional>

struct GLFWwindow;

namespace corncob::platform {

// On Windows, follows the Shift keys from raw keyboard input as well as from GLFW. With NumLock on, Windows reports a
// Shift release whenever a numpad key is pressed with Shift held, and some keyboards do the same with the arrow keys, so
// GLFW's Shift state drops out while steering with the cannon held. Does nothing elsewhere.
void track_physical_shift(GLFWwindow *window);
// Whether the GLFW Shift key named is physically held, where it is tracked; otherwise (another key, or another
// platform), nothing.
std::optional<bool> physical_shift(int glfw_key);

} // namespace corncob::platform
