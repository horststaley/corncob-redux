#pragma once

#include <optional>

namespace corncob::game {

// One finger, or the mouse's button, over the menus: each press ends as a tap where it lifts, or drags the rows, never
// both. Places are the menu's own pixels, and times seconds of one steady clock.
class menu_pointer {
private:
  struct gesture {
    double x;
    double y;
    double row;
    bool settled;                                                              // The page had shown long enough when it began.
    bool dragging{false};
    int rows{0};                                                               // Scrolled so far.
  };
  std::optional<gesture> held;
  double ready_at{0};                                                          // When a press begins to count.

public:
  static double constexpr slop{8.0};                                           // How far a tap may stray,
  static double constexpr row_height{16.0};                                    // and how far a drag goes for each row, but on a page of taller ones.
  static double constexpr settling{0.25};                                      // How long a page shows before a press counts,
  static double constexpr settling_longer{1.0};                                // or after flight, whose controls are tapped fast, or before an end.

  // A page came to show: what was held began on another, and is dropped.
  void opened(double now, double settle = settling);
  void press(double x, double y, double now, double row = row_height);
  // How many rows further the drag has gone since last asked: positive towards the list's end, as the pointer moves up.
  int move(double x, double y);
  // Whether that was a tap.
  bool release(double x, double y);
  void cancel();
};

} // namespace corncob::game
