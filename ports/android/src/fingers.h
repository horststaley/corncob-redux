#pragma once

#include <set>
#include "pad.h"
#include "phone_app.h"

namespace corncob::android {

// Which of the app's parts each finger is: the pad's where it went down on a button or a slider, or else the menus' beneath,
// for as long as it is down, wherever it goes. Android tells one view of every finger, by a number it uses again once the
// finger has lifted. Places are in points, and times are seconds of the clock that touches are timed by.
class fingers {
private:
  ios::pad &pad;
  ios::phone_app &app;
  std::set<int> on_pad;
  std::set<int> on_menus;

public:
  fingers(ios::pad &pad, ios::phone_app &app) : pad{pad}, app{app} {}

  void down(int which, double x, double y, double at, double now);
  void move(int which, double x, double y, double at, double now);
  void lift(int which, double x, double y, double at, double now);
  // The system took a finger back, as a palm's.
  void cancel(int which, double at, double now);
  // The system took every finger away, for a gesture of its own or another app.
  void cancel(double at, double now);
};

} // namespace corncob::android
