#include "screens.h"
#include <algorithm>
#include <array>
#include <cmath>
#include "maths/integer.h"

namespace corncob::graphics {

namespace {

using box = screened_view::box;

bool behind(view_point const &point, box const &screen) {
  /// Whether the way from the eye, at the origin and outside the screen, to the point passes through the screen or ends in it
  double enter{0};
  double leave{1};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    if(point[axis] == 0) {
      if(screen.low[axis] > 0 || screen.high[axis] < 0) return false;
      continue;
    }
    double const first{screen.low[axis] / point[axis]};
    double const last{screen.high[axis] / point[axis]};
    enter = std::max(enter, std::min(first, last));
    leave = std::min(leave, std::max(first, last));
  }
  return enter <= leave;
}
view_point corner(box const &extent, unsigned int const which) {
  return {(which & 1u) != 0 ? extent.high.x : extent.low.x, (which & 2u) != 0 ? extent.high.y : extent.low.y, (which & 4u) != 0 ? extent.high.z : extent.low.z};
}
bool covered(box const &extent, std::span<box const> const screens, unsigned int const halvings) {
  /// What is behind one screen is convex, so a box whose corners are all behind it is; a box behind several is cut in halves
  auto corner_behind{[&](unsigned int const which, box const &screen){return behind(corner(extent, which), screen);}};
  std::array<unsigned int, 8> constexpr corners{0, 1, 2, 3, 4, 5, 6, 7};
  if(!std::ranges::all_of(corners, [&](unsigned int const which){
    return std::ranges::any_of(screens, [&](box const &screen){return corner_behind(which, screen);});
  })) return false;
  if(std::ranges::any_of(screens, [&](box const &screen){
    return std::ranges::all_of(corners, [&](unsigned int const which){return corner_behind(which, screen);});
  })) return true;
  if(halvings == 0) return false;
  view_point const size{extent.high - extent.low};
  unsigned int longest{0};
  for(unsigned int axis{1}; axis != 3; ++axis) {
    if(size[axis] > size[longest]) longest = axis;
  }
  double const middle{(extent.low[longest] + extent.high[longest]) * 0.5};
  box near{view_point{extent.low}, view_point{extent.high}};
  box far{view_point{extent.low}, view_point{extent.high}};
  near.high[longest] = middle;
  far.low[longest] = middle;
  return covered(near, screens, halvings - 1) && covered(far, screens, halvings - 1);
}

} // anonymous namespace

screened_view::screened_view(std::span<resources::solid_box const> const standing, maths::world_position const &eye, double const spread) : spread{spread} {
  double constexpr touching{4};
  for(auto const &screen : standing) {
    // from the eye, the short way round where the world's coordinates wrap; a model unit is two of the world's
    auto from_eye{[&](unsigned int const axis){return maths::dword(static_cast<int64_t>(screen.low[axis]) - eye[axis]) * 0.5;}};
    auto size{[&](unsigned int const axis){return (static_cast<double>(screen.high[axis]) - screen.low[axis]) * 0.5;}};
    view_point const low{from_eye(0), from_eye(1), from_eye(2)};
    view_point const high{low.x + size(0), low.y + size(1), low.z + size(2)};
    bool const within{low.x < touching && low.y < touching && low.z < touching && high.x > -touching && high.y > -touching && high.z > -touching};
    if(!within) screens.push_back({view_point{low}, view_point{high}});
  }
}

bool screened_view::hides(box const &extent) const {
  if(screens.empty()) return false;
  auto furthest{[&](unsigned int const axis){return std::max(std::abs(extent.low[axis]), std::abs(extent.high[axis]));}};
  double const margin{spread * std::hypot(furthest(0), furthest(1), furthest(2))};
  view_point const edge{margin, margin, margin};
  return covered({view_point{extent.low - edge}, view_point{extent.high + edge}}, screens, 3);
}

} // namespace corncob::graphics
