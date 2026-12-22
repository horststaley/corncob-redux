#include "rdp_backend.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <variant>
#include <libdragon.h>
#include "graphics/depth_raster.h"

// The game's own RSP commands (rsp_corncob.S).
extern "C" {
DEFINE_RSP_UCODE(rsp_corncob);
}

namespace corncob::n64 {

namespace {

// The overlay's id, once registered, and its commands, as rsp_corncob.S lists them: a fan of n corners, up to its
// MAXIMUM_CORNERS, is command n - 3, then the primitive colour, a view, a model's turn, and a model's polygon of up to
// POLYGON_CORNERS corners, without an anchor and with one.
uint32_t corncob_overlay{0};
unsigned int constexpr most_fan_corners{10};
unsigned int constexpr prim_colour_command{most_fan_corners - 2};
unsigned int constexpr view_command{prim_colour_command + 1};
unsigned int constexpr turn_command{prim_colour_command + 2};
unsigned int constexpr turned_polygon_command{prim_colour_command + 3};
size_t constexpr turned_corners{8};
// The views the RSP turns models in, as many as rsp_corncob.S's VIEWS keeps and the polygon command's view bit names.
unsigned int constexpr turned_views{2};
// The RSP turns a model in a view only where every point of it is at least this deep, so that the reach of a corner's
// reciprocal depth stays within 15 bits and its depth well above the RDP's nearest, and no more than this many pixels
// across or down from the view's middle for each this deep, which keeps its corners well within the RDP's reach.
double constexpr turned_nearest{96};
double constexpr turned_spread{1000};

using graphics::clip_rectangle;
using graphics::perspective_view;
using graphics::view_drawing;
using graphics::view_point;

// The RDP's depth runs from 0, nearest, to 1, and the RSP sets a triangle up from 15 bits of it at each corner: a point
// at reciprocal depth r takes 1 - depth_reach * r, so that its steps are finest where the original's polygons meet.
// Corners may go below 0, to -0.5, which the RDP still clamps to 0 at a pixel; clipping at the view's edges keeps them
// that far only for what is nearer than 43 units (0.85 m).
float constexpr depth_reach{64};
float constexpr nearest_depth{-0.5f};
// Each step of paint order raises depth, so that later artwork in the same plane wins, as the CPU renderer's depth test
// lets it. The RDP keeps a pixel's depth to about a 2048th of its distance from 1, and compares a new pixel with that,
// so a step raises reciprocal depth by that part; and the RSP truncates each corner to a step of its own, so a step
// adds two of those too. The raise stays with the pixel, letting later artwork win over earlier as far behind it as the
// steps between them reach, at most half its depth again; the scene draws objects far to near, so later artwork is
// mostly nearer anyway.
float constexpr relative_step{1.0f / 2048};
float constexpr order_step{2.0f / 0x7fff};
unsigned int constexpr maximum_order{1024};

struct point {
  float x;
  float y;
  float depth;                                                                 // Reciprocal.
};

// A polygon's reciprocal depth over the frame, from its plane: across * x + down * y + base.
struct depth_plane {
  double across;
  double down;
  double base;
};

// For a disc of `sides` sides, 8 to 32, the cosine and sine of each side's end, the first side's start being angle 0:
// worked out the first time a disc of so many sides is drawn, as each disc worked them out before, so the same floats.
using disc_turn_table = std::array<std::array<float, 2>, 32>;
disc_turn_table const &disc_turns(int const sides) {
  static std::array<disc_turn_table, 33> tables{};
  static std::array<bool, 33> made{};
  auto &table{tables[static_cast<size_t>(sides)]};
  if(!made[static_cast<size_t>(sides)]) {
    for(int side{1}; side <= sides; ++side) {
      float const angle{static_cast<float>(side) * 6.2831853f / static_cast<float>(sides)};
      table[static_cast<size_t>(side - 1)] = {std::cos(angle), std::sin(angle)};
    }
    made[static_cast<size_t>(sides)] = true;
  }
  return table;
}

color_t shown(render::rgba_pixel const &colour, uint8_t const alpha = 255) {
  return RGBA32(colour.red, colour.green, colour.blue, alpha);
}

// One frame's recording drawn, command by command, in the RDP's standard mode with a flat colour.
class frame_drawer {
private:
  graphics::world_frame const &frame;
  view_drawing const &drawing;
  unsigned int &polygons;
  unsigned int view_index{~0u};
  unsigned int scissor_view{~0u};                                              // The view the RDP's scissor is set to.
  perspective_view const *view{nullptr};                                      // The current view, among the frame's.
  double inverse_focal_x{0};
  double inverse_focal_y{0};
  std::vector<std::array<double, 2>> inverse_focals;                           // Each view's, worked out once a frame.
  int colour{-1};
  bool stippled{false};
  bool depth_on{false};
  std::vector<unsigned int> orders;                                            // Each view's, which never overlap.
  std::vector<view_point> clipped;
  std::vector<view_point> spare;
  std::vector<view_point> model_corners;                                       // A model polygon's, turned by the processor.
  // How the model whose polygons come next is drawn in each view: not at all, turned and projected by the RSP, or by the
  // processor, as other polygons are.
  enum class model_place : uint8_t {outside, turned, processor};
  std::vector<model_place> model_views;
  view_drawing::model_transform const *model{nullptr};
  int model_shift{0};                                                          // Its turn's bits below the point.
  bool model_sent{false};                                                      // Whether the RSP has its turn yet.
  // Each view's clipping planes at its sides, as inside() takes them, and the lengths of their normals.
  struct sides {
    double left, right, top, bottom;
    double left_length, right_length, top_length, bottom_length;
  };
  std::vector<sides> view_sides;
  // A triangle's corner as the RDP takes it: on a quarter pixel, at a depth, and as rdpq_triangle hands it to the RSP.
  struct corner {
    float shown[3];
    std::array<uint32_t, 2> handed;
  };
  std::vector<corner> fan_corners;                                             // A polygon's, for its fan.
  // Whether a triangle drawn through rdpq has marked the RDP's pipeline in use since the last change of mode, so that
  // rdpq's next change waits for it: until then, triangles may be handed to the RSP directly. Cleared when in doubt.
  bool pipe_in_use{false};

