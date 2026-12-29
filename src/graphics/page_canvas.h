#pragma once

#include <string>
#include <string_view>
#include "graphics/interface.h"
#include "graphics/menu_screen.h"

namespace corncob::graphics {

// A page of large boxes to tap, in the menus' colours and letters, that fills its screen. Places are the screen's units
// from where its 640 begin: for fingers drawn twice as finely, which has room for letters between the sizes a coarser page
// has.
class page_canvas {
public:
  enum class size {
    small,
    label,
    title,
  };
  enum class align {
    left,
    middle,
    right,
  };
  struct box {
    int left;
    int top;
    int right;
    int bottom;
  };
  static render::rgba_pixel constexpr paper{0, 0, 170};
  static render::rgba_pixel constexpr chosen_paper{0, 0, 85};
  static render::rgba_pixel constexpr line{85, 85, 255};
  static render::rgba_pixel constexpr yellow{255, 255, 85};
  static render::rgba_pixel constexpr white{255, 255, 255};
  static render::rgba_pixel constexpr grey{170, 170, 170};
  static render::rgba_pixel constexpr cyan{85, 255, 255};
  static render::rgba_pixel constexpr green{85, 255, 85};

private:
  int detail;
  int left;
  int top;
  interface_canvas canvas;
  std::string *said;

  int pixels(size letters) const noexcept;
  void write(int x, int middle, std::string_view words, size letters, render::rgba_pixel colour, align side);

public:
  // Everything written on the page goes to said as well, a line for each.
  page_canvas(render::framebuffer &target, std::span<uint8_t const> font, menu_screen const &screen, std::string *said = nullptr);
  // How wide a letter is.
  int letter(size letters) const noexcept;
  void fill(box const &area, render::rgba_pixel colour);
  void outline(box const &area, render::rgba_pixel colour);
  // A box to tap: dark with a white edge while it is the one chosen.
  void card(box const &area, bool chosen);
  // Words centred down on middle, from, about or up to x.
  void text(int x, int middle, std::string_view words, size letters, render::rgba_pixel colour, align side = align::left);
  // Words with a backslash before the letter that stands for them, which shows in yellow.
  void lettered(int x, int middle, std::string_view words, size letters, render::rgba_pixel colour);
  // The edge of a round button about there.
  void ring(int x, int middle, int radius, render::rgba_pixel colour);
  // A triangle pointing right, larger than the font's.
  void arrow(int left, int middle, render::rgba_pixel colour);
};

} // namespace corncob::graphics
