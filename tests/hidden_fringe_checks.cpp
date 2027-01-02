#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "gpu/covered_tiles.h"
#include "gpu/view_geometry.h"
#include "graphics/depth_raster.h"
#include "graphics/view_drawing.h"

namespace {

namespace gpu = corncob::gpu;
namespace graphics = corncob::graphics;
using graphics::perspective_view;
using graphics::view_drawing;
using graphics::view_point;

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}

// The generator's own bits, as the standard leaves its distributions' results to each library.
class chance {
private:
  std::mt19937_64 bits{289};

public:
  double between(double const low, double const high) {return low + (high - low) * (static_cast<double>(bits() >> 11) * 0x1p-53);}
  unsigned int below(unsigned int const count) {return static_cast<unsigned int>(bits() % count);}
};

perspective_view view_of(graphics::clip_rectangle const &bounds, bool const rear, double const pixel_scale = 1.0) {
  double const across{static_cast<double>(bounds.right - bounds.left)};
  return {.bounds{bounds}, .focal_x{across * 0.6}, .focal_y{across * 0.55}, .centre_x{(bounds.left + bounds.right) * 0.5 + 0.3},
          .centre_y{(bounds.top + bounds.bottom) * 0.5 - 0.2}, .rear{rear}, .pixel_scale{pixel_scale}};
}

using shape = std::function<void(view_drawing::recorder &)>;

uint32_t constexpr frame{5};
uint32_t constexpr order_bits{0xffffu << gpu::order_shift};

gpu::view_geometry gathered(std::span<shape const> const shapes, perspective_view const &view) {
  std::array const views{view};
  view_drawing drawing;
  drawing.begin(views);
  auto recorder{drawing.in(views[0])};
  for(auto const &draw : shapes) draw(recorder);
  gpu::view_geometry result;
  gpu::gather(drawing, 0, views[0], {.smooth = true, .glowing = true, .frame = frame}, result);
  return result;
}

// What the shaders leave at a pixel of a pass: its reciprocal depth, and its place in paint order.
struct surface {
  float stored{0};                                                             // As the depth buffer holds it, raised by paint order.
  float depth{0};
  uint32_t order{0};
};

bool stippled_out(uint32_t const colour, int const x, int const y) {
  if((colour & 255u) < 16) return false;
  uint32_t h{static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ frame * 0xcb1ab31fu};
  h ^= h >> 15;
  h *= 0x2c1b3c6du;
  h ^= h >> 12;
  return (h & 1u) == 0;
}

