#pragma once

#include <array>
#include <optional>

namespace corncob::ios {

// The menus' buttons that change a setting, TILT, LOG and SEND, kept safe from touches not meant for them. Times are
// seconds of one steady clock.

// A button's place, in the pad's points.
struct settings_place {
  double left;
  double top;
  double width;
  double height;
};

// The places of TILT, LOG and SEND, one under another from the top left of the area that starts at left and top, for
// menus whose other buttons have sides of size. MENU, in play, is at the top right.
std::array<settings_place, 3> settings_places(double left, double top, double size);

// Tells a tap meant for a settings button from a stray touch, as of a thumb at rest or one still tapping where a button
// was in flight.
class settings_guard {
private:
  std::optional<double> shown_at;

public:
  static double constexpr settling{1.0};                                       // How long after the buttons show a touch must begin,
  static double constexpr longest{1.0};                                        // and the longest it may last.

  // The buttons came to show.
  void shown(double now);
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
