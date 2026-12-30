#pragma once

#include <string_view>
#include "metal/world_renderer.h"

// The GPU renderer that touch_game draws with, and what its logs call the app. Each app that is built from touch_game.cpp has
// a header of this name.
namespace corncob::ios {

using port_renderer = metal::world_renderer;
inline std::string_view constexpr port_name{"iOS"};

} // namespace corncob::ios
