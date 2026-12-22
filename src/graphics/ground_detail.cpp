#include "ground_detail.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include "maths/integer.h"

namespace corncob::graphics {

namespace {

maths::world_position distant_point(uint16_t const width, int32_t const height, maths::random_source &random) noexcept {
  /// GRAND/SGRNDPT draw each signed high word before its independent low word
  auto coordinate{[width, &random]{
    int32_t const high{random.below(width) - width / 2};
    return high * 65'536 + random.next();
  }};
  int32_t const x{coordinate()};
  int32_t const y{coordinate()};
  return {x, y, height};
}

// The share of the ground field's native range within which the nearest dots show: twice the observer's height.
double constexpr nearest_reach{0.0625};
// The furthest a dot shows from the observer, keeping the cells around it within world coordinates.
double constexpr maximum_reach{0x4000'0000};
// Dots showing per doubling of size, for a reach of one size: pi * 4 ln 4 / 3.
double constexpr dots_per_octave{5.80687};
// The power of a dot's size that its reach grows with. Above one, each doubling of distance holds more dots than the last:
// 2^(2 - 2 / reach_growth) times as many, here 1.32. reach_of() in update() raises to this power by square roots.
double constexpr reach_growth{1.25};
// The coarsest grid, whose cells still have distinct wrapped coordinates.
int constexpr coarsest_level{31};

uint64_t mix(uint64_t value) noexcept {
  /// SplitMix64's finaliser
  value ^= value >> 30;
  value *= 0xbf58'476d'1ce4'e5b9u;
  value ^= value >> 27;
  value *= 0x94d0'49bb'1331'11ebu;
  return value ^ (value >> 31);
}
double unit(uint64_t const bits) noexcept {
  /// A fraction in [0, 1) from the low 21 bits
  return static_cast<double>(bits & 0x1f'ffffu) / 0x20'0000;
}

} // anonymous namespace

void regenerate_ground_point(maths::world_position &point, maths::world_position const &observer, maths::random_source &random, double const range_multiplier) noexcept {
  /// GRNDPT leaves underground points untouched; DRANDR keeps the original wrapping range and signed half-range subtraction
  if(observer.z < 0) return;
  uint32_t const native_range{static_cast<uint32_t>(observer.z) * 64u};
  uint32_t const range{range_multiplier == 1.0 ? native_range
    : static_cast<uint32_t>(std::clamp(native_range * range_multiplier, 0.0, static_cast<double>(std::numeric_limits<int32_t>::max())))};
  auto coordinate{[range, &random](int32_t const centre){
    int64_t const product{static_cast<int64_t>(static_cast<uint64_t>(range) * random.next() >> 16)};
    return maths::dword(static_cast<int64_t>(centre) + product - (maths::dword(range) >> 1));
  }};
  point = maths::world_position{coordinate(observer.x), coordinate(observer.y), 0};
}
maths::world_position generate_star_point(maths::random_source &random) noexcept {
  /// The original stars are world points at a fixed height, rather than a static bitmap or a pregenerated constant bank
  return distant_point(16'384, 0x0800'0000, random);
}
void ground_field::density(unsigned int const count) {
  if(budget == count) return;
  budget = count;
  ready = false;
}
void ground_field::range(double const multiplier) {
  if(range_multiplier == multiplier) return;
  range_multiplier = multiplier;
  ready = false;
}
void ground_field::initialise(maths::world_position const &observer, maths::random_source &random) {
  /// Initialise all three eighty-point banks, including the unused far bank and final records beyond the drawing loop
  // update() replaces the ground bank with its own dots, which draw nothing from the stream. The bank is still made here:
  // the native check compares it with the DOS game's, and the stars come from the same stream after it, so their places
  // depend on its draws.
  if(ready) return;
  placed.reset();
  ground.assign(budget, maths::world_position{0, 0, 0});
  for(unsigned int i{0}; i != ground.size(); ++i) {
    maths::world_position point{0, 0, 0};
    regenerate_ground_point(point, observer, random, range_multiplier);
    if(i + 1 < ground.size()) ground[i + 1] = maths::world_position{point};
  }
  for(unsigned int i{0}; i != ground.size(); ++i) static_cast<void>(distant_point(6, 0, random));
  for(unsigned int i{0}; i != sky.size(); ++i) {
    auto const point{generate_star_point(random)};
    if(i + 1 < sky.size()) sky[i + 1] = maths::world_position{point};
  }
  ready = true;
}
void ground_field::update(maths::world_position const &observer, maths::random_source &random, bool const shown) {
  /// Choose the dots around the observer from where it is now alone, so that no flight path can bunch them up or line them up
  // Every dot belongs to the world: one to each cell of a grid for each scale, each grid twice as coarse as the last, placed
  // in its cell by the cell's hash. A dot has a size between its cell's and twice that, and shows within its reach, which
  // grows a little faster than its size, while that reach is between the nearest and furthest the observer's height
  // allows. The nearest doubling of distance holds an even share of the budget, and each doubling beyond it more dots
  // than the last, so that they crowd towards the horizon.
  if(observer.z < 0) return;
  maths::world_position const centre{observer.x, observer.y, std::max(observer.z, 100)};
  initialise(centre, random);
  // the dots depend on nothing else, so those chosen here last still stand
  if(!shown || placed == centre) return;
  placed = centre;
  ground.clear();
  if(budget == 0) return;
  double const native_reach{centre.z * 32.0};                                  // DRANDR's half range
  double const nearest{native_reach * std::min(range_multiplier, nearest_reach)};
  double const furthest{std::min(native_reach * range_multiplier, maximum_reach)};
  if(furthest <= nearest) return;
  // The doublings of distance between them. Where maximum_reach cuts the furthest short of one, the dots are no finer
  // than for one: the nearer the two come, the finer the grids an even share would take, and the more cells to visit.
  double const doublings{std::max(1.0, std::log2(furthest / nearest))};
  // how many of their sizes the smallest dots' reach is, for that even share of the budget
  double const spread{std::sqrt(budget * reach_growth / (dots_per_octave * doublings))};
  double const smallest{nearest / spread};
  double const largest{smallest * std::pow(furthest / nearest, 1.0 / reach_growth)};
  auto const reach_of{[nearest, smallest](double const size){
    // the size's ratio to the smallest, to the power of reach_growth
    double const ratio{size / smallest};
    return nearest * ratio * std::sqrt(std::sqrt(ratio));
  }};
  // reach_of(size) is nearest * (size / smallest)^reach_growth, rounded a few times: within a millionth of this times a
  // cell's growth, its size to that power as a float, which decides most dots without working out their reach.
  double const reach_per_growth{nearest / (smallest * std::sqrt(std::sqrt(smallest)))};
  double const most_reach_per_growth{reach_per_growth * (1.0 + 1e-6)};
  double const least_reach_per_growth{reach_per_growth * (1.0 - 1e-6)};
  // A cell's key: its row and column but for the 4 bits each wraps to, which stay within 29 bits as each comes within 2^32
  // of the origin, and its grid, below 32; none is all ones, as no grid is 63.
  auto const key_of{[](int const level, int64_t const row, int64_t const column){
    uint64_t constexpr bits{(uint64_t{1} << 29) - 1};
    return (static_cast<uint64_t>(row >> 4) & bits) << 35 | (static_cast<uint64_t>(column >> 4) & bits) << 6 | static_cast<uint64_t>(level);
  }};
  unsigned int constexpr cell_count{8 * 16 * 16};
  if(cells.places.empty()) {
    cells.places.resize(cell_count);
    cells.growths.resize(cell_count);
    cells.sizes.resize(cell_count);
  }
  int const finest{std::clamp(static_cast<int>(std::floor(std::log2(smallest))), 0, coarsest_level)};
  int const coarsest{std::clamp(static_cast<int>(std::floor(std::log2(largest))), 0, coarsest_level)};
  for(int level{finest}; level <= coarsest; ++level) {
    double const cell{std::exp2(level)};
    int64_t const margin{static_cast<int64_t>(std::ceil(std::min(reach_of(cell * 2.0), furthest)))};
    // No dot's reach is beyond the margin, so a cell all of whose places are as far as it holds none that shows. A row's or
    // column's edges less the observer's place are whole numbers within margin + cell, at most 2^30 + 2^31; dx and dy below,
    // one of those and a fraction of 21 bits of a cell, are under 2^32 and multiples of 2^min(0, level - 21), so at most 53
    // bits and exact, and so no nearer than a cell's nearest edge.
    double const outside{static_cast<double>(margin) * static_cast<double>(margin)};
    auto nearest_edge{[cell](double const low){
      double const high{low + cell};
      return low > 0 ? low : high < 0 ? -high : 0.0;
    }};
    int64_t const first_row{(centre.y - margin) >> level};
    int64_t const first_column{(centre.x - margin) >> level};
    int64_t const last_column{(centre.x + margin) >> level};
    double row_low{static_cast<double>(first_row) * cell - centre.y};
    for(int64_t row{first_row}; row <= (centre.y + margin) >> level; ++row, row_low += cell) {
      double const row_edge{nearest_edge(row_low)};
      if(row_edge * row_edge >= outside) continue;
      double column_low{static_cast<double>(first_column) * cell - centre.x};
      for(int64_t column{first_column}; column <= last_column; ++column, column_low += cell) {
        double const column_edge{nearest_edge(column_low)};
        if(column_edge * column_edge + row_edge * row_edge >= outside) continue;
        unsigned int const slot{static_cast<unsigned int>(level & 7) << 8 | static_cast<unsigned int>(row & 15) << 4 | static_cast<unsigned int>(column & 15)};
        uint64_t const key{key_of(level, row, column)};
        auto &place{cells.places[slot]};
        if(place.key != key) {
          // hash the wrapped coordinates, so that the field is seamless where world positions wrap
          uint64_t const x{static_cast<uint32_t>(column << level)};
          uint64_t const y{static_cast<uint32_t>(row << level)};
          uint64_t const hash{mix(mix(x << 32 | y) + static_cast<unsigned int>(level))};
          // sizes are rarer towards twice the cell, by as much as a reach in step with them would show more of them
          double const size{cell / std::sqrt(1.0 - 0.75 * unit(hash >> 42))};
          place = {key, static_cast<float>(unit(hash)), static_cast<float>(unit(hash >> 21))};
          cells.growths[slot] = static_cast<float>(size * std::sqrt(std::sqrt(size)));
          cells.sizes[slot] = size;
        }
        double const dx{column_low + place.x * cell};
        double const dy{row_low + place.y * cell};
        double const distance{dx * dx + dy * dy};
        if(distance >= outside) continue;
        // a size is at least its cell's
        if(cell < smallest && cells.sizes[slot] < smallest) continue;
        double const growth{cells.growths[slot]};
        double const most_reach{most_reach_per_growth * growth};
        if(distance > most_reach * most_reach) continue;
        double const least_reach{least_reach_per_growth * growth};
        if(most_reach >= furthest || distance >= least_reach * least_reach) {
          double const reach{reach_of(cells.sizes[slot])};
          if(reach >= furthest) continue;
          if(distance >= reach * reach) continue;
        }
        // dx and dy are under 2^32 (above), so std::floor's whole number, without its call.
        auto const floored{[](double const offset){
          auto const whole{static_cast<int64_t>(offset)};
          return static_cast<double>(whole) > offset ? whole - 1 : whole;
        }};
        ground.push_back({maths::dword(centre.x + floored(dx)), maths::dword(centre.y + floored(dy)), 0});
      }
    }
  }
}
std::span<maths::world_position> ground_field::points() noexcept {
  /// The native bank after initialise(), then the dots update() chose
  return ground;
}
std::span<maths::world_position const> ground_field::stars() const noexcept {
  /// The star bank retains its anchor and first seventy-nine generated records throughout the sortie
  return sky;
}

} // namespace corncob::graphics
