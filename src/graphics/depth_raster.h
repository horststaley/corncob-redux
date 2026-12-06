#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#include "vectorstorm/vector/vector3.h"
#include "graphics/raster.h"

namespace corncob::graphics {

using view_point = vec3<double>;
struct perspective_view {
  clip_rectangle bounds;
  double focal_x;
  double focal_y;
  double centre_x;
  double centre_y;
  bool rear;
  double pixel_scale{1.0};                                                     // Screen size of one pixel in the original graphics mode.
};

// A polygon outline, already oriented for its view, clipped to the near plane and the view's edges, as the
// rasteriser fills it: a fan from the clipped outline's first point.
std::vector<view_point> clip_polygon(perspective_view const &view, std::span<view_point const> oriented);
// A stroke's ends, already oriented, clipped to the near plane and to the view's edges widened by half a stroke, as the
// rasteriser clips them. False when nothing of it is left.
bool clip_stroke(perspective_view const &view, view_point &a, view_point &b);

// The rasteriser's rules, shared with the GPU renderer, which must light the pixels these light.
struct projected_point {
  double x;
  double y;
  double depth;                                                                // Reciprocal depth.
};
// A point already oriented, on screen, with its reciprocal depth.
projected_point project(perspective_view const &view, view_point const &point);
// How many pixels across a detail point or stroke is at a reciprocal depth.
double detail_width(perspective_view const &view, double reciprocal_depth, double footprint_scale = 1.0);
// A disc's radius in pixels, at least half of one, for its diameter at an oriented depth.
double disc_radius(perspective_view const &view, double depth, double diameter);
// The rows a triangle on screen may fill, top to bottom, and the pixels it fills on one of them, first to last; none
// when first is past last.
std::pair<int, int> triangle_rows(perspective_view const &view, projected_point const &a, projected_point const &b, projected_point const &c);
std::pair<int, int> triangle_row(perspective_view const &view, projected_point const &a, projected_point const &b, projected_point const &c, int y);
// Twice a triangle's area on screen, signed by its winding; a triangle with less than 1e-12 fills nothing.
double triangle_area(projected_point const &a, projected_point const &b, projected_point const &c);
// A stroke under a pixel wide is a walk of evenly spaced points from first to last, each lighting the pixel it falls in
// at its own depth; lit(x, y, reciprocal_depth) is called for each, in order, whether or not it lies in the view.
template<typename visit> void walk_thin_stroke(projected_point const &first, projected_point const &last, visit &&lit) {
  int const steps{std::max(1, static_cast<int>(std::ceil(std::max(std::abs(last.x - first.x), std::abs(last.y - first.y)))))};
  for(int i{0}; i <= steps; ++i) {
    double const t{static_cast<double>(i) / steps};
    lit(static_cast<int>(std::floor(first.x + (last.x - first.x) * t)), static_cast<int>(std::floor(first.y + (last.y - first.y) * t)), first.depth + (last.depth - first.depth) * t);
  }
}

// Reciprocal depth keeps precision at the horizon without imposing a far plane.
class depth_raster {
private:
  indexed_framebuffer &target;
  std::vector<float> &depth;
  perspective_view view;
  random_source &random;
  std::vector<size_t> *drawn{nullptr};                                         // While set, pixel() records the pixels it draws here.
  view_point orient(view_point const &source) const;
  projected_point project(view_point const &point) const;
  double detail_width(double reciprocal_depth, double footprint_scale = 1.0) const;
  void detail_point(projected_point const &point, colour_index colour, double footprint_scale = 1.0);
  void pixel(int x, int y, double reciprocal_depth, colour_index colour);
  void triangle(projected_point a, projected_point b, projected_point c, colour_index colour);
  // Smooth edges: blend a fringe up to a pixel wide around what the 16-colour rasteriser drew, in full colour only.
  bool smooth() const noexcept;
  void fringe_pixel(int x, int y, double reciprocal_depth, colour_index colour, double coverage);
  void polygon_fringe(std::span<projected_point const> points, colour_index colour);
  void line_fringe(projected_point from, projected_point to, colour_index colour, std::vector<size_t> &stroke);
  void disc_fringe(projected_point const &centre, double radius, colour_index colour, double strength);

public:
  depth_raster(indexed_framebuffer &target, std::vector<float> &depth, perspective_view view, random_source &random);
  // surface_depth is the parent billboard's camera-space X, before rear-view orientation
  void polygon(std::span<view_point const> vertices, colour_index colour, std::optional<double> surface_depth = std::nullopt);
  void line(view_point a, view_point b, colour_index colour, std::optional<double> surface_depth = std::nullopt);
  void point(view_point const &position, colour_index colour, double footprint_scale = 1.0);
  void disc(view_point centre, double diameter, colour_index colour, std::optional<double> surface_depth = std::nullopt);
};

} // namespace corncob::graphics
