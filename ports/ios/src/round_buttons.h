#pragma once

#include <array>
#include <cstddef>
#include <iterator>
#include "pad.h"
#include "weapon_outline.h"

namespace corncob::ios {

// The round buttons, in flight and on foot, in pad_weapons' order, then pad_actions', and then FAST.
struct round_button {
  game::control_id id;
  char const *label;
  weapon_drawing drawing;
};
std::array<round_button, pad_weapons.size() + pad_actions.size() + 1> constexpr round_buttons{[]{
  using enum weapon_drawing;
  weapon_drawing constexpr drawings[]{guns, missile, cannon, bomb, guns, jump, drop, charge, blast, fast};
  static_assert(std::size(drawings) == pad_weapons.size() + pad_actions.size() + 1);
  std::array<round_button, std::size(drawings)> made{};
  for(std::size_t index{0}; index < pad_weapons.size(); ++index) made[index] = {pad_weapons[index].id, pad_weapons[index].label, drawings[index]};
  for(std::size_t index{0}; index < pad_actions.size(); ++index) {
    made[pad_weapons.size() + index] = {pad_actions[index].id, pad_actions[index].label, drawings[pad_weapons.size() + index]};
  }
  made.back() = {pad_fast.control, "FAST", drawings[made.size() - 1]};
  return made;
}()};

} // namespace corncob::ios
