#include "device_motion.h"
#include <cmath>

namespace corncob::android {

namespace {

double constexpr standard_gravity{9.81};                                       // In m/s², as Android's sensors have it, near enough: only the direction counts.

} // anonymous namespace

void device_motion::gravity(double const x, double const y, double const z, double const at) {
  // Zeros keep their signs, so that a hold gives the same on a screen each way up, bit for bit.
  tilt_vec3 const down{-x / standard_gravity, -y / standard_gravity, -z / standard_gravity};
  bool const finite{std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(at)};
  held.reset();
  if(finite && (down.x != 0 || down.y != 0 || down.z != 0)) held = {.gravity{down}, .at{at}};
}

std::optional<ios::motion_sample> device_motion::sample() const {
  auto now{held};
  if(now) now->rotation = turning;
  return now;
}

void device_motion::forget() {
  held.reset();
  turning = {};
}

} // namespace corncob::android
