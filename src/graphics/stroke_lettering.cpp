#include "stroke_lettering.h"

namespace corncob::graphics {

std::vector<glyph_stroke> stroke_glyph(char const letter) {
  /// Stroke lettering drawn for Redux, on a grid 6 units high whose width stroke_glyph_width gives
  switch(letter) {
  case '0': return {{{1, 0}, {2, 0}, {3, 1}, {3, 5}, {2, 6}, {1, 6}, {0, 5}, {0, 1}, {1, 0}}};
  case '1': return {{{0.5, 1}, {1.5, 0}, {1.5, 6}}};
  case '2': return {{{0, 1}, {1, 0}, {2, 0}, {3, 1}, {3, 2}, {0, 6}, {3, 6}}};
  case '3': return {{{0, 1}, {1, 0}, {2, 0}, {3, 1}, {3, 2}, {2, 3}, {1, 3}}, {{2, 3}, {3, 4}, {3, 5}, {2, 6}, {1, 6}, {0, 5}}};
  case '4': return {{{2.5, 6}, {2.5, 0}, {0, 4}, {3, 4}}};
  case '5': return {{{3, 0}, {0, 0}, {0, 2.5}, {2, 2.5}, {3, 3.5}, {3, 5}, {2, 6}, {1, 6}, {0, 5}}};
  case '6': return {{{3, 1}, {2, 0}, {1, 0}, {0, 1}, {0, 5}, {1, 6}, {2, 6}, {3, 5}, {3, 4}, {2, 3}, {1, 3}, {0, 4}}};
  case '7': return {{{0, 0}, {3, 0}, {3, 1}, {1, 6}}};
  case '8': return {{{1, 0}, {2, 0}, {3, 1}, {3, 2}, {2, 3}, {1, 3}, {0, 2}, {0, 1}, {1, 0}}, {{1, 3}, {2, 3}, {3, 4}, {3, 5}, {2, 6}, {1, 6}, {0, 5}, {0, 4}, {1, 3}}};
  case '9': return {{{0, 5}, {1, 6}, {2, 6}, {3, 5}, {3, 1}, {2, 0}, {1, 0}, {0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 2}}};
  case 'C': return {{{4, 1}, {3, 0}, {1, 0}, {0, 1}, {0, 5}, {1, 6}, {3, 6}, {4, 5}}};
  case 'H': return {{{0, 0}, {0, 6}}, {{4, 0}, {4, 6}}, {{0, 3}, {4, 3}}};
  case 'N': return {{{0, 6}, {0, 0}, {4, 6}, {4, 0}}};
  case 'E': return {{{3, 0}, {0, 0}, {0, 6}, {3, 6}}, {{0, 3}, {2, 3}}};
  case 'S': return {{{3, 1}, {2, 0}, {1, 0}, {0, 1}, {0, 2}, {1, 3}, {2, 3}, {3, 4}, {3, 5}, {2, 6}, {1, 6}, {0, 5}}};
  case 'W': return {{{0, 0}, {1.5, 6}, {3, 2}, {4.5, 6}, {6, 0}}};
  // A comma hangs a little below the line, as a digit group's does.
  case ',': return {{{0.5, 5.4}, {0.5, 6}, {0, 7}}};
  case '-': return {{{0, 3}, {3, 3}}};
#ifndef N64
  case 'A': return {{{0, 6}, {2, 0}, {4, 6}}, {{0.8, 3.7}, {3.2, 3.7}}};
  case 'B': return {{{0, 0}, {0, 6}, {2, 6}, {3, 5}, {3, 4}, {2, 3}, {0, 3}}, {{0, 0}, {2, 0}, {3, 1}, {3, 2}, {2, 3}}};
  case 'D': return {{{0, 0}, {0, 6}, {2, 6}, {3.5, 4.5}, {3.5, 1.5}, {2, 0}, {0, 0}}};
  case 'F': return {{{3, 0}, {0, 0}, {0, 6}}, {{0, 3}, {2, 3}}};
  case 'G': return {{{4, 1}, {3, 0}, {1, 0}, {0, 1}, {0, 5}, {1, 6}, {3, 6}, {4, 5}, {4, 3.2}, {2.5, 3.2}}};
  case 'I': return {{{0, 0}, {0, 6}}};
  case 'K': return {{{0, 0}, {0, 6}}, {{3.5, 0}, {0, 3.6}}, {{1.2, 2.5}, {3.5, 6}}};
  case 'L': return {{{0, 0}, {0, 6}, {3, 6}}};
  case 'M': return {{{0, 6}, {0, 0}, {2.5, 4}, {5, 0}, {5, 6}}};
  case 'O': return {{{1, 0}, {3, 0}, {4, 1}, {4, 5}, {3, 6}, {1, 6}, {0, 5}, {0, 1}, {1, 0}}};
  case 'P': return {{{0, 6}, {0, 0}, {2, 0}, {3, 1}, {3, 2.3}, {2, 3.3}, {0, 3.3}}};
  case 'R': return {{{0, 6}, {0, 0}, {2, 0}, {3, 1}, {3, 2.2}, {2, 3.2}, {0, 3.2}}, {{1.7, 3.2}, {3.3, 6}}};
  case 'T': return {{{0, 0}, {4, 0}}, {{2, 0}, {2, 6}}};
  case 'U': return {{{0, 0}, {0, 5}, {1, 6}, {3, 6}, {4, 5}, {4, 0}}};
  case 'V': return {{{0, 0}, {2, 6}, {4, 0}}};
  case 'Y': return {{{0, 0}, {2, 3}, {4, 0}}, {{2, 3}, {2, 6}}};
  case ':': return {{{0, 1.8}, {0, 2.2}}, {{0, 4.8}, {0, 5.2}}};
#endif
  default: return {};
  }
}

double stroke_glyph_width(char const letter) noexcept {
  /// The span of a glyph's strokes, which with the line's own width is the lettering's width
  switch(letter) {
  case 'C':
  case 'H':
  case 'N':
    return 4;
  case 'W':
    return 6;
  case ',':
    return 0.5;
#ifndef N64
  case 'A':
  case 'G':
  case 'O':
  case 'T':
  case 'U':
  case 'V':
  case 'Y':
    return 4;
  case 'D':
  case 'K':
    return 3.5;
  case 'M':
    return 5;
  case 'I':
  case ':':
    return 0;
#endif
  default:
    return 3;
  }
}

} // namespace corncob::graphics
