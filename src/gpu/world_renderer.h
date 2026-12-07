#pragma once

#include <array>
#include <string>
#include "graphics/world_backend.h"
#include "gpu/gl_api.h"

namespace corncob::gpu {

// Draws the 3D views with OpenGL 3.3 core into an offscreen target, then reads them back into the frame.
// Depth is the CPU renderer's reciprocal depth, so nothing has a far plane, and later coplanar artwork wins.
class world_renderer final : public graphics::world_backend {
private:
  gl_context &context;
  gl_api api;
  std::string description;
  GLuint framebuffer{0};
  GLuint colour{0};
  GLuint depth{0};
  render::video_size target{0, 0};
  struct program {
    GLuint id{0};
    GLint frame_size{-1};
    GLint lens{-1};
    GLint rear{-1};
    GLint pixel_scale{-1};
    GLint palette{-1};
    GLint frame{-1};
    GLint horizon{-1};
    GLint full_colour{-1};
    GLint base{-1};
    GLint haze{-1};
    GLint haze_colour{-1};
    GLint haze_scale{-1};
    GLint extent{-1};
  };
  enum shader_kind : unsigned int {
    background_shader,
    polygon_shader,
    line_shader,
    point_shader,
    disc_shader,
    star_shader,
    shader_count,
  };
  std::array<program, shader_count> programs{};
  std::array<GLuint, shader_count> arrays{};
  std::array<GLuint, shader_count> buffers{};
  // The full-colour look's tables: the palette effects', haze's weights, the sky's colours, and where the horizon
  // splits each of the view's rows.
  enum table_kind : unsigned int {
    effects_table,
    haze_table,
    sky_table,
    split_table,
    table_count,
  };
  std::array<GLuint, table_count> tables{};

  void resize(render::video_size size);
  void release() noexcept;
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override;

public:
  // Compiles its shaders in the context; throws std::runtime_error saying why it cannot draw.
  explicit world_renderer(gl_context &context);
  ~world_renderer() override;
  world_renderer(world_renderer const &) = delete;
  world_renderer &operator=(world_renderer const &) = delete;
  // The context's renderer and version, for reports.
  std::string const &device() const noexcept {return description;}
};

} // namespace corncob::gpu
