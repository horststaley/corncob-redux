#include "covered_tiles.h"
#include <algorithm>
#include <cmath>
#include "gpu/view_geometry.h"

namespace corncob::gpu {

namespace {
// How far inside a face's edges, in pixels, a pixel's centre must lie to be surely filled: more than the graphics card's
// own rounding of its corners, to a 256th of a pixel or finer, can move them.
double constexpr margin{0.125};
// What a pixel keeps may lie behind something else drawn there by as much as paint order raises depth, and by single
// precision's rounding: this much more than both.
double constexpr behind{1.0 + maximum_order * order_step + 1e-4};
// The rounding of a plane's depth, worked out in single precision from the view's centre in single precision, for each
// unit of its terms.
double constexpr plane_rounding{1e-6};
// The least an edge's length squared may be, for an edge 1e-150 of a pixel long. From about 1e-162 down the square rounds to
// 0, and the length with it; this keeps well clear of that.
double constexpr least_squared{1e-300};
} // anonymous namespace

void covered_tiles::clear(graphics::clip_rectangle const &view_bounds) {
  bounds = view_bounds;
  across = std::max(0, (bounds.right - bounds.left + tile - 1) / tile);
  down = std::max(0, (bounds.bottom - bounds.top + tile - 1) / tile);
  nearest.assign(static_cast<std::size_t>(across) * static_cast<std::size_t>(down), 0.0f);
  row.resize(static_cast<std::size_t>(across));
}

void covered_tiles::cover(graphics::perspective_view const &view, std::span<graphics::projected_point const> const corners,
                          std::span<std::array<float, 3> const> const planes, float const anchor) {
  /// A tile counts where every pixel's centre in it lies inside all of the outline's edges, all turning one way, as do
  /// the fan's triangles: they then fill it between them, and its depth there is at least the least of their planes'
  std::size_t const count{corners.size()};
  double left{static_cast<double>(bounds.right)};
  double right{static_cast<double>(bounds.left)};
  double top{static_cast<double>(bounds.bottom)};
  double bottom{static_cast<double>(bounds.top)};
  for(auto const &corner : corners) {
    left = std::min(left, corner.x);
    right = std::max(right, corner.x);
    top = std::min(top, corner.y);
    bottom = std::max(bottom, corner.y);
  }
  if(!(right - left > 1 && bottom - top > 1)) return;
  if(!(anchor > 0) && std::ranges::any_of(planes, [](auto const &plane){return plane == std::array<float, 3>{};})) return;
  double winding{0};
  for(std::size_t i{1}; i + 1 < count; ++i) {
    double const area{graphics::triangle_area(corners[0], corners[i], corners[i + 1])};
    if(std::abs(area) < 1e-12) {
      // A triangle left out of the fan leaves no gap only where two of its corners are one.
      auto same{[](auto const &a, auto const &b){return a.x == b.x && a.y == b.y;}};
      if(!same(corners[i], corners[i + 1]) && !same(corners[0], corners[i]) && !same(corners[0], corners[i + 1])) return;
      continue;
    }
    if(!(area * winding >= 0)) return;
    winding = area > 0 ? 1.0 : -1.0;
  }
  if(winding == 0) return;
  // An edge whose length came out as 0 would be given no margin, so an outline with one anywhere near as short covers
  // nothing. One from a corner to the same place needs no margin.
  for(std::size_t i{0}; i != count; ++i) {
    auto const &p{corners[i]};
    auto const &q{corners[(i + 1) % count]};
    double const x{q.x - p.x};
    double const y{q.y - p.y};
    if(x * x + y * y < least_squared && (x != 0 || y != 0)) return;
  }
  // A tile's pixels' centres run from `first` to `last`; the view may end partway through its last tile.
  auto first{[](int const start, int const index){return start + index * tile + 0.5;}};
  auto last{[](int const start, int const end, int const index){return std::min(start + (index + 1) * tile, end) - 0.5;}};
  int const first_row{std::clamp(static_cast<int>(std::floor((top - bounds.top) / tile)), 0, down)};
  int const last_row{std::clamp(static_cast<int>(std::ceil((bottom - bounds.top) / tile)), 0, down)};
  // How large a pixel's distance from the view's centre, and the centre itself, which is rounded too, are at most.
  double const reach_x{std::abs(view.centre_x) + std::max(std::abs(view.centre_x - bounds.left), std::abs(view.centre_x - bounds.right))};
  double const reach_y{std::abs(view.centre_y) + std::max(std::abs(view.centre_y - bounds.top), std::abs(view.centre_y - bounds.bottom))};
  for(int j{first_row}; j < last_row; ++j) {
    double const upper{first(bounds.top, j)};
    double const lower{last(bounds.top, bounds.bottom, j)};
    // The centres across that lie inside every edge, all the way down the row of tiles.
    double low{static_cast<double>(bounds.left)};
    double high{static_cast<double>(bounds.right)};
    for(std::size_t i{0}; i != count; ++i) {
      auto const &p{corners[i]};
      auto const &q{corners[(i + 1) % count]};
      double const a{(p.y - q.y) * winding};
      double const b{(q.x - p.x) * winding};
      double const length{std::sqrt(a * a + b * b)};
      // Inside by the margin where a * (x - p.x) is at least this.
      double const least{margin * length - std::min(b * (upper - p.y), b * (lower - p.y))};
      if(a > 0) {
        low = std::max(low, p.x + least / a);
      } else if(a < 0) {
        high = std::min(high, p.x + least / a);
      } else if(least > 0) {
        high = low;
        break;
      }
    }
    if(!(low < high)) continue;
    int const begin{static_cast<int>(std::ceil((low - 0.5 - bounds.left) / tile))};
    int end{std::min(across, static_cast<int>(std::floor((high + 0.5 - bounds.left) / tile)))};
    if(end == across - 1 && last(bounds.left, bounds.right, end) <= high) end = across;
    if(begin >= end) continue;
    auto const tiles{static_cast<std::size_t>(end - begin)};
    if(anchor > 0) {
      std::fill_n(row.begin(), tiles, static_cast<float>(anchor / behind));
    } else {
      bool started{false};
      for(auto const &plane : planes) {
        // The plane's least over the row's first tile, and how that changes from tile to tile.
        double const terms{std::abs(plane[0]) + std::abs(plane[1]) * reach_x + std::abs(plane[2]) * reach_y};
        double const corner_x{first(bounds.left, begin) + (plane[1] > 0 ? tile - 1 : 0)};
        double const corner_y{plane[2] > 0 ? lower : upper};
        auto const start{static_cast<float>((plane[0] + plane[1] * (view.centre_x - corner_x) + plane[2] * (view.centre_y - corner_y) - plane_rounding * terms) / behind)};
        auto const step{static_cast<float>(-plane[1] * static_cast<double>(tile) / behind)};
        for(std::size_t i{0}; i != tiles; ++i) {
          float const depth{start + step * static_cast<float>(i)};
          row[i] = started ? std::min(row[i], depth) : depth;
        }
        started = true;
      }
      if(!started) return;
    }
    float *const covered{nearest.data() + static_cast<std::size_t>(j) * static_cast<std::size_t>(across) + begin};
    for(std::size_t i{0}; i != tiles; ++i) covered[i] = std::max(covered[i], row[i]);
  }
}

bool covered_tiles::hides(graphics::clip_rectangle const &pixels, float const reach) const noexcept {
  if(pixels.left >= pixels.right || pixels.top >= pixels.bottom) return true;
  int const width{(pixels.right - 1 - bounds.left) / tile - (pixels.left - bounds.left) / tile + 1};
  int const rows{(pixels.bottom - 1 - bounds.top) / tile - (pixels.top - bounds.top) / tile + 1};
  float const *const tiles{look().at(pixels.left, pixels.top)};
  for(int j{0}; j != rows; ++j) {
    float const *const row_tiles{tiles + static_cast<std::size_t>(j) * static_cast<std::size_t>(across)};
    for(int i{0}; i != width; ++i) {
      if(!(reach < row_tiles[i])) return false;
    }
  }
  return true;
}

} // namespace corncob::gpu
