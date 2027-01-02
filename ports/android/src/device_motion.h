#pragma once

#include <optional>
#include "tilt_centre.h"

namespace corncob::android {

// How the device is held, from Android's sensors, as the shared tilt takes it from Core Motion. Both have the device's own
// axes, x towards its right edge, y its top edge and z out of the screen, whichever way up the screen is. But a device at rest
// measures the push that holds it up, in metres a second squared, where Core Motion gives gravity itself, in g. Times are
// seconds of one steady clock.
class device_motion {
private:
  std::optional<ios::motion_sample> held;
  bool any{false};

public:
  // Whether the device has sensors that measure how it is held: not found from their readings.
  void set_measures(bool const measures) {any = measures;}
  bool measures() const {return any;}

  // A reading of the gravity sensor, or of the accelerometer where there is none: the latest of either counts.
  void gravity(double x, double y, double z, double at);
  void acceleration(double const x, double const y, double const z, double const at) {gravity(x, y, z, at);}
  // The latest hold, or none if there is none; none if the latest is no direction or is without a time, rather than an older one.
  std::optional<ios::motion_sample> sample() const {return held;}
  // Forgets every reading, as the sensors are let go of.
  void forget() {held.reset();}
};

} // namespace corncob::android