std::vector<surface> drawn(gpu::view_geometry const &geometry, perspective_view const &view) {
  /// The polygons, thin strokes among them, and discs, drawn in order as the shaders draw them, in single precision
  auto const width{static_cast<std::size_t>(view.bounds.right)};
  std::vector<surface> result(width * static_cast<std::size_t>(view.bounds.bottom));
  double const orientation{view.rear ? -1.0 : 1.0};
  auto write{[&](int const x, int const y, float const depth, float const bias, uint32_t const colour, uint32_t const base){
    auto &there{result[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)]};
    float const raised{std::min(depth * bias, 1.0f)};
    if(stippled_out(colour, x, y) || !(raised >= there.stored)) return;
    there = {raised, depth, base + (colour >> gpu::order_shift)};
  }};
  for(auto const &run : geometry.runs) {
    auto const first{static_cast<std::size_t>(run.first)};
    auto const last{first + static_cast<std::size_t>(run.count)};
    if(run.shape == gpu::drawn_shape::polygon) {
      for(std::size_t i{first}; i != last; i += 3) {
        auto const &vertex{geometry.polygons[i]};
        std::array<graphics::projected_point, 3> corners{};
        for(std::size_t n{0}; n != 3; ++n) {
          auto const &position{geometry.polygons[i + n].position};
          corners[n] = graphics::project(view, {position[0] * orientation, position[1], position[2]});
        }
        auto const [top, bottom]{graphics::triangle_rows(view, corners[0], corners[1], corners[2])};
        for(int y{top}; y < bottom; ++y) {
          auto const [left, right]{graphics::triangle_row(view, corners[0], corners[1], corners[2], y)};
          for(int x{left}; x <= right; ++x) {
            float const depth{vertex.anchor > 0 ? vertex.anchor
                              : vertex.plane[0] + vertex.plane[1] * (static_cast<float>(view.centre_x) - (static_cast<float>(x) + 0.5f))
                                                + vertex.plane[2] * (static_cast<float>(view.centre_y) - (static_cast<float>(y) + 0.5f))};
            write(x, y, depth, vertex.bias, vertex.colour, run.order);
          }
        }
      }
    } else if(run.shape == gpu::drawn_shape::disc) {
      for(std::size_t i{first}; i != last; i += 6) {
        auto const &vertex{geometry.discs[i]};
        view_point const centre{vertex.position[0] * orientation, vertex.position[1], vertex.position[2]};
        auto const at{graphics::project(view, centre)};
        double const radius{graphics::disc_radius(view, centre.x, vertex.diameter)};
        auto const from{[](double const value, int const limit){return static_cast<int>(std::max(std::floor(value), static_cast<double>(limit)));}};
        auto const to{[](double const value, int const limit){return static_cast<int>(std::min(std::ceil(value), static_cast<double>(limit)));}};
        for(int y{from(at.y - radius, view.bounds.top)}; y < to(at.y + radius, view.bounds.bottom); ++y) {
          for(int x{from(at.x - radius, view.bounds.left)}; x < to(at.x + radius, view.bounds.right); ++x) {
            if(std::hypot(x + 0.5 - at.x, y + 0.5 - at.y) > radius) continue;
            write(x, y, vertex.anchor > 0 ? vertex.anchor : static_cast<float>(at.depth), vertex.bias, vertex.colour, run.order);
          }
        }
      }
    }
  }
  return result;
}

struct fringe {
  gpu::fringe_vertex vertex;
  uint32_t order;
  // The same but for their places in paint order.
  bool matches(fringe const &other) const {
    auto const &a{vertex};
    auto const &b{other.vertex};
    return a.pixel[0] == b.pixel[0] && a.pixel[1] == b.pixel[1] && a.depth == b.depth && a.nearest == b.nearest && a.weight == b.weight
      && (a.colour & ~order_bits) == (b.colour & ~order_bits) && a.shading == b.shading;
  }
};

std::vector<fringe> fringes_of(gpu::view_geometry const &geometry) {
  std::vector<fringe> result;
  for(auto const &run : geometry.runs) {
    if(run.shape != gpu::drawn_shape::fringe) continue;
    for(int i{run.first}; i != run.first + run.count; ++i) {
      auto const &vertex{geometry.fringes[static_cast<std::size_t>(i)]};
      result.push_back({vertex, run.order + (vertex.colour >> gpu::order_shift)});
    }
  }
  return result;
}

struct tally {
  std::size_t whole{0};
  std::size_t kept{0};
};

void compare(std::vector<shape> const &shapes, perspective_view const &view, std::string const &what, tally &total) {
  /// Every fringe each shape has alone, where nothing else can hide it, is there among them all, in the same order, or is
  /// one that the shaders would leave out: behind what its pixel ends with
  std::vector<fringe> whole;
  uint32_t order{0};
  for(auto const &draw : shapes) {
    auto const alone{gathered({&draw, 1}, view)};
    ++order;
    for(auto const &found : fringes_of(alone)) whole.push_back({found.vertex, order});
  }
  auto const together{gathered(shapes, view)};
  auto const kept{fringes_of(together)};
  auto const surfaces{drawn(together, view)};
  auto next{kept.begin()};
  // The last shape whose fringe was kept, and its place among them all: a later shape's is later.
  uint32_t shape{0};
  uint32_t place{0};
  for(auto const &expected : whole) {
    auto const x{static_cast<std::size_t>(expected.vertex.pixel[0])};
    auto const y{static_cast<std::size_t>(expected.vertex.pixel[1])};
    auto const &there{surfaces[y * static_cast<std::size_t>(view.bounds.right) + x]};
    bool const hidden{expected.vertex.nearest < there.depth};
    if(next != kept.end() && next->matches(expected) && (expected.order == shape ? next->order == place : next->order > place)) {
      shape = expected.order;
      place = next->order;
      ++next;
      continue;
    }
    require(hidden, what + ": a fringe pixel at " + std::to_string(x) + ", " + std::to_string(y) + " that shows was left out");
  }
  require(next == kept.end(), what + ": a fringe pixel is not its shape's own");
  total.whole += whole.size();
  total.kept += kept.size();
}

