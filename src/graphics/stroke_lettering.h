#pragma once

#include <vector>
#include "graphics/instruments.h"

namespace corncob::graphics {

// Stroke lettering made for Redux, which the sharp instruments' dials and the third-person view's HUD are lettered in:
// each glyph is a few lines on a grid 6 units high, 0 at its top.
using glyph_stroke = std::vector<panel_point>;

// A glyph's strokes, each a line through its points; none for a character the lettering lacks, a space among them.
std::vector<glyph_stroke> stroke_glyph(char letter);

// The span of a glyph's strokes across the grid: with the line's own width, the lettering's width.
double stroke_glyph_width(char letter) noexcept;

} // namespace corncob::graphics
