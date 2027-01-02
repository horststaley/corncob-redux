#include "view_geometry.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>
#include "gpu/covered_tiles.h"
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "graphics/polygon_fringe.h"

namespace corncob::gpu {

namespace {

using graphics::view_drawing;
using graphics::perspective_view;
using graphics::view_point;

// A stroke's depth is its own line's, not the face's under it at the pixel's centre, and on a face seen at a slant,
// such as a building's outline along the corner of two walls, the two differ by more than a step of order. The CPU
// renderer lets a pixel win up to a part in 100,000 behind what is there already, so a stroke after anything but a
// stroke, typically after the faces it lies on, stands that many steps above it. Paint order goes on from there, so
// what is drawn after the stroke, the next of an outline's strokes among them, wins over it by a step, as over
// anything else; an outline's strokes take the jump once, so the raise doesn't climb by it with every stroke.
uint32_t constexpr stroke_steps{10};
static_assert(stroke_steps * order_step > 0.99e-5 && stroke_steps * order_step < 1.01e-5, "the CPU renderer's depth tolerance");

// How the full-colour look shades a shape: each channel's sun lighting, out of 256, in ten bits each, and whether haze
// may veil it, as colour_target's lit face and `hazed` say. Ignored in the original colours.
uint32_t constexpr hazed_shading{1u << 30};
uint32_t shading(std::array<uint16_t, 3> const &light, bool const hazed) {
  auto channel{[](uint16_t const scale){return std::min<uint32_t>(scale, 1023);}};
  return channel(light[0]) | channel(light[1]) << 10 | channel(light[2]) << 20 | (hazed ? hazed_shading : 0);
}
std::array<uint16_t, 3> constexpr unlit{256, 256, 256};

void set(float (&target)[3], view_point const &source) {
  target[0] = static_cast<float>(source.x);
  target[1] = static_cast<float>(source.y);
  target[2] = static_cast<float>(source.z);
}

// Whether the shaders' stipple leaves out this pixel, as stippled() decides it.
bool stipple_drops(int const x, int const y, uint32_t const frame) {
  uint32_t h{static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ frame * 0xcb1ab31fu};
  h ^= h >> 15;
  h *= 0x2c1b3c6du;
  h ^= h >> 12;
  return (h & 1u) == 0;
}

// A face's reciprocal depth as a function of its pixel, in its view's oriented camera space. On the face's plane
// n.p = h, the ray through screen point (sx, sy) is p = x (1, (cx - sx) / fx, (cy - sy) / fy), so
// 1 / x = n.x / h + n.y / (fx h) (cx - sx) + n.z / (fy h) (cy - sy). None for a face edge on to the eye.
std::array<float, 3> depth_plane(std::span<view_point const> const outline, graphics::perspective_view const &view) {
  double nx{0};
  double ny{0};
  double nz{0};
  double cx{0};
  double cy{0};
  double cz{0};
  for(std::size_t i{0}; i != outline.size(); ++i) {
    auto const &a{outline[i]};
    auto const &b{outline[(i + 1) % outline.size()]};
    nx += (a.y - b.y) * (a.z + b.z);
    ny += (a.z - b.z) * (a.x + b.x);
    nz += (a.x - b.x) * (a.y + b.y);
    cx += a.x;
    cy += a.y;
    cz += a.z;
  }
  auto const count{static_cast<double>(outline.size())};
  double const h{(nx * cx + ny * cy + nz * cz) / count};
  double const scale{std::hypot(nx, ny, nz) * std::hypot(cx, cy, cz) / count};
  if(!(std::abs(h) > 1e-9 * scale)) return {};
  return {static_cast<float>(nx / h), static_cast<float>(ny / (view.focal_x * h)), static_cast<float>(nz / (view.focal_y * h))};
}

// Each of `puffs` that may reach the view and lies nearer than `fade_end`, farthest first, over the pixels its box in
// camera space covers, cut at the near plane; one around the eye covers the whole view. `fill` sets the rest of each of
// a puff's six corners.
template<typename puff_type, typename vertex_type, typename fill_type>
void gather_puffs(std::span<puff_type const> const puffs, double const fade_end, graphics::perspective_view const &view, maths::rotation const &rotation,
                  std::vector<vertex_type> &result, fill_type &&fill) {
  result.clear();
  auto const &bounds{view.bounds};
  double const orientation{view.rear ? -1.0 : 1.0};
  double constexpr near_plane{1.0};
  struct placed {
    double order;
    std::size_t index;
    std::array<float, 4> rect;
  };
  std::vector<placed> order;
  for(std::size_t index{0}; index != puffs.size(); ++index) {
    auto const &puff{puffs[index]};
    double const distance{puff.offset.length()};
    if(distance - puff.radius > fade_end) continue;
    view_point const centre{puff.centre.x * orientation, puff.centre.y, puff.centre.z};
    // The ellipsoid's reach along each camera axis, upright in the world: its radius across and radius * squash up.
    std::array<double, 3> reach{};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      auto const &row{rotation.rows[axis]};
      reach[axis] = std::hypot(row.x * puff.radius, row.y * puff.radius, row.z * puff.radius * puff.squash) / 32768.0;
    }
    if(centre.x + reach[0] <= near_plane) continue;
    // Its box beyond the near plane is a box, whose corners bound what the view shows of it.
    double const front{std::max(centre.x - reach[0], near_plane)};
    auto left{static_cast<double>(bounds.right)};
    auto top{static_cast<double>(bounds.bottom)};
    auto right{static_cast<double>(bounds.left)};
    auto bottom{static_cast<double>(bounds.top)};
    for(unsigned int corner{0}; corner != 8; ++corner) {
      view_point const point{(corner & 1u) != 0 ? centre.x + reach[0] : front, centre.y + ((corner & 2u) != 0 ? reach[1] : -reach[1]),
                             centre.z + ((corner & 4u) != 0 ? reach[2] : -reach[2])};
      auto const projected{graphics::project(view, point)};
      left = std::min(left, projected.x);
      right = std::max(right, projected.x);
      top = std::min(top, projected.y);
      bottom = std::max(bottom, projected.y);
    }
    left = std::max(std::floor(left), static_cast<double>(bounds.left));
    top = std::max(std::floor(top), static_cast<double>(bounds.top));
    right = std::min(std::ceil(right), static_cast<double>(bounds.right));
    bottom = std::min(std::ceil(bottom), static_cast<double>(bounds.bottom));
    if(left >= right || top >= bottom) continue;
    std::array<float, 4> const rect{static_cast<float>(left), static_cast<float>(top), static_cast<float>(right), static_cast<float>(bottom)};
    order.push_back({graphics::draw_order(puff), index, rect});
  }
  std::ranges::sort(order, [](placed const &lhs, placed const &rhs){
    return lhs.order != rhs.order ? lhs.order > rhs.order : lhs.index < rhs.index;
  });
  result.reserve(order.size() * 6);
  for(auto const &[key, index, rect] : order) {
    for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}}) {
      vertex_type &added{result.emplace_back()};
      std::ranges::copy(rect, added.rect);
      added.corner[0] = x;
      added.corner[1] = y;
      fill(added, puffs[index]);
    }
  }
}
// A pass's shapes that have fringes, kept until the pass has been gathered, and then those of their fringes' pixels that
// its faces don't surely hide, in the order the shapes were drawn.
class fringe_list {
public:
  // How a fringe is drawn: its shape's colour, as its vertices have it, its shading and its place in paint order.
  struct look {
    uint32_t colour;
    uint32_t shading;
    uint32_t order;
  };

private:
  struct polygon_shape {
    std::size_t first;                                                         // Its corners in `corners`.
    std::size_t count;
  };
  struct stroke_shape {
    graphics::projected_point first;
    graphics::projected_point last;
    double maximum_width;
  };
  struct disc_shape {
    graphics::projected_point centre;
    double radius;
  };
  struct fringed_shape {
    std::variant<polygon_shape, stroke_shape, disc_shape> shape;
    look drawn;
    graphics::clip_rectangle reach;                                            // The pixels of the view its fringe may take.
    float nearest;                                                             // At least how near its fringe passes the depth test.
  };
  graphics::perspective_view const &view;
  uint32_t frame;
  view_geometry &result;
  covered_tiles covered;
  bool started{false};                                                         // Whether the pass has anything yet; until then `covered` isn't ready.
  std::vector<fringed_shape> shapes;
  std::vector<graphics::projected_point> corners;
  std::vector<uint64_t> lit;                                                   // The pixels a stroke's own walk lit, which its fringe leaves alone.

