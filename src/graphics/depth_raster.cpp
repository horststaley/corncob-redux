#include "depth_raster.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>
#include "graphics/full_colour.h"
#include "graphics/ground_shadow.h"

namespace corncob::graphics {

namespace {

// World centimetres are halved in model space: this is a one-metre detail footprint.
// At the original 300-pixel focal length it is one pixel wide at 300 metres.
double constexpr detail_diameter{50.0};

double edge(double ax, double ay, double bx, double by, double x, double y) {
  return (bx - ax) * (y - ay) - (by - ay) * (x - ax);
}

double clip_distance(perspective_view const &view, clip_rectangle const &edges, view_point const &p, unsigned int const index) {
  // Clip in camera space before dividing, including objects straddling the eye.
  switch(index) {
  case 0:
    return p.x - 1.0;
  case 1:
    return (view.centre_x - edges.left) * p.x - view.focal_x * p.y;
  case 2:
    return (edges.right - view.centre_x) * p.x + view.focal_x * p.y;
  case 3:
    return (view.centre_y - edges.top) * p.x - view.focal_y * p.z;
  default:
    return (edges.bottom - view.centre_y) * p.x + view.focal_y * p.z;
  }
}

// Clipped to `edges`: a band's raster clips to its whole view.
std::vector<view_point> clip_polygon(perspective_view const &view, clip_rectangle const &edges, std::span<view_point const> const oriented) {
  std::vector<view_point> clipped(oriented.begin(), oriented.end());
  for(unsigned int i{0}; i != 5 && !clipped.empty(); ++i) {
    std::vector<view_point> next;
    for(size_t n{0}; n < clipped.size(); ++n) {
      auto const &a{clipped[n]};
      auto const &b{clipped[(n + 1) % clipped.size()]};
      double const da{clip_distance(view, edges, a, i)};
      double const db{clip_distance(view, edges, b, i)};
      if(da >= 0) next.push_back(a);
      if((da >= 0) != (db >= 0)) next.push_back(a + (b - a) * (da / (da - db)));
    }
    clipped = std::move(next);
  }
  return clipped;
}

bool clip_stroke(perspective_view const &view, clip_rectangle const &edges, view_point &a, view_point &b) {
  double const margin{std::max(1.0, view.pixel_scale) * 0.5};
  for(unsigned int i{0}; i != 5; ++i) {
    // Include the stroke's width when clipping at the viewport edges.
    auto distance{[&](view_point const &p){return clip_distance(view, edges, p, i) + (i == 0 ? 0.0 : margin * p.x);}};
    double const da{distance(a)};
    double const db{distance(b)};
    if(da < 0 && db < 0) return false;
    if(da < 0) {
      a += (b - a) * (da / (da - db));
    } else if(db < 0) b = a + (b - a) * (da / (da - db));
  }
  return true;
}

} // anonymous namespace

std::vector<view_point> clip_polygon(perspective_view const &view, std::span<view_point const> const oriented) {
  return clip_polygon(view, view.bounds, oriented);
}
bool clip_stroke(perspective_view const &view, view_point &a, view_point &b) {
  return clip_stroke(view, view.bounds, a, b);
}

std::optional<view_point> facing_normal(std::span<view_point const> const vertices) {
  view_point normal{0, 0, 0};
  view_point centre{0, 0, 0};
  for(size_t i{0}; i != vertices.size(); ++i) {
    auto const &a{vertices[i]};
    auto const &b{vertices[(i + 1) % vertices.size()]};
    normal += view_point{(a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y)};
    centre += a;
  }
  double const length{normal.length()};
  if(!(length > 0)) return std::nullopt;
  normal /= length;
  if(normal.x * centre.x + normal.y * centre.y + normal.z * centre.z > 0) normal = -normal;
  return normal;
}

projected_point project(perspective_view const &view, view_point const &p) {
  return {view.centre_x - p.y * view.focal_x / p.x, view.centre_y - p.z * view.focal_y / p.x, 1.0 / p.x};
}
double detail_width(perspective_view const &view, double const reciprocal_depth, double const footprint_scale) {
  return std::clamp(detail_diameter * footprint_scale * view.focal_x * reciprocal_depth, 1.0, std::max(1.0, view.pixel_scale));
}
double detail_footprint(perspective_view const &view, double const depth, double const width) {
  return width * depth / (detail_diameter * view.focal_x);
}
double disc_radius(perspective_view const &view, double const depth, double const diameter) {
  return std::max(0.5, diameter * view.focal_x / depth * 0.5);
}
double triangle_area(projected_point const &a, projected_point const &b, projected_point const &c) {
  return edge(a.x, a.y, b.x, b.y, c.x, c.y);
}
std::pair<int, int> triangle_rows(perspective_view const &view, projected_point const &a, projected_point const &b, projected_point const &c) {
  return {
    std::max(view.bounds.top, static_cast<int>(std::floor(std::min({a.y, b.y, c.y})))),
    std::min(view.bounds.bottom, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y})))),
  };
}
std::pair<int, int> triangle_row(perspective_view const &view, projected_point const &a, projected_point const &b, projected_point const &c, int const y) {
  double left{static_cast<double>(view.bounds.right)};
  double right{static_cast<double>(view.bounds.left)};
  auto intersect{[&](projected_point const &first, projected_point const &last){
    double const row{y + 0.5};
    if((first.y <= row && last.y > row) || (last.y <= row && first.y > row)) {
      double const x{first.x + (last.x - first.x) * (row - first.y) / (last.y - first.y)};
      left = std::min(left, x);
      right = std::max(right, x);
    }
  }};
  intersect(a, b);
  intersect(b, c);
  intersect(c, a);
  return {
    static_cast<int>(std::ceil(std::clamp(left - 0.5, static_cast<double>(view.bounds.left), static_cast<double>(view.bounds.right)))),
    static_cast<int>(std::floor(std::clamp(right - 0.5, static_cast<double>(view.bounds.left - 1), static_cast<double>(view.bounds.right - 1)))),
  };
}

