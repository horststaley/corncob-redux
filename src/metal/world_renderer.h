#pragma once

#include <memory>
#include <string>
#include "graphics/world_backend.h"
#include "render/video_mode.h"

namespace corncob::metal {

// Draws the 3D views with Metal, as gpu::world_renderer draws them with OpenGL: the same geometry, gathered by
// gpu/view_geometry.h, through the same shaders in Metal's language, and finished on the GPU by the same passes. Depth is
// the CPU renderer's reciprocal depth, so nothing has a far plane, and later coplanar artwork wins.
class world_renderer final : public graphics::world_backend {
private:
  struct state;
  std::unique_ptr<state> self;

  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override;
  bool finishes() const noexcept override;
  void keep(graphics::world_frame const &frame, graphics::view_drawing const &drawing) override;
  void complete(graphics::frame_finish const &finish) override;
  void hand_back(render::framebuffer &output) override;

public:
  // Draws on the device, an id<MTLDevice>, and its queue, an id<MTLCommandQueue>, or on the system's default device and a
  // queue of its own where they are null; throws std::runtime_error saying why it cannot draw.
  explicit world_renderer(void *device = nullptr, void *queue = nullptr);
  ~world_renderer() override;
  world_renderer(world_renderer const &) = delete;
  world_renderer &operator=(world_renderer const &) = delete;
  // The device's name, for reports.
  std::string const &device() const noexcept;
  // Why frames can't be finished on the GPU, so that they are read back for the processor to finish; nothing if they can.
  std::string const &finishing_failure() const noexcept;
  // The last frame finished on the GPU, an id<MTLTexture> whose first row is the frame's top, and its size; none before
  // the first. Shown after it on the same queue, it is shown finished.
  void *finished_texture() const noexcept;
  render::video_size finished_size() const noexcept;
  void *command_queue() const noexcept;
};

} // namespace corncob::metal