  static uint64_t key(int const x, int const y) {return static_cast<uint64_t>(static_cast<uint32_t>(y)) << 32 | static_cast<uint32_t>(x);}
  bool inside(int const x, int const y) const {
    return x >= view.bounds.left && x < view.bounds.right && y >= view.bounds.top && y < view.bounds.bottom;
  }
  // Readies `covered` for a pass's first shape, so that a view without fringes never pays for it.
  void start() {
    if(!started) covered.clear(view.bounds);
    started = true;
  }
  void add(std::variant<polygon_shape, stroke_shape, disc_shape> const &shape, look const &drawn, std::span<graphics::projected_point const> const around, double const reach) {
    /// A shape whose fringe lies within `reach` of the points it is `around`, and no nearer than the nearest of them
    auto const [left, right]{std::ranges::minmax(around, {}, &graphics::projected_point::x)};
    auto const [top, bottom]{std::ranges::minmax(around, {}, &graphics::projected_point::y)};
    auto within{[](double const value, int const low, int const high){return static_cast<int>(std::clamp(value, static_cast<double>(low), static_cast<double>(high)));}};
    graphics::clip_rectangle const pixels{within(std::floor(left.x - reach - 0.5), view.bounds.left, view.bounds.right), within(std::floor(top.y - reach - 0.5), view.bounds.top, view.bounds.bottom),
                                          within(std::ceil(right.x + reach + 0.5), view.bounds.left, view.bounds.right), within(std::ceil(bottom.y + reach + 0.5), view.bounds.top, view.bounds.bottom)};
    if(pixels.left >= pixels.right || pixels.top >= pixels.bottom) return;
    // Further than the depth test lets a fringe reach past its own depth, by more than single precision's rounding.
    double const nearest{std::ranges::max(around, {}, &graphics::projected_point::depth).depth * 1.00002};
    start();
    shapes.push_back({shape, drawn, pixels, static_cast<float>(nearest)});
  }
  // Takes the pixels of a fringe within the view. Each passes the depth test as the CPU renderer's does, up to a part in
  // 100,000 behind what is there: where the depth there, a float, is at most the largest float at most that far behind,
  // exactly where it is at most that.
  auto pixels(look const &drawn) {
    return [covered{covered.look()}, &fringes = result.fringes, drawn](int const x, int const y, double const reciprocal, double const coverage){
      if(!(reciprocal > 0)) return;
      double const reach{reciprocal * 1.00001};
      auto const rounded{static_cast<float>(reach)};
      // The next float below where it was rounded up, as it is above 0; without a branch, which would go either way at random.
      auto const nearest{std::bit_cast<float>(std::bit_cast<uint32_t>(rounded) - static_cast<uint32_t>(rounded > reach))};
      auto const weight{graphics::fringe_weight(static_cast<graphics::colour_index>(drawn.colour & 255u), coverage)};
      if(weight == 0 || covered.hides(x, y, nearest)) return;
      fringes.push_back({{static_cast<float>(x), static_cast<float>(y)}, static_cast<float>(reciprocal), nearest, static_cast<float>(static_cast<int>(weight)) / 256.0f,
                         drawn.colour, drawn.shading});
    };
  }
  void find(polygon_shape const &shape, fringed_shape const &item) {
    graphics::walk_polygon_fringe(view, std::span{corners}.subspan(shape.first, shape.count), [tiles{covered.look()}, nearest{item.nearest}](int const x, int const y){return !tiles.hides(x, y, nearest);},
                                  pixels(item.drawn));
  }
  void find(stroke_shape const &shape, fringed_shape const &item) {
    /// Around the pixels its own walk lit: those in the view that the stipple keeps
    bool const stippled{(item.drawn.colour & 255u) > 15};
    lit.clear();
    auto const lights{[&](int const x, int const y, double){
      if(inside(x, y) && !(stippled && stipple_drops(x, y, frame))) lit.push_back(key(x, y));
    }};
    if(shape.maximum_width <= 1.0) {
      graphics::walk_thin_stroke(shape.first, shape.last, lights);
    } else {
      graphics::wide_stroke(view, shape.first, shape.last, shape.maximum_width, lights);
    }
    std::ranges::sort(lit);
    graphics::line_fringe(view, shape.first, shape.last, stippled, [&](int const x, int const y){return std::ranges::binary_search(lit, key(x, y));},
                          pixels(item.drawn));
  }
  void find(disc_shape const &shape, fringed_shape const &item) {
    graphics::disc_fringe(view, shape.centre, shape.radius, pixels(item.drawn));
  }

public:
  fringe_list(graphics::perspective_view const &drawn_view, uint32_t const drawn_frame, view_geometry &geometry) : view{drawn_view}, frame{drawn_frame}, result{geometry} {}
  std::size_t size() const noexcept {return shapes.size();}
  void polygon(std::span<graphics::projected_point const> const outline, look const &drawn) {
    add(polygon_shape{corners.size(), outline.size()}, drawn, outline, 1.0);
    corners.insert(corners.end(), outline.begin(), outline.end());
  }
  void stroke(graphics::projected_point const &first, graphics::projected_point const &last, double const maximum_width, look const &drawn) {
    add(stroke_shape{first, last, maximum_width}, drawn, std::array{first, last}, maximum_width * 0.5 + 1.0);
  }
  void disc(graphics::projected_point const &centre, double const radius, look const &drawn) {
    add(disc_shape{centre, radius}, drawn, std::array{centre}, radius + 1.0);
  }
  // A face drawn solidly, as covered_tiles takes it.
  void cover(std::span<graphics::projected_point const> const outline, std::span<std::array<float, 3> const> const planes, float const anchor) {
    start();
    covered.cover(view, outline, planes, anchor);
  }
  // Gathers the pass's fringes, and starts the next.
  void finish(unsigned int const pass) {
    for(auto const &item : shapes) {
      if(covered.hides(item.reach, item.nearest)) continue;
      std::size_t const before{result.fringes.size()};
      std::visit([&](auto const &shape){find(shape, item);}, item.shape);
      result.extend(drawn_shape::fringe, pass, before, item.drawn.order);
    }
    started = false;
    shapes.clear();
    corners.clear();
  }
};
} // anonymous namespace

