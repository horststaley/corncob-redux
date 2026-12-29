#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include "gpu/world_renderer.h"
#include "metal/chip_watch.h"

// The GPU renderer that touch_game draws with, and what its logs call the app: the desktop's own, in the phone's OpenGL ES.
namespace corncob::ios {

class port_renderer final : public gpu::world_renderer {
public:
  using world_renderer::world_renderer;
  // The frame finished last, as shown_frame has it: the texture's name.
  void *finished_texture() const noexcept {return reinterpret_cast<void *>(static_cast<std::uintptr_t>(world_renderer::finished_texture()));}
  // None is once begun: the app begins no frame while the GPU is behind (android::gpu_frames).
  bool take_dropped() noexcept {return false;}
};
// The device is the app's android::screen_presenter. Throws std::exception saying why there can be none.
std::unique_ptr<port_renderer> make_port_renderer(void *device, void *queue, metal::chip_watch *watch);
inline std::string_view constexpr port_name{"Android"};

} // namespace corncob::ios
