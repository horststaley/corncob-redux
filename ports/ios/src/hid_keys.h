#pragma once

namespace corncob::ios {

// The GLFW key code, as the game's bindings and key handling know keys, of a key on a hardware keyboard by its USB HID
// usage on the keyboard page, as UIKey's keyCode gives it; platform::key::unbound for a key the game has no code for.
int glfw_key(long hid_usage) noexcept;

} // namespace corncob::ios
