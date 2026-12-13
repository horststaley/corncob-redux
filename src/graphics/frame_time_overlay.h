#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include "render/frame_timing.h"
#include "render/framebuffer.h"

namespace corncob::graphics {

// The developer's frame-time readout, over the top left of the window's frame: the last second's frame times, part by
// part, refreshed twice a second, and a graph of the last frames.
class frame_time_overlay {
private:
  std::deque<render::frame_record> second;                                     // The frames of the last second.
  std::deque<double> graph;                                                    // The last frames' totals.
  render::frame_summary shown{};
  render::frame_record latest{};
  double refreshed{-1};

public:
  static unsigned int constexpr graph_frames{240};
  void add(render::frame_record const &record);
  // Draws it, at a size to read in a frame of this size; font is the 8-pixel-high interface font.
  void draw(render::framebuffer &frame, std::span<uint8_t const> font) const;
  // What draw puts over the frame's top left corner, pixel for pixel, for a frame shown from the graphics card.
  render::framebuffer image(unsigned int frame_width, unsigned int frame_height, std::span<uint8_t const> font) const;
};

} // namespace corncob::graphics
