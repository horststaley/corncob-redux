#pragma once

#include <optional>

namespace corncob::android {

// Which refreshes of the display get a frame of the game: every one up to 100 Hz, and above that every second, third or
// further one, so that at least 59 frames a second are drawn, evenly, and no more than are worth their battery. The least
// is 59 rather than 60 as a display of 120 Hz may really be one of 119.88. Times are seconds of the display's clock.
class frame_pacer {
private:
  double rate{60};
  double steps{1};                                                             // Refreshes a frame, a whole number.
  std::optional<double> latest;                                                // The latest refresh told of,
  double drawn{0};                                                             // and the last that got a frame, once there is one.

public:
  // The display's refreshes a second: 60 if that is no rate.
  void set_refresh(double hertz);
  // Whether the refresh at this time gets a frame. One told of again, or out of order, doesn't.
  bool due(double at);
  // The seconds from one frame to the next.
  double interval() const {return steps / rate;}
  // The next refresh gets a frame, whenever it is.
  void start_afresh() {latest.reset();}
};

} // namespace corncob::android