  // The scissor follows the view only once something is drawn in it: the views take turns, shape by shape, and most of
  // what one view is given lies outside it.
  void use_view(unsigned int const index) {
    if(index == view_index) return;
    view_index = index;
    view = &frame.views[index];
    inverse_focal_x = inverse_focals[index][0];
    inverse_focal_y = inverse_focals[index][1];
  }
  // A stippled colour, above 15, lights each pixel it reaches by chance, half of them, as the CPU's random stream does:
  // the RDP compares the colour's alpha, a half, with noise.
  void use_colour(uint8_t const index) {
    if(scissor_view != view_index) {
      scissor_view = view_index;
      rdpq_set_scissor(view->bounds.left, view->bounds.top, view->bounds.right, view->bounds.bottom);
      pipe_in_use = false;
    }
    if(index == colour) return;
    colour = index;
    bool const stipple{index > 15};
    if(stipple != stippled) {
      stippled = stipple;
      rdpq_mode_alphacompare(stipple ? -1 : 0);
      pipe_in_use = false;
    }
    rspq_write(corncob_overlay, prim_colour_command, 0, color_to_packed32(shown(frame.colours[index & 15u], stipple ? 128 : 255)));
  }
  void use_depth(bool const on) {
    if(on == depth_on) return;
    depth_on = on;
    rdpq_mode_zbuf(on, on);
    pipe_in_use = false;
  }
  // How the current shape's place in the paint order raises its depths: a scale for depth_reach, and a step.
  struct order_raise {
    float scale;
    float step;
  };
  order_raise raise() const {
    float const steps{static_cast<float>(std::min(orders[view_index], maximum_order))};
    return {1.0f + steps * relative_step, steps * order_step};
  }
  // A point's depth for the RDP, raised by its shape's place in the paint order.
  static float rdp_depth(double const reciprocal, order_raise const &raised) {
    float const depth{1.0f - depth_reach * static_cast<float>(reciprocal) * raised.scale - raised.step};
    return std::clamp(depth, nearest_depth, 1.0f);
  }
  // A rear view reverses depth, keeping the aircraft's left on the screen's left.
  view_point orient(view_point const &source) const {
    view_point point{source};
    if(view->rear) point.x = -point.x;
    return point;
  }
  // Distance inside clipping plane `index`: the near plane, then the view's edges widened by margin pixels, in camera
  // space before dividing, as the CPU renderer clips. Clipping at the edges keeps every corner in sight, so that its
  // depth is one the RDP can hold.
  double inside(view_point const &p, unsigned int const index, double const margin = 0) const {
    switch(index) {
    case 0:
      return p.x - 1.0;
    case 1:
      return (view->centre_x - view->bounds.left + margin) * p.x - view->focal_x * p.y;
    case 2:
      return (view->bounds.right + margin - view->centre_x) * p.x + view->focal_x * p.y;
    case 3:
      return (view->centre_y - view->bounds.top + margin) * p.x - view->focal_y * p.z;
    default:
      return (view->bounds.bottom + margin - view->centre_y) * p.x + view->focal_y * p.z;
    }
  }
  point project(view_point const &p) const {
    double const reciprocal{1.0 / p.x};
    return {static_cast<float>(view->centre_x - p.y * view->focal_x * reciprocal), static_cast<float>(view->centre_y - p.z * view->focal_y * reciprocal),
            static_cast<float>(reciprocal)};
  }
  // Without antialiasing the RDP lights a pixel whose top-left corner a triangle covers, and the CPU renderer one whose
  // middle it covers, so a triangle moves half a pixel up and left. The RDP places corners on quarter pixels, so each
  // goes to the nearest, where the RSP would move it up and left; and a polygon's corner takes its plane's depth where
  // it lands, so that triangles in one plane agree on it, where nearby depth changes by many of paint order's steps in
  // a quarter pixel down the frame.
  static corner corner_of(point const &p, depth_plane const *const plane, order_raise const &raised) {
    // The nearest quarter pixel half a pixel up or left, in quarters, by truncating what is positive for any coordinate
    // the views reach: a call to floor costs more.
    auto quarters{[](float const coordinate){return static_cast<int>(coordinate * 4.0f + (0.5f - 2.0f + 1024.0f)) - 1024;}};
    int const x{quarters(p.x)};
    int const y{quarters(p.y)};
    corner result;
    auto &shown{result.shown};
    shown[0] = static_cast<float>(x) * 0.25f;
    shown[1] = static_cast<float>(y) * 0.25f;
    shown[2] = rdp_depth(plane ? plane->across * (shown[0] + 0.5) + plane->down * (shown[1] + 0.5) + plane->base : p.depth, raised);
    // Quarter pixels, and 15 bits of depth.
    auto const z{static_cast<int16_t>(shown[2] * 0x7fff)};
    result.handed = {uint32_t{static_cast<uint16_t>(x)} << 16 | static_cast<uint16_t>(y), uint32_t{static_cast<uint16_t>(z)} << 16};
    return result;
  }
  // The fan of triangles (0, from, from + 1), (0, from + 1, from + 2), and so on to the last corner, handed to the RSP in
  // commands of the game's overlay, of at most most_fan_corners corners each.
  static void hand_fan(corner const *const fan, size_t from, size_t const count) {
    while(from + 1 < count) {
      size_t const end{std::min(count, from + most_fan_corners - 1)};
      size_t const size{3 + 2 * (end - from)};
      if(rspq_cur_pointer > rspq_cur_sentinel - size) rspq_next_buffer();
      volatile uint32_t *const command{rspq_cur_pointer};
      volatile uint32_t *word{command + 1};
      auto hand{[&](corner const &c){
        word[0] = c.handed[0];
        word[1] = c.handed[1];
        word += 2;
      }};
      hand(fan[0]);
      for(size_t n{from}; n != end; ++n) hand(fan[n]);
      rspq_cur_pointer = word;
      // The command's first word last, as rspq_write_end writes it: the RSP takes the command once it is there.
      *command = corncob_overlay + (static_cast<uint32_t>(end - from - 2) << 24);
      from = end - 1;
    }
  }
  // A polygon's triangles, as a fan from its first corner.
  void fan(corner const *const corners, size_t const count) {
    if(pipe_in_use) {
      hand_fan(corners, 1, count);
      return;
    }
    // After a change of mode, the first triangle through rdpq, which marks the pipeline in use.
    rdpq_triangle(&TRIFMT_ZBUF, corners[0].shown, corners[1].shown, corners[2].shown);
    pipe_in_use = true;
    hand_fan(corners, 2, count);
  }
  void triangle(corner const &a, corner const &b, corner const &c) {
    corner const corners[]{a, b, c};
    fan(corners, 3);
  }
  void triangle(point const &a, point const &b, point const &c, depth_plane const *const plane = nullptr) {
    auto const raised{raise()};
    triangle(corner_of(a, plane, raised), corner_of(b, plane, raised), corner_of(c, plane, raised));
  }
  // Columns [left, right) and rows [top, bottom) of the frame at one depth, as two triangles.
  void square(float const left, float const top, float const right, float const bottom, float const reciprocal) {
    auto const raised{raise()};
    corner const corners[]{corner_of({left, top, reciprocal}, nullptr, raised), corner_of({right, top, reciprocal}, nullptr, raised),
                           corner_of({right, bottom, reciprocal}, nullptr, raised), corner_of({left, bottom, reciprocal}, nullptr, raised)};
    fan(corners, 4);
  }

