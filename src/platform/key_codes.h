#pragma once

// Portable GLFW key identifiers, kept independent of the windowing library so
// bindings, saved settings and the headless menus use the same vocabulary.
namespace corncob::platform::key {

inline int constexpr unbound{-1}, space{32};
inline int constexpr apostrophe{39}, comma{44}, minus{45}, period{46}, slash{47}, digit_0{48}, semicolon{59}, equal{61};
inline int constexpr letter_a{65}, letter_z{90}, left_bracket{91}, backslash{92}, right_bracket{93}, grave_accent{96}, world_1{161};
inline int constexpr escape{256}, enter{257}, tab{258}, backspace{259}, insert{260}, erase{261};
inline int constexpr right{262}, left{263}, down{264}, up{265}, page_up{266}, page_down{267}, home{268}, end{269};
inline int constexpr caps_lock{280}, scroll_lock{281}, num_lock{282}, print_screen{283}, pause{284}, first_function{290}, last_help_function{293},
                     last_function{314};
inline int constexpr keypad_0{320}, keypad_1{321}, keypad_2{322}, keypad_3{323}, keypad_4{324}, keypad_5{325}, keypad_6{326}, keypad_7{327}, keypad_8{328},
                     keypad_9{329}, keypad_decimal{330}, keypad_divide{331}, keypad_multiply{332}, keypad_subtract{333}, keypad_add{334},
                     keypad_enter{335}, keypad_equal{336};
inline int constexpr left_shift{340}, left_control{341}, left_alt{342}, left_super{343}, right_shift{344}, right_control{345}, right_alt{346},
                     right_super{347}, menu{348}, last{348};

// A letter's key, 'A' to 'Z', and function key F1 onwards.
constexpr int letter(char const upper) noexcept {return letter_a + (upper - 'A');}
constexpr int function(int const number) noexcept {return first_function + number - 1;}

constexpr bool valid(int const code) noexcept {
  return code == unbound || (code >= 32 && code <= 96) || code == 161 || code == 162 || (code >= escape && code <= last);
}

} // namespace corncob::platform::key

namespace corncob::platform {

// GLFW's key actions and modifier bits, which every platform's keys arrive as.
enum class key_action : int {
  release = 0,
  press = 1,
  repeat = 2,
};
inline int constexpr shift_modifier{0x1}, control_modifier{0x2}, alt_modifier{0x4}, super_modifier{0x8};

} // namespace corncob::platform
