#include "screen_area.h"
#include <algorithm>
#include <cmath>
#include "exact_sums.h"

namespace corncob::android {

namespace {

double constexpr enough_height{375};                                           // Points, which the buttons are laid out for.
double constexpr gesture_edge{48};                                             // Points from an edge in which a finger may begin the back gesture, and more.

double size_of(double const given) {
  return std::isfinite(given) && given > 0 ? given : 0;
}

// Part of a line, in pixels or points.
struct stretch {
  double from;
  double to;
};

// The part of whole that is left once so much is taken at each end, counted from the ends of a line of this size.
stretch inset(double const size, double const before, double const after, stretch const &whole) {
  double const from{std::clamp(before, whole.from, whole.to)};
  return {from, std::clamp(size - after, from, whole.to)};
}

ios::menu_place place_of(stretch const &across, stretch const &down, double const density) {
  return {across.from / density, down.from / density, (across.to - across.from) / density, (down.to - down.from) / density};
}

struct length {
  double from;
  double size;
};

// What of a length is in a window of this size, for one that is: never nothing, however short it is.
length within(length const &whole, double const window) {
  if(whole.from < 0) return {0, std::min(whole.from + whole.size, window)};
  return {whole.from, std::min(whole.size, window - whole.from)};
}

bool overlaps(length const &whole, double const window) {
  return whole.size > 0 && whole.from < window && whole.from + whole.size > 0 && window > 0;
}

ios::tilt_screen tilt_of(window_facts const &window) {
  // Turned to ROTATION_90, a phone has its top at the player's left, which is an iPhone's landscape right. A tablet's screen
  // that is landscape at ROTATION_0 is a quarter turn from its body's axes as those are for a phone.
  bool const known{window.rotation >= 0 && window.rotation <= 3};
  int const rotation{known ? window.rotation : 1};
  return {
    .orientation{rotation < 2 ? TILT_LANDSCAPE_RIGHT : TILT_LANDSCAPE_LEFT},
    .settled{known},
    .quarters{rotation % 2 == 0 ? 1 : 0},
    .width{size_of(window.mounted_width)},
    .height{size_of(window.mounted_height)},
  };
}

} // anonymous namespace

std::array<double, 4> gestures_taken(window_facts const &window) {
  double const density{size_of(window.density) > 0 ? window.density : 1};
  auto taken{window.gestures};
  if((size_of(window.height) - size_of(taken[1])) / density < enough_height) taken[1] = 0;
  return taken;
}

screen_facts measure_screen(window_facts const &window) {
  double const width{size_of(window.width)};
  double const height{size_of(window.height)};
  double const given{size_of(window.density)};
  double const density{given > 0 ? given : 1};
  auto const [hole_left, hole_top, hole_right, hole_bottom]{window.cutout};
  auto const [top_left, top_right, bottom_right, bottom_left]{window.corners};
  // The screen is wide, so that the corners cost it least at its sides.
  double const left{std::max({size_of(hole_left), size_of(top_left), size_of(bottom_left)})};
  double const right{std::max({size_of(hole_right), size_of(top_right), size_of(bottom_right)})};
  double const top{size_of(hole_top)};
  double const bottom{size_of(hole_bottom)};
  // The gestures begin at the window's edges too, and so take only what the hole and the corners haven't.
  auto const [swipe_left, swipe_top, swipe_right, swipe_bottom]{window.gestures};

  stretch const across{inset(width, left, right, {0, width})};
  stretch const down{inset(height, top, bottom, {0, height})};
  return {
    .width{width / density},
    .height{height / density},
    .clear{place_of(across, down, density)},
    .reach{place_of(inset(width, size_of(swipe_left), size_of(swipe_right), across), inset(height, size_of(swipe_top), size_of(swipe_bottom), down), density)},
    .scale{density},
    .tilt{tilt_of(window)},
    .refresh{window.refresh},
  };
}

std::vector<ios::menu_place> gesture_exclusions(std::span<ios::menu_place const> const controls, screen_facts const &screen) {
  std::vector<ios::menu_place> places;
  for(auto const &[left, top, width, height] : controls) {
    if(!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(width) || !std::isfinite(height)) continue;
    if(!overlaps({left, width}, screen.width) || !overlaps({top, height}, screen.height)) continue;
    bool const at_left{left <= gesture_edge};
    bool const at_right{!(exact_sum{screen.width, -gesture_edge} > exact_sum{left, width})};
    if(!at_left && !at_right) continue;
    auto [from, across]{within({left, width}, screen.width)};
    if(at_left) {
      across = std::min(from + across, screen.width);
      from = 0;
    }
    if(at_right) across = screen.width - from;
    auto const [upper, down]{within({top, height}, screen.height)};
    places.push_back({from, upper, across, down});
  }
  return places;
}

} // namespace corncob::android
