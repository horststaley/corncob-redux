#include "strollers.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace corncob::graphics {

namespace {

// One side of a loop, from a point to the next or from the last to the first.
struct loop_side {
  maths::world_position const &from;
  vec3<double> along;                                                          // world units, exact in a double
};

loop_side side_of(std::vector<maths::world_position> const &loop, size_t const index) {
  auto const &from{loop[index]};
  auto const &to{loop[(index + 1) % loop.size()]};
  return {from, vec3<double>{static_cast<double>(to.x) - from.x, static_cast<double>(to.y) - from.y, static_cast<double>(to.z) - from.z}};
}

maths::angle facing(vec3<double> const &along, maths::angle const own) {
  /// The way a side runs over the ground, or the stroller's own heading on one that only climbs
  if(along.x == 0 && along.y == 0) return own;
  return static_cast<maths::angle>(std::lround(std::atan2(along.y, along.x) * (32768 / std::numbers::pi)));
}

} // anonymous namespace

stroll_moment stroll(resources::scenery_stroller const &stroller, double const clock) {
  /// Whole rounds of the frames and whole laps are taken off by fmod, which is exact and ends however late the clock is
  double const time{clock + stroller.start};
  auto const frames{stroller.frames.size()};
  double const in_round{std::fmod(time, stroller.frame_time * static_cast<double>(frames))};
  stroll_moment result{.heading{stroller.heading}, .frame{std::min(static_cast<size_t>(in_round / stroller.frame_time), frames - 1)}};
  result.position = stroller.loop.front();
  if(stroller.speed <= 0) return result;

  // In seconds rather than world units, so that however slow the stroller is, its place in the lap is as near as the clock's.
  auto seconds_along{[&](size_t const index){return side_of(stroller.loop, index).along.length() / stroller.speed;}};
  double lap{0};
  for(size_t i{0}; i != stroller.loop.size(); ++i) lap += seconds_along(i);
  if(lap <= 0) return result;

  double left{std::fmod(time, lap)};
  for(size_t i{0}; i != stroller.loop.size(); ++i) {
    double const takes{seconds_along(i)};
    if(takes <= 0) continue;
    // Rounding can leave a little over at the lap's end: the last side of any length then keeps its far end.
    auto const [from, along]{side_of(stroller.loop, i)};
    double const share{std::min(left / takes, 1.0)};
    auto moved{[share](int32_t const start, double const distance){
      return static_cast<int32_t>(start + std::llround(distance * share));
    }};
    result.position = {moved(from.x, along.x), moved(from.y, along.y), moved(from.z, along.z)};
    result.heading = facing(along, stroller.heading);
    if(left < takes) break;
    left -= takes;
  }
  return result;
}

} // namespace corncob::graphics
