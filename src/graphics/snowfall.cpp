#include "snowfall.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <numbers>

namespace corncob::graphics {

namespace {

uint32_t scramble(uint32_t value) noexcept {
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  value ^= value >> 16;
  return value;
}

// A flake's numbers, 0 to 1, by its own number and which of them it is.
double share(uint32_t const flake, uint32_t const which) noexcept {
  return scramble(flake * 0x9e3779b9u ^ which * 0x8da6b343u) / 4294967296.0;
}

// World units. A box's side is a power of two, so that its flakes meet where the world's coordinates wrap.
struct snow_box {
  double side;
  unsigned int flakes;
  double diameter;
};
std::array<snow_box, 3> constexpr boxes{
  snow_box{.side{32'768}, .flakes{2'500}, .diameter{38}},
  snow_box{.side{131'072}, .flakes{9'000}, .diameter{110}},
  snow_box{.side{524'288}, .flakes{8'000}, .diameter{300}},
};
double constexpr wind_x{700};                                                  // How fast it drifts and falls, in world units a second.
double constexpr wind_y{-300};
double constexpr slowest_fall{1'200};
double constexpr fastest_fall{2'400};
double constexpr sway{90};                                                     // How far a flake swings either side of its way down.

struct flake_nature {
  vec3<double> place;                                                          // its place in its box at the start, in world units
  double fall;
  double swings;                                                               // a second
  double phase;                                                                // of its swing, in turns
  double shown;                                                                // the distance it shows within, squared
  double diameter;                                                             // model units
};
std::vector<flake_nature> natures() {
  std::vector<flake_nature> result;
  uint32_t number{0};
  for(auto const &box : boxes) {
    for(unsigned int i{0}; i != box.flakes; ++i, ++number) {
      auto of{[number](uint32_t const which, double const low, double const high){return std::lerp(low, high, share(number, which));}};
      // Each shows from its own distance in, so that the snow thins out rather than ending at an edge.
      double const shown{of(6, 0.25, 0.5) * box.side};
      result.push_back({
        .place{of(0, 0, box.side), of(1, 0, box.side), of(2, 0, box.side)},
        .fall{of(3, slowest_fall, fastest_fall)},
        .swings{of(4, 0.15, 0.35)},
        .phase{of(5, 0, 1)},
        .shown{shown * shown},
        .diameter{box.diameter * of(7, 0.35, 0.65)},
      });
    }
  }
  return result;
}

} // anonymous namespace

std::vector<snowflake> falling_snow(resources::snowfall const &snow, maths::world_position const &eye, double const seconds, double const clear) {
  // Over a megabyte, so made on the heap by the first snow alone: the N64's flights have no room for it.
  static std::vector<flake_nature> const flakes{natures()};
  std::vector<snowflake> result;
  double constexpr furthest{boxes.back().side / 2};
  if(eye.z - furthest > snow.top) return result;
  // Only a shelter within the snow's reach of the eye can hold a flake.
  std::vector<resources::solid_box> near;
  std::ranges::copy_if(snow.shelters, std::back_inserter(near), [&](resources::solid_box const &box){
    return box.low.x - furthest < eye.x && box.high.x + furthest > eye.x && box.low.y - furthest < eye.y && box.high.y + furthest > eye.y;
  });
  auto next{flakes.begin()};
  for(auto const &box : boxes) {
    for(unsigned int i{0}; i != box.flakes; ++i, ++next) {
      auto const &flake{*next};
      // Its place in the world as an offset from the eye, the nearest of its box's repeats.
      vec3<double> offset{flake.place.x + wind_x * seconds - eye.x, flake.place.y + wind_y * seconds - eye.y, flake.place.z - flake.fall * seconds - eye.z};
      for(unsigned int axis{0}; axis != 3; ++axis) offset[axis] -= box.side * std::floor(offset[axis] / box.side + 0.5);
      double const distance{offset.length_sq()};
      if(distance < clear * clear || distance > flake.shown) continue;
      double const swing{(seconds * flake.swings + flake.phase) * 2 * std::numbers::pi};
      offset.x += sway * std::sin(swing);
      offset.y += sway * std::cos(swing);
      vec3<double> const place{offset + vec3<double>{eye}};
      if(place.z <= 0 || place.z >= snow.top) continue;
      bool const sheltered{std::ranges::any_of(near, [&](resources::solid_box const &shelter){
        return place.x > shelter.low.x && place.x < shelter.high.x && place.y > shelter.low.y && place.y < shelter.high.y
               && place.z > shelter.low.z && place.z < shelter.high.z;
      })};
      if(sheltered) continue;
      result.push_back({view_point{offset * 0.5}, flake.diameter});
    }
  }
  return result;
}

} // namespace corncob::graphics
