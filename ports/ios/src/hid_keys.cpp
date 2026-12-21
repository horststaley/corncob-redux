#include "hid_keys.h"
#include "platform/key_codes.h"

namespace corncob::ios {

namespace keys = platform::key;

int glfw_key(long const hid_usage) noexcept {
  // Letters, then digits 1 to 9 and 0, run in order in both.
  if(hid_usage >= 0x04 && hid_usage <= 0x1d) return keys::letter_a + static_cast<int>(hid_usage - 0x04);
  if(hid_usage >= 0x1e && hid_usage <= 0x26) return keys::digit_0 + 1 + static_cast<int>(hid_usage - 0x1e);
  if(hid_usage >= 0x3a && hid_usage <= 0x45) return keys::function(1 + static_cast<int>(hid_usage - 0x3a));
  if(hid_usage >= 0x68 && hid_usage <= 0x73) return keys::function(13 + static_cast<int>(hid_usage - 0x68));
  if(hid_usage >= 0x59 && hid_usage <= 0x61) return keys::keypad_1 + static_cast<int>(hid_usage - 0x59);
  switch(hid_usage) {
  case 0x27: return keys::digit_0;
  case 0x28: return keys::enter;
  case 0x29: return keys::escape;
  case 0x2a: return keys::backspace;
  case 0x2b: return keys::tab;
  case 0x2c: return keys::space;
  case 0x2d: return keys::minus;
  case 0x2e: return keys::equal;
  case 0x2f: return keys::left_bracket;
  case 0x30: return keys::right_bracket;
  case 0x31: return keys::backslash;
  case 0x32: return keys::backslash;                                           // The ISO keyboard's key beside Return.
  case 0x33: return keys::semicolon;
  case 0x34: return keys::apostrophe;
  case 0x35: return keys::grave_accent;
  case 0x36: return keys::comma;
  case 0x37: return keys::period;
  case 0x38: return keys::slash;
  case 0x39: return keys::caps_lock;
  case 0x46: return keys::print_screen;
  case 0x47: return keys::scroll_lock;
  case 0x48: return keys::pause;
  case 0x49: return keys::insert;
  case 0x4a: return keys::home;
  case 0x4b: return keys::page_up;
  case 0x4c: return keys::erase;
  case 0x4d: return keys::end;
  case 0x4e: return keys::page_down;
  case 0x4f: return keys::right;
  case 0x50: return keys::left;
  case 0x51: return keys::down;
  case 0x52: return keys::up;
  case 0x53: return keys::num_lock;
  case 0x54: return keys::keypad_divide;
  case 0x55: return keys::keypad_multiply;
  case 0x56: return keys::keypad_subtract;
  case 0x57: return keys::keypad_add;
  case 0x58: return keys::keypad_enter;
  case 0x62: return keys::keypad_0;
  case 0x63: return keys::keypad_decimal;
  case 0x64: return keys::world_1;                                             // The ISO keyboard's key beside the left Shift.
  case 0x65: return keys::menu;
  case 0x67: return keys::keypad_equal;
  case 0xe0: return keys::left_control;
  case 0xe1: return keys::left_shift;
  case 0xe2: return keys::left_alt;
  case 0xe3: return keys::left_super;
  case 0xe4: return keys::right_control;
  case 0xe5: return keys::right_shift;
  case 0xe6: return keys::right_alt;
  case 0xe7: return keys::right_super;
  default: return keys::unbound;
  }
}

} // namespace corncob::ios
