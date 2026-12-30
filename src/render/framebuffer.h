#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include "render/video_mode.h"

namespace corncob::render {

struct screen_layout {
  static unsigned int constexpr width{640};
  static unsigned int constexpr height{350};
  static unsigned int constexpr pixel_count{width * height};
  static unsigned int constexpr mask_stride{width / 8};
  static unsigned int constexpr mask_bytes{mask_stride * height};
  static int constexpr display_width{640};
  static int constexpr crt_height{480};
};

struct rgba_pixel {
  uint8_t red;
  uint8_t green;
  uint8_t blue;
  uint8_t alpha{255};
};
static_assert(sizeof(rgba_pixel) == 4);

struct framebuffer {
  unsigned int width{screen_layout::width};
  unsigned int height{screen_layout::height};
  std::vector<rgba_pixel> pixels{screen_layout::pixel_count};
};

enum class display_aspect {
  square_pixels,
  crt
};

// A place in a frame, in its pixels.
struct frame_point {
  double x;
  double y;
};

struct viewport {
  int x;
  int y;
  int width;
  int height;
};

viewport fit_viewport(int width, int height, int source_width = screen_layout::width, int source_height = screen_layout::height,
                      display_aspect aspect = display_aspect::square_pixels) noexcept;
// The place in a frame of this size that a point of the screen shows, the frame filling the rectangle at left and top,
// in the point's units. A point outside the rectangle gives a place outside the frame.
frame_point point_in_frame(double x, double y, double left, double top, double width, double height, video_size frame) noexcept;
// The point of the screen that shows a place of that frame.
frame_point point_on_screen(frame_point place, double left, double top, double width, double height, video_size frame) noexcept;

} // namespace corncob::render