void gather(graphics::view_drawing const &drawing, unsigned int const view_index, graphics::perspective_view const &view, gather_options const options,
            view_geometry &result) {
  /// Polygons and strokes are clipped here as the CPU renderer clips them, so that they fill the same pixels; points and
  /// discs, and polygons, that light no pixel of the view are left out, by the CPU renderer's own pixel rules, since
  /// something that lights none must not raise later artwork. Paint order counts only what the view draws. Fringes are
  /// found here by the CPU renderer's own code, but for those that a face of their pass surely hides.
  result.clear();
  double const orientation{view.rear ? -1.0 : 1.0};
  std::vector<view_point> oriented;
  auto inside{[&](double const x, double const y){
    return x >= view.bounds.left && x < view.bounds.right && y >= view.bounds.top && y < view.bounds.bottom;
  }};
  // A point's square of whole pixels, as the CPU's detail point and the point shader place it.
  auto point_shows{[&](view_point const &p, double const footprint){
    if(p.x < 1.0) return false;
    auto const centre{graphics::project(view, p)};
    // The CPU renderer's own first test, which also keeps what follows within int's range.
    double const margin{std::max(1.0, view.pixel_scale)};
    if(centre.x + margin < view.bounds.left || centre.x - margin >= view.bounds.right || centre.y + margin < view.bounds.top || centre.y - margin >= view.bounds.bottom) return false;
    int const size{static_cast<int>(std::lround(graphics::detail_width(view, centre.depth, footprint)))};
    int const left{static_cast<int>(std::floor(centre.x)) - size / 2};
    int const top{static_cast<int>(std::floor(centre.y)) - size / 2};
    return left < view.bounds.right && left + size > view.bounds.left && top < view.bounds.bottom && top + size > view.bounds.top;
  }};
  struct projected_disc {
    graphics::projected_point centre;
    double radius;
  };
  // A disc's centre and radius on the view, unless the CPU renderer first leaves it out, as it does a disc whose radius
  // doesn't reach the view, even one whose centre truncates into it.
  auto disc_reach{[&](view_point const &p, double const diameter) -> std::optional<projected_disc> {
    if(p.x < 1.0) return std::nullopt;
    auto const centre{graphics::project(view, p)};
    double const radius{graphics::disc_radius(view, p.x, diameter)};
    if(centre.x + radius < view.bounds.left || centre.x - radius >= view.bounds.right || centre.y + radius < view.bounds.top || centre.y - radius >= view.bounds.bottom) return std::nullopt;
    return projected_disc{centre, radius};
  }};
  auto disc_shows{[&](projected_disc const &disc){
    auto const &[centre, radius]{disc};
    if(radius <= 0.5) return inside(std::trunc(centre.x), std::trunc(centre.y));
    if(view.bounds.left >= view.bounds.right || view.bounds.top >= view.bounds.bottom) return false;
    // The view's pixel centre nearest the disc's centre.
    double const x{std::clamp(std::floor(centre.x) + 0.5, view.bounds.left + 0.5, view.bounds.right - 0.5)};
    double const y{std::clamp(std::floor(centre.y) + 0.5, view.bounds.top + 0.5, view.bounds.bottom - 0.5)};
    return (x - centre.x) * (x - centre.x) + (y - centre.y) * (y - centre.y) <= radius * radius;
  }};
  // Whether a polygon's fan, clipped and projected, fills a pixel by the CPU renderer's triangle rows.
  auto polygon_shows{[&](std::span<graphics::projected_point const> const fan){
    for(std::size_t i{1}; i + 1 < fan.size(); ++i) {
      if(std::abs(graphics::triangle_area(fan[0], fan[i], fan[i + 1])) < 1e-12) continue;
      auto const [top, bottom]{graphics::triangle_rows(view, fan[0], fan[i], fan[i + 1])};
      for(int y{top}; y < bottom; ++y) {
        auto const [first, last]{graphics::triangle_row(view, fan[0], fan[i], fan[i + 1], y)};
        if(first <= last) return true;
      }
    }
    return false;
  }};
  // Each pass starts with a cleared depth buffer, and so with no raise.
  unsigned int pass{0};
  uint32_t painted{0};
  bool after_stroke{false};                                                    // Whether the last that drew was a stroke.
  // The full-colour look's haze and sun lighting, as the recording sets them, from a new colour_target's.
  bool hazed{true};
  std::optional<graphics::sun_light> light;
  uint8_t glow{0};
  // A polygon's clipped corners on the view, and its triangles' planes.
  std::vector<graphics::projected_point> corners;
  std::vector<std::array<float, 3>> planes;
  // Where the next that draws comes in its pass's paint order, for the shaders' order output, while smooth edges are on.
  uint32_t order{1};
  // The shapes of the pass whose fringes are found at its end, once all that may hide them has been gathered.
  fringe_list fringes{view, options.frame, result};
  for(auto const &command : drawing.recorded()) {
    if(auto const *const setting{std::get_if<view_drawing::haze>(&command)}) {
      hazed = setting->on;
      continue;
    }
    if(auto const *const setting{std::get_if<view_drawing::glow_level>(&command)}) {
      glow = setting->value;
      continue;
    }
    if(auto const *const setting{std::get_if<view_drawing::lighting>(&command)}) {
      light = setting->light;
      continue;
    }
    // Only sun lighting lights a shape, and only a face, so that everything else keeps its colour; but time-of-day skies
    // colour the sun, the one thing drawn without haze.
    uint32_t const plain{shading(!hazed && options.sun_disc ? *options.sun_disc : unlit, hazed)};
    if(std::holds_alternative<view_drawing::clear_depth>(command)) {
      fringes.finish(pass);
      ++pass;
      result.passes = pass + 1;
      painted = 0;
      order = 1;
      after_stroke = false;
      continue;
    }
    auto const raise{[&](uint32_t const steps){return 1.0 + std::min(steps, maximum_order) * order_step;}};
    auto const bias{static_cast<float>(raise(painted))};
    // A billboard's artwork shares its reciprocal depth, or none, 0; nothing is drawn of a billboard behind the eye.
    auto anchored{[&](std::optional<double> const &surface_depth)->std::optional<double>{
      if(!surface_depth) return 0.0;
      double const anchor_depth{*surface_depth * orientation};
      if(anchor_depth < 1.0) return std::nullopt;
      return 1.0 / anchor_depth;
    }};
    // What the command is drawn as, if anything, in this view: a thin stroke is drawn as pixels.
    std::optional<drawn_shape> drawn;
    std::size_t before{0};
    std::size_t const fringes_before{fringes.size()};
    uint32_t steps{1};                                                         // Of paint order, if it draws.
    bool stroke{false};
    auto draw_as{[&](drawn_shape const shape){
      drawn = shape;
      before = result.size(shape);
    }};
    // What a shape's colour carries above its palette index: its glow, and its place in paint order.
    uint32_t const above{(options.glowing ? uint32_t{glow} << 8 : 0u) | (options.smooth ? (order & 0xffffu) << order_shift : 0u)};
    std::visit([&](auto const &item){
      using item_type = std::remove_cvref_t<decltype(item)>;
      if constexpr(std::is_same_v<item_type, view_drawing::polygon>) {
        if(item.view != view_index) return;
        auto const anchor{anchored(item.surface_depth)};
        if(!anchor) return;
        draw_as(drawn_shape::polygon);
        oriented.clear();
        for(auto const &vertex : drawing.outline(item)) oriented.emplace_back(vertex.x * orientation, vertex.y, vertex.z);
        auto clipped{graphics::clip_polygon(view, oriented)};
        if(clipped.size() < 3) return;
        // Billboard artwork stays unlit; every other face is lit by its own plane, as the CPU renderer lights it.
        auto const normal{light && !item.surface_depth ? graphics::facing_normal(drawing.outline(item)) : std::nullopt};
        uint32_t const face{normal ? shading(graphics::face_light(*light, *normal), hazed) : plain};
        corners.clear();
        for(auto const &corner : clipped) {
          auto &projected{corners.emplace_back(graphics::project(view, corner))};
          if(item.surface_depth) projected.depth = *anchor;
        }
        // The fringe goes round the polygon even where its fill lights no pixel, as the CPU renderer's does.
        if(options.smooth) fringes.polygon(corners, {item.colour | above, face, order});
        if(!polygon_shows(corners)) return;
        planes.clear();
        for(std::size_t i{1}; i + 1 < clipped.size(); ++i) {
          // The CPU leaves out a triangle of the fan with no area, which single precision may not see as having none.
          if(std::abs(graphics::triangle_area(corners[0], corners[i], corners[i + 1])) < 1e-12) continue;
          // Each triangle of the fan takes its own plane, as the CPU interpolates each across its own corners: a face
          // that animation has bent is not one plane.
          std::array<view_point, 3> const triangle{view_point{clipped[0]}, view_point{clipped[i]}, view_point{clipped[i + 1]}};
          auto const &plane{planes.emplace_back(depth_plane(triangle, view))};
          for(auto const &corner : triangle) {
            solid_vertex &added{result.polygons.emplace_back()};
            // Back into camera space, which the shader orients again.
            set(added.position, view_point{corner.x * orientation, corner.y, corner.z});
            std::ranges::copy(plane, added.plane);
            added.anchor = static_cast<float>(*anchor);
            added.bias = bias;
            added.colour = item.colour | above;
            added.shading = face;
          }
        }
        // A stippled face leaves gaps, which hide nothing.
        if(options.smooth && item.colour < 16) fringes.cover(corners, planes, static_cast<float>(*anchor));
      } else if constexpr(std::is_same_v<item_type, view_drawing::line>) {
        if(item.view != view_index) return;
        auto const anchor{anchored(item.surface_depth)};
        if(!anchor) return;
        view_point a{item.from.x * orientation, item.from.y, item.from.z};
        view_point b{item.to.x * orientation, item.to.y, item.to.z};
        draw_as(drawn_shape::line);
        stroke = true;
        if(!after_stroke) steps = stroke_steps;
        auto const stroke_bias{static_cast<float>(raise(painted + steps - 1))};
        if(!graphics::clip_stroke(view, a, b)) return;
        auto first{graphics::project(view, a)};
        auto last{graphics::project(view, b)};
        if(item.surface_depth) first.depth = last.depth = *anchor;
        double const maximum_width{std::max(graphics::detail_width(view, first.depth), graphics::detail_width(view, last.depth))};
        if(maximum_width <= 1.0) {
          // A thin stroke is the CPU renderer's walk, made here in double precision as the CPU makes it: a stroke clipped
          // at two opposite edges of the view spans a whole number of pixels, so every point of its walk falls on a
          // pixel's edge, where single precision would round the whole walk a step along.
          draw_as(drawn_shape::polygon);
          graphics::walk_thin_stroke(first, last, [&](int const x, int const y, double const reciprocal){
            if(!inside(x, y)) return;
            // The pixel as a square face at oriented depth 2, inside the clip volume, drawn at the walk's depth.
            for(auto const &[across, down] : std::array<std::pair<int, int>, 6>{{{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}}) {
              solid_vertex &added{result.polygons.emplace_back()};
              set(added.position, view_point{2.0 * orientation, (view.centre_x - (x + across)) * 2.0 / view.focal_x, (view.centre_y - (y + down)) * 2.0 / view.focal_y});
              added.anchor = static_cast<float>(reciprocal);
              added.bias = stroke_bias;
              added.colour = item.colour | above;
              added.shading = plain;
            }
          });
          if(options.smooth) fringes.stroke(first, last, maximum_width, {item.colour | above, plain, order});
          return;
        }
        // A wide stroke with no length is a detail point, which has no fringe.
        if(options.smooth && std::abs(last.x - first.x) + std::abs(last.y - first.y) >= 1e-8) {
          fringes.stroke(first, last, maximum_width, {item.colour | above, plain, order});
        }
        a.x *= orientation;
        b.x *= orientation;
        for(auto const &[end, side] : std::array<std::pair<float, float>, 6>{{{-1, -1}, {-1, 1}, {1, 1}, {-1, -1}, {1, 1}, {1, -1}}}) {
          line_vertex &added{result.lines.emplace_back()};
          set(added.position, end < 0 ? a : b);
          set(added.other, end < 0 ? b : a);
          added.corner[0] = end;
          added.corner[1] = side;
          added.anchor = static_cast<float>(*anchor);
          added.bias = stroke_bias;
          added.colour = item.colour | above;
          added.shading = plain;
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::point>) {
        if(item.view != view_index) return;
        draw_as(drawn_shape::point);
        if(!point_shows({item.position.x * orientation, item.position.y, item.position.z}, item.footprint_scale)) return;
        for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}}) {
          point_vertex &added{result.points.emplace_back()};
          set(added.position, item.position);
          added.corner[0] = x;
          added.corner[1] = y;
          added.footprint = static_cast<float>(item.footprint_scale);
          added.bias = bias;
          added.colour = item.colour | above;
          added.shading = plain;
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::disc> || std::is_same_v<item_type, view_drawing::ball>) {
        // A ball is a disc with no billboard depth, lit as a sphere by sun lighting.
        if(item.view != view_index) return;
        std::optional<double> anchor{0.0};
        if constexpr(std::is_same_v<item_type, view_drawing::disc>) anchor = anchored(item.surface_depth);
        if(!anchor) return;
        bool const sphere{std::is_same_v<item_type, view_drawing::ball> && light};
        draw_as(drawn_shape::disc);
        view_point const centre{item.centre.x * orientation, item.centre.y, item.centre.z};
        // A disc's fringe, which a ball takes lit at its centre, follows any disc that reaches the view and is over a
        // pixel's radius, as the CPU renderer's does, even where the disc itself lights no pixel.
        auto const reach{disc_reach(centre, item.diameter)};
        if(options.smooth && reach && reach->radius > 0.5) {
          auto projected{reach->centre};
          if(*anchor > 0) projected.depth = *anchor;
          uint32_t const fringe_shading{sphere ? shading(graphics::face_light(*light, view_point{view.rear ? 1.0 : -1.0, 0, 0}), hazed) : plain};
          fringes.disc(projected, reach->radius, {item.colour | above, fringe_shading, order});
        }
        if(!reach || !disc_shows(*reach)) return;
        for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}}) {
          disc_vertex &added{result.discs.emplace_back()};
          set(added.position, item.centre);
          added.corner[0] = x;
          added.corner[1] = y;
          added.diameter = static_cast<float>(item.diameter);
          added.anchor = static_cast<float>(*anchor);
          added.bias = bias;
          added.colour = item.colour | above;
          added.shading = plain;
          added.light[3] = 0;
          if(sphere) {
            added.light[0] = static_cast<float>(light->direction.x);
            added.light[1] = static_cast<float>(light->direction.y);
            added.light[2] = static_cast<float>(light->direction.z);
            added.light[3] = static_cast<float>(light->brightest);
            for(unsigned int channel{0}; channel != 3; ++channel) {
              added.ambient[channel] = static_cast<float>(light->ambient[channel]);
              added.diffuse[channel] = static_cast<float>(light->diffuse[channel]);
            }
          }
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::flat_point>) {
        if(item.view != view_index) return;
        draw_as(drawn_shape::star);
        result.stars.push_back({{static_cast<float>(item.position.x), static_cast<float>(item.position.y)}, item.colour | (above & ~0xffffu)});
      }
    }, command);
    if(!drawn) continue;
    bool const filled{result.size(*drawn) != before};
    bool const fringed{fringes.size() != fringes_before};
    if(!filled && !fringed) continue;
    if(options.glowing && glow != 0) result.glows = true;
    // Stars are drawn without depth, so take no part in paint order; nor do fringes, which leave depth as it was.
    if(*drawn != drawn_shape::star && filled) {
      painted += steps;
      after_stroke = stroke;
    }
    result.extend(*drawn, pass, before, order);
    if(options.smooth) ++order;
  }
  fringes.finish(pass);
}

