#include "screen_turn.h"

namespace corncob::ios {

tilt_vec3 screen_gravity(tilt_vec3 const g, int const quarters) {
  /// The screen's x is the device's x turned anticlockwise with it, so gravity in the screen's axes turns the other way
  switch(((quarters % 4) + 4) % 4) {
  case 1:
    return {g.y, -g.x, g.z};
  case 2:
    return {-g.x, -g.y, g.z};
  case 3:
    return {-g.y, g.x, g.z};
  default:
    return g;
  }
}

} // namespace corncob::ios
