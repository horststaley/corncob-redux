#pragma once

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
// Rows [top, bottom) of the frame, and the full-colour target that drawing there writes through, if any.
struct row_band {
  int top;
  int bottom;
  colour_target *colour;
};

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
  struct projected_point {
    double x;
    double y;
    double depth;
  };
  view_point orient(view_point const &source) const;
  double plane(view_point const &point, unsigned int index) const;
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
  void triangle(projected_point a, projected_point b, projected_point c, colour_index colour);
  // Smooth edges: blend a fringe up to a pixel wide around what the 16-colour rasteriser drew, in full colour only.
  bool smooth() const noexcept;
  void fringe_pixel(int x, int y, double reciprocal_depth, colour_index colour, double coverage);
  void polygon_fringe(std::span<projected_point const> points, colour_index colour);
  void line_fringe(projected_point from, projected_point to, colour_index colour, std::vector<size_t> &stroke);
  void disc_fringe(projected_point const &centre, double radius, colour_index colour, double strength);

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
};

} // namespace corncob::graphics
