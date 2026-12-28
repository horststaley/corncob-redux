#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <vector>
#include "graphics/screens.h"

namespace {

namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
using graphics::screened_view;
using graphics::view_point;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

void hiding_checks() {
  /// A wall 100 model units across and 50 high, 100 east of the eye, and what stands behind it, beside it and before it
  std::vector<resources::solid_box> const wall{{.low{200, -100, -100}, .high{220, 100, 100}}};
  maths::world_position const eye{0, 0, 0};
  screened_view const view{wall, eye, 0};
  require(view.hides({{200, -20, -20}, {240, 20, 20}}), "what stands behind a wall is seen");
  require(view.hides({{200, -90, -90}, {210, 90, 90}}), "what stands in a wall's shadow, wider than the wall, is seen");
  require(!view.hides({{200, -120, -20}, {240, 20, 20}}), "what shows past a wall's side is hidden");
  require(!view.hides({{200, -20, -20}, {240, 20, 120}}), "what shows over a wall is hidden");
  require(!view.hides({{50, -5, -5}, {90, 5, 5}}), "what stands before a wall is hidden");
  require(!view.hides({{50, -5, -5}, {200, 5, 5}}), "what stands on both sides of a wall is hidden");
  require(!view.hides({{-240, -20, -20}, {-200, 20, 20}}), "what stands behind the eye is hidden by a wall before it");
  // with room for what is drawn past a shape's edges, which grows with its distance
  screened_view const wide{wall, eye, 0.1};
  require(wide.hides({{200, -20, -20}, {240, 20, 20}}) && !wide.hides({{200, -90, -90}, {210, 90, 90}}), "no room is left round a wall for smooth edges");
  // two walls with no gap between them hide what neither hides alone; a gap shows it
  std::vector<resources::solid_box> pair{{.low{200, -400, -400}, .high{220, 0, 400}}, {.low{200, 0, -400}, .high{220, 400, 400}}};
  screened_view::box const behind_both{{200, -100, -20}, {240, 100, 20}};
  require(screened_view{pair, eye, 0}.hides(behind_both), "what stands behind two walls that meet is seen");
  pair[1].low.y = 40;
  require(!screened_view{pair, eye, 0}.hides(behind_both), "what shows between two walls is hidden");
  // an eye in a wall, or against it, sees past it, as a camera may go anywhere
  require(!screened_view{wall, {210, 0, 0}, 0}.hides({{200, -20, -20}, {240, 20, 20}}), "a wall hides the world from an eye in it");
  require(!screened_view{wall, {196, 0, 0}, 0}.hides({{200, -20, -20}, {240, 20, 20}}), "a wall hides the world from an eye against it");
  // and across the world's ends
  int32_t constexpr east_end{std::numeric_limits<int32_t>::max()};
  int32_t constexpr west_end{std::numeric_limits<int32_t>::min()};
  std::vector<resources::solid_box> const beyond{{.low{west_end + 100, -100, -100}, .high{west_end + 120, 100, 100}}};
  require(screened_view{beyond, {east_end - 99, 0, 0}, 0}.hides({{200, -20, -20}, {240, 20, 20}}), "a wall across the world's end hides nothing");
  require(!screened_view{{}, eye, 0}.hides({{200, -20, -20}, {240, 20, 20}}), "no wall hides something");
}

void sampling_checks() {
  /// Whatever is hidden behind random walls, the way from the eye to every point of it, and to points a little round it, meets one of them
  std::mt19937 random{245};
  auto whole{[&](int const low, int const high){return std::uniform_int_distribution<int>{low, high}(random);}};
  unsigned int hidden{0};
  for(unsigned int trial{0}; trial != 20'000; ++trial) {
    std::vector<resources::solid_box> walls;
    maths::world_position const eye{whole(-2'000, 2'000), whole(-2'000, 2'000), whole(0, 600)};
    for(unsigned int wall{0}; wall != 6; ++wall) {
      maths::world_position const low{whole(-3'000, 3'000), whole(-3'000, 3'000), whole(-100, 0)};
      walls.push_back({.low{maths::world_position{low}}, .high{low.x + whole(1, 3'000), low.y + whole(1, 3'000), whole(1, 1'200)}});
    }
    double const spread{trial % 2 == 0 ? 0 : 0.02};
    screened_view::box box{{0, 0, 0}, {0, 0, 0}};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      box.low[axis] = whole(-3'000, 3'000) / (axis == 2 ? 10 : 1);
      box.high[axis] = box.low[axis] + whole(0, 300);
    }
    if(!screened_view{walls, eye, spread}.hides(box)) continue;
    ++hidden;
    for(unsigned int sample{0}; sample != 60; ++sample) {
      view_point point{0, 0, 0};
      for(unsigned int axis{0}; axis != 3; ++axis) {
        // its corners, edges and faces as often as its middle
        double const share{std::clamp(whole(-50, 150) / 100.0, 0.0, 1.0)};
        point[axis] = box.low[axis] + (box.high[axis] - box.low[axis]) * share;
      }
      double const room{spread * point.length() / std::sqrt(3.0)};
      for(unsigned int axis{0}; axis != 3; ++axis) point[axis] += room * whole(-100, 100) / 100.0;
      // whether the way to it meets any wall, each as large as it is and no larger
      bool met{false};
      for(auto const &wall : walls) {
        double enter{0};
        double leave{1};
        for(unsigned int axis{0}; axis != 3; ++axis) {
          double const low{(static_cast<double>(wall.low[axis]) - eye[axis]) / 2 - 1e-6};
          double const high{(static_cast<double>(wall.high[axis]) - eye[axis]) / 2 + 1e-6};
          // moving or not, the part of the way that lies between the wall's two sides on this axis
          if(std::abs(point[axis]) < 1e-12) {
            if(low > 0 || high < 0) leave = -1;
          } else if(point[axis] > 0) {
            enter = std::max(enter, low / point[axis]);
            leave = std::min(leave, high / point[axis]);
          } else {
            enter = std::max(enter, high / point[axis]);
            leave = std::min(leave, low / point[axis]);
          }
        }
        met = met || enter <= leave;
      }
      require(met, "something in sight of the eye is hidden");
    }
  }
  require(hidden > 2'000, "random walls hide almost nothing");
}

} // anonymous namespace

int main() try {
  hiding_checks();
  sampling_checks();
  std::cout << "Screens and what they hide checked" << std::endl;
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
