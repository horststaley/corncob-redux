#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include "graphics/menu_screen.h"

namespace corncob::ios {

// The menus' buttons, and among them those that change a setting, TILT, LOG and SEND, kept safe from touches not meant for
// them. Times are seconds of one steady clock.

// A place on the screen, in the pad's points.
struct menu_place {
  double left;
  double top;
  double width;
  double height;

  bool operator==(menu_place const &) const = default;
};

// Where the menus' buttons are and where the menu is, which none of them covers.
struct menu_layout {
  menu_place menu;                                                             // What the menu may fill.
  menu_place up;
  menu_place down;
  menu_place left;                                                             // Not shown with the settings, which may take their place:
  menu_place right;                                                            // the main menu has nothing for them to do.
  menu_place accept;
  menu_place back;
  menu_place keyboard;
  std::array<menu_place, 3> settings;                                          // TILT, LOG and SEND, far from MENU, whose place in play is the top right.
};

// The layout on a screen whose part clear of its notch and corners this is: a column at each edge, or on a screen too
// narrow for that a row along the foot.
menu_layout lay_out_menus(menu_place const &area);

// Where a picture of so many pixels goes that has only NEXT over it, on a screen of so many of its own to a point: as large
// as that part holds with every pixel of the picture as many of the screen's, or beside the buttons where that is larger.
menu_place lay_out_picture(menu_place const &area, double width, double height, double scale);

// That whole screen, so wide and high, as the pages that fill it are drawn: what they say on all of that part, less the
// settings' where those show, and nothing to tap less than 44 points high.
graphics::menu_screen fill_screen(double width, double height, menu_place const &area);
// How many points each of its units is.
double unit_of(menu_place const &menu);

// Something to tap: its name, and its middle in points of the screen.
struct tap_target {
  std::string name;
  double x;
  double y;
};
// A page, and all that it and the pad have to tap on a screen of so many points, in a line for the simulator's runs to touch
// them by.
std::string tell_taps(std::string_view page, double width, double height, std::span<tap_target const> targets);

// Tells a tap meant for a settings button from a stray touch, as of a thumb at rest or one still tapping where a button
// was in flight.
class settings_guard {
private:
  std::optional<double> shown_at;

public:
  static double constexpr settling{1.0};                                       // How long after the buttons show a touch must begin,
  static double constexpr longest{1.0};                                        // and the longest it may last.

  // The buttons are to show anew, or could not be shown: nothing is meant until they have been seen.
  void hidden();
  // A frame with them reached the screen, the first of which starts their settling.
  void seen(double now);
  // Whether a touch that began and lifted then was meant.
  bool meant(double began, double lifted) const;
};

// The tilt's sensitivity as TILT steps it: up through the settings from off, 0, and from the highest back to off, but only
// on a second tap while the first's request for it stands.
class tilt_steps {
private:
  std::optional<double> asked_at;

public:
  static double constexpr asks_for{4.0};                                       // How long the request stands, and shows, from when it is made.

  // What a tap now sets it to; none if it takes another tap to turn tilt off.
  std::optional<double> tap(double sensitivity, double now);
};

} // namespace corncob::ios