  void background(perspective_view const &shown_view) {
    /// scene_renderer::background's split of each row at the horizon, which is a straight line across the view
    auto const &rotation{frame.rotation};
    auto const &bounds{shown_view.bounds};
    double const direction{shown_view.rear ? -1.0 : 1.0};
    double const horizontal{-rotation.rows[1].z * shown_view.focal_y};
    // Row y's height above the horizon, at its left edge, is base - across * y.
    double const base{rotation.rows[0].z * shown_view.focal_x * shown_view.focal_y * direction + rotation.rows[2].z * shown_view.centre_y * shown_view.focal_x
      + horizontal * (bounds.left - shown_view.centre_x)};
    double const across{rotation.rows[2].z * shown_view.focal_x};
    auto fill{[&](double const left, double const top, double const right, double const bottom, uint8_t const index){
      if(left >= right || top >= bottom) return;
      use_colour(index);
      rdpq_fill_rectangle(left, top, right, bottom);
      pipe_in_use = false;
    }};
    if(horizontal == 0) {
      // Rows at or above the horizon are sky: base - across * y >= 0.
      if(across == 0) {
        fill(bounds.left, bounds.top, bounds.right, bounds.bottom, base >= 0 ? 11 : 2);
        return;
      }
      double const split{base / across};
      if(across < 0) {
        fill(bounds.left, bounds.top, bounds.right, std::clamp(std::ceil(split), double(bounds.top), double(bounds.bottom)), 2);
        fill(bounds.left, std::clamp(std::ceil(split), double(bounds.top), double(bounds.bottom)), bounds.right, bounds.bottom, 11);
      } else {
        double const last_sky{std::clamp(std::floor(split) + 1, double(bounds.top), double(bounds.bottom))};
        fill(bounds.left, bounds.top, bounds.right, last_sky, 11);
        fill(bounds.left, last_sky, bounds.right, bounds.bottom, 2);
      }
      return;
    }
    // Columns left of the crossing take one colour and the rest the other: the crossing is left - height / horizontal,
    // a straight line down the rows, at each row's top edge. The triangles sample each pixel's middle, half a pixel on.
    uint8_t const left_colour{static_cast<uint8_t>(horizontal > 0 ? 2 : 11)};
    uint8_t const right_colour{static_cast<uint8_t>(horizontal > 0 ? 11 : 2)};
    fill(bounds.left, bounds.top, bounds.right, bounds.bottom, right_colour);
    auto crossing{[&](double const y){return bounds.left - (base - across * (y - 0.5)) / horizontal + 0.5;}};
    // The part of the view left of the crossing: the view's rectangle cut by that line, whichever edges it crosses, with
    // its corners inside the view. (A nearly level horizon crosses the rows thousands of pixels away, beyond the RSP's
    // 16-bit corners.)
    using view_corner = std::array<double, 2>;
    std::array<view_corner, 4> const view_corners{{{double(bounds.left), double(bounds.top)}, {double(bounds.right), double(bounds.top)},
                                                    {double(bounds.right), double(bounds.bottom)}, {double(bounds.left), double(bounds.bottom)}}};
    std::array<view_corner, 5> part{};
    size_t count{0};
    for(size_t i{0}; i != view_corners.size(); ++i) {
      auto const &a{view_corners[i]};
      auto const &b{view_corners[(i + 1) % view_corners.size()]};
      // How far each corner is left of the crossing, along its row.
      double const da{crossing(a[1]) - a[0]};
      double const db{crossing(b[1]) - b[0]};
      if(da >= 0) part[count++] = a;
      if((da >= 0) != (db >= 0)) {
        double const t{da / (da - db)};
        part[count++] = {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
      }
    }
    if(count < 3) return;
    use_colour(left_colour);
    point const first{static_cast<float>(part[0][0]), static_cast<float>(part[0][1]), 0};
    for(size_t i{1}; i + 1 < count; ++i) {
      triangle(first, {static_cast<float>(part[i][0]), static_cast<float>(part[i][1]), 0}, {static_cast<float>(part[i + 1][0]), static_cast<float>(part[i + 1][1]), 0});
    }
  }

  // The plane through a polygon's corners, in camera space, as reciprocal depth over the frame: its normal is across
  // its diagonals, or two sides of a triangle. None for a polygon seen edge on, or one that animation has bent out of
  // a plane, whose triangles each take their own.
  std::optional<depth_plane> plane_of(std::span<view_point const> const corners) const {
    size_t const count{corners.size()};
    if(count < 3) return std::nullopt;
    auto const &first{corners[0]};
    auto const &second{corners[count == 3 ? 1 : count / 4]};
    auto const &third{corners[count == 3 ? 2 : count / 2]};
    auto const &fourth{corners[count == 3 ? 0 : count * 3 / 4]};
    double const ux{third.x - first.x}, uy{third.y - first.y}, uz{third.z - first.z};
    double const vx{fourth.x - second.x}, vy{fourth.y - second.y}, vz{fourth.z - second.z};
    double const nx{uy * vz - uz * vy}, ny{uz * vx - ux * vz}, nz{ux * vy - uy * vx};
    double const distance{nx * first.x + ny * first.y + nz * first.z};
    double const normal{nx * nx + ny * ny + nz * nz};
    if(!(distance * distance > 1e-18 * normal * first.length_sq())) return std::nullopt;
    if(count > 3) {
      auto const bent{[&](view_point const &corner){
        double const off{nx * corner.x + ny * corner.y + nz * corner.z - distance};
        return off * off > 1e-10 * normal * corner.length_sq();
      }};
      // A quad's diagonals lie in the plane, so its fourth corner is off it by as much as its second.
      if(count == 4 ? bent(second) : std::ranges::any_of(corners, bent)) return std::nullopt;
    }
    // A pixel at (x, y) looks along (1, (centre_x - x) / focal_x, (centre_y - y) / focal_y) times its depth.
    double const inverse{1.0 / distance};
    double const across{-ny * inverse * inverse_focal_x};
    double const down{-nz * inverse * inverse_focal_y};
    return depth_plane{across, down, nx * inverse - across * view->centre_x - down * view->centre_y};
  }

  void polygon(view_drawing::polygon const &shape) {
    ++polygons;
    polygon(drawing.outline(shape), shape.colour, shape.surface_depth);
  }
  // A model's polygon, unless its model lies wholly outside the view.
  void model_polygon(view_drawing::model_polygon const &shape) {
    ++polygons;
    auto const placed{model_views[shape.view]};
    if(placed == model_place::outside || shape.count < 3) return;
    if(placed == model_place::turned && shape.count + (shape.anchor ? 1 : 0) <= turned_corners) {
      turned_polygon(shape);
      return;
    }
    std::optional<double> surface_depth;
    drawing.outline(shape, model_corners, surface_depth);
    polygon(model_corners, shape.colour, surface_depth);
  }
  void polygon(std::span<view_point const> const vertices, uint8_t const colour, std::optional<double> const &surface_depth) {
    double anchor{0};
    if(surface_depth) {
      anchor = view->rear ? -*surface_depth : *surface_depth;
      if(anchor < 1.0) return;
    }
    clipped.clear();
    for(auto const &vertex : vertices) clipped.push_back(orient(vertex));
    // Wholly outside one of the planes, it leaves nothing to draw, and needs no plane of its own.
    for(unsigned int plane{0}; plane != 5; ++plane) {
      if(std::ranges::none_of(clipped, [&](view_point const &p){return inside(p, plane) >= 0;})) return;
    }
    auto const surface{surface_depth ? depth_plane{0, 0, 1.0 / anchor} : plane_of(clipped)};
    for(unsigned int plane{0}; plane != 5 && clipped.size() >= 3; ++plane) {
      if(std::ranges::all_of(clipped, [&](view_point const &p){return inside(p, plane) >= 0;})) continue;
      spare.clear();
      for(size_t n{0}; n != clipped.size(); ++n) {
        auto const &a{clipped[n]};
        auto const &b{clipped[(n + 1) % clipped.size()]};
        double const da{inside(a, plane)};
        double const db{inside(b, plane)};
        if(da >= 0) spare.push_back(a);
        if((da >= 0) != (db >= 0)) spare.push_back(a + (b - a) * (da / (da - db)));
      }
      std::swap(clipped, spare);
    }
    if(clipped.size() < 3) return;
    use_colour(colour);
    auto vertex{[&](view_point const &p){
      auto result{project(p)};
      if(surface_depth) result.depth = static_cast<float>(1.0 / anchor);
      return result;
    }};
    if(surface) {
      // In one plane, each corner is the same for every triangle of the fan.
      auto const raised{raise()};
      fan_corners.clear();
      for(auto const &p : clipped) fan_corners.push_back(corner_of(vertex(p), &*surface, raised));
      fan(fan_corners.data(), fan_corners.size());
      ++orders[view_index];
      return;
    }
    point const first{vertex(clipped.front())};
    point previous{vertex(clipped[1])};
    for(size_t i{2}; i < clipped.size(); ++i) {
      point const next{vertex(clipped[i])};
      // Without one plane, each triangle of the fan takes its own, as the CPU renderer interpolates each across its own
      // corners; or, seen edge on, its corners' own depths.
      std::array<view_point, 3> const corners{view_point{clipped.front()}, view_point{clipped[i - 1]}, view_point{clipped[i]}};
      auto const own{plane_of(corners)};
      triangle(first, previous, next, own ? &*own : nullptr);
      previous = next;
    }
    ++orders[view_index];
  }

  // A stroke from first to last on the frame, width pixels across its major axis: a ribbon over the pixels the CPU's
  // walk lights, a row (or column) for each column (or row) from the first's to the last's.
  void stroke(point first, point last, float const width) {
    float const dx{last.x - first.x};
    float const dy{last.y - first.y};
    bool const across{std::abs(dx) >= std::abs(dy)};
    if(across ? first.x > last.x : first.y > last.y) std::swap(first, last);
    float const run{across ? last.x - first.x : last.y - first.y};
    float const rise{across ? last.y - first.y : last.x - first.x};
    float const start{std::floor(across ? first.x : first.y)};
    float const end{std::floor(across ? last.x : last.y) + 1};
    float const slope{run > 0 ? rise / run : 0};
    float const gradient{run > 0 ? (last.depth - first.depth) / run : 0};
    // The walk lights the pixel each of its points falls in: across the stroke, the pixel whose middle lies within half a
    // pixel of the line.
    auto along{[&](float const at, float const side){
      float const from{at - (across ? first.x : first.y)};
      float const off{(across ? first.y : first.x) + slope * from + side};
      float const reciprocal{first.depth + gradient * std::clamp(from, 0.0f, run)};
      return across ? point{at, off, reciprocal} : point{off, at, reciprocal};
    }};
    float const half{width * 0.5f};
    point const a{along(start, -half)};
    point const b{along(end, -half)};
    point const c{along(end, half)};
    point const d{along(start, half)};
    auto const raised{raise()};
    corner const corners[]{corner_of(a, nullptr, raised), corner_of(b, nullptr, raised), corner_of(c, nullptr, raised), corner_of(d, nullptr, raised)};
    fan(corners, 4);
  }

  void line(view_drawing::line const &shape) {
    double anchor{0};
    if(shape.surface_depth) {
      anchor = view->rear ? -*shape.surface_depth : *shape.surface_depth;
      if(anchor < 1.0) return;
    }
    auto a{orient(shape.from)};
    auto b{orient(shape.to)};
    double const margin{std::max(1.0, view->pixel_scale) * 0.5};
    for(unsigned int plane{0}; plane != 5; ++plane) {
      double const extra{plane == 0 ? 0.0 : margin};
      double const da{inside(a, plane, extra)};
      double const db{inside(b, plane, extra)};
      if(da < 0 && db < 0) return;
      if(da < 0) {
        a += (b - a) * (da / (da - db));
      } else if(db < 0) {
        b = a + (b - a) * (da / (da - db));
      }
    }
    auto first{project(a)};
    auto last{project(b)};
    if(shape.surface_depth) first.depth = last.depth = static_cast<float>(1.0 / anchor);
    use_colour(shape.colour);
    // Ends that land on one point are one point, as near as the nearer: the processor lights both and the nearer wins.
    bool const point{std::abs(last.x - first.x) + std::abs(last.y - first.y) < 1e-8};
    if(point) first.depth = last.depth = std::max(first.depth, last.depth);
    double const width{std::max(graphics::detail_width(*view, first.depth), graphics::detail_width(*view, last.depth))};
    if(width > 1.0 && point) {
      detail_square(first.x, first.y, first.depth, rounded(width));
    } else {
      stroke(first, last, static_cast<float>(std::max(1.0, width)));
    }
    ++orders[view_index];
  }

  // A width of a pixel or more to the nearest whole number, halves up, as std::lround gives it: its fraction is exact.
  static int rounded(double const width) {
    int const whole{static_cast<int>(width)};
    return whole + (width - whole >= 0.5 ? 1 : 0);
  }
  // A square of size pixels whose top-left is size / 2 up and left of the pixel the point falls in.
  void detail_square(float const x, float const y, float const reciprocal, int const size) {
    float const left{std::floor(x) - static_cast<float>(size / 2)};
    float const top{std::floor(y) - static_cast<float>(size / 2)};
    square(left, top, left + static_cast<float>(size), top + static_cast<float>(size), reciprocal);
  }

  void detail(view_drawing::point const &shape) {
    auto const centre{orient(shape.position)};
    if(centre.x < 1.0) return;
    auto const p{project(centre)};
    double const margin{std::max(1.0, view->pixel_scale)};
    auto const &bounds{view->bounds};
    if(p.x + margin < bounds.left || p.x - margin >= bounds.right || p.y + margin < bounds.top || p.y - margin >= bounds.bottom) return;
    use_colour(shape.colour);
    detail_square(p.x, p.y, p.depth, rounded(graphics::detail_width(*view, p.depth, shape.footprint_scale)));
    ++orders[view_index];
  }

  // A disc of a diameter at its centre's depth, or the anchor's: the pixels whose middles it covers.
  void disc(view_point const &centre_point, double const diameter, uint8_t const index, std::optional<double> const &surface_depth) {
    double anchor{0};
    if(surface_depth) {
      anchor = view->rear ? -*surface_depth : *surface_depth;
      if(anchor < 1.0) return;
    }
    auto const centre{orient(centre_point)};
    if(centre.x < 1.0) return;
    auto p{project(centre)};
    if(surface_depth) p.depth = static_cast<float>(1.0 / anchor);
    double const radius{graphics::disc_radius(*view, centre.x, diameter)};
    auto const &bounds{view->bounds};
    if(p.x + radius < bounds.left || p.x - radius >= bounds.right || p.y + radius < bounds.top || p.y - radius >= bounds.bottom) return;
    use_colour(index);
    if(radius <= 0.5) {
      float const x{static_cast<float>(static_cast<int>(p.x))};
      float const y{static_cast<float>(static_cast<int>(p.y))};
      square(x, y, x + 1, y + 1, p.depth);
    } else if(radius > 16) {
      // A large disc, row by row within the view, as the processor lights it: a fan's corners could lie thousands of
      // pixels out, beyond the RSP's 16-bit corners, and its sides would stray from the circle by more than a pixel.
      int const top{static_cast<int>(std::floor(std::max<double>(bounds.top, p.y - radius)))};
      int const bottom{static_cast<int>(std::ceil(std::min<double>(bounds.bottom, p.y + radius)))};
      for(int y{top}; y < bottom; ++y) {
        double const down{y + 0.5 - p.y};
        double const squared{radius * radius - down * down};
        if(squared < 0) continue;
        double const half{std::sqrt(squared)};
        // The columns whose middles are within half of the centre.
        double const left{std::max<double>(bounds.left, std::ceil(p.x - half - 0.5))};
        double const right{std::min<double>(bounds.right, std::floor(p.x + half - 0.5) + 1)};
        if(left < right) square(static_cast<float>(left), static_cast<float>(y), static_cast<float>(right), static_cast<float>(y + 1), p.depth);
      }
    } else {
      // The triangles (centre, a side's start, its end) round the disc are a fan from the centre over the sides' ends,
      // each corner worked out once.
      int const sides{std::clamp(static_cast<int>(radius * 2) + 6, 8, 32)};
      float const r{static_cast<float>(radius)};
      auto const &turns{disc_turns(sides)};
      auto const raised{raise()};
      fan_corners.clear();
      fan_corners.push_back(corner_of(p, nullptr, raised));
      fan_corners.push_back(corner_of({p.x + r, p.y, p.depth}, nullptr, raised));
      for(int side{1}; side <= sides; ++side) {
        auto const &turn{turns[static_cast<size_t>(side - 1)]};
        fan_corners.push_back(corner_of({p.x + r * turn[0], p.y + r * turn[1], p.depth}, nullptr, raised));
      }
      fan(fan_corners.data(), fan_corners.size());
    }
    ++orders[view_index];
  }

  // A flat overlay pixel, such as a star: its colour, with no depth test and no depth.
  void star(view_drawing::flat_point const &shape) {
    auto const &bounds{view->bounds};
    auto const &position{shape.position};
    if(position.x < bounds.left || position.x >= bounds.right || position.y < bounds.top || position.y >= bounds.bottom) return;
    use_depth(false);
    use_colour(shape.colour & 15u);
    square(static_cast<float>(position.x), static_cast<float>(position.y), static_cast<float>(position.x + 1), static_cast<float>(position.y + 1), 0);
    use_depth(true);
  }

  // Where a model's points can be in each view: the sphere round them, of its reach's length about its origin, and so
  // a little more, for rounding and a turn's rows a little longer than one. Outside one of a view's clipping planes, none
  // of its polygons has a corner inside the plane, and none is drawn. Wholly deep enough and near enough the middle, the
  // RSP turns and projects its polygons, with no clipping, keeping its points in 32 bits with as many below the point
  // as leave a bit to spare, at most 14.
  void place_model(view_drawing::model_transform const &place) {
    model = &place;
    model_sent = false;
    auto const &reach{place.reach};
    double const radius{std::sqrt(double(reach[0]) * reach[0] + double(reach[1]) * reach[1] + double(reach[2]) * reach[2]) * (1 + 1.0 / 1024) + 1};
    double const farthest{std::max({std::abs(place.origin.x), std::abs(place.origin.y), std::abs(place.origin.z)}) + radius};
    // The most bits that keep the farthest point below 2^30, and the nearest depth that keeps a depth's high half at
    // least 4, 2^18 with them.
    int &shift{model_shift};
    shift = 14;
    double limit{0x1p16};
    while(shift > 0 && farthest >= limit) {
      --shift;
      limit *= 2;
    }
    double const least{limit * 0x1p-12};
    for(unsigned int index{0}; index != frame.views.size(); ++index) {
      auto const &shown{frame.views[index]};
      auto const &sides{view_sides[index]};
      double const x{shown.rear ? -place.origin.x : place.origin.x};
      double const y{shown.focal_x * place.origin.y};
      double const z{shown.focal_y * place.origin.z};
      bool const outside{x + radius < 1.0 || sides.left * x - y + sides.left_length * radius < 0 || sides.right * x + y + sides.right_length * radius < 0
                         || sides.top * x - z + sides.top_length * radius < 0 || sides.bottom * x + z + sides.bottom_length * radius < 0};
      // The RSP needs each depth's high half at least 4.
      double const nearest{x - radius};
      bool const turned{index < turned_views && farthest < limit && nearest >= turned_nearest && nearest >= least
                        && (std::abs(place.origin.y) + radius) * shown.focal_x <= turned_spread * nearest
                        && (std::abs(place.origin.z) + radius) * shown.focal_y <= turned_spread * nearest};
      model_views[index] = outside ? model_place::outside : turned ? model_place::turned : model_place::processor;
    }
  }

  // A view's scales, middle and edges, as rsp_corncob.S's VIEWS keeps them.
  void send_view(unsigned int const index) {
    auto const &shown{frame.views[index]};
    std::array<int32_t, 4> const values{static_cast<int32_t>(std::lround(-4 * shown.focal_x * 0x10000)), static_cast<int32_t>(std::lround(-4 * shown.focal_y * 0x10000)),
                                        static_cast<int32_t>(std::lround((4 * shown.centre_x - 1.5) * 0x10000)),
                                        static_cast<int32_t>(std::lround((4 * shown.centre_y - 1.5) * 0x10000))};
    std::array<uint16_t, 12> halves{};
    for(size_t lane{0}; lane != values.size(); ++lane) {
      halves[lane] = static_cast<uint16_t>(static_cast<uint32_t>(values[lane]) >> 16);
      halves[4 + lane] = static_cast<uint16_t>(values[lane]);
    }
    auto const &bounds{shown.bounds};
    halves[8] = static_cast<uint16_t>(4 * bounds.left - 2);
    halves[9] = static_cast<uint16_t>(4 * bounds.right);
    halves[10] = static_cast<uint16_t>(4 * bounds.top - 2);
    halves[11] = static_cast<uint16_t>(4 * bounds.bottom);
    hand_halves(view_command, index, halves);
  }
  // A command of the overlay's, written as hand_fan writes its own: these 16-bit halves, two to a word, after the first.
  static void hand_halves(unsigned int const id, uint32_t const low, std::span<uint16_t const> const halves) {
    size_t const size{1 + halves.size() / 2};
    if(rspq_cur_pointer > rspq_cur_sentinel - size) rspq_next_buffer();
    volatile uint32_t *const command{rspq_cur_pointer};
    for(size_t word{0}; word != halves.size() / 2; ++word) command[1 + word] = uint32_t{halves[2 * word]} << 16 | halves[2 * word + 1];
    rspq_cur_pointer = command + size;
    *command = corncob_overlay + (id << 24) + low;
  }
  // The model's turn and place, as rsp_corncob.S's TURN keeps them: each coefficient of the turn, times 2^-15, and the
  // place, with model_shift bits below the point, in 16.16 for the RSP's products with 16-bit coordinates.
  void send_turn() {
    auto const &rows{model->matrix.rows};
    double const scale{std::ldexp(1.0, model_shift)};
    std::array<int32_t, 12> values{};
    for(size_t row{0}; row != 3; ++row) {
      values[row * 4] = rows[row].x * (int32_t{2} << model_shift);
      values[row * 4 + 1] = rows[row].y * (int32_t{2} << model_shift);
      values[row * 4 + 2] = rows[row].z * (int32_t{2} << model_shift);
      values[row * 4 + 3] = static_cast<int32_t>(std::lround(model->origin[static_cast<unsigned int>(row)] * scale));
    }
    std::array<uint16_t, 24> halves{};
    auto split{[&](size_t const from, size_t const count, size_t const to){
      for(size_t lane{0}; lane != count; ++lane) {
        auto const value{static_cast<uint32_t>(values[from + lane])};
        halves[to + lane] = static_cast<uint16_t>(value >> 16);
        halves[to + count + lane] = static_cast<uint16_t>(value);
      }
    }};
    split(0, 8, 0);
    split(8, 4, 16);
    hand_halves(turn_command, 0, halves);
  }

  // A model's polygon, turned, projected and drawn by the RSP.
  void turned_polygon(view_drawing::model_polygon const &shape) {
    use_colour(shape.colour);
    if(!pipe_in_use) {
      // A triangle through rdpq, of no size, to mark the RDP's pipeline in use.
      float const nowhere[3]{0, 0, 1};
      rdpq_triangle(&TRIFMT_ZBUF, nowhere, nowhere, nowhere);
      pipe_in_use = true;
    }
    if(!model_sent) {
      send_turn();
      model_sent = true;
    }
    unsigned int const steps{std::min(orders[view_index], maximum_order)};
    ++orders[view_index];
    // The reach of reciprocal depth, 64 * 0x7fff times the paint order's scale over 2^32, by the turn's bits, in 16.16.
    static_assert(depth_reach == 64 && relative_step == 1.0f / 2048 && order_step == 2.0f / 0x7fff, "raise() and rdp_depth() as the RSP takes them");
    auto const reach{static_cast<uint32_t>((int64_t{0x7fff} * (2048 + steps) << model_shift) >> 21)};
    auto const depth{static_cast<uint16_t>(0x7fff - 2 * steps)};
    // The RSP reads the corners from memory, as they are.
    data_cache_hit_writeback(shape.corners, shape.count * sizeof(*shape.corners));
    std::array<uint16_t, 8> halves{static_cast<uint16_t>(reach >> 16), static_cast<uint16_t>(reach)};
    auto const address{PhysicalAddr(shape.corners)};
    halves[2] = static_cast<uint16_t>(address >> 16);
    halves[3] = static_cast<uint16_t>(address);
    size_t used{4};
    if(shape.anchor) {
      for(unsigned int axis{0}; axis != 3; ++axis) halves[4 + axis] = static_cast<uint16_t>((*shape.anchor)[axis]);
      used = 8;
    }
    hand_halves(turned_polygon_command + (shape.anchor ? 1u : 0u), (static_cast<uint32_t>(shape.count) << 20) + (shape.view << 19)
                + (view->rear ? 1u << 17 : 0u) + depth, std::span{halves.data(), used});
  }

  void clear_depth() {
    rdpq_set_scissor(0, 0, frame.size.width, frame.size.height);
    view_index = scissor_view = ~0u;
    rdpq_clear_z(ZBUF_MAX);
    pipe_in_use = false;
    std::ranges::fill(orders, 0u);
  }

public:
  frame_drawer(graphics::world_frame const &frame, view_drawing const &drawing, unsigned int &polygons) : frame{frame}, drawing{drawing}, polygons{polygons} {}

  // A command of the recording.
  void draw(view_drawing::command const &command) {
    std::visit([&](auto const &shape){
      using command_type = std::remove_cvref_t<decltype(shape)>;
      if constexpr(std::is_same_v<command_type, view_drawing::model_transform>) {
        place_model(shape);
      } else if constexpr(std::is_same_v<command_type, view_drawing::clear_depth>) {
        clear_depth();
      } else if constexpr(requires {shape.view;}) {
        use_view(shape.view);
        if constexpr(std::is_same_v<command_type, view_drawing::polygon>) {
          polygon(shape);
        } else if constexpr(std::is_same_v<command_type, view_drawing::line>) {
          line(shape);
        } else if constexpr(std::is_same_v<command_type, view_drawing::point>) {
          detail(shape);
        } else if constexpr(std::is_same_v<command_type, view_drawing::disc>) {
          disc(shape.centre, shape.diameter, shape.colour, shape.surface_depth);
        } else if constexpr(std::is_same_v<command_type, view_drawing::ball>) {
          // Unlit in the palette's colours, a ball is a disc.
          disc(shape.centre, shape.diameter, shape.colour, std::nullopt);
        } else if constexpr(std::is_same_v<command_type, view_drawing::flat_point>) {
          star(shape);
        } else if constexpr(std::is_same_v<command_type, view_drawing::model_polygon>) {
          model_polygon(shape);
        }
      }
      // Haze, lighting and glow change only the full-colour look.
    }, command);
  }

  void draw() {
    orders.assign(frame.views.size(), 0);
    inverse_focals.clear();
    view_sides.clear();
    for(auto const &shown_view : frame.views) {
      inverse_focals.push_back({1.0 / shown_view.focal_x, 1.0 / shown_view.focal_y});
      auto const &bounds{shown_view.bounds};
      double const left{shown_view.centre_x - bounds.left};
      double const right{bounds.right - shown_view.centre_x};
      double const top{shown_view.centre_y - bounds.top};
      double const bottom{bounds.bottom - shown_view.centre_y};
      auto const length{[](double const side, double const focal){return std::sqrt(side * side + focal * focal);}};
      view_sides.push_back({left, right, top, bottom, length(left, shown_view.focal_x), length(right, shown_view.focal_x), length(top, shown_view.focal_y),
                            length(bottom, shown_view.focal_y)});
    }
    model_views.assign(frame.views.size(), model_place::processor);
    rdpq_set_scissor(0, 0, frame.size.width, frame.size.height);
    rdpq_clear_z(ZBUF_MAX);
    rdpq_set_mode_standard();
    rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
    rdpq_mode_dithering(DITHER_NONE_NONE);
    rdpq_mode_zbuf(false, false);
    for(unsigned int index{0}; index != frame.views.size(); ++index) {
      use_view(index);
      background(frame.views[index]);
    }
    // The views the RSP turns models in.
    for(unsigned int index{0}; index != std::min<size_t>(frame.views.size(), turned_views); ++index) send_view(index);
    use_depth(true);
    for(auto const &command : drawing.recorded()) draw(command);
    if(stippled) rdpq_mode_alphacompare(0);
  }
};

// The frame's columns and rows outside every one of these rectangles, as rectangles.
std::vector<clip_rectangle> outside(clip_rectangle const &whole, std::span<clip_rectangle const> holes) {
  std::vector<clip_rectangle> pieces{whole};
  for(auto const &hole : holes) {
    std::vector<clip_rectangle> next;
    for(auto const &piece : pieces) {
      int const left{std::max(piece.left, hole.left)};
      int const right{std::min(piece.right, hole.right)};
      int const top{std::max(piece.top, hole.top)};
      int const bottom{std::min(piece.bottom, hole.bottom)};
      if(left >= right || top >= bottom) {
        next.push_back(piece);
        continue;
      }
      if(piece.top < top) next.push_back({piece.left, piece.top, piece.right, top});
      if(bottom < piece.bottom) next.push_back({piece.left, bottom, piece.right, piece.bottom});
      if(piece.left < left) next.push_back({piece.left, top, left, bottom});
      if(right < piece.right) next.push_back({right, top, piece.right, bottom});
    }
    pieces = std::move(next);
  }
  return pieces;
}

} // anonymous namespace

rdp_backend::rdp_backend(surface_t &depth) : depth{depth} {
  if(!corncob_overlay) corncob_overlay = rspq_overlay_register(&rsp_corncob);
}

bool rdp_backend::panel_layout::same(graphics::cockpit_finish const &cockpit, clip_rectangle const &area) const noexcept {
  return base && base == cockpit.base && left == cockpit.left && top == cockpit.top && scale == cockpit.scale && covered.left == area.left
    && covered.top == area.top && covered.right == area.right && covered.bottom == area.bottom;
}

void rdp_backend::render(graphics::world_frame const &, view_drawing const &, render::framebuffer &) {
  throw std::runtime_error{"the N64 draws only frames it finishes itself"};
}

void rdp_backend::keep(graphics::world_frame const &frame, view_drawing const &drawing) {
  if(frame.full_colour || frame.glow || frame.clouds || frame.skies || frame.prop_vapour || frame.dust_smoke || frame.ground) {
    throw std::runtime_error{"the N64 draws the original look alone"};
  }
  if(frame.keep_depths || frame.keep_indices || frame.keep_clearness || !frame.surface_depths.empty() || !frame.surface_colours.empty()
     || !frame.cloud_clearness.empty()) {
    throw std::runtime_error{"the N64 draws no shadows"};
  }
  if(frame.size.width != depth.width || frame.size.height != depth.height) throw std::runtime_error{"the frame is not the Z-buffer's size"};
  views.clear();
  for(auto const &view : frame.views) views.push_back(view.bounds);
  polygon_count = 0;
  try {
    frame_drawer{frame, drawing, polygon_count}.draw();
  } catch(...) {
    // The processor draws the frame again at once, moving and letting go of the corners the RSP may still be reading.
    rspq_wait();
    throw;
  }
  corners_read = rspq_syncpoint_new();
}

void rdp_backend::complete(graphics::frame_finish const &finish) {
  try {
    finish_frame(finish);
  } catch(...) {
    // As in keep: the processor draws the frame again at once.
    rspq_wait();
    throw;
  }
}

void rdp_backend::finish_frame(graphics::frame_finish const &finish) {
  if(!finish.cockpit || finish.layer || !finish.shadows.empty() || !finish.glow_levels.empty()) {
    throw std::runtime_error{"the N64 finishes frames with the cockpit alone"};
  }
  auto const &cockpit{*finish.cockpit};
  auto &kept{memory[slot]};
  slot = (slot + 1) % frames_in_flight;
  clip_rectangle const whole{0, 0, static_cast<int>(depth.width), static_cast<int>(depth.height)};
  auto const around{outside(whole, views)};
  rdpq_set_scissor(0, 0, whole.right, whole.bottom);
  // What the panel misses, around the views, shows index 0: black, but for the palette's fading and cycling.
  rdpq_set_mode_fill(shown(cockpit.colours.empty() ? render::rgba_pixel{0, 0, 0} : cockpit.colours[0]));
  for(auto const &piece : around) rdpq_fill_rectangle(piece.left, piece.top, piece.right, piece.bottom);
  if(cockpit.panel) {
    // The panel's rows [200, 350) take these of the frame's pixels, each the panel pixel under its top-left corner.
    auto const &panel{*cockpit.panel};
    double const scale{cockpit.scale};
    clip_rectangle const covered{
      std::max(whole.left, static_cast<int>(std::ceil(cockpit.left))),
      std::max(whole.top, static_cast<int>(std::ceil(cockpit.top + 200 * scale))),
      std::min(whole.right, static_cast<int>(std::ceil(cockpit.left + panel.width * scale))),
      std::min(whole.bottom, static_cast<int>(std::ceil(cockpit.top + panel.height * scale))),
    };
    if(covered.left < covered.right && covered.top < covered.bottom) {
      int const width{covered.right - covered.left};
      int const height{covered.bottom - covered.top};
      int const stride{(width + 7) & ~7};
      if(!layout.same(cockpit, covered)) {
        // Every frame's memory was made for the layout before, or for none.
        for(auto &frame : memory) frame.base.reset();
        bool const based{cockpit.base && cockpit.drawn && cockpit.base->width == panel.width && cockpit.base->height == panel.height};
        layout.base = based ? cockpit.base : nullptr;
        layout.left = cockpit.left;
        layout.top = cockpit.top;
        layout.scale = scale;
        layout.covered = covered;
        layout.stride = static_cast<unsigned int>(stride);
        layout.columns.resize(static_cast<size_t>(width));
        for(int x{0}; x != width; ++x) {
          layout.columns[static_cast<size_t>(x)] = std::min(panel.width - 1, static_cast<unsigned int>(std::floor((covered.left + x - cockpit.left) / scale)));
        }
        layout.rows.resize(static_cast<size_t>(height));
        for(int y{0}; y != height; ++y) {
          layout.rows[static_cast<size_t>(y)] = std::min(panel.height - 1, static_cast<unsigned int>(std::floor((covered.top + y - cockpit.top) / scale)));
        }
        // Both go one way, so those that take each of the panel's columns, or rows, come together.
        auto starts{[](std::vector<unsigned int> const &taken, unsigned int const count, std::vector<unsigned int> &first){
          first.resize(count + 1);
          for(unsigned int index{0}; index <= count; ++index) {
            first[index] = static_cast<unsigned int>(std::ranges::lower_bound(taken, index) - taken.begin());
          }
        }};
        starts(layout.columns, panel.width, layout.column_starts);
        starts(layout.rows, panel.height, layout.row_starts);
      }
      kept.panel.resize(static_cast<size_t>(stride) * static_cast<size_t>(height));
      // The pixels the instruments drew this frame and in the frame this memory was made for are all that can differ: in
      // each row, the blocks either drew in.
      auto const &rows{layout.row_starts};
      auto const &columns{layout.column_starts};
      bool const since{layout.base && kept.base == layout.base && cockpit.drawn && kept.drawn.blocks.size() == panel.height
                       && cockpit.drawn->blocks.size() == panel.height && kept.drawn.shift == cockpit.drawn->shift};
      for(unsigned int row{0}; row != panel.height; ++row) {
        if(rows[row] == rows[row + 1]) continue;
        auto const *const from{panel.pixels.data() + static_cast<size_t>(row) * panel.width};
        auto remake{[&](unsigned int const first, unsigned int const end){
          for(unsigned int y{rows[row]}; y != rows[row + 1]; ++y) {
            auto *const to{kept.panel.data() + static_cast<size_t>(y) * layout.stride};
            for(unsigned int x{columns[first]}; x != columns[end]; ++x) to[x] = from[layout.columns[x]];
          }
        }};
        if(since) {
          cockpit.drawn->runs(kept.drawn.blocks[row] | cockpit.drawn->blocks[row], panel.width, remake);
        } else {
          remake(0, panel.width);
        }
      }
      // Without the frame's blocks, what it is made from is not known.
      kept.base = cockpit.drawn ? layout.base : nullptr;
      if(cockpit.drawn) kept.drawn = *cockpit.drawn;
      for(size_t index{0}; index != kept.colours.size(); ++index) {
        auto const &colour{index < cockpit.colours.size() ? cockpit.colours[index] : render::rgba_pixel{}};
        kept.colours[index] = color_to_packed16(RGBA32(colour.red, colour.green, colour.blue, 255));
      }
      data_cache_hit_writeback(kept.panel.data(), kept.panel.size());
      data_cache_hit_writeback(kept.colours.data(), sizeof(kept.colours));
      auto const image{surface_make(kept.panel.data(), FMT_CI8, static_cast<uint32_t>(width), static_cast<uint32_t>(height), static_cast<uint32_t>(stride))};
      rdpq_set_mode_copy(false);
      rdpq_mode_tlut(TLUT_RGBA16);
      rdpq_tex_upload_tlut(kept.colours.data(), 0, static_cast<int>(kept.colours.size()));
      for(auto const &piece : around) {
        int const left{std::max(piece.left, covered.left)};
        int const right{std::min(piece.right, covered.right)};
        int const top{std::max(piece.top, covered.top)};
        int const bottom{std::min(piece.bottom, covered.bottom)};
        if(left >= right || top >= bottom) continue;
        rdpq_blitparms_t const part{.s0 = left - covered.left, .t0 = top - covered.top, .width = right - left, .height = bottom - top};
        rdpq_tex_blit(&image, static_cast<float>(left), static_cast<float>(top), &part);
      }
      rdpq_mode_tlut(TLUT_NONE);
    }
  }
  if(!cockpit.gunsight.empty()) {
    auto const &grey{cockpit.colours.size() > 7 ? cockpit.colours[7] : render::rgba_pixel{}};
    rdpq_set_mode_fill(shown(grey));
    for(auto const &stroke : cockpit.gunsight) rdpq_fill_rectangle(stroke.left, stroke.top, stroke.right, stroke.bottom);
  }
}

void rdp_backend::hand_back(render::framebuffer &) {
  throw std::runtime_error{"the N64 shows its frames from the RDP"};
}

} // namespace corncob::n64
