#include "page_canvas.h"

namespace corncob::graphics {

page_canvas::page_canvas(render::framebuffer &target, std::span<uint8_t const> const font, menu_screen const &screen, std::string *const said) :
  detail{screen.thumb > 0 ? 2 : 1},
  left{screen.left * detail},
  top{screen.top * detail},
  canvas{target, font, 16, static_cast<unsigned int>(screen.across * detail), static_cast<unsigned int>(screen.down * detail)},
  said{said} {
  canvas.clear(paper);
}
int page_canvas::pixels(size const letters) const noexcept {
  /// How many pixels each of the font's is drawn as: labels stand between the others only where the page is fine enough
  switch(letters) {
  case size::small:
    return detail;
  case size::label:
    return detail == 1 ? 1 : 3;
  case size::title:
    return 2 * detail;
  }
  return detail;
}
int page_canvas::letter(size const letters) const noexcept {
  return 8 * pixels(letters) / detail;
}
void page_canvas::fill(box const &area, render::rgba_pixel const colour) {
  canvas.rectangle(left + area.left * detail, top + area.top * detail, left + area.right * detail, top + area.bottom * detail, colour);
}
void page_canvas::outline(box const &area, render::rgba_pixel const colour) {
  for(int n{0}; n != detail; ++n) canvas.box(left + area.left * detail + n, top + area.top * detail + n, left + area.right * detail - n, top + area.bottom * detail - n, colour);
}
void page_canvas::card(box const &area, bool const chosen) {
  fill(area, chosen ? chosen_paper : paper);
  outline(area, chosen ? white : line);
}
void page_canvas::text(int const x, int const middle, std::string_view const words, size const letters, render::rgba_pixel const colour, align const side) {
  if(said) said->append(words).push_back('\n');
  write(x, middle, words, letters, colour, side);
}
void page_canvas::write(int const x, int const middle, std::string_view const words, size const letters, render::rgba_pixel const colour, align const side) {
  int const each{pixels(letters)};
  int const wide{static_cast<int>(words.size()) * 8 * each};
  int const from{left + x * detail - (side == align::left ? 0 : side == align::middle ? wide / 2 : wide)};
  canvas.text(from, top + middle * detail - 8 * each, words, colour, static_cast<unsigned int>(each));
}
void page_canvas::lettered(int x, int const middle, std::string_view const words, size const letters, render::rgba_pixel const colour) {
  auto const mark{words.find('\\')};
  auto const before{words.substr(0, mark)};
  if(said) said->append(before).append(words.substr(std::min(mark, words.size() - 1) + 1)).push_back('\n');
  write(x, middle, before, letters, colour, align::left);
  x += static_cast<int>(before.size()) * letter(letters);
  write(x, middle, words.substr(mark + 1, 1), letters, yellow, align::left);
  write(x + letter(letters), middle, words.substr(mark + 2), letters, colour, align::left);
}
void page_canvas::ring(int const x, int const middle, int const radius, render::rgba_pixel const colour) {
  int const outer{radius * detail};
  int const inner{outer - detail};
  for(int down{-outer}; down != outer; ++down) {
    for(int across{-outer}; across != outer; ++across) {
      // By each pixel's middle, so that the ring is the same on every side.
      int const away{(2 * across + 1) * (2 * across + 1) + (2 * down + 1) * (2 * down + 1)};
      if(away > 4 * outer * outer || away <= 4 * inner * inner) continue;
      int const column{left + x * detail + across};
      int const row{top + middle * detail + down};
      canvas.rectangle(column, row, column + 1, row + 1, colour);
    }
  }
}
void page_canvas::arrow(int const left, int const middle, render::rgba_pixel const colour) {
  for(int n{0}; n != 24; ++n) fill({left + n, middle - 16 + n * 2 / 3, left + 1 + n, middle + 16 - n * 2 / 3}, colour);
}

} // namespace corncob::graphics
