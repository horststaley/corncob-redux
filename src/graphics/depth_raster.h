#pragma once

#include <algorithm>
#include <cmath>
#include <array>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#include "vectorstorm/vector/vector3.h"
#include "graphics/raster.h"

namespace corncob::graphics {

class shadow_mask;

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
// Rows [top, bottom) of the frame, and the full-colour target that drawing there writes through, if any.
struct row_band {
  int top;
  int bottom;
  colour_target *colour;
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
// A face's unit normal by Newell's method, turned towards the eye at the origin, which sun lighting lights it by; none
// for a face without area.
std::optional<view_point> facing_normal(std::span<view_point const> vertices);
// How many pixels across a detail point or stroke is at a reciprocal depth.
double detail_width(perspective_view const &view, double reciprocal_depth, double footprint_scale = 1.0);
// The footprint scale that makes a detail point at this depth `width` pixels wide, within detail_width()'s limits.
double detail_footprint(perspective_view const &view, double depth, double width);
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

// A stroke wider than a pixel somewhere along it, walked as a narrow ribbon along its major axis: lit(x, y, reciprocal
// depth) for each pixel it lights, once each; those outside the view's columns or rows may be among them.
void wide_stroke(perspective_view const &view, projected_point first, projected_point last, double maximum_width,
                 std::function_ref<void(int x, int y, double reciprocal_depth)> lit);
// Smooth edges, shared with the GPU renderer. Each calls fringe(x, y, reciprocal depth, coverage) for the pixels of a
// shape's fringe within the view's bounds, before any depth test; coverage may exceed 1.
using fringe_visit = std::function_ref<void(int x, int y, double reciprocal_depth, double coverage)>;
// Pixels whose centres lie outside a polygon's fill, projected and clipped as it fills, but within a pixel of it.
void polygon_fringe(perspective_view const &view, std::span<projected_point const> points, fringe_visit fringe);
// Pixels within a pixel of a stroke, a capsule of its tapered width, but for those its own pixels took, which drew(x, y)
// says; a stippled stroke's gaps stay open.
void line_fringe(perspective_view const &view, projected_point from, projected_point to, bool stippled, std::function_ref<bool(int x, int y)> drew,
                 fringe_visit fringe);
// A ring up to a pixel wide outside the pixels whose centres a disc covers; a one-pixel disc stays a crisp dot, like a
// model point, and the ring fades in as the disc grows to a pixel's radius.
void disc_fringe(perspective_view const &view, projected_point const &centre, double radius, fringe_visit fringe);
// A fringe pixel's blend out of 256 for its coverage: a stippled colour covers half its pixels.
inline unsigned int fringe_weight(colour_index const colour, double coverage) {
  if(colour > 15) coverage *= 0.5;
  // Rounded as std::lround rounds it, without a call for each pixel, nor a branch, which would go either way at random.
  double const scaled{std::clamp(coverage, 0.0, 1.0) * 256};
  auto const whole{static_cast<unsigned int>(scaled)};
  return whole + static_cast<unsigned int>(scaled - whole >= 0.5);
}

// Reciprocal depth keeps precision at the horizon without imposing a far plane.
class depth_raster {
private:
  indexed_framebuffer &target;
  std::vector<float> &depth;
  perspective_view view;                                                       // Its bounds may be narrowed to a band of rows.
  clip_rectangle frustum;                                                      // The view's own bounds, which clip geometry.
  random_source &random;
  colour_target *view_colour;
  std::vector<size_t> *drawn{nullptr};                                         // While set, pixel() records the pixels it draws here.
  view_point orient(view_point const &source) const;
  // Oriented and clipped to the view, as they are drawn; a stroke is false when none of it is in view.
  std::vector<view_point> clip(std::span<view_point const> vertices) const;
  bool clip(view_point &a, view_point &b) const;
  projected_point project(view_point const &point) const;
  double detail_width(double reciprocal_depth, double footprint_scale = 1.0) const;
  std::pair<int, int> rows_around(double low, double high, double margin) const;
  // A disc's radius in pixels, its centre oriented, as it is drawn and as its rows are bounded
  double disc_radius(view_point const &centre, double diameter) const;
  void detail_point(projected_point const &point, colour_index colour, double footprint_scale = 1.0);
  void pixel(int x, int y, double reciprocal_depth, colour_index colour);
  template<typename plot> void scan(projected_point a, projected_point b, projected_point c, plot &&draw);
  void triangle(projected_point a, projected_point b, projected_point c, colour_index colour);
  // Smooth edges: blend a fringe up to a pixel wide around what the 16-colour rasteriser drew, in full colour only.
  bool smooth() const noexcept;
  void fringe_pixel(int x, int y, double reciprocal_depth, colour_index colour, double coverage);
  void line_fringe(projected_point from, projected_point to, colour_index colour, std::vector<size_t> &stroke);
  void disc_fringe(projected_point const &centre, double radius, colour_index colour);

public:
  depth_raster(indexed_framebuffer &target, std::vector<float> &depth, perspective_view view, random_source &random);
  // Draws only the view's pixels within `band`, exactly as the whole view draws them, so that bands can be drawn at once.
  depth_raster(indexed_framebuffer &target, std::vector<float> &depth, perspective_view view, random_source &random, row_band band);
  // surface_depth is the parent billboard's camera-space X, before rear-view orientation
  void polygon(std::span<view_point const> vertices, colour_index colour, std::optional<double> surface_depth = std::nullopt);
  void line(view_point a, view_point b, colour_index colour, std::optional<double> surface_depth = std::nullopt);
  void point(view_point const &position, colour_index colour, double footprint_scale = 1.0);
  void disc(view_point centre, double diameter, colour_index colour, std::optional<double> surface_depth = std::nullopt);
  // A disc drawn as a ball: with sun lighting, each pixel is lit as the sphere's surface there.
  void ball(view_point centre, double diameter, colour_index colour);
  // Rows of the view, [first, second), outside which each call above draws nothing, wherever the band is.
  std::pair<int, int> polygon_rows(std::span<view_point const> vertices) const;
  std::pair<int, int> line_rows(view_point a, view_point b) const;
  std::pair<int, int> point_rows(view_point const &position) const;
  std::pair<int, int> disc_rows(view_point centre, double diameter) const;
  // Shades visible pixels inside the polygon by coverage sixteenths, in a dither of black in monochrome; writes no depth.
  void shadow(std::span<view_point const> vertices, unsigned int coverage, shadow_mask &mask);
};

} // namespace corncob::graphics
