#pragma once

#include <bitset>
#include <string>
#include <string_view>
#include "graphics/interface.h"

namespace corncob::graphics {

class menu_canvas {
private:
  interface_canvas &canvas;
  unsigned int foreground{7};
  unsigned int background{1};
  unsigned int border{14};
  unsigned int emphasis{14};
  std::string shown_name;                                                     // The screen's name as last drawn.

public:
  static unsigned int constexpr columns{80};
  static unsigned int constexpr rows{25};
  // Which of its cells hold a letter or a mark, row after row.
  using lettering = std::bitset<std::size_t{columns} * rows>;

private:
  lettering drawn;
  lettering sides;                                                            // Those of drawn that hold a panel's side or a bar.

  void mark(int column, int row, char letter) noexcept;
  void mark_line(int column, int row, std::string_view line) noexcept;

public:
  explicit menu_canvas(interface_canvas &canvas);
  void clear();
  void colours(unsigned int foreground, unsigned int background, unsigned int border, unsigned int emphasis = 14);
  void shadow(int left, int top, int right, int bottom);
  void text(int column, int row, std::string_view text, unsigned int colour = 16, unsigned int background = 16);
  // For a menu whose lines aren't rows of cells: from a pixel on, in a colour of its own.
  void text_at(int x, int y, std::string_view text, render::rgba_pixel colour);
  void rich_text(int column, int row, std::string_view text, unsigned int colour = 16, unsigned int width = columns);
  void rich_text(int column, int row, std::string_view text, unsigned int colour, unsigned int width, bool &highlighted);
  void panel(int left, int top, int right, int bottom, unsigned int colour = 16, bool double_border = false, bool shadow = true);
  void frame(std::string_view title);
  void heading(std::string_view title);
  // A screen titled other than by its heading, or not at all, names itself here.
  void name(std::string_view title);
  std::string_view name() const noexcept;
  // The cells that are words' or marks', the spaces between a line's words with them.
  lettering letters() const noexcept;
  void option(int column, int row, std::string_view label, bool selected);
};

} // namespace corncob::graphics
