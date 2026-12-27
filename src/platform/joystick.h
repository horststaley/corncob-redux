#pragma once

#include <optional>
#include <vector>
#include "game/joystick.h"
#include "game/two_players.h"

namespace corncob::platform {

std::optional<game::joystick_sample> poll_joystick(int requested);
// The controllers two players can fly with, by device index, and one of them as it is held now.
std::vector<int> connected_pads();
game::pad_sample poll_pad(int device);

} // namespace corncob::platform