depth_raster::depth_raster(indexed_framebuffer &target, std::vector<float> &depth, perspective_view view, random_source &random)
  :
  depth_raster{target, depth, view, random, {view.bounds.top, view.bounds.bottom, target.colour}} {
}
depth_raster::depth_raster(indexed_framebuffer &target, std::vector<float> &depth, perspective_view const view, random_source &random,
                           row_band const band)
  :
  target{target},
    depth{depth},
    view{view},
    frustum{view.bounds},
    random{random},
    view_colour{band.colour} {
  /// Rows outside the band are skipped wherever they would be visited; every other step is as for the whole view
  this->view.bounds.top = std::max(view.bounds.top, band.top);
  this->view.bounds.bottom = std::min(view.bounds.bottom, band.bottom);
}
view_point depth_raster::orient(view_point const &source) const {
  view_point point{source};
  // A rear-view mirror reverses depth while keeping aircraft-left on screen-left.
  if(view.rear) point.x = -point.x;
  return point;
}
std::vector<view_point> depth_raster::clip(std::span<view_point const> const vertices) const {
  std::vector<view_point> oriented;
  for(auto const &point : vertices) oriented.push_back(orient(point));
  return clip_polygon(view, frustum, oriented);
}
bool depth_raster::clip(view_point &a, view_point &b) const {
  a = orient(a);
  b = orient(b);
  return clip_stroke(view, frustum, a, b);
}
projected_point depth_raster::project(view_point const &p) const {
  return graphics::project(view, p);
}
double depth_raster::detail_width(double const reciprocal_depth, double const footprint_scale) const {
  return graphics::detail_width(view, reciprocal_depth, footprint_scale);
}
void depth_raster::detail_point(projected_point const &point, colour_index const colour, double const footprint_scale) {
  int const size{static_cast<int>(std::lround(detail_width(point.depth, footprint_scale)))};
  // Square footprints preserve the original pixel artwork without filtering the palette.
  int const left{static_cast<int>(std::floor(point.x)) - size / 2};
  int const top{static_cast<int>(std::floor(point.y)) - size / 2};
  for(int y{std::max(top, view.bounds.top)}; y < std::min(top + size, view.bounds.bottom); ++y) {
    for(int x{std::max(left, view.bounds.left)}; x < std::min(left + size, view.bounds.right); ++x) pixel(x, y, point.depth, colour);
  }
}
void depth_raster::point(view_point const &position, colour_index const colour, double const footprint_scale) {
  auto const centre{orient(position)};
  if(centre.x < 1.0) return;
  auto const p{project(centre)};
  double const margin{std::max(1.0, view.pixel_scale)};
  if(p.x + margin < frustum.left || p.x - margin >= frustum.right || p.y + margin < frustum.top || p.y - margin >= frustum.bottom) return;
  detail_point(p, colour, footprint_scale);
}
void depth_raster::pixel(int const x, int const y, double const reciprocal_depth, colour_index colour) {
  if(x < view.bounds.left || x >= view.bounds.right || y < view.bounds.top || y >= view.bounds.bottom) return;
  auto const index{static_cast<size_t>(y) * target.width + static_cast<unsigned int>(x)};
  // Later coplanar artwork wins: runway paint, windows and faces keep their authored order.
  if(reciprocal_depth * 1.00001 < depth[index]) return;
  if(colour > 15 && (random.next() & 1u) == 0) return;
  colour &= 15u;
  target.pixels[index] = target.monochrome ? render::hercules_colour(colour, x) : colour;
  depth[index] = static_cast<float>(reciprocal_depth);
  if(view_colour) view_colour->write(view, x, y, view_colour->colour(colour), reciprocal_depth);
  if(drawn) drawn->push_back(index);
}
template<typename plot> void depth_raster::scan(projected_point a, projected_point b, projected_point c, plot &&draw) {
  double area{triangle_area(a, b, c)};
  if(std::abs(area) < 1e-12) return;
  if(area < 0) {
    std::swap(b, c);
    area = -area;
  }
  auto const [top, bottom]{triangle_rows(view, a, b, c)};
  double const gradient{(-(c.y - b.y) * a.depth - (a.y - c.y) * b.depth - (b.y - a.y) * c.depth) / area};
  for(int y{top}; y < bottom; ++y) {
    auto const [first, last]{triangle_row(view, a, b, c, y)};
    double reciprocal{(edge(b.x, b.y, c.x, c.y, first + 0.5, y + 0.5) * a.depth
      + edge(c.x, c.y, a.x, a.y, first + 0.5, y + 0.5) * b.depth
      + edge(a.x, a.y, b.x, b.y, first + 0.5, y + 0.5) * c.depth) / area};
    for(int x{first}; x <= last; ++x) {
      draw(x, y, reciprocal);
      reciprocal += gradient;
    }
  }
}
void depth_raster::triangle(projected_point a, projected_point b, projected_point c, colour_index const colour) {
  scan(a, b, c, [&](int const x, int const y, double const reciprocal){pixel(x, y, reciprocal, colour);});
}
void depth_raster::polygon(std::span<view_point const> const vertices, colour_index const colour, std::optional<double> const surface_depth) {
  double const anchor_depth{surface_depth ? (view.rear ? -*surface_depth : *surface_depth) : 0.0};
  if(surface_depth && anchor_depth < 1.0) return;
  auto const clipped{clip(vertices)};
  if(clipped.size() < 3) return;
  // Billboard artwork stays unlit; every other face is lit by its own plane, so coplanar markings match their surface.
  auto const normal{view_colour && !surface_depth ? facing_normal(vertices) : std::nullopt};
  if(normal) view_colour->light_face(*normal);
  auto vertex{[&](view_point const &point){
    auto result{project(point)};
    if(surface_depth) result.depth = 1.0 / anchor_depth;
    return result;
  }};
  auto const a{vertex(clipped.front())};
  for(size_t i{1}; i + 1 < clipped.size(); ++i) triangle(a, vertex(clipped[i]), vertex(clipped[i + 1]), colour);
  if(smooth()) {
    std::vector<projected_point> points;
    for(auto const &point : clipped) points.push_back(vertex(point));
    graphics::polygon_fringe(view, points, [&](int const x, int const y, double const reciprocal_depth, double const coverage){
      fringe_pixel(x, y, reciprocal_depth, colour, coverage);
    });
  }
  if(normal) view_colour->unlit_face();
}
void depth_raster::shadow(std::span<view_point const> const vertices, unsigned int const coverage, shadow_mask &mask) {
  auto const clipped{clip(vertices)};
  if(clipped.size() < 3 || coverage == 0) return;
  // Nearer scenery hides the shadow, while the surface it lies on does not. A shadow and a long runway polygon
  // beneath it can disagree by a few parts in 100,000 of depth, more than pixel()'s tolerance for coplanar artwork.
  // Recording for a backend that holds the depth itself, every pixel in the view is recorded, to be tested there.
  bool const recording{mask.recording()};
  auto visible{[&](int const x, int const y, double const reciprocal){
    return x >= view.bounds.left && x < view.bounds.right && y >= view.bounds.top && y < view.bounds.bottom && reciprocal > 0
      && (recording || reciprocal * 1.0001 >= depth[static_cast<size_t>(y) * target.width + static_cast<unsigned int>(x)]);
  }};
  // In full colour a recorded pixel takes haze's weight on the shadow, as the frame darkens it once the shadows are done.
  auto record{[&](int const x, int const y, double const reciprocal, unsigned int const coverage){
    auto *const fragment{mask.record(static_cast<unsigned int>(x), static_cast<unsigned int>(y), reciprocal, coverage)};
    if(fragment && mask.full_colour() && target.colour) {
      fragment->data |= target.colour->shadow_haze(view, x, y, static_cast<float>(reciprocal)) << 16;
    }
  }};
  // In full colour every covered pixel takes the shadow's strength, which darkens it when the frame's shadows are done.
  // In sixteen colours the pixel takes its colour's shade, solidly, at the shadow's level, which the frame shows; the
  // monochrome display, with no shades, dithers black instead.
  auto shade{[&](int const x, int const y, double const reciprocal){
    if(!visible(x, y, reciprocal)) return;
    auto const index{static_cast<size_t>(y) * target.width + static_cast<unsigned int>(x)};
    if(recording) {
      record(x, y, reciprocal, mask.full_colour() ? 255 : shadow_level(coverage));
      return;
    }
    if(mask.full_colour()) {
      mask.cover(index, 255, reciprocal);
      return;
    }
    auto const column{static_cast<unsigned int>(x)};
    auto const row{static_cast<unsigned int>(y)};
    if(target.monochrome) {
      if(shadow_dithered(column, row, mask.veiled(index, coverage)) && mask.claim(column, row)) target.pixels[index] = 0;
      return;
    }
    unsigned int const level{shadow_level(coverage)};
    // Beneath clouds the GPU drew, only what shows through them takes the shade, and nothing beneath a thick cloud; the
    // CPU draws no clouds.
    unsigned int const clear{mask.clear(index)};
    if(level == 0 || clear == 0 || !mask.claim(column, row)) return;
    // The GPU's views in the palette's colours show the shade through their colour target at once.
    if(target.colour) {
      target.colour->overlay_shaded(index, target.pixels[index], level, clear);
    } else {
      target.pixels[index] = shadowed_index(target.pixels[index], level);
    }
  }};
  std::vector<projected_point> points;
  for(auto const &point : clipped) points.push_back(project(point));
  for(size_t i{1}; i + 1 < points.size(); ++i) scan(points.front(), points[i], points[i + 1], shade);
  // With smooth edges, the shadow's outline blends over a pixel, as other polygons' do. A shadow lies on its surface, so
  // its fringe is depth-tested at the shadow's plane carried out to the pixel, not at its nearest edge: seen at a
  // grazing angle, the surface a pixel nearer the camera than an edge is nearer by more than the test allows.
  if(smooth()) {
    size_t widest{1};
    for(size_t i{2}; i + 1 < points.size(); ++i) {
      auto area{[&](size_t const n){return std::abs(triangle_area(points[0], points[n], points[n + 1]));}};
      if(area(i) > area(widest)) widest = i;
    }
    auto const &a{points[0]};
    auto const &b{points[widest]};
    auto const &c{points[widest + 1]};
    double const area{triangle_area(a, b, c)};
    if(std::abs(area) < 1e-12) return;
    graphics::polygon_fringe(view, points, [&](int const x, int const y, double, double const fringe){
      double const reciprocal{(edge(b.x, b.y, c.x, c.y, x + 0.5, y + 0.5) * a.depth + edge(c.x, c.y, a.x, a.y, x + 0.5, y + 0.5) * b.depth
        + edge(a.x, a.y, b.x, b.y, x + 0.5, y + 0.5) * c.depth) / area};
      if(!visible(x, y, reciprocal)) return;
      auto const coverage{static_cast<unsigned int>(std::lround(std::clamp(fringe, 0.0, 1.0) * 255))};
      if(recording) {
        record(x, y, reciprocal, coverage);
      } else {
        mask.cover(static_cast<size_t>(y) * target.width + static_cast<unsigned int>(x), coverage, reciprocal);
      }
    });
  }
}
void depth_raster::line(view_point a, view_point b, colour_index const colour, std::optional<double> const surface_depth) {
  // attached artwork keeps its projection but shares the parent billboard's depth
  double const anchor_depth{surface_depth ? (view.rear ? -*surface_depth : *surface_depth) : 0.0};
  if(surface_depth && anchor_depth < 1.0) return;
  if(!clip(a, b)) return;
  // A stroke's fringe must leave the pixels its own walk drew, whose depth it samples differently.
  std::vector<size_t> stroke;
  if(smooth()) drawn = &stroke;
  struct stop_recording {
    std::vector<size_t> *&drawn;
    ~stop_recording() {drawn = nullptr;}
  } const stopped{drawn};
  auto first{project(a)};
  auto last{project(b)};
  if(surface_depth) first.depth = last.depth = 1.0 / anchor_depth;
  double const maximum_width{std::max(detail_width(first.depth), detail_width(last.depth))};
  if(maximum_width <= 1.0) {
    walk_thin_stroke(first, last, [&](int const x, int const y, double const reciprocal){pixel(x, y, reciprocal, colour);});
    if(smooth()) line_fringe(first, last, colour, stroke);
    return;
  }
  if(std::abs(last.x - first.x) + std::abs(last.y - first.y) < 1e-8) {
    first.depth = std::max(first.depth, last.depth);
    detail_point(first, colour);
    return;
  }
  wide_stroke(view, first, last, maximum_width, [&](int const x, int const y, double const reciprocal){pixel(x, y, reciprocal, colour);});
  if(smooth()) line_fringe(first, last, colour, stroke);
}
void depth_raster::disc(view_point centre, double const diameter, colour_index const colour, std::optional<double> const surface_depth) {
  double const anchor_depth{surface_depth ? (view.rear ? -*surface_depth : *surface_depth) : 0.0};
  if(surface_depth && anchor_depth < 1.0) return;
  centre = orient(centre);
  if(centre.x < 1.0) return;
  auto p{project(centre)};
  if(surface_depth) p.depth = 1.0 / anchor_depth;
  double const radius{disc_radius(centre, diameter)};
  if(p.x + radius < frustum.left || p.x - radius >= frustum.right || p.y + radius < frustum.top || p.y - radius >= frustum.bottom) return;
  int const left{static_cast<int>(std::floor(std::max<double>(view.bounds.left, p.x - radius)))};
  int const right{static_cast<int>(std::ceil(std::min<double>(view.bounds.right, p.x + radius)))};
  int const top{static_cast<int>(std::floor(std::max<double>(view.bounds.top, p.y - radius)))};
  int const bottom{static_cast<int>(std::ceil(std::min<double>(view.bounds.bottom, p.y + radius)))};
  if(radius <= 0.5) {
    pixel(static_cast<int>(p.x), static_cast<int>(p.y), p.depth, colour);
    return;
  }
  for(int y{top}; y < bottom; ++y) {
    for(int x{left}; x < right; ++x) {
      double const dx{x + 0.5 - p.x};
      double const dy{y + 0.5 - p.y};
      if(dx * dx + dy * dy <= radius * radius) pixel(x, y, p.depth, colour);
    }
  }
  if(smooth()) disc_fringe(p, radius, colour);
}
void depth_raster::ball(view_point centre, double const diameter, colour_index const colour) {
  /// A disc whose pixels, with sun lighting, are each lit as the sphere's surface under them
  centre = orient(centre);
  if(centre.x < 1.0) return;
  auto const p{project(centre)};
  double const radius{disc_radius(centre, diameter)};
  if(p.x + radius < frustum.left || p.x - radius >= frustum.right || p.y + radius < frustum.top || p.y - radius >= frustum.bottom) return;
  bool const lit{view_colour && view_colour->light};
  // The sphere's unit normal under a pixel, turned towards the eye, in the unmirrored camera space lights use.
  auto light{[&](double const across, double const down){
    double const toward{std::sqrt(std::max(0.0, 1.0 - across * across - down * down))};
    view_colour->light_face(view_point{view.rear ? toward : -toward, -across, -down});
  }};
  if(radius <= 0.5) {
    if(lit) light(0, 0);
    pixel(static_cast<int>(p.x), static_cast<int>(p.y), p.depth, colour);
    if(lit) view_colour->unlit_face();
    return;
  }
  int const left{static_cast<int>(std::floor(std::max<double>(view.bounds.left, p.x - radius)))};
  int const right{static_cast<int>(std::ceil(std::min<double>(view.bounds.right, p.x + radius)))};
  int const top{static_cast<int>(std::floor(std::max<double>(view.bounds.top, p.y - radius)))};
  int const bottom{static_cast<int>(std::ceil(std::min<double>(view.bounds.bottom, p.y + radius)))};
  for(int y{top}; y < bottom; ++y) {
    for(int x{left}; x < right; ++x) {
      double const dx{x + 0.5 - p.x};
      double const dy{y + 0.5 - p.y};
      if(dx * dx + dy * dy > radius * radius) continue;
      if(lit) light(dx / radius, dy / radius);
      pixel(x, y, p.depth, colour);
    }
  }
  // The fringe takes the light at the ball's centre.
  if(smooth()) {
    if(lit) light(0, 0);
    disc_fringe(p, radius, colour);
  }
  if(lit) view_colour->unlit_face();
}
bool depth_raster::smooth() const noexcept {
  return view_colour && view_colour->smooth_edges;
}
void depth_raster::fringe_pixel(int const x, int const y, double const reciprocal_depth, colour_index const colour, double coverage) {
  /// Blend without touching the indexed frame, depth or the random stream, so that only the full-colour view changes
  if(x < view.bounds.left || x >= view.bounds.right || y < view.bounds.top || y >= view.bounds.bottom || !(reciprocal_depth > 0)) return;
  if(reciprocal_depth * 1.00001 < depth[static_cast<size_t>(y) * target.width + static_cast<unsigned int>(x)]) return;
  auto const weight{fringe_weight(colour, coverage)};
  if(weight != 0) view_colour->cover(view, x, y, view_colour->colour(colour), reciprocal_depth, weight);
}
void depth_raster::line_fringe(projected_point const from, projected_point const to, colour_index const colour, std::vector<size_t> &stroke) {
  std::ranges::sort(stroke);
  graphics::line_fringe(view, from, to, colour > 15, [&](int const x, int const y){
    return std::ranges::binary_search(stroke, static_cast<size_t>(y) * target.width + static_cast<unsigned int>(x));
  }, [&](int const x, int const y, double const reciprocal_depth, double const coverage){fringe_pixel(x, y, reciprocal_depth, colour, coverage);});
}
void depth_raster::disc_fringe(projected_point const &centre, double const radius, colour_index const colour) {
  graphics::disc_fringe(view, centre, radius, [&](int const x, int const y, double const reciprocal_depth, double const coverage){
    fringe_pixel(x, y, reciprocal_depth, colour, coverage);
  });
}

