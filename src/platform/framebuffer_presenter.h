#pragma once

#include <memory>
#include "render/framebuffer.h"
#include "render/video_mode.h"

struct GLFWwindow;

namespace corncob::platform {

// Shows frames in the window, through its own OpenGL context: a legacy context's fixed pipeline, or, in a core
// profile context, a shader, which can also show a frame the GPU renderer finished in that context without its
// pixels ever reaching the processor.
class framebuffer_presenter {
private:
  GLFWwindow &window;
  render::display_aspect aspect;
  unsigned int texture{0};
  unsigned int texture_width{render::screen_layout::width};
  unsigned int texture_height{render::screen_layout::height};
  struct core_drawing;
  std::unique_ptr<core_drawing> core;                                          // In a core profile context only.

  // Clears the window and returns the frame's viewport in it, or false if the window has no area.
  bool begin(unsigned int width, unsigned int height);
  void finish();

public:
  framebuffer_presenter(GLFWwindow &window, render::display_aspect aspect);
  ~framebuffer_presenter();
  framebuffer_presenter(framebuffer_presenter const &) = delete;
  framebuffer_presenter &operator=(framebuffer_presenter const &) = delete;
  framebuffer_presenter(framebuffer_presenter &&) = delete;
  framebuffer_presenter &operator=(framebuffer_presenter &&) = delete;
  // Whether the window's context is a core profile one, which can show a texture of its own directly.
  bool core_profile() const noexcept {return core != nullptr;}
  void present(render::framebuffer const &source);
  // In a core profile context: shows the texture, an RGBA8 frame of this size whose first row is its top, and over its
  // top left corner, pixel for pixel, the overlay, if any.
  void present(unsigned int frame_texture, render::video_size size, render::framebuffer const *overlay = nullptr);
};

} // namespace corncob::platform
