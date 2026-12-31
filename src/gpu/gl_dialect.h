#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>

// What the GPU renderer decides from what an OpenGL context says of itself: plain decisions, which call no OpenGL.

namespace corncob::gpu {

// What a context says of itself.
struct context_facts {
  char const *version{nullptr};                                                // GL_VERSION, which ends in a zero; null for none.
  int major{0};
  int minor{0};
  int targets{0};                                                              // How many it can draw into at once.
  bool draws_floats{false};                                                    // Whether it lists GL_EXT_color_buffer_float,
  bool blends_floats{false};                                                   // and GL_EXT_float_blend.
};

// Which OpenGL a context has that the renderer can use: the desktop's, or OpenGL ES, a phone's.
struct gl_dialect {
  bool es{false};
  int major{0};
  int minor{0};
  bool blends_floats{false};                                                   // Whether it can blend into a 32-bit floating-point target.

  bool least(int wanted_major, int wanted_minor) const noexcept;
  // Whether its shaders can fuse a multiplication and an addition into one rounding.
  bool fuses() const noexcept;
  // A shader's first line, which names its language's version, without the line's end.
  std::string version_line() const;
};

// The outputs a pixel may have, by their bits in a choice of them, and the most that are drawn at once: every OpenGL ES
// has four targets at the least, and some have no more.
enum output_kind : unsigned int {
  colour_output,
  glow_output,
  depth_output,
  index_output,
  order_output,
  output_count,
};
inline unsigned int constexpr place_count{4};

// The dialect, or why the renderer can't use the context: the first thing it lacks, as the end of a sentence about it.
std::expected<gl_dialect, std::string> classify_context(context_facts const &said);

// Whether a frame can be finished on the GPU exactly as the processor finishes it, whose own code may fuse a multiplication
// and an addition; otherwise the views are read back, and the processor finishes it.
bool finishes_frames(gl_dialect const &dialect, bool processor_fuses) noexcept;

// Which target each output goes to, by its kind, for a choice of outputs with the bit 1u << kind for each. The palette
// index and the draw order share a place, and so a choice of both has none, and neither has one of anything else.
std::optional<std::array<unsigned int, output_count>> output_places(unsigned int outputs) noexcept;

// Part of a frame, in pixels.
struct pixel_rectangle {
  std::size_t left{0};
  std::size_t top{0};
  std::size_t width{0};
  std::size_t height{0};
};

// The first of the four channels of each pixel handed back, tightly packed, into its place in a frame of one channel, whose
// rows are row_length long. A channel has 1 or 4 bytes. Whether it could: if not, nothing is written. The two don't overlap.
bool take_first_channel(std::span<std::byte const> pixels, std::size_t channel_bytes, pixel_rectangle const &part, std::span<std::byte> frame, std::size_t row_length) noexcept;

// The linear level, out of 65535, that a share of the brightest stands for, as the resolving shader brings it back.
int linear_level(float share) noexcept;

} // namespace corncob::gpu
