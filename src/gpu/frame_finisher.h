#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "graphics/raster.h"
#include "graphics/world_backend.h"
#include "gpu/gl_api.h"

namespace corncob::gpu {

// Finishes a frame on the graphics card from the views the world renderer kept there, exactly as scene_renderer
// finishes one on the processor: the shadows the processor cast darken the views where nothing nearer hides them, glow
// spreads from the views' lights, and what the processor draws around and over the views goes on top. The frame stays
// on the card, to be shown from there, or read back whole.
class frame_finisher {
public:
  struct view {
    graphics::clip_rectangle bounds;
    double pixel_scale;
    bool glowing;
  };
  // What the world renderer kept of a frame's views: textures the frame's size, each 0 where it kept none.
  struct kept_views {
    render::video_size size{0, 0};
    GLuint colour{0};                                                          // RGBA8; the alpha is how much shows through the clouds, while veiled.
    GLuint depths{0};                                                          // R32F, the reciprocal depth.
    GLuint indices{0};                                                         // R8, the palette index.
    GLuint glow{0};                                                            // R8, the glow out of 255.
    GLuint linear_levels{0};                                                   // R16UI, each sRGB level in linear light.
    std::vector<view> views;
    bool veiled{false};
  };

  // Whether a context of this version can finish frames exactly as the processor does: it must fuse multiply-adds
  // where the processor does, which needs OpenGL 4.0 or OpenGL ES 3.2.
  static bool possible(gl_dialect const &dialect) noexcept;
  // Compiles its shaders in the current context, which must be current whenever it is used, and when it is
  // destroyed unless it was abandoned.
  frame_finisher(gl_api const &api, gl_dialect const &dialect);
  ~frame_finisher();
  frame_finisher(frame_finisher const &) = delete;
  frame_finisher &operator=(frame_finisher const &) = delete;
  // Once its context is lost, which frees what was made in it: destroying it then calls no OpenGL.
  void abandon() noexcept {abandoned = true;}
  void finish(kept_views const &kept, graphics::frame_finish const &finish);
  // The last frame finished, as an RGBA8 texture whose first row is the frame's top, and its size.
  GLuint texture() const noexcept {return composed;}
  render::video_size size() const noexcept {return frame;}
  // Reads it back into the output, which takes its size.
  void read(render::framebuffer &output);

private:
  gl_api const &api;
  enum program_kind : unsigned int {
    shadow_program,
    resolve_program,
    accumulate_program,
    downsample_program,
    prefix_program,
    spread_program,
    combine_program,
    compose_program,
    apply_program,
    program_count,
  };
  bool abandoned{false};
  std::array<GLuint, program_count> programs{};
  GLuint empty_array{0};
  GLuint shadow_array{0};
  GLuint shadow_buffer{0};
  render::video_size frame{0, 0};
  // The frame's size: the strongest shadow on each pixel and, beside a depth buffer, the first one's haze or level;
  // the views as lit, shadows and all; what the processor draws, as last uploaded; and the finished frame.
  GLuint strengths{0};
  GLuint firsts{0};
  GLuint first_depth{0};
  GLuint lit{0};
  GLuint layer{0};
  GLuint composed{0};
  std::vector<render::rgba_pixel> uploaded;
  // Glow's grid, a view's cells or its half-size cells, sized for the largest view's: each channel's light, a copy to
  // blur into and out of, the running sums at every few cells, and each cell's glow; and the tables that place each
  // pixel between the cells, and the curve the light saturates by.
  render::video_size grid{0, 0};
  GLuint tight{0};
  GLuint wide{0};
  GLuint blurred{0};
  GLuint prefix{0};
  GLuint added{0};
  GLuint rows{0};
  GLuint columns{0};
  GLuint curve{0};
  GLuint tones{0};                                                             // Shadows' colours, four rows of them.
  std::vector<std::pair<GLuint, GLuint>> targets;                              // Each texture drawn into, and its framebuffer.

  GLuint target(GLuint texture);
  void resize(render::video_size size);
  void resize_grid(render::video_size size);
  void draw(program_kind kind, render::video_size size);
  GLint uniform(program_kind kind, char const *name) const;
  void bind(unsigned int unit, GLuint texture);
  void shadows(kept_views const &kept, graphics::frame_finish const &finish);
  void bloom(kept_views const &kept, view const &glowing, std::span<float const> levels);
  void upload_layer(render::framebuffer const &source);
  void release() noexcept;
};

} // namespace corncob::gpu
