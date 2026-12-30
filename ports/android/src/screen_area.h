#pragma once

#include <array>
#include <span>
#include <vector>
#include "menu_settings.h"
#include "tilt_centre.h"

namespace corncob::android {

// The game's window as Android tells of it, in pixels.
struct window_facts {
  double width{0};
  double height{0};
  double density{1};                                                           // Pixels a point, which Android calls a dp.
  std::array<double, 4> cutout{};                                              // What the camera's hole takes at the left, top, right and bottom.
  std::array<double, 4> corners{};                                             // The rounded corners' radii: top left, top right, bottom right, bottom left.
  std::array<double, 4> gestures{};                                            // What the system's gestures take, as the cutout.
  int rotation{1};                                                             // Surface.ROTATION_0 to 270, as 0 to 3.
  double refresh{60};                                                          // Hz.
  double mounted_width{0};                                                     // The panel's own pixels, as mounted.
  double mounted_height{0};
};

// The same as the shared app takes it, in points.
struct screen_facts {
  double width{0};
  double height{0};
  ios::menu_place clear{};                                                     // Clear of the camera's hole and the rounded corners: the picture's,
  ios::menu_place reach{};                                                     // and the buttons', within it, clear of the system's gestures too.
  double scale{1};                                                             // Pixels a point.
  ios::tilt_screen tilt{};
  double refresh{60};                                                          // Hz.
};

// What the system's gestures take from the buttons, as the window tells of it, but nothing at the top of a low window. The
// smallest iPhone's 375 points are the least that the buttons are laid out for with room to spare, and many phones have 360:
// without the top's 24, the buttons of MORE's pop-out would be 29 points on one of 640x360 rather than 41. Those at the top
// are only tapped, and it is a swipe that the system waits for there.
std::array<double, 4> gestures_taken(window_facts const &window);

// What isn't a size, a number that isn't finite or is negative, counts as none, and a density that isn't one as 1.
screen_facts measure_screen(window_facts const &window);

// The places to keep Android's back gesture off, in points: each control near the left or right edge, out to that edge and
// as far as it is in the window, in the controls' order.
std::vector<ios::menu_place> gesture_exclusions(std::span<ios::menu_place const> controls, screen_facts const &screen);

} // namespace corncob::android
