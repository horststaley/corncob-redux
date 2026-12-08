#pragma once

#include <array>
#include <span>
#include <vector>
#include "graphics/instruments.h"
#include "graphics/raster.h"
#include "render/framebuffer.h"

namespace corncob::graphics {

// Where the 640x350 panel sits in a frame: its top-left corner and how many frame pixels each of its pixels spans.
struct panel_placement {
  double left;
  double top;
  double scale;
};

// Sharp instruments: the gauges' dials, needles and control marks drawn as shapes at the frame's own resolution, over
// the panel the frame already shows. The dials never move, so they are painted once for a frame size.
class sharp_instruments {
public:
  // One shape, in the panel's pixels, drawn as the panel draws: replacing the colour, or lighting the high plane.
  struct shape {
    enum class form : uint8_t {
      box,                                                                     // a: centre; b: half size; width: corner radius.
      ellipse,                                                                 // a: centre; b: radii.
      ring,                                                                    // a: centre; b: radii; width: half the line's width.
      segment,                                                                 // a to b, with round ends; width: half the line's width.
    };
    form kind;
    panel_point a;
    panel_point b;
    double width;
    pixel_operation operation;
    colour_index colour;
    // The frame pixels it can touch: columns [left, right) and rows [top, bottom).
    int left{0};
    int top{0};
    int right{0};
    int bottom{0};
  };

  // How a frame pixel the dials reach is made up: the share still showing the panel under it, and the shares painted
  // black and grey.
  struct dial_pixel {
    float panel;
    float black;
    float grey;
  };

private:
  panel_placement placement;
  int width;
  int height;
  std::vector<shape> dial_shapes;
  std::array<std::vector<shape>, 2> lit_numerals;                              // The altimeter's 1 and 2, drawn with the marks in their lit colour.
  // The frame pixels the dials can reach: columns [left, right) and rows [top, bottom), row by row.
  int left{0};
  int top{0};
  int right{0};
  int bottom{0};
  std::vector<dial_pixel> dial_pixels;
  std::vector<int> columns;                                                    // The panel's column under each frame column.

  shape placed(shape value) const noexcept;

public:
  // Lays out the dials for frames of this size with the panel placed there, and paints them once.
  sharp_instruments(panel_placement const &placement, unsigned int width, unsigned int height);
  bool fits(panel_placement const &placement, unsigned int width, unsigned int height) const noexcept;
  std::span<shape const> dials() const noexcept;
  // A frame's needles and marks, which instrument_marks gives exactly, as shapes, with the altimeter's 1 and 2 coloured
  // for the height in the readings.
  std::vector<shape> marks(std::span<instrument_mark const> marks, instrument_readings const &readings) const;
  // Draws the dials and marks over frame rows [top, bottom), starting from the panel's own pixels and mixing its colours
  // at shapes' edges.
  void draw(render::framebuffer &output, indexed_framebuffer const &panel, std::array<render::rgba_pixel, 16> const &palette, bool monochrome,
            std::span<shape const> marks, int top, int bottom) const;
};

} // namespace corncob::graphics