void wide_stroke(perspective_view const &view, projected_point first, projected_point last, double const maximum_width,
                 std::function_ref<void(int x, int y, double reciprocal_depth)> const lit) {
  // Walk a narrow ribbon along the major axis, visiting each covered pixel once.
  // Perspective depth determines both the local thickness and its occlusion.
  bool const steep{std::abs(last.y - first.y) > std::abs(last.x - first.x)};
  if(steep) {
    std::swap(first.x, first.y);
    std::swap(last.x, last.y);
  }
  if(first.x > last.x) std::swap(first, last);
  double const dx{last.x - first.x};
  double const dy{last.y - first.y};
  double const length_squared{dx * dx + dy * dy};
  double const radius{maximum_width * 0.5};
  double const ribbon{radius * std::sqrt(1.0 + dy * dy / (dx * dx))};
  int const major_begin{steep ? view.bounds.top : view.bounds.left};
  int const major_end{steep ? view.bounds.bottom : view.bounds.right};
  int const minor_begin{steep ? view.bounds.left : view.bounds.top};
  int const minor_end{steep ? view.bounds.right : view.bounds.bottom};
  int const begin{std::max(major_begin, static_cast<int>(std::floor(first.x - radius)))};
  int const end{std::min(major_end, static_cast<int>(std::ceil(last.x + radius)))};
  for(int major{begin}; major < end; ++major) {
    double const t{std::clamp((major + 0.5 - first.x) / dx, 0.0, 1.0)};
    double const centre{first.y + dy * t};
    double const reciprocal{first.depth + (last.depth - first.depth) * t};
    if(detail_width(view, reciprocal) < 1.5) {
      if(major + 1.0 < first.x || major > last.x) continue;
      int const minor{static_cast<int>(std::floor(centre))};
      lit(steep ? minor : major, steep ? major : minor, reciprocal);
      continue;
    }
    int const low{std::max(minor_begin, static_cast<int>(std::floor(centre - ribbon)))};
    int const high{std::min(minor_end, static_cast<int>(std::ceil(centre + ribbon)))};
    for(int minor{low}; minor < high; ++minor) {
      double const along{std::clamp(((major + 0.5 - first.x) * dx + (minor + 0.5 - first.y) * dy) / length_squared, 0.0, 1.0)};
      double const depth{first.depth + (last.depth - first.depth) * along};
      double const width{detail_width(view, depth)};
      double const x{major + 0.5 - first.x - dx * along};
      double const y{minor + 0.5 - first.y - dy * along};
      double const squared_distance{x * x + y * y};
      double const squared_radius{width * width * 0.25};
      if(squared_distance < squared_radius || (squared_distance == squared_radius && y < 0.0)) {
        lit(steep ? minor : major, steep ? major : minor, depth);
      }
    }
  }
}
unsigned int fringe_weight(colour_index const colour, double coverage) {
  // Stippled colours cover half their pixels.
  if(colour > 15) coverage *= 0.5;
  return static_cast<unsigned int>(std::lround(std::clamp(coverage, 0.0, 1.0) * 256));
}
void polygon_fringe(perspective_view const &view, std::span<projected_point const> const points, fringe_visit const fringe) {
  /// Pixels whose centres lie outside the filled polygon but within a pixel of it take coverage by their distance
  size_t const count{points.size()};
  // The polygon fills as a fan of triangles from its first point, skipping those too thin to fill and turning the rest
  // one way, as scan() does.
  bool fills{false};
  std::vector<std::array<projected_point const *, 3>> triangles;
  for(size_t i{1}; i + 1 < count; ++i) {
    double const area{triangle_area(points[0], points[i], points[i + 1])};
    if(std::abs(area) < 1e-12) continue;
    // An area that isn't a number is neither under the limit nor over it.
    fills = fills || std::abs(area) >= 1e-12;
    triangles.push_back({&points[0], &points[area < 0 ? i + 1 : i], &points[area < 0 ? i : i + 1]});
  }
  if(!fills) return;
  double twice_area{0};
  for(size_t i{0}; i != count; ++i) twice_area += points[i].x * points[(i + 1) % count].y - points[(i + 1) % count].x * points[i].y;
  double const winding{twice_area > 0 ? 1.0 : -1.0};
  // Any other outline, concave, crossing itself or with no area, fills as that fan's union, which need not be its
  // outline: its edges are the outline's and the fan's diagonals, and a row may cross it more than once. An outline
  // that turns the same way at every corner, and once round in all, is convex and simple, and so fills as itself;
  // one that crosses itself turns further, and one that doubles back turns half a turn more or less.
  // Turns are measured between the outline's distinct corners: clipping repeats a point that lies on a clip plane, and
  // an edge of no length has no direction to turn from.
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
    double const turn{edge(a.x, a.y, b.x, b.y, c.x, c.y)};
    if(turn * winding < 0) convex = false;
    turning += std::atan2(turn, (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y));
  }
  if(std::abs(std::abs(turning) - 2 * std::numbers::pi) > std::numbers::pi / 2) convex = false;
  // Distance is always measured to the fan's edges, diagonals included: rounding can leave a centre on a diagonal to
  // neither of the triangles that share it, even in a convex polygon, and that pinhole then takes the fringe. Outside
  // a convex polygon its outline is nearer than any diagonal, and is measured first, so it is what decides there.
  size_t const fan_edges{2 * count - 3};
  size_t const edges{convex ? count : fan_edges};
  auto ends{[&](size_t const k){
    return k < count ? std::pair<projected_point const &, projected_point const &>{points[k], points[(k + 1) % count]}
                     : std::pair<projected_point const &, projected_point const &>{points[0], points[k - count + 2]};
  }};
  // Whether the fan filled a pixel of the row being visited, by the spans its triangles fill there, which the row's
  // pixels share: a centre exactly on an edge may be left to neither side, and must then take the fringe.
  std::vector<std::pair<int, int>> spans;
  auto filled{[&](int const x){
    return std::ranges::any_of(spans, [x](auto const &span){return span.first <= x && x <= span.second;});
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
  std::vector<run> runs;
  for(size_t k{0}; k != fan_edges; ++k) {
    auto const [p, q]{ends(k)};
    double const dx{q.x - p.x};
    double const dy{q.y - p.y};
    runs.push_back({p, dx, dy, q.depth - p.depth, dx * dx + dy * dy, std::min(p.y, q.y), std::max(p.y, q.y)});
  }
  std::vector<run> reaching;
  struct sample {
    double coverage;
    double reciprocal_depth;
  };
  auto measure{[&](int const column, int const line){
    double const x{column + 0.5};
    double const y{line + 0.5};
    // Exact distance to the fill from outside: the nearest of its edges, or of its triangles' edges, whose union it is.
    // The fringe takes the depth of that nearest point, which reciprocal depth reaches linearly along the edge, rather
    // than extending the polygon's plane.
    if(filled(column)) return sample{0.0, 0.0};
    double nearest{std::numeric_limits<double>::infinity()};
    double depth{0};
    for(auto const &run : reaching) {
      auto const &p{run.from};
      double const t{run.length_squared > 0 ? std::clamp(((x - p.x) * run.dx + (y - p.y) * run.dy) / run.length_squared, 0.0, 1.0) : 0.0};
      double const ox{x - p.x - run.dx * t};
      double const oy{y - p.y - run.dy * t};
      double const squared{ox * ox + oy * oy};
      if(squared < nearest) {
        nearest = squared;
        depth = p.depth + run.depth_change * t;
      }
    }
    // Most pixels are out of reach, and take no root.
    if(nearest >= 1.0) return sample{0.0, 0.0};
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
    // The polygon's extent within a pixel of this row's centres, and where the row's centre line crosses it.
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
    spans.clear();
    for(auto const &[a, b, c] : triangles) {
      auto const span{triangle_row(view, *a, *b, *c, y)};
      if(span.first <= span.second) spans.push_back(span);
    }
    // An edge a pixel or more above or below the row reaches none of it; half a pixel more keeps rounding out of it.
    reaching.clear();
    for(auto const &run : runs) {
      if(run.lower >= row - 1.5 && run.upper <= row + 1.5) reaching.push_back(run);
    }
    auto visit{[&](int const from, int const to){
      for(int x{from}; x < to; ++x) {
        auto const point{measure(x, y)};
        if(point.coverage > 0) fringe(x, y, point.reciprocal_depth, point.coverage);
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
void line_fringe(perspective_view const &view, projected_point const from, projected_point const to, bool const stippled,
                 std::function_ref<bool(int x, int y)> const drew, fringe_visit const fringe) {
  /// Treat the stroke as a capsule of its tapered width: pixels within a pixel of it take coverage by their distance
  double const dx{to.x - from.x};
  double const dy{to.y - from.y};
  double const length_squared{dx * dx + dy * dy};
  if(length_squared < 1e-16) return;
  bool const steep{std::abs(dy) > std::abs(dx)};
  double const major_from{steep ? from.y : from.x};
  double const major_change{steep ? dy : dx};
  double const minor_from{steep ? from.x : from.y};
  double const minor_change{steep ? dx : dy};
  double const reach{std::max(detail_width(view, from.depth), detail_width(view, to.depth)) * 0.5 + 1.0};
  double const across{reach * std::sqrt(1.0 + minor_change * minor_change / (major_change * major_change)) + 1.0};
  int const major_begin{steep ? view.bounds.top : view.bounds.left};
  int const major_end{steep ? view.bounds.bottom : view.bounds.right};
  int const minor_begin{steep ? view.bounds.left : view.bounds.top};
  int const minor_end{steep ? view.bounds.right : view.bounds.bottom};
  int const begin{std::max(major_begin, static_cast<int>(std::floor(std::min(major_from, major_from + major_change) - reach)))};
  int const end{std::min(major_end, static_cast<int>(std::ceil(std::max(major_from, major_from + major_change) + reach)))};
  for(int major{begin}; major < end; ++major) {
    double const centre{minor_from + minor_change * std::clamp((major + 0.5 - major_from) / major_change, 0.0, 1.0)};
    int const low{std::max(minor_begin, static_cast<int>(std::floor(centre - across)))};
    int const high{std::min(minor_end, static_cast<int>(std::ceil(centre + across)))};
    for(int minor{low}; minor < high; ++minor) {
      int const x{steep ? minor : major};
      int const y{steep ? major : minor};
      double const along{std::clamp(((x + 0.5 - from.x) * dx + (y + 0.5 - from.y) * dy) / length_squared, 0.0, 1.0)};
      double const ox{x + 0.5 - from.x - dx * along};
      double const oy{y + 0.5 - from.y - dy * along};
      double const depth{from.depth + (to.depth - from.depth) * along};
      // A stroke one pixel wide is walked a pixel per step: fade its neighbours by their distance from its centre line,
      // so that the fringe does not double its weight. A wider stroke's fringe lies outside its tapered width.
      double const width{detail_width(view, depth)};
      double const outside{std::sqrt(ox * ox + oy * oy) - (width < 1.5 ? 0.0 : width * 0.5)};
      // Inside a wide stroke, cover what its own pixel walk missed, except for stippled strokes, whose gaps stay open. A thin
      // stippled stroke's gaps lie beside its centre line, so they take only a faint fringe, at half strength.
      if(outside >= 1.0 || (outside <= 0.0 && stippled)) continue;
      if(drew(x, y)) continue;
      fringe(x, y, depth, 1.0 - std::max(0.0, outside));
    }
  }
}
void disc_fringe(perspective_view const &view, projected_point const &centre, double const radius, fringe_visit const fringe) {
  /// A ring up to a pixel wide outside the pixels whose centres the disc covers, fading in with the radius
  double const strength{std::min(1.0, (radius - 0.5) * 2)};
  double const outer{radius + 1.0};
  int const top{std::max(view.bounds.top, static_cast<int>(std::floor(centre.y - outer)))};
  int const bottom{std::min(view.bounds.bottom, static_cast<int>(std::ceil(centre.y + outer)))};
  for(int y{top}; y < bottom; ++y) {
    double const dy{y + 0.5 - centre.y};
    if(std::abs(dy) >= outer) continue;
    double const half{std::sqrt(outer * outer - dy * dy)};
    int const left{std::max(view.bounds.left, static_cast<int>(std::floor(centre.x - half)))};
    int const right{std::min(view.bounds.right, static_cast<int>(std::ceil(centre.x + half)))};
    for(int x{left}; x < right; ++x) {
      double const dx{x + 0.5 - centre.x};
      double const squared{dx * dx + dy * dy};
      if(squared <= radius * radius) continue;
      double const outside{std::sqrt(squared) - radius};
      if(outside < 1.0) fringe(x, y, centre.depth, (1.0 - outside) * strength);
    }
  }
}

double depth_raster::disc_radius(view_point const &centre, double const diameter) const {
  return graphics::disc_radius(view, centre.x, diameter);
}
std::pair<int, int> depth_raster::rows_around(double const low, double const high, double const margin) const {
  /// Whole rows from `margin` above `low` to `margin` below `high`, within the view
  auto row{[&](double const y){return static_cast<int>(std::clamp(y, static_cast<double>(frustum.top), static_cast<double>(frustum.bottom)));}};
  if(!(low <= high)) return {frustum.top, frustum.bottom};
  return {row(std::floor(low - margin)), row(std::ceil(high + margin) + 1.0)};
}
std::pair<int, int> depth_raster::polygon_rows(std::span<view_point const> const vertices) const {
  /// The fill keeps to the clipped corners' rows, and the fringe to a pixel and a half beyond them
  auto const clipped{clip(vertices)};
  if(clipped.size() < 3) return {0, 0};
  double low{std::numeric_limits<double>::infinity()};
  double high{-low};
  for(auto const &point : clipped) {
    low = std::min(low, project(point).y);
    high = std::max(high, project(point).y);
  }
  return rows_around(low, high, 2.0);
}
std::pair<int, int> depth_raster::line_rows(view_point a, view_point b) const {
  /// A stroke and its fringe reach less than its widest width and two pixels beyond its clipped ends' rows
  if(!clip(a, b)) return {0, 0};
  double const first{project(a).y};
  double const last{project(b).y};
  return rows_around(std::min(first, last), std::max(first, last), std::max(1.0, view.pixel_scale) + 4.0);
}
std::pair<int, int> depth_raster::point_rows(view_point const &position) const {
  auto const centre{orient(position)};
  if(centre.x < 1.0) return {0, 0};
  double const y{project(centre).y};
  return rows_around(y, y, std::max(1.0, view.pixel_scale) + 2.0);
}
std::pair<int, int> depth_raster::disc_rows(view_point centre, double const diameter) const {
  centre = orient(centre);
  if(centre.x < 1.0) return {0, 0};
  double const y{project(centre).y};
  return rows_around(y, y, disc_radius(centre, diameter) + 2.0);
}

} // namespace corncob::graphics