void gather_vapour(graphics::prop_vapour_frame const &details, std::vector<vapour_vertex> &result) {
  /// The same corners serve every view, each orienting them for itself
  result.clear();
  result.reserve(details.triangles.size());
  for(auto const &corner : details.triangles) {
    bool const disc{corner.kind == graphics::prop_vapour_frame::part::disc};
    auto const &colour{disc ? details.disc : details.vapour};
    auto const &rim{disc ? details.tips : details.vapour};
    vapour_vertex &added{result.emplace_back()};
    set(added.position, corner.position);
    added.local[0] = static_cast<float>(corner.across);
    added.local[1] = static_cast<float>(corner.up);
    added.alpha = static_cast<float>(corner.alpha);
    added.colour[0] = colour.red;
    added.colour[1] = colour.green;
    added.colour[2] = colour.blue;
    added.rim[0] = rim.red;
    added.rim[1] = rim.green;
    added.rim[2] = rim.blue;
    added.kind = disc ? 0.0f : 1.0f;
  }
}

void gather_clouds(graphics::cloud_frame const &clouds, graphics::perspective_view const &view, maths::rotation const &rotation,
                   std::vector<cloud_vertex> &result) {
  gather_puffs(std::span{clouds.puffs}, clouds.fade_end, view, rotation, result, [](cloud_vertex &added, graphics::cloud_frame::puff const &puff){
    set(added.offset, puff.offset);
    added.shape[0] = static_cast<float>(puff.radius);
    added.shape[1] = static_cast<float>(puff.squash);
    added.shape[2] = static_cast<float>(puff.density);
    added.shape[3] = static_cast<float>(puff.seed);
    added.layer[0] = static_cast<float>(puff.base);
    added.layer[1] = static_cast<float>(puff.top);
  });
}

void gather_smoke(graphics::smoke_frame const &smoke, graphics::perspective_view const &view, maths::rotation const &rotation,
                  std::vector<smoke_vertex> &result) {
  gather_puffs(std::span{smoke.puffs}, smoke.fade_end, view, rotation, result, [](smoke_vertex &added, graphics::smoke_frame::puff const &puff){
    set(added.offset, puff.offset);
    added.shape[0] = static_cast<float>(puff.radius);
    added.shape[1] = static_cast<float>(puff.squash);
    added.shape[2] = static_cast<float>(puff.density);
    added.shape[3] = static_cast<float>(puff.seed);
    for(unsigned int channel{0}; channel != 3; ++channel) added.colour[channel] = static_cast<float>(puff.colour[channel]);
  });
}
} // namespace corncob::gpu
