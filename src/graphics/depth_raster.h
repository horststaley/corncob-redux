#pragma once

#include <optional>
#include <span>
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

// Reciprocal depth keeps precision at the horizon without imposing a far plane.
class depth_raster {
private:
  indexed_framebuffer &target;
  std::vector<float> &depth;
  perspective_view view;
  random_source &random;
  std::vector<size_t> *drawn{nullptr};                                         // While set, pixel() records the pixels it draws here.
  struct projected_point {
    double x;
    double y;
    double depth;
  };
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
