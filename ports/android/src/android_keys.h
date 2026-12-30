#pragma once

namespace corncob::android {

// The GLFW key code, as the game's bindings and key handling know keys, of an Android key by its KeyEvent.KEYCODE_ number;
// platform::key::unbound for one the game has no code for, such as the volume's, which stays Android's.
int glfw_key(int key_code) noexcept;
// GLFW's modifiers held, from KeyEvent's meta state.
int glfw_modifiers(int meta_state) noexcept;

} // namespace corncob::android
