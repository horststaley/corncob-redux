#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "graphics/depth_raster.h"

namespace {

namespace graphics = corncob::graphics;
using graphics::projected_point;

double doubled_area(double const ax, double const ay, double const bx, double const by, double const x, double const y) {
  return (bx - ax) * (y - ay) - (by - ay) * (x - ax);
}

void pixel_by_pixel(graphics::perspective_view const &view, std::span<projected_point const> const points, graphics::fringe_visit const fringe) {
  /// The old polygon_fringe(), which worked out every triangle and edge again at each pixel
  size_t const count{points.size()};
  bool fills{false};
  for(size_t i{1}; i + 1 < count; ++i) {
    fills = fills || std::abs(doubled_area(points[0].x, points[0].y, points[i].x, points[i].y, points[i + 1].x, points[i + 1].y)) >= 1e-12;
  }
  if(!fills) return;
  double twice_area{0};
  for(size_t i{0}; i != count; ++i) twice_area += points[i].x * points[(i + 1) % count].y - points[(i + 1) % count].x * points[i].y;
  double const winding{twice_area > 0 ? 1.0 : -1.0};
  std::vector<size_t> corners;
  for(size_t i{0}; i != count; ++i) {
    if(corners.empty() || points[i].x != points[corners.back()].x || points[i].y != points[corners.back()].y) corners.push_back(i);
  }
  while(corners.size() > 1 && points[corners.back()].x == points[corners.front()].x && points[corners.back()].y == points[corners.front()].y) corners.pop_back();
  bool convex{std::abs(twice_area) >= 1e-9 && corners.size() >= 3};
  double turning{0};
  for(size_t i{0}; i != corners.size(); ++i) {
    auto const &a{points[corners[i]]};
    auto const &b{points[corners[(i + 1) % corners.size()]]};
    auto const &c{points[corners[(i + 2) % corners.size()]]};
    double const turn{doubled_area(a.x, a.y, b.x, b.y, c.x, c.y)};
    if(turn * winding < 0) convex = false;
    turning += std::atan2(turn, (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y));
  }
  if(std::abs(std::abs(turning) - 2 * std::numbers::pi) > std::numbers::pi / 2) convex = false;
  size_t const fan_edges{2 * count - 3};
  size_t const edges{convex ? count : fan_edges};
  auto ends{[&](size_t const k){
    return k < count ? std::pair<projected_point const &, projected_point const &>{points[k], points[(k + 1) % count]}
                     : std::pair<projected_point const &, projected_point const &>{points[0], points[k - count + 2]};
  }};
  auto filled{[&](int const x, int const y){
    double const row{y + 0.5};
    for(size_t i{1}; i + 1 < count; ++i) {
      auto const &a{points[0]};
      auto b{points[i]};
      auto c{points[i + 1]};
      double const area{doubled_area(a.x, a.y, b.x, b.y, c.x, c.y)};
      if(std::abs(area) < 1e-12) continue;
      if(area < 0) std::swap(b, c);
      double left{static_cast<double>(view.bounds.right)};
      double right{static_cast<double>(view.bounds.left)};
      auto intersect{[&](projected_point const &first, projected_point const &last){
        if((first.y <= row && last.y > row) || (last.y <= row && first.y > row)) {
          double const crossing{first.x + (last.x - first.x) * (row - first.y) / (last.y - first.y)};
          left = std::min(left, crossing);
          right = std::max(right, crossing);
        }
      }};
      intersect(a, b);
      intersect(b, c);
      intersect(c, a);
      int const first{static_cast<int>(std::ceil(std::clamp(left - 0.5, static_cast<double>(view.bounds.left), static_cast<double>(view.bounds.right))))};
      int const last{static_cast<int>(std::floor(std::clamp(right - 0.5, static_cast<double>(view.bounds.left - 1), static_cast<double>(view.bounds.right - 1))))};
      if(first <= x && x <= last) return true;
    }
    return false;
  }};
  struct sample {
    double coverage;
    double reciprocal_depth;
  };
  auto measure{[&](int const column, int const line){
    double const x{column + 0.5};
    double const y{line + 0.5};
    if(filled(column, line)) return sample{0.0, 0.0};
    double nearest{std::numeric_limits<double>::infinity()};
    double depth{0};
    for(size_t k{0}; k != fan_edges; ++k) {
      auto const [p, q]{ends(k)};
      double const ex{q.x - p.x};
      double const ey{q.y - p.y};
      double const length_squared{ex * ex + ey * ey};
      double const t{length_squared > 0 ? std::clamp(((x - p.x) * ex + (y - p.y) * ey) / length_squared, 0.0, 1.0) : 0.0};
      double const ox{x - p.x - ex * t};
      double const oy{y - p.y - ey * t};
      if(ox * ox + oy * oy < nearest) {
        nearest = ox * ox + oy * oy;
        depth = p.depth + (q.depth - p.depth) * t;
      }
    }
    return sample{1.0 - std::sqrt(nearest), depth};
  }};
  double top{std::numeric_limits<double>::infinity()};
  double bottom{-top};
  for(auto const &point : points) {
    top = std::min(top, point.y);
    bottom = std::max(bottom, point.y);
  }
  int const first_row{std::max(view.bounds.top, static_cast<int>(std::floor(top - 1.5)))};
  int const last_row{std::min(view.bounds.bottom, static_cast<int>(std::ceil(bottom + 1.0)))};
  for(int y{first_row}; y < last_row; ++y) {
    double const row{y + 0.5};
    double low{std::numeric_limits<double>::infinity()};
    double high{-low};
    double enter{low};
    double leave{-low};
    for(size_t k{0}; k != edges; ++k) {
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
    auto visit{[&](int const from, int const to){
      for(int x{from}; x < to; ++x) {
        auto const point{measure(x, y)};
        if(point.coverage > 0) fringe(x, y, point.reciprocal_depth, point.coverage);
      }
    }};
    bool const chord{convex && enter <= leave};
    int const inner_left{chord ? static_cast<int>(std::ceil(enter + 0.5)) : right};
    int const inner_right{chord ? static_cast<int>(std::floor(leave - 1.5)) : left};
    if(inner_left < inner_right && filled(inner_left, y) && filled(inner_right - 1, y)) {
      visit(left, std::min(right, inner_left));
      int previous{inner_left - 1};
      for(size_t k{count}; k != fan_edges; ++k) {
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

struct fringe_call {
  int x;
  int y;
  uint64_t depth;                                                              // Its bits, as the coverage's.
  uint64_t coverage;
  bool operator==(fringe_call const &) const = default;
};

template<typename fringe_type> std::vector<fringe_call> calls(fringe_type const &fringe, graphics::perspective_view const &view, std::span<projected_point const> const points) {
  std::vector<fringe_call> result;
  fringe(view, points, [&](int const x, int const y, double const depth, double const coverage){
    result.push_back({x, y, std::bit_cast<uint64_t>(depth), std::bit_cast<uint64_t>(coverage)});
  });
  return result;
}

struct tally {
  unsigned int polygons{0};
  unsigned int fringed{0};
  size_t pixels{0};
};

void compare(graphics::perspective_view const &view, std::span<projected_point const> const points, char const *const what, tally &total) {
  /// The same pixels in the same order, each with the same depth and coverage, bit for bit
  auto const expected{calls(pixel_by_pixel, view, points)};
  auto const found{calls(graphics::polygon_fringe, view, points)};
  ++total.polygons;
  if(!expected.empty()) ++total.fringed;
  total.pixels += expected.size();
  if(found == expected) return;
  auto const at{static_cast<size_t>(std::ranges::mismatch(expected, found).in1 - expected.begin())};
  std::cerr << what << ", polygon " << total.polygons << ": " << expected.size() << " fringe pixels expected and " << found.size() << " found, the first to differ number " << at << '\n';
  std::cerr.precision(17);
  for(auto const &point : points) std::cerr << "  {" << point.x << ", " << point.y << ", " << point.depth << "}\n";
  throw std::runtime_error{std::string{"the fringe changed round "} + what};
}

// The generator's own bits, as the standard leaves its distributions' results to each library.
class chance {
private:
  std::mt19937_64 bits{254};

public:
  double between(double const low, double const high) {
    return low + (high - low) * (static_cast<double>(bits() >> 11) * 0x1p-53);
  }
  unsigned int below(unsigned int const count) {
    return static_cast<unsigned int>(bits() % count);
  }
};

graphics::perspective_view view_of(graphics::clip_rectangle const &bounds, bool const rear = false) {
  double const across{static_cast<double>(bounds.right - bounds.left)};
  return {.bounds{bounds}, .focal_x{across * 0.6}, .focal_y{across * 0.55}, .centre_x{(bounds.left + bounds.right) * 0.5},
          .centre_y{(bounds.top + bounds.bottom) * 0.5}, .rear{rear}, .pixel_scale{2.0}};
}

void screen_checks(chance &random, tally &total) {
  /// Outlines of random corners on the screen, whatever their winding: concave, crossing themselves, or with no area
  std::array const views{view_of({0, 0, 64, 48}), view_of({17, 9, 78, 70}), view_of({5, 3, 6, 40}), view_of({0, 20, 90, 21})};
  // How far corners spread, in pixels: under one, a few, the view's size, far past it, and farther than clipping leaves any.
  for(double const spread : {0.4, 3.0, 25.0, 70.0, 900.0, 1e7}) {
    // Corners anywhere, on quarter pixels, so on pixels' centres and edges and in line with each other, or on whole ones.
    for(double const grid : {0.0, 0.25, 0.5, 1.0}) {
      for(unsigned int n{0}; n != 700; ++n) {
        auto const &view{views[n % views.size()]};
        double const x{random.between(view.bounds.left - 2.0, view.bounds.right + 2.0)};
        double const y{random.between(view.bounds.top - 2.0, view.bounds.bottom + 2.0)};
        std::vector<projected_point> points;
        unsigned int const corners{3 + random.below(7)};
        for(unsigned int i{0}; i != corners; ++i) {
          projected_point point{x + random.between(-spread, spread), y + random.between(-spread, spread), random.between(1e-5, 1.0)};
          if(grid > 0) {
            point.x = std::round(point.x / grid) * grid;
            point.y = std::round(point.y / grid) * grid;
          }
          // Some corners repeat the one before, as clipping leaves them, or lie level with it or straight above or below.
          if(!points.empty()) {
            switch(random.below(12)) {
            case 0:
              point = points.back();
              break;
            case 1:
              point.y = points.back().y;
              break;
            case 2:
              point.x = points.back().x;
              break;
            default:
              break;
            }
          }
          points.push_back(point);
        }
        compare(view, points, "an outline of random corners", total);
      }
    }
  }
}

void convex_checks(chance &random, tally &total) {
  /// Convex outlines, wound either way and begun at any corner, whose rows are walked at their ends alone; some squashed
  /// into slivers, and some seen almost edge-on
  auto const view{view_of({3, 2, 99, 83})};
  for(unsigned int n{0}; n != 6000; ++n) {
    unsigned int const corners{3 + random.below(9)};
    std::vector<double> turns;
    for(unsigned int i{0}; i != corners; ++i) turns.push_back(random.between(0, 2 * std::numbers::pi));
    std::ranges::sort(turns);
    if(n % 2 == 1) std::ranges::reverse(turns);
    double const wide{std::exp(random.between(-1.0, 6.0))};
    double const tall{wide * std::exp(random.between(-9.0, 0.0))};
    double const lean{random.between(0, 2 * std::numbers::pi)};
    double const x{random.between(0, 100)};
    double const y{random.between(0, 85)};
    std::vector<projected_point> points;
    for(double const turn : turns) {
      double const u{wide * std::cos(turn)};
      double const v{tall * std::sin(turn)};
      points.push_back({x + u * std::cos(lean) - v * std::sin(lean), y + u * std::sin(lean) + v * std::cos(lean), random.between(1e-5, 1.0)});
    }
    compare(view, points, "a convex outline", total);
  }
}

void clipped_checks(chance &random, tally &total) {
  /// Flat faces in front of the camera and round it, clipped to the view and projected as both renderers draw them
  for(bool const rear : {false, true}) {
    auto const view{view_of({8, 4, 128, 74}, rear)};
    for(unsigned int n{0}; n != 6000; ++n) {
      double const away{std::exp(random.between(0.0, 7.0))};
      double const size{away * std::exp(random.between(-5.0, 2.5))};
      auto direction{[&]{return graphics::view_point{random.between(-1, 1), random.between(-1, 1), random.between(-1, 1)};}};
      graphics::view_point const centre{away, random.between(-away, away), random.between(-away * 0.6, away * 0.6)};
      auto const across{direction()};
      auto const up{direction()};
      std::vector<graphics::view_point> face;
      unsigned int const corners{3 + random.below(6)};
      for(unsigned int i{0}; i != corners; ++i) {
        double const turn{2 * std::numbers::pi * i / corners};
        face.push_back(centre + across * (size * std::cos(turn)) + up * (size * std::sin(turn)));
      }
      auto const clipped{graphics::clip_polygon(view, face)};
      if(clipped.size() < 3) continue;
      std::vector<projected_point> points;
      for(auto const &corner : clipped) points.push_back(graphics::project(view, corner));
      compare(view, points, "a clipped face", total);
    }
  }
}

void broken_checks(chance &random, tally &total) {
  /// Outlines with corners that aren't numbers, some or all of them, which no caller should pass
  auto const view{view_of({0, 0, 64, 48})};
  double constexpr nan{std::numeric_limits<double>::quiet_NaN()};
  for(unsigned int n{0}; n != 3000; ++n) {
    std::vector<projected_point> points;
    unsigned int const corners{3 + random.below(5)};
    for(unsigned int i{0}; i != corners; ++i) points.push_back({random.between(-10, 74), random.between(-10, 58), random.between(1e-5, 1.0)});
    for(unsigned int i{0}; i != 1 + n % 2; ++i) (random.below(2) == 0 ? points[random.below(corners)].x : points[random.below(corners)].y) = nan;
    compare(view, points, "an outline with broken corners", total);
  }
}

} // anonymous namespace

int main() {
  chance random;
  tally total;
  screen_checks(random, total);
  convex_checks(random, total);
  clipped_checks(random, total);
  broken_checks(random, total);
  if(total.fringed < total.polygons / 2) throw std::runtime_error{"most of the polygons had no fringe to compare"};
  std::cout << "Fringes unchanged round " << total.polygons << " polygons, " << total.fringed << " of them fringed, by " << total.pixels << " pixels\n";
  return EXIT_SUCCESS;
}
