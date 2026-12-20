#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>
#include "vectorstorm/vector/vector2.h"
#include "maths/random.h"
#include "render/framebuffer.h"
#include "render/video_mode.h"

namespace corncob::graphics {

using screen_point = vec2<int>;
using colour_index = uint8_t;

// Where a frame has been drawn in since it was cleared: for each row, a bit for each block of columns drawn in, the
// row's columns split into at most 32 blocks of 1 << shift.
struct drawn_rows {
  std::vector<uint32_t> blocks;
  unsigned int shift{0};

  void clear(unsigned int const width, unsigned int const height) {
    shift = 0;
    while(((width + (1u << shift) - 1) >> shift) > 32) ++shift;
    blocks.assign(height, 0);
  }
  // Columns [left, right) of row y, right beyond left.
  void add(int const y, int const left, int const right) noexcept {
    unsigned int const first{static_cast<unsigned int>(left) >> shift};
    unsigned int const last{static_cast<unsigned int>(right - 1) >> shift};
    blocks[static_cast<size_t>(y)] |= ((2u << last) - 1) & ~((1u << first) - 1);
  }
  // Calls `columns(left, right)` for each run of blocks drawn in, of these bits of a row's: its columns [left, right),
  // as far as the row's width.
  template<typename columns_function>
  void runs(uint32_t bits, unsigned int const width, columns_function &&columns) const {
    for(unsigned int block{0}; bits != 0; bits >>= 1, ++block) {
      if((bits & 1u) == 0) continue;
      unsigned int end{block + 1};
      for(bits >>= 1; (bits & 1u) != 0; bits >>= 1) ++end;
      columns(block << shift, std::min(width, end << shift));
      block = end;
    }
  }
};

struct clip_rectangle {
  int left;
  int top;
  int right;
  int bottom;
};

bool clip_wire_line(screen_point &start, screen_point &end, clip_rectangle const &bounds) noexcept;

class colour_target;

struct indexed_framebuffer {
  unsigned int width{render::screen_layout::width};
  unsigned int height{render::screen_layout::height};
  bool monochrome{false};
  std::vector<colour_index> pixels = std::vector<colour_index>(render::screen_layout::pixel_count);
  colour_target *colour{nullptr};                                              // Modern look: drawing also writes full colour here.
  drawn_rows *written{nullptr};                                                // When set, each pixel drawn is added.
};

using random_source = maths::random_source;

enum class pixel_operation {
  replace,
  high_plane,
};

class raster {
private:
  indexed_framebuffer &target;
  clip_rectangle bounds;
  random_source &random;
  pixel_operation operation;

  bool clip_line(screen_point &start, screen_point &end) const noexcept;
  void raw_pixel(int x, int y, colour_index colour, bool patterned = true) noexcept;
  void span(int y, int left, int right, colour_index colour, uint8_t mask = 0xff) noexcept;

public:
  raster(indexed_framebuffer &target, clip_rectangle bounds, random_source &random, pixel_operation operation = pixel_operation::replace);
  void point(screen_point const &position, colour_index colour) noexcept;
  void line(screen_point start, screen_point end, colour_index colour) noexcept;
  void wire(screen_point start, screen_point end, colour_index colour) noexcept;
  void polygon(std::span<screen_point const> vertices, colour_index colour) noexcept;
  void disc(screen_point const &centre, int diameter, colour_index colour) noexcept;
};

} // namespace corncob::graphics
