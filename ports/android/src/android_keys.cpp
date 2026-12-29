#include "android_keys.h"
#include "platform/key_codes.h"

namespace corncob::android {

namespace keys = platform::key;

int glfw_key(int const key_code) noexcept {
  // Android's numbers never change. Digits, letters, function keys and the keypad's digits run in order in both.
  if(key_code >= 7 && key_code <= 16) return keys::digit_0 + (key_code - 7);
  if(key_code >= 29 && key_code <= 54) return keys::letter_a + (key_code - 29);
  if(key_code >= 131 && key_code <= 142) return keys::function(1 + (key_code - 131));
  if(key_code >= 145 && key_code <= 153) return keys::keypad_1 + (key_code - 145);
  switch(key_code) {
  case 4: return keys::escape;                                                 // BACK, as the game's own way back.
  case 19: return keys::up;
  case 20: return keys::down;
  case 21: return keys::left;
  case 22: return keys::right;
  case 23: return keys::enter;                                                 // DPAD_CENTER
  case 55: return keys::comma;
  case 56: return keys::period;
  case 57: return keys::left_alt;
  case 58: return keys::right_alt;
  case 59: return keys::left_shift;
  case 60: return keys::right_shift;
  case 61: return keys::tab;
  case 62: return keys::space;
  case 66: return keys::enter;
  case 67: return keys::backspace;                                             // DEL
  case 68: return keys::grave_accent;
  case 69: return keys::minus;
  case 70: return keys::equal;
  case 71: return keys::left_bracket;
  case 72: return keys::right_bracket;
  case 73: return keys::backslash;
  case 74: return keys::semicolon;
  case 75: return keys::apostrophe;
  case 76: return keys::slash;
  case 82: return keys::menu;
  case 92: return keys::page_up;
  case 93: return keys::page_down;
  case 111: return keys::escape;
  case 112: return keys::erase;                                                // FORWARD_DEL
  case 113: return keys::left_control;
  case 114: return keys::right_control;
  case 115: return keys::caps_lock;
  case 116: return keys::scroll_lock;
  case 117: return keys::left_super;
  case 118: return keys::right_super;
  case 120: return keys::print_screen;                                         // SYSRQ
  case 121: return keys::pause;                                                // BREAK
  case 122: return keys::home;                                                 // MOVE_HOME
  case 123: return keys::end;                                                  // MOVE_END
  case 124: return keys::insert;
  case 143: return keys::num_lock;
  case 144: return keys::keypad_0;
  case 154: return keys::keypad_divide;
  case 155: return keys::keypad_multiply;
  case 156: return keys::keypad_subtract;
  case 157: return keys::keypad_add;
  case 158: return keys::keypad_decimal;
  case 160: return keys::keypad_enter;
  case 161: return keys::keypad_equal;
  default: return keys::unbound;
  }
}

int glfw_modifiers(int const meta_state) noexcept {
  return ((meta_state & 0x1) != 0 ? platform::shift_modifier : 0) | ((meta_state & 0x1000) != 0 ? platform::control_modifier : 0)
    | ((meta_state & 0x2) != 0 ? platform::alt_modifier : 0) | ((meta_state & 0x10000) != 0 ? platform::super_modifier : 0);
}

} // namespace corncob::android
