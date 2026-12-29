#include "snowfall.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <numeric>
#include <ranges>
#include <span>

namespace corncob::graphics {

namespace {

uint32_t scramble(uint32_t const number) noexcept {
  uint32_t value{number};
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  value ^= value >> 16;
  return value;
}

// A flake's numbers, by its own number and which of them it is: any 32 bits, or 0 to 1.
uint32_t hashed(uint32_t const flake, uint32_t const which) noexcept {
  return scramble(flake * 0x9e3779b9u ^ which * 0x8da6b343u);
}
double share(uint32_t const flake, uint32_t const which) noexcept {
  return hashed(flake, which) / 4294967296.0;
}

// World units. A box's side is a power of two, so that its flakes meet where the world's coordinates wrap.
struct snow_box {
  unsigned int side_bits;
  unsigned int flakes;
  double diameter;

  constexpr double side() const noexcept {
    return static_cast<double>(1u << side_bits);
  }
};
std::array<snow_box, 3> constexpr boxes{
  snow_box{.side_bits{15}, .flakes{9'000}, .diameter{44}},
  snow_box{.side_bits{17}, .flakes{42'000}, .diameter{130}},
  snow_box{.side_bits{19}, .flakes{26'000}, .diameter{380}},
};
double constexpr wind_x{700};                                                  // How fast it drifts and falls, in world units a second.
double constexpr wind_y{-300};
double constexpr slowest_fall{1'200};
double constexpr fastest_fall{2'400};
double constexpr sway{90};                                                     // How far a flake swings either side of its way down.

// Distances here are in shares of the flake's box, a whole turn of 32 bits to its side, so that arithmetic on them wraps
// as the box repeats.
double constexpr turn{4294967296.0};
struct flake_nature {
  vec3<uint32_t> place;                                                        // its place in its box at the start
  float fall;                                                                  // world units a second
  float swings;                                                                // a second
  uint32_t phase;                                                              // of its swing
  float shown;                                                                 // the distance it shows within, squared, in world units
  float diameter;                                                              // model units
};
std::vector<flake_nature> natures() {
  std::vector<flake_nature> result;
  result.reserve(std::accumulate(boxes.begin(), boxes.end(), size_t{0}, [](size_t const sum, snow_box const &box){return sum + box.flakes;}));
  uint32_t number{0};
  for(auto const &box : boxes) {
    for(unsigned int i{0}; i != box.flakes; ++i, ++number) {
      auto of{[number](uint32_t const which, double const low, double const high){return static_cast<float>(std::lerp(low, high, share(number, which)));}};
      // Each shows from its own distance in, so that the snow thins out rather than ending at an edge.
      float const shown{of(6, 0.3, 0.5) * static_cast<float>(box.side())};
      result.push_back({
        .place{hashed(number, 0), hashed(number, 1), hashed(number, 2)},
        .fall{of(3, slowest_fall, fastest_fall)},
        .swings{of(4, 0.15, 0.35)},
        .phase{hashed(number, 5)},
        .shown{shown * shown},
        .diameter{static_cast<float>(box.diameter) * of(7, 0.3, 0.7)},
      });
    }
  }
  return result;
}

uint32_t turned(double const distance, double const side) noexcept {
  /// A distance in world units as a share of the box, however many times it goes round
  return static_cast<uint32_t>(static_cast<int64_t>(distance * (turn / side)));
}

double swayed(uint32_t const phase) noexcept {
  /// A swing from side to side, -1 to 1, by its phase, a whole turn of 32 bits: near a sine, for much less work
  double const along{static_cast<int32_t>(phase) / (turn / 2)};
  return 4 * along * (1 - std::abs(along));
}

// A shelter's roof as it is seen from the eye, in world units.
struct roof {
  // A line over the ground, which a place's x and y put over 0 on one side of it.
  struct side {
    double x;
    double y;
    double offset;
  };
  vec3<double> low;                                                            // around its corners
  vec3<double> high;
  std::array<side, 4> sides;                                                   // over 0 on the roof's own side of each
  side slope;                                                                  // how high it is anywhere

  bool covers(vec3<double> const &place) const noexcept {
    auto at{[&](side const &line){return line.x * place.x + line.y * place.y + line.offset;}};
    return place.z < at(slope) && std::ranges::all_of(sides, [&](side const &line){return at(line) > 0;});
  }
};
roof over(resources::snow_shelter const &shelter, maths::world_position const &eye) {
  /// Its middle the short way round from the eye where the world's coordinates wrap, and its corners from there, so that all of it
  /// near the eye is where it stands, however wide it is and whichever corner comes first
  auto middle_of{[&](unsigned int const axis){
    auto const [low, high]{std::ranges::minmax(shelter.corners | std::views::transform([axis](vec3<int32_t> const &corner){return corner[axis];}))};
    return std::midpoint(low, high);
  }};
  vec3<int32_t> const centre{middle_of(0), middle_of(1), 0};
  auto short_way{[&](unsigned int const axis){return static_cast<double>(static_cast<int32_t>(static_cast<uint32_t>(centre[axis]) - static_cast<uint32_t>(eye[axis])));}};
  vec3<double> const start{short_way(0), short_way(1), -static_cast<double>(eye.z)};
  std::array<vec3<double>, 4> corners;
  std::ranges::transform(shelter.corners, corners.begin(), [&](vec3<int32_t> const &corner){return start + vec3<double>{corner} - vec3<double>{centre};});
  roof result{.low{vec3<double>{corners.front()}}, .high{vec3<double>{corners.front()}}, .sides{}, .slope{}};
  vec3<double> normal{0, 0, 0};
  vec3<double> middle{0, 0, 0};
  for(size_t i{0}; i != corners.size(); ++i) {
    auto const &a{corners[i]};
    auto const &b{corners[(i + 1) % corners.size()]};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      result.low[axis] = std::min(result.low[axis], a[axis]);
      result.high[axis] = std::max(result.high[axis], a[axis]);
    }
    result.sides[i] = {.x{a.y - b.y}, .y{b.x - a.x}, .offset{a.x * b.y - a.y * b.x}};
    normal += vec3<double>{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
    middle += a * 0.25;
  }
  // The roof is to the left of each side if its corners go round to the left, and to the right if they go the other way.
  if(normal.z < 0) {
    for(auto &[x, y, offset] : result.sides) {
      x = -x;
      y = -y;
      offset = -offset;
    }
  }
  result.slope = {.x{-normal.x / normal.z}, .y{-normal.y / normal.z}, .offset{(normal.x * middle.x + normal.y * middle.y) / normal.z + middle.z}};
  // Corners rounded to whole units stray a little from one plane, which then rises over the highest of them.
  for(auto const &corner : corners) result.high.z = std::max(result.high.z, result.slope.x * corner.x + result.slope.y * corner.y + result.slope.offset);
  return result;
}

} // anonymous namespace

std::vector<snowflake> falling_snow(resources::snowfall const &snow, maths::world_position const &eye, double const seconds, double const clear) {
  // Over a megabyte, so made on the heap by the first snow alone: the N64's flights have no room for it.
  static std::vector<flake_nature> const flakes{natures()};
  std::vector<snowflake> result;
  double constexpr furthest{boxes.back().side() / 2};
  if(eye.z - furthest > snow.top) return result;
  // The shelters within the furthest flakes' reach, the tallest first, so that a flake over the rest needn't be tried in them.
  auto within_reach{[](roof const &item, double const reach){return item.low.x < reach && item.high.x > -reach && item.low.y < reach && item.high.y > -reach;}};
  std::vector<roof> roofs;
  for(auto const &shelter : snow.shelters) {
    if(auto const item{over(shelter, eye)}; within_reach(item, furthest + sway + 1)) roofs.push_back(item);
  }
  std::ranges::sort(roofs, std::greater{}, [](roof const &item){return item.high.z;});
  std::vector<roof> near;
  struct placed_flake {
    flake_nature const *nature;
    float x;
    float y;
    float z;
  };
  std::vector<placed_flake> in_range(std::ranges::max(boxes, {}, &snow_box::flakes).flakes + 1);
  auto next{flakes.begin()};
  for(auto const &box : boxes) {
    double const side{box.side()};
    auto const unit{static_cast<float>(side / turn)};
    // Those within these flakes' own reach, their sway included.
    near.clear();
    std::ranges::copy_if(roofs, std::back_inserter(near), [&](roof const &item){return within_reach(item, side / 2 + sway + 1);});
    // The eye's own place in the box, less how far the wind has carried the snow.
    auto placed{[&](int32_t const coordinate){return static_cast<uint32_t>(coordinate) << (32 - box.side_bits);}};
    vec3<uint32_t> const from{placed(eye.x) - turned(wind_x * seconds, side), placed(eye.y) - turned(wind_y * seconds, side), placed(eye.z)};
    // First the flakes in range, each written down and kept by counting it or not: a branch for each, which goes either
    // way as often, would take longer than the rest of the work.
    auto offset_of{[&](uint32_t const share){return static_cast<float>(static_cast<int32_t>(share)) * unit;}};
    size_t found{0};
    for(unsigned int i{0}; i != box.flakes; ++i, ++next) {
      // Its place in the world as an offset from the eye, the nearest of its box's repeats.
      float const x{offset_of(next->place.x - from.x)};
      float const y{offset_of(next->place.y - from.y)};
      float const z{offset_of(next->place.z - from.z - turned(next->fall * seconds, side))};
      in_range[found] = {&*next, x, y, z};
      found += x * x + y * y + z * z <= next->shown;
    }
    for(auto const &[nature, x, y, z] : std::span{in_range}.first(found)) {
      auto const &flake{*nature};
      uint32_t const phase{flake.phase + turned(seconds * flake.swings, 1)};
      vec3<double> const swung{x + sway * swayed(phase), y + sway * swayed(phase + (1u << 30)), z};
      double const height{eye.z + swung.z};
      if(height <= 0 || height >= snow.top || swung.length_sq() < clear * clear) continue;
      bool const sheltered{std::ranges::any_of(near | std::views::take_while([&](roof const &item){return item.high.z > swung.z;}), [&](roof const &item){
        return swung.x > item.low.x && swung.x < item.high.x && swung.y > item.low.y && swung.y < item.high.y && item.covers(swung);
      })};
      if(sheltered) continue;
      result.push_back({view_point{swung * 0.5}, flake.diameter});
    }
  }
  return result;
}

} // namespace corncob::graphics