// A flat face round a centre, leaning any way.
std::vector<view_point> face(chance &random, view_point const &centre, double const size, double const lean) {
  auto direction{[&](double const depth){return view_point{random.between(-depth, depth), random.between(-1, 1), random.between(-1, 1)};}};
  auto const across{direction(lean)};
  auto const up{direction(lean)};
  std::vector<view_point> result;
  unsigned int const corners{3 + random.below(4)};
  for(unsigned int i{0}; i != corners; ++i) {
    double const turn{6.283185307179586 * i / corners};
    result.push_back(centre + across * (size * std::cos(turn)) + up * (size * std::sin(turn)));
  }
  return result;
}

shape random_shape(chance &random, bool const rear) {
  double const side{rear ? -1.0 : 1.0};
  double const away{std::exp(random.between(0.5, 7.0))};
  view_point const centre{away * side, random.between(-away, away), random.between(-away * 0.8, away * 0.8)};
  auto const colour{static_cast<graphics::colour_index>(random.below(8) == 0 ? 16 + random.below(16) : random.below(16))};
  // Some artwork lies at one depth, as a billboard's does.
  std::optional<double> const anchor{random.below(5) == 0 ? std::optional{away * side * random.between(0.8, 1.2)} : std::nullopt};
  switch(random.below(8)) {
  case 0:
    return [=, other{centre + view_point{random.between(-away, away) * 0.9, random.between(-away, away), random.between(-away, away)}}](auto &to){to.line(view_point{centre}, view_point{other}, colour, anchor);};
  case 1:
    return [=, diameter{away * std::exp(random.between(-5.0, 0.5))}](auto &to){to.disc(view_point{centre}, diameter, colour, anchor);};
  case 2:
    return [=](auto &to){to.point(centre, colour);};
  case 3:
    // Edge-on, or nearly.
    return [=, corners{face(random, centre, away * 0.5, 30)}](auto &to){to.polygon(corners, colour, anchor);};
  default:
    // Some far bigger than the view, through the eye's own plane and the view's edges.
    return [=, corners{face(random, centre, away * std::exp(random.between(-3.0, 2.0)), random.between(0, 1.5))}](auto &to){to.polygon(corners, colour, anchor);};
  }
}

void scene_checks(chance &random, tally &total) {
  /// Many shapes at random, in views whose size is and isn't a whole number of tiles, ahead and in the mirror
  for(bool const rear : {false, true}) {
    for(auto const &bounds : {graphics::clip_rectangle{0, 0, 160, 96}, graphics::clip_rectangle{13, 7, 150, 92}, graphics::clip_rectangle{3, 5, 9, 70}}) {
      for(double const pixel_scale : {1.0, 3.0}) {
        for(unsigned int n{0}; n != 40; ++n) {
          std::vector<shape> shapes;
          unsigned int const count{2 + random.below(40)};
          for(unsigned int i{0}; i != count; ++i) shapes.push_back(random_shape(random, rear));
          compare(shapes, view_of(bounds, rear, pixel_scale), "a scene at random", total);
        }
      }
    }
  }
}

