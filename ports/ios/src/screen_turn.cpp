#include "screen_turn.h"
#include <cmath>
#include <numbers>
#include <optional>

namespace corncob::ios {

namespace {

// How far gravity runs from the foot of a landscape screen, in radians, 0 to pi; none where it lies too near the face to
// say, or isn't usable.
std::optional<double> from_foot(tilt_vec3 const g, tilt_orientation const orientation) {
  if(!std::isfinite(g.x) || !std::isfinite(g.y) || !std::isfinite(g.z)) return std::nullopt;
  // On the screen, as tilt.c turns it: landscape right turns the device's top to the screen's left, landscape left to
  // its right.
  double const across{orientation == TILT_LANDSCAPE_LEFT ? g.y : -g.y};
  double const up{orientation == TILT_LANDSCAPE_LEFT ? -g.x : g.x};
  double const in_plane{std::hypot(across, up)};
  double const length{std::hypot(in_plane, g.z)};
  if(!(length > 0) || in_plane < length * std::sin(25.0 * std::numbers::pi / 180.0)) return std::nullopt;
  return std::atan2(std::abs(across), -up);
}

} // anonymous namespace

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

std::optional<int> screen_quarters(tilt_vec3 const gravity, tilt_orientation const orientation, bool const turnable) {
  if(!turnable) return 0;
  auto const unturned{from_foot(gravity, orientation)};
  if(!unturned) return std::nullopt;
  // Turning the screen in its own plane leaves gravity as near its face as it was, so each turn has an angle too, but for
  // rounding at the edge of the 25 degrees, where a turn without one is passed over.
  int nearest{0};
  double nearest_angle{*unturned};
  for(int turns{1}; turns != 4; ++turns) {
    double const angle{from_foot(screen_gravity(gravity, turns), orientation).value_or(std::numbers::pi)};
    if(angle < nearest_angle) {
      nearest = turns;
      nearest_angle = angle;
    }
  }
  return nearest;
}

} // namespace corncob::ios
