#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <span>
#include <utility>
#include <vector>
#include "graphics/depth_raster.h"

// The walk round a polygon that finds its fringe, for polygon_fringe() and for the GPU renderers' geometry, which leaves
// out of it what can't be seen.
namespace corncob::graphics {

namespace fringe_walk {
// A list whose greatest size is known when it is made, kept on the stack while that is small.
template<typename item, std::size_t room> class short_list {
private:
  std::array<item, room> near;
  std::vector<item> far;
  item *first;
  std::size_t used{0};

public:
  explicit short_list(std::size_t const most) {
    if(most > room) far.resize(most);
    first = most > room ? far.data() : near.data();
  }
  short_list(short_list const &) = delete;
  short_list &operator=(short_list const &) = delete;
  void push_back(item const &value) {first[used++] = value;}
  void pop_back() {--used;}
  void clear() {used = 0;}
  std::size_t size() const {return used;}
  bool empty() const {return used == 0;}
  item &operator[](std::size_t const index) {return first[index];}
  item &back() {return first[used - 1];}
  item *begin() {return first;}
  item *end() {return first + used;}
};
} // namespace fringe_walk

// As polygon_fringe() says, calling fringe(x, y, reciprocal depth, coverage) for each pixel, but for those where
// seen(x, y) says that none of this polygon's fringe can show.
template<typename seen_type, typename fringe_type>
void walk_polygon_fringe(perspective_view const &view, std::span<projected_point const> const points, seen_type &&seen, fringe_type &&fringe) {
  std::size_t constexpr room{12};
  std::size_t const count{points.size()};
  if(count < 3) return;
  // The polygon fills as a fan of triangles from its first point, skipping those too thin to fill and turning the rest
  // one way, as the rasteriser's scan() does.
  bool fills{false};
  fringe_walk::short_list<std::array<projected_point const *, 3>, room> triangles{count};
  for(std::size_t i{1}; i + 1 < count; ++i) {
    double const area{triangle_area(points[0], points[i], points[i + 1])};
    if(std::abs(area) < 1e-12) continue;
    // An area that isn't a number is neither under the limit nor over it.
    fills = fills || std::abs(area) >= 1e-12;
    triangles.push_back({&points[0], &points[area < 0 ? i + 1 : i], &points[area < 0 ? i : i + 1]});
  }
  if(!fills) return;
  double twice_area{0};
  for(std::size_t i{0}; i != count; ++i) twice_area += points[i].x * points[(i + 1) % count].y - points[(i + 1) % count].x * points[i].y;
  double const winding{twice_area > 0 ? 1.0 : -1.0};
  // Any other outline, concave, crossing itself or with no area, fills as that fan's union, which need not be its
  // outline: its edges are the outline's and the fan's diagonals, and a row may cross it more than once. An outline
  // that turns the same way at every corner, and once round in all, is convex and simple, and so fills as itself;
  // one that crosses itself turns further, and one that doubles back turns half a turn more or less.
  // Turns are measured between the outline's distinct corners: clipping repeats a point that lies on a clip plane, and
  // an edge of no length has no direction to turn from.
  fringe_walk::short_list<std::size_t, room> corners{count};
  for(std::size_t i{0}; i != count; ++i) {
    if(corners.empty() || points[i].x != points[corners.back()].x || points[i].y != points[corners.back()].y) corners.push_back(i);
  }
  while(corners.size() > 1 && points[corners.back()].x == points[corners[0]].x && points[corners.back()].y == points[corners[0]].y) corners.pop_back();
  bool convex{std::abs(twice_area) >= 1e-9 && corners.size() >= 3};
  // An outline that plainly turns one way at every corner has gone round once when its edges turn from pointing up the
  // screen to down it, or back, twice in all. One that hardly turns somewhere, or nearly doubles back, has its turns
  // added up instead.
  bool plain{convex};
  unsigned int reversals{0};
  auto corner{[&](std::size_t const i) -> projected_point const & {return points[corners[i < corners.size() ? i : i - corners.size()]];}};
  for(std::size_t i{0}; plain && i != corners.size(); ++i) {
    auto const &a{corner(i)};
    auto const &b{corner(i + 1)};
    auto const &c{corner(i + 2)};
    double const ax{b.x - a.x};
    double const ay{b.y - a.y};
    double const bx{c.x - b.x};
    double const by{c.y - b.y};
    plain = triangle_area(a, b, c) * winding > 1e-9 * (ax * ax + ay * ay + bx * bx + by * by);
    if((ay > 0 || (ay == 0 && ax > 0)) != (by > 0 || (by == 0 && bx > 0))) ++reversals;
  }
  if(plain) {
    convex = reversals == 2;
  } else {
    double turning{0};
    for(std::size_t i{0}; i != corners.size(); ++i) {
      auto const &a{corner(i)};
      auto const &b{corner(i + 1)};
      auto const &c{corners.size() > 1 ? corner(i + 2) : a};
      double const turn{triangle_area(a, b, c)};
      if(turn * winding < 0) convex = false;
      turning += std::atan2(turn, (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y));
    }
    if(std::abs(std::abs(turning) - 2 * std::numbers::pi) > std::numbers::pi / 2) convex = false;
  }
  // Distance is always measured to the fan's edges, diagonals included: rounding can leave a centre on a diagonal to
  // neither of the triangles that share it, even in a convex polygon, and that pinhole then takes the fringe. Outside
  // a convex polygon its outline is nearer than any diagonal, and is measured first, so it is what decides there.
  std::size_t const fan_edges{2 * count - 3};
  std::size_t const edges{convex ? count : fan_edges};
  auto ends{[&](std::size_t const k){
    return k < count ? std::pair<projected_point const &, projected_point const &>{points[k], points[(k + 1) % count]}
                     : std::pair<projected_point const &, projected_point const &>{points[0], points[k - count + 2]};
  }};
  // Whether the fan filled a pixel of the row being visited, by the spans its triangles fill there, which the row's
  // pixels share: a centre exactly on an edge may be left to neither side, and must then take the fringe.
  fringe_walk::short_list<std::pair<int, int>, room> spans{count};
  auto filled{[&](int const x){
    for(auto const &span : spans) {
      if(span.first <= x && x <= span.second) return true;
    }
    return false;
  }};
  // The fan's edges as measure() takes them, and those near enough to the row being visited to reach its pixels.
  struct run {
    projected_point from;
    double dx;
    double dy;
    double depth_change;
    double length_squared;
    double upper;
    double lower;
  };
  fringe_walk::short_list<run, 2 * room> runs{fan_edges};
  for(std::size_t k{0}; k != fan_edges; ++k) {
    auto const [p, q]{ends(k)};
    double const dx{q.x - p.x};
    double const dy{q.y - p.y};
    runs.push_back({p, dx, dy, q.depth - p.depth, dx * dx + dy * dy, std::min(p.y, q.y), std::max(p.y, q.y)});
  }
  fringe_walk::short_list<run const *, 2 * room> reaching{fan_edges};
  // The nearest point of an edge to a pixel's centre: how far away it is, squared, and the reciprocal depth there, which
  // reciprocal depth reaches linearly along the edge; the fringe takes that, rather than extend the polygon's plane.
  struct approach {
    double squared;
    double depth;
  };
  auto nearest_on{[](run const &run, double const x, double const y){
    auto const &p{run.from};
    double const t{run.length_squared > 0 ? std::clamp(((x - p.x) * run.dx + (y - p.y) * run.dy) / run.length_squared, 0.0, 1.0) : 0.0};
    double const ox{x - p.x - run.dx * t};
    double const oy{y - p.y - run.dy * t};
    return approach{ox * ox + oy * oy, p.depth + run.depth_change * t};
  }};
  auto measure{[&](int const column, int const line){
    double const x{column + 0.5};
    double const y{line + 0.5};
    // Exact distance to the fill from outside: the nearest of its edges, or of its triangles' edges, whose union it is.
    approach nearest{std::numeric_limits<double>::infinity(), 0};
    for(auto const *const run : reaching) {
      // An edge whose whole line lies over a pixel away can't decide anything, and takes no division.
      double const aside{(x - run->from.x) * run->dy - (y - run->from.y) * run->dx};
      if(aside * aside > run->length_squared * 1.000001) continue;
      auto const found{nearest_on(*run, x, y)};
      if(found.squared < nearest.squared) nearest = found;
    }
    // Most pixels are out of reach, and take no root.
    if(nearest.squared >= 1.0) return;
    double const coverage{1.0 - std::sqrt(nearest.squared)};
    if(coverage > 0) fringe(column, line, nearest.depth, coverage);
  }};
  // The pixels [x, end) of a row, each of which one edge alone decides, worked out several at a time.
  auto measure_along{[&](run const &edge, int x, int const end, int const line){
    int constexpr batch{16};
    std::array<double, batch> coverage;
    std::array<double, batch> depth;
    run const decides{edge};
    double const y{line + 0.5};
    while(x < end) {
      if(!seen(x, line)) {
        ++x;
        continue;
      }
      int const size{std::min(batch, end - x)};
      for(int i{0}; i < size; ++i) {
        auto const found{nearest_on(decides, x + i + 0.5, y)};
        coverage[static_cast<std::size_t>(i)] = 1.0 - std::sqrt(found.squared);
        depth[static_cast<std::size_t>(i)] = found.depth;
      }
      for(int i{0}; i < size; ++i) {
        if(coverage[static_cast<std::size_t>(i)] > 0) fringe(x + i, line, depth[static_cast<std::size_t>(i)], coverage[static_cast<std::size_t>(i)]);
      }
      x += size;
    }
  }};
  double top{std::numeric_limits<double>::infinity()};
  double bottom{-top};
  for(auto const &point : points) {
    top = std::min(top, point.y);
    bottom = std::max(bottom, point.y);
  }
  int const first_row{std::max(view.bounds.top, static_cast<int>(std::floor(top - 1.5)))};
  int const last_row{std::min(view.bounds.bottom, static_cast<int>(std::ceil(bottom + 1.0)))};
  // Most rows of a convex polygon lie far from any corner, where one edge bounds them on the left and one on the right:
  // each then decides the pixels beside it alone, so that nothing else need be measured, nor the fill be worked out. A
  // row where anything comes within rounding of a pixel's centre, or the two edges come close, is left to the walk below.
  double constexpr rounding{1e-6};
  struct side {
    run const *edge;
    double slope;                                                              // Across, for each row down.
    double reach;                                                              // How far across a pixel's distance from it is.
    double at(double const row) const {return edge->from.x + slope * (row - edge->from.y);}
  };
  side left_side{};
  side right_side{};
  fringe_walk::short_list<side, room> diagonals{count};
  int plain_until{first_row};                                                  // The rows before this from the last found are between the two sides.
  int corners_until{first_row};                                                // Those before this have a corner near.
  auto find_sides{[&](int const y){
    /// Sets how far from row y corners stay near, or stay away, and then the sides
    double const row{y + 0.5};
    double next{bottom};
    for(auto const &point : points) {
      if(point.y >= row - 1.5 && point.y <= row + 1.5) {
        corners_until = y + 1;
        return;
      }
      if(point.y > row) next = std::min(next, point.y);
    }
    corners_until = y + 1;
    std::array<side, 2> found{};
    unsigned int crossing{0};
    diagonals.clear();
    for(std::size_t k{0}; k != fan_edges; ++k) {
      auto const &run{runs[k]};
      if(!(run.upper < row && run.lower > row)) continue;
      side const added{&run, run.dx / run.dy, std::sqrt(run.length_squared) / std::abs(run.dy)};
      if(k >= count) {
        diagonals.push_back(added);
      } else {
        if(crossing == 2) return;
        found[crossing++] = added;
      }
    }
    if(crossing != 2) return;
    bool const swapped{found[0].at(row) > found[1].at(row)};
    left_side = found[swapped ? 1 : 0];
    right_side = found[swapped ? 0 : 1];
    plain_until = std::min(last_row, static_cast<int>(std::ceil(next - 2.0)));
  }};
  auto near_centre{[&](double const x){return std::abs(x - std::floor(x) - 0.5) < rounding;}};
  auto between_sides{[&](int const y){
    /// Visits the row's fringe and returns true, unless the row needs the whole walk
    double const row{y + 0.5};
    double const enter{left_side.at(row)};
    double const leave{right_side.at(row)};
    if(!(leave - enter >= 2.0) || near_centre(enter) || near_centre(leave)) return false;
    for(auto const &diagonal : diagonals) {
      double const x{diagonal.at(row)};
      if(!(x > enter + 0.02 && x < leave - 0.02) || near_centre(x)) return false;
    }
    auto beside{[&](side const &side, double const low, double const high){
      // The pixels whose centres lie between, which are all but those a pixel away.
      int const begin{static_cast<int>(std::ceil(std::max(low - 0.5, static_cast<double>(view.bounds.left))))};
      int const end{static_cast<int>(std::ceil(std::min(high - 0.5, static_cast<double>(view.bounds.right))))};
      measure_along(*side.edge, begin, end, y);
    }};
    beside(left_side, enter - left_side.reach - rounding, enter);
    beside(right_side, leave, leave + right_side.reach + rounding);
    return true;
  }};
  // Rows near corners, or along a nearly level edge, are visited a stretch at a time: where a pixel's nearest point on one
  // edge lies a little way in from both its ends, that edge alone decides it. That needs a polygon whose fan's triangles all
  // turn one way, each well away from flat, so that no other edge comes within rounding of being as near.
  double constexpr inset{0.25};                                                // How far in from its ends, in pixels.
  bool stretches{convex && count <= room};
  for(std::size_t i{1}; stretches && i + 1 < count; ++i) {
    auto const &a{points[i]};
    auto const &b{points[i + 1]};
    // A corner repeated beside the first lays a diagonal along an edge, and rounding would decide between them.
    if(a.x == b.x && a.y == b.y && i != 1 && i + 2 != count) continue;
    double const first{runs[i == 1 ? 0 : count + i - 2].length_squared};
    double const second{runs[i].length_squared};
    double const third{runs[i + 2 == count ? count - 1 : count + i - 1].length_squared};
    double const area{triangle_area(points[0], a, b)};
    stretches = area * winding > 0 && area * area > 1e-8 * std::max({first * second, second * third, third * first});
  }
  for(auto const &point : points) stretches = stretches && std::abs(point.x) < 16384 && std::abs(point.y) < 16384;
  struct bearing {
    double slope;                                                              // Across, for each row down; none for a level edge.
    double length;
    double per_dx;
    double per_dy;
    double inset_along;
    bool level;
    bool upright;
  };
  std::array<bearing, 2 * room> bearings;
  if(stretches) {
    for(std::size_t k{0}; k != fan_edges; ++k) {
      auto const &run{runs[k]};
      double const length{std::sqrt(run.length_squared)};
      bool const level{std::abs(run.dy) <= 1e-5 * std::abs(run.dx)};
      bool const upright{std::abs(run.dx) <= 1e-9 * std::abs(run.dy)};
      bearings[k] = {run.dy != 0 ? run.dx / run.dy : 0.0, length, upright ? 0.0 : 1.0 / run.dx, level ? 0.0 : 1.0 / run.dy, inset * length, level, upright};
    }
  }
  auto along_edges{[&](int const y){
    /// Visits the row's fringe and returns true, unless the row needs the whole walk
    double const row{y + 0.5};
    double low{std::numeric_limits<double>::infinity()};
    double high{-low};
    double enter{low};
    double leave{-low};
    reaching.clear();
    struct stretch {
      run const *edge;
      int begin;
      int end;
    };
    std::array<stretch, room> found;
    std::size_t used{0};
    for(std::size_t k{0}; k != fan_edges; ++k) {
      auto const &run{runs[k]};
      if(run.lower < row - 1.5 || run.upper > row + 1.5) continue;
      reaching.push_back(&run);
      auto const &edge{bearings[k]};
      auto x_at{[&](double const y_value){return run.from.x + edge.slope * (y_value - run.from.y);}};
      bool const crossed{(run.from.y <= row) != (run.from.y + run.dy <= row)};
      if(edge.level) {
        if(run.upper <= row + 1e-3 && run.lower >= row - 1e-3) return false;
      } else if(crossed || (run.upper <= row + rounding && run.lower >= row - rounding)) {
        double const x{x_at(row)};
        if(!crossed || near_centre(x)) return false;
        if(k < count) {
          enter = std::min(enter, x);
          leave = std::max(leave, x);
        }
      }
      if(k >= count) continue;
      if(run.lower < row - 1.0 || run.upper > row + 1.0) continue;
      double const from{edge.level ? run.from.x : x_at(std::clamp(row - 1.0, run.upper, run.lower))};
      double const to{edge.level ? run.from.x + run.dx : x_at(std::clamp(row + 1.0, run.upper, run.lower))};
      low = std::min({low, from, to});
      high = std::max({high, from, to});
      // Where the edge decides: across its line's near side, within a pixel, and between its ends, each of them in by the inset.
      double const down{row - run.from.y};
      double begin{static_cast<double>(view.bounds.left)};
      double end{static_cast<double>(view.bounds.right)};
      auto keep{[&](double const first, double const last){
        begin = std::max(begin, std::min(first, last));
        end = std::min(end, std::max(first, last));
      }};
      if(edge.inset_along * 2 >= run.length_squared) continue;
      if(edge.upright) {
        if(down * run.dy < edge.inset_along || down * run.dy > run.length_squared - edge.inset_along) continue;
      } else {
        keep(run.from.x + (edge.inset_along - down * run.dy) * edge.per_dx, run.from.x + (run.length_squared - edge.inset_along - down * run.dy) * edge.per_dx);
      }
      double const outward{winding * edge.length};
      if(edge.level) {
        // Nowhere near the row, by now, so wholly on one side of it.
        if(down * run.dx * winding > 0) continue;
      } else {
        keep(run.from.x + down * run.dx * edge.per_dy, run.from.x + (down * run.dx + outward * (1.0 + rounding)) * edge.per_dy);
      }
      if(!(begin < end)) continue;
      int const first{static_cast<int>(std::ceil(begin - 0.5))};
      int const last{static_cast<int>(std::ceil(end - 0.5))};
      if(first < last) found[used++] = {&run, first, last};
    }
    if(low > high) return true;
    int const left{std::max(view.bounds.left, static_cast<int>(std::floor(low - 1.5)))};
    int const right{std::min(view.bounds.right, static_cast<int>(std::ceil(high + 1.0)))};
    auto visit_edges{[&](int x, int const to){
      while(x < to) {
        // The stretch that x is in, if any, and otherwise where the next one starts.
        stretch const *within{nullptr};
        int next{to};
        for(std::size_t i{0}; i != used; ++i) {
          auto const &stretch{found[i]};
          if(stretch.begin <= x && x < stretch.end) within = &stretch;
          if(stretch.begin > x) next = std::min(next, stretch.begin);
        }
        if(within) {
          int const end{std::min(to, within->end)};
          measure_along(*within->edge, x, end, y);
          x = end;
        } else {
          for(; x < next; ++x) {
            if(seen(x, y)) measure(x, y);
          }
        }
      }
    }};
    if(enter <= leave) {
      visit_edges(left, std::min(right, static_cast<int>(std::ceil(enter - 0.5))));
      visit_edges(std::max(left, static_cast<int>(std::ceil(leave - 0.5))), right);
    } else {
      visit_edges(left, right);
    }
    return true;
  }};
  for(int y{first_row}; y < last_row; ++y) {
    if(convex) {
      if(y >= plain_until && y >= corners_until) find_sides(y);
      if(y < plain_until && between_sides(y)) continue;
      if(stretches && along_edges(y)) continue;
    }
    double const row{y + 0.5};
    // The polygon's extent within a pixel of this row's centres, and where the row's centre line crosses it.
    double low{std::numeric_limits<double>::infinity()};
    double high{-low};
    double enter{low};
    double leave{-low};
    for(std::size_t k{0}; k != edges; ++k) {
      auto const [p, q]{ends(k)};
      auto x_at{[&](double const y_value){return p.x + (q.x - p.x) * (y_value - p.y) / (q.y - p.y);}};
      double const upper{std::min(p.y, q.y)};
      double const lower{std::max(p.y, q.y)};
      if(lower < row - 1.0 || upper > row + 1.0) continue;
      if(upper == lower) {
        low = std::min({low, p.x, q.x});
        high = std::max({high, p.x, q.x});
        continue;
      }
      for(double const y_value : {std::clamp(row - 1.0, upper, lower), std::clamp(row + 1.0, upper, lower)}) {
        low = std::min(low, x_at(y_value));
        high = std::max(high, x_at(y_value));
      }
      if((p.y <= row) != (q.y <= row)) {
        enter = std::min(enter, x_at(row));
        leave = std::max(leave, x_at(row));
      }
    }
    if(low > high) continue;
    int const left{std::max(view.bounds.left, static_cast<int>(std::floor(low - 1.5)))};
    int const right{std::min(view.bounds.right, static_cast<int>(std::ceil(high + 1.0)))};
    spans.clear();
    for(auto const &[a, b, c] : triangles) {
      auto const span{triangle_row(view, *a, *b, *c, y)};
      if(span.first <= span.second) spans.push_back(span);
    }
    // An edge a pixel or more above or below the row reaches none of it; half a pixel more keeps rounding out of it.
    reaching.clear();
    for(auto const &run : runs) {
      if(run.lower >= row - 1.5 && run.upper <= row + 1.5) reaching.push_back(&run);
    }
    auto visit{[&](int const from, int const to){
      for(int x{from}; x < to; ++x) {
        if(seen(x, y) && !filled(x)) measure(x, y);
      }
    }};
    // Centres on a convex polygon's chord, short of its ends, are inside: only its ends need measuring, and the pixels
    // where the row crosses a fan diagonal, in case rounding left one to neither triangle. A row along a straight run of
    // the outline through the first point may lie in a fan triangle too thin to fill, so the chord's ends must be filled.
    bool const chord{convex && enter <= leave};
    int const inner_left{chord ? static_cast<int>(std::ceil(enter + 0.5)) : right};
    int const inner_right{chord ? static_cast<int>(std::floor(leave - 1.5)) : left};
    if(inner_left < inner_right && filled(inner_left) && filled(inner_right - 1)) {
      visit(left, std::min(right, inner_left));
      // The diagonals fan out from one point, so a row crosses them in order and a pixel two cross is crossed in turn.
      int previous{inner_left - 1};
      for(std::size_t k{count}; k != fan_edges; ++k) {
        auto const [p, q]{ends(k)};
        if((p.y <= row) == (q.y <= row)) continue;
        int const x{static_cast<int>(std::floor(p.x + (q.x - p.x) * (row - p.y) / (q.y - p.y)))};
        if(inner_left <= x && x < inner_right && x != previous) visit(x, x + 1);
        previous = x;
      }
      visit(std::max(left, inner_right), right);
    } else {
      visit(left, right);
    }
  }
}

} // namespace corncob::graphics