void raised_checks(tally &total) {
  /// Paint order raised as far as it goes lets a face win up to 0.4% behind another, so that what ends up at a pixel lies
  /// behind what hid it; fringes at every depth about there are kept or left out as what ends up there decides
  auto const view{view_of({0, 0, 160, 96}, false)};
  auto square{[](double const depth, double const half, graphics::colour_index const colour){
    return [=](auto &to){to.polygon(std::array{view_point{depth, half, half}, view_point{depth, -half, half}, view_point{depth, -half, -half}, view_point{depth, half, -half}}, colour);};
  }};
  std::vector<shape> shapes;
  for(unsigned int i{0}; i != 24; ++i) shapes.push_back(square(100.0 * (1.0 + i * 0.0004), 3.0 + i, 4));
  shapes.push_back(square(100, 200, 1));
  for(unsigned int i{0}; i != 4200; ++i) shapes.push_back(square(300, 8, 2));
  shapes.push_back(square(100.3, 200, 3));
  require(gathered(shapes, view).polygons.back().bias > 1.004f, "paint order isn't raised as far as it goes");
  compare(shapes, view, "faces under the most paint order raises", total);
}

void order_checks() {
  /// More shapes than the vertices' share of paint order counts: their runs count the rest, and each fringe has its shape's
  auto const view{view_of({0, 0, 160, 96}, false)};
  unsigned int constexpr count{70'000};
  std::vector<shape> const shapes(count, [](auto &to){to.polygon(std::array{view_point{50, 1, 1}, view_point{50, -1, 1}, view_point{50, 0, -1}}, 4);});
  auto const geometry{gathered(shapes, view)};
  uint32_t order{0};
  for(auto const &run : geometry.runs) {
    if(run.shape != gpu::drawn_shape::polygon) continue;
    for(int i{run.first}; i != run.first + run.count; i += 3) {
      require(run.order + (geometry.polygons[static_cast<std::size_t>(i)].colour >> gpu::order_shift) == ++order, "a polygon lost its place in paint order");
    }
  }
  require(order == count, "a polygon wasn't drawn");
  order = 0;
  std::size_t each{0};
  auto const fringes{fringes_of(geometry)};
  for(auto const &found : fringes) {
    if(found.order != order) {
      require(found.order == order + 1 && (order < 2 || each == fringes.size() / count), "a fringe lost its place in paint order");
      order = found.order;
      each = 0;
    }
    ++each;
  }
  require(order == count, "a polygon's fringe wasn't drawn");
  // One draw for the polygons and one for their fringes, but for where the vertices' count starts again.
  require(geometry.runs.size() == 4, "the shapes were drawn in " + std::to_string(geometry.runs.size()) + " runs");
}

void pass_checks() {
  /// A face hides nothing of the pass before it or after it, whose depth is its own
  std::array const views{view_of({0, 0, 160, 96}, false)};
  auto small{[](auto &to){to.polygon(std::array{view_point{90, 5, 5}, view_point{90, -5, 5}, view_point{90, 0, -5}}, 4);}};
  auto wall{[](auto &to){to.polygon(std::array{view_point{50, 90, 90}, view_point{50, -90, 90}, view_point{50, -90, -90}, view_point{50, 90, -90}}, 1);}};
  auto count{[&](bool const apart){
    view_drawing drawing;
    drawing.begin(views);
    auto recorder{drawing.in(views[0])};
    small(recorder);
    if(apart) drawing.clear_depth_buffer();
    wall(recorder);
    if(apart) drawing.clear_depth_buffer();
    small(recorder);
    gpu::view_geometry geometry;
    gpu::gather(drawing, 0, views[0], {.smooth = true, .glowing = false, .frame = frame}, geometry);
    return geometry.fringes.size();
  }};
  require(count(false) == 0, "a wall before them doesn't hide two small faces' fringes");
  require(count(true) > 20 && count(true) % 2 == 0, "a wall hides fringes of another pass");
}

void rounding_checks(chance &random) {
  /// No tile hides what the shaders, in single precision throughout, may leave at a pixel in it, on faces near where they
  /// are seen edge-on, whose depth is the small difference of large terms, and in views whose centre single precision rounds
  double const most{1.0 + gpu::maximum_order * gpu::order_step};
  unsigned int covered{0};
  for(unsigned int n{0}; n != 4000; ++n) {
    int const left{static_cast<int>(random.below(1900))};
    int const top{static_cast<int>(random.below(2100))};
    graphics::clip_rectangle const bounds{left, top, left + 9 + static_cast<int>(random.below(160)), top + 9 + static_cast<int>(random.below(60))};
    perspective_view const view{.bounds{bounds}, .focal_x{75}, .focal_y{75}, .centre_x{random.between(bounds.left, bounds.right)},
                                .centre_y{random.between(bounds.top, bounds.bottom)}, .rear{n % 2 == 1}, .pixel_scale{1.0}};
    std::array const corners{graphics::projected_point{static_cast<double>(bounds.left), static_cast<double>(bounds.top), 1}, graphics::projected_point{static_cast<double>(bounds.right), static_cast<double>(bounds.top), 1},
                             graphics::projected_point{static_cast<double>(bounds.right), static_cast<double>(bounds.bottom), 1}, graphics::projected_point{static_cast<double>(bounds.left), static_cast<double>(bounds.bottom), 1}};
    // Its depth is next to nothing at some pixel of the view, and grows from there.
    double const across{n % 3 == 0 ? 0.0 : random.between(-0.02, 0.02)};
    double const down{random.between(-0.02, 0.02)};
    double const x{static_cast<double>(bounds.left + static_cast<int>(random.below(static_cast<unsigned int>(bounds.right - bounds.left)))) + 0.5};
    double const y{static_cast<double>(bounds.top + static_cast<int>(random.below(static_cast<unsigned int>(bounds.bottom - bounds.top)))) + 0.5};
    std::array const plane{static_cast<float>(random.between(0.0, 0.01) - across * (view.centre_x - x) - down * (view.centre_y - y)), static_cast<float>(across), static_cast<float>(down)};
    gpu::covered_tiles tiles;
    tiles.clear(bounds);
    tiles.cover(view, corners, std::array{plane, plane}, 0);
    auto const look{tiles.look()};
    for(int row{bounds.top}; row != bounds.bottom; ++row) {
      for(int column{bounds.left}; column != bounds.right; ++column) {
        if(!(*look.at(column, row) > 0)) continue;
        ++covered;
        float const depth{plane[0] + plane[1] * (static_cast<float>(view.centre_x) - (static_cast<float>(column) + 0.5f)) + plane[2] * (static_cast<float>(view.centre_y) - (static_cast<float>(row) + 0.5f))};
        require(!look.hides(column, row, static_cast<float>(depth / most)), "a tile hides more than single precision surely covers");
      }
    }
  }
  require(covered > 1'000'000, "few tiles were covered");
}

void short_edge_checks() {
  /// An outline with an edge so short that its length comes out as 0, or not far from it, covers nothing, while one that
  /// only repeats a corner, as clipping leaves some, covers what it does without it
  perspective_view const view{.bounds{0, 0, 16, 1}, .focal_x{75}, .focal_y{75}, .centre_x{8}, .centre_y{0.5}, .rear{false}, .pixel_scale{1.0}};
  std::array<std::array<float, 3>, 3> const planes{{{1, 0, 0}, {1, 0, 0}, {1, 0, 0}}};
  graphics::projected_point const tip{0, 0.5, 1};
  auto covers{[&](graphics::projected_point const &last, float const anchor){
    gpu::covered_tiles tiles;
    tiles.clear(view.bounds);
    tiles.cover(view, std::array{tip, graphics::projected_point{16, -0.0009, 1}, graphics::projected_point{16, 1.0009, 1}, tip, last}, planes, anchor);
    return std::pair{*tiles.look().at(0, 0) > 0, *tiles.look().at(8, 0) > 0};
  }};
  for(float const anchor : {0.0f, 1.0f}) {
    require(covers(tip, anchor) == std::pair{false, true}, "a repeated corner changed what an outline covers");
    for(double const length : {1e-200, 1e-170, 1e-162, 1e-155, 5e-324}) {
      require(covers({length, 0.5, 1}, anchor) == std::pair{false, false}, "an outline with a vanishingly short edge covers a tile");
    }
  }
}

void rectangle_checks() {
  /// A rectangle is hidden where all its pixels are, and an empty one always is: among them {8, 8, 16, 16}, wholly hidden at
  /// the view's last tile without starting at its first
  for(graphics::clip_rectangle const bounds : {graphics::clip_rectangle{0, 0, 16, 16}, graphics::clip_rectangle{3, 5, 24, 27}}) {
    auto const view{view_of(bounds, false)};
    for(int const middle : {bounds.left, bounds.left + 8}) {
      gpu::covered_tiles tiles;
      tiles.clear(bounds);
      // Everything from `middle` rightwards.
      auto corner{[](int const x, int const y){return graphics::projected_point{static_cast<double>(x), static_cast<double>(y), 1};}};
      tiles.cover(view, std::array{corner(middle, bounds.top), corner(bounds.right, bounds.top), corner(bounds.right, bounds.bottom), corner(middle, bounds.bottom)}, {}, 1);
      auto const look{tiles.look()};
      for(int top{bounds.top}; top != bounds.bottom; ++top) {
        for(int bottom{top}; bottom <= bounds.bottom; ++bottom) {
          for(int left{bounds.left}; left != bounds.right; ++left) {
            bool every{true};
            for(int right{left}; right <= bounds.right; ++right) {
              if(right != left) for(int y{top}; y != bottom; ++y) every = every && look.hides(right - 1, y, 0.5f);
              require(tiles.hides({left, top, right, bottom}, 0.5f) == every, "a rectangle isn't hidden just where all its pixels are");
            }
          }
        }
      }
    }
  }
}

void slit_checks() {
  /// Outlines that go straight back along themselves at a corner, which polygon_fringe_checks' own rarely do, though they
  /// turn one way at every other: an edge within them is nearest to some pixel, which takes its coverage and depth
  struct slit {
    std::vector<graphics::projected_point> outline;
    int x;
    int y;
    double coverage;
    double depth;
  };
  std::array const slits{
    slit{{{44, 41, 0.32}, {46, 41, 0.46}, {43, 43, 0.08}, {43, 40, 0.49}, {46, 41, 0.55}}, 45, 41, 0.86132495094369266, 0.38692307692307693},
    slit{{{21, 1.75, 0.34}, {18.75, 0.25, 0.85}, {21, 2.5, 0.62}, {22, 2.25, 0.34}, {18.75, 0.25, 0.79}}, 19, 1, 0.64644660940672627, 0.74777777777777776},
    slit{{{42, 64, 0.28}, {48, 64, 0.72}, {52, 47, 0.67}, {45, 47, 0.4}, {33, 65, 0.37}, {49, 64, 0.38}}, 48, 63, 0.62781108269598573, 0.71827868852459009},
  };
  auto const view{view_of({0, 0, 96, 80}, false)};
  for(auto const &[outline, x, y, coverage, depth] : slits) {
    unsigned int found{0};
    graphics::polygon_fringe(view, outline, [&](int const at_x, int const at_y, double const at_depth, double const at_coverage){
      if(at_x != x || at_y != y) return;
      ++found;
      require(std::abs(at_coverage - coverage) < 1e-9 && std::abs(at_depth - depth) < 1e-9, "a pixel beside a slit took another edge's fringe");
    });
    require(found == 1, "a slit's fringe lost a pixel");
  }
}

} // anonymous namespace

int main() try {
  chance random;
  tally total;
  scene_checks(random, total);
  raised_checks(total);
  order_checks();
  pass_checks();
  rounding_checks(random);
  short_edge_checks();
  rectangle_checks();
  slit_checks();
  require(total.kept < total.whole * 3 / 4, "few hidden fringes were left out");
  std::cout << "Of " << total.whole << " fringe pixels, " << total.kept << " kept\n";
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
