#pragma once

#include <memory>
#include <string_view>
#include "metal/world_renderer.h"

// The GPU renderer that touch_game draws with, and what its logs call the app. Each app that is built from touch_game.cpp has
// a header of this name.
namespace corncob::ios {

using port_renderer = metal::world_renderer;
inline std::unique_ptr<port_renderer> make_port_renderer(void *const device, void *const queue, metal::chip_watch *const watch) {
  return std::make_unique<port_renderer>(device, queue, watch);
}
inline std::string_view constexpr port_name{"iOS"};

} // namespace corncob::ios
