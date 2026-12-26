#pragma once

#include <algorithm>

namespace corncob::graphics {

// The screen a page of large boxes is drawn to fill. What it has to say is 640 units across, clear of whatever the screen
// has at its edges, and the page's own blue goes on to them. A window's is the menus' 640 by 400, with no edges.
struct menu_screen {
  int height{400};                                                             // What the page says may be this high.
  int left{0};                                                                 // The blue beside it
  int top{0};                                                                  // and over it.
  int across{640};                                                             // The whole screen.
  int down{400};
  int thumb{0};                                                                // The least height of anything to tap; none for a mouse.

  bool operator==(menu_screen const &) const = default;
  // How high something to tap is: enough for a finger, or as low as a mouse can do with.
  int constexpr tall(int const finger, int const mouse) const noexcept {
    return thumb > 0 ? std::max(finger, thumb) : mouse;
  }
};

} // namespace corncob::graphics
