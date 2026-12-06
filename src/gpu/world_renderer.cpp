#include "world_renderer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace corncob::gpu {

namespace {

using graphics::view_drawing;
using graphics::perspective_view;
using graphics::view_point;

// Each step of paint order raises depth this much, so that later artwork in the same plane wins, as the CPU
// renderer's depth test lets it, whether it is the same object's or the next one's. A face's depth comes from its
// plane, so faces in one plane agree closely and a small step suffices; strokes, interpolated by the hardware, need
// it too. The raise also stays with the pixel, letting later artwork win up to 0.4% behind earlier, at the cap; the
// scene draws objects far to near, so later artwork is mostly nearer anyway.
double constexpr order_step{1e-6};
uint32_t constexpr maximum_order{4096};
// A stroke's depth is its own line's, not the face's under it at the pixel's centre, and on a face seen at a slant,
// such as a building's outline along the corner of two walls, the two differ by more than a step of order. The CPU
// renderer lets a pixel win up to a part in 100,000 behind what is there already, so a stroke after anything but a
// stroke, typically after the faces it lies on, stands that many steps above it. Paint order goes on from there, so
// what is drawn after the stroke, the next of an outline's strokes among them, wins over it by a step, as over
// anything else; an outline's strokes take the jump once, so the raise doesn't climb by it with every stroke.
uint32_t constexpr stroke_steps{10};
static_assert(stroke_steps * order_step > 0.99e-5 && stroke_steps * order_step < 1.01e-5, "the CPU renderer's depth tolerance");

struct solid_vertex {
  float position[3];
  float plane[3];                                                              // Reciprocal depth across the screen; all 0 for none.
  float anchor;                                                                // Reciprocal depth shared by billboard artwork; 0 for none.
  float bias;
  uint32_t colour;
};
struct line_vertex {
  float position[3];
  float other[3];
  float corner[2];                                                             // Which end (-1 first, 1 last) and which side.
  float anchor;
  float bias;
  uint32_t colour;
};
struct point_vertex {
  float position[3];
  float corner[2];                                                             // Which corner of the square, 0 or 1 each way.
  float footprint;
  float bias;
  uint32_t colour;
};
struct disc_vertex {
  float position[3];
  float corner[2];
  float diameter;
  float anchor;
  float bias;
  uint32_t colour;
};
struct star_vertex {
  float pixel[2];
  uint32_t colour;
};

std::string_view constexpr common_source{R"(#version 330 core
uniform vec2 frame_size;
uniform vec4 lens;
uniform float rear;
uniform float pixel_scale;
// Camera space has x ahead, y left and z up; the mirror reverses depth only.
vec3 orient(vec3 p) {return vec3(p.x * rear, p.y, p.z);}
vec2 screen(vec3 p) {return vec2(lens.x - p.y * lens.z / p.x, lens.y - p.z * lens.w / p.x);}
// A pixel position at depth x, as clip coordinates whose w is that depth. Rows run downwards from the first in memory.
vec4 place(vec2 s, float x) {return vec4((2.0 * s.x / frame_size.x - 1.0) * x, (2.0 * s.y / frame_size.y - 1.0) * x, 2.0 - x, x);}
// The CPU renderer's width for a detail point or stroke at a reciprocal depth.
float detail_width(float reciprocal, float footprint) {return clamp(50.0 * footprint * lens.z * reciprocal, 1.0, max(1.0, pixel_scale));}
)"};

std::string_view constexpr fragment_common{R"(#version 330 core
uniform vec4 palette[16];
uniform uint frame;
out vec4 result;
// Stippled colours cover about half their pixels, as the CPU renderer's random test does.
bool stippled(uint colour) {
  if(colour < 16u) return false;
  uvec2 p = uvec2(gl_FragCoord.xy);
  uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u ^ frame * 0xcb1ab31fu;
  h ^= h >> 15u;
  h *= 0x2c1b3c6du;
  h ^= h >> 12u;
  return (h & 1u) == 0u;
}
void shade(uint colour, float reciprocal, float bias) {
  if(stippled(colour)) discard;
  gl_FragDepth = min(reciprocal * bias, 1.0);
  result = palette[colour & 15u];
}
)"};

struct shader_source {
  std::string_view vertex;
  std::string_view fragment;
  std::array<char const *, 6> attributes;
};

std::array<shader_source, 6> constexpr sources{{
  {
    // The horizon divides the view as the CPU renderer's background() divides each row.
    R"(
void main() {
  vec2 corner = vec2((gl_VertexID & 1) * 4 - 1, (gl_VertexID & 2) * 2 - 1);
  gl_Position = vec4(corner, 0.0, 1.0);
}
)",
    R"(
uniform vec3 horizon;
uniform vec4 lens;
uniform float rear;
void main() {
  vec2 p = floor(gl_FragCoord.xy);
  float height = horizon.x * rear - horizon.z * (p.y - lens.y) / lens.w - horizon.y * (p.x - lens.x) / lens.z;
  result = palette[height >= 0.0 ? 11 : 2];
}
)",
    {},
  },
  {
    R"(
in vec3 position;
in vec3 plane;
in float anchor;
in float bias;
in uint colour;
flat out vec3 face_plane;
flat out float face_anchor;
flat out float face_bias;
flat out uint face_colour;
void main() {
  vec3 p = orient(position);
  face_plane = plane;
  gl_Position = vec4((2.0 * (lens.x * p.x - p.y * lens.z) / frame_size.x - p.x), (2.0 * (lens.y * p.x - p.z * lens.w) / frame_size.y - p.x), 2.0 - p.x, p.x);
  face_anchor = anchor;
  face_bias = bias;
  face_colour = colour;
}
)",
    R"(
uniform vec4 lens;
flat in vec3 face_plane;
flat in float face_anchor;
flat in float face_bias;
flat in uint face_colour;
// A triangle's reciprocal depth from its plane, at the pixel's centre, rather than interpolated by the hardware from
// its corners: triangles in one plane then agree to the last bit or nearly, wherever a face was split.
float face_depth() {
  if(face_plane == vec3(0.0)) return gl_FragCoord.w;
  return face_plane.x + face_plane.y * (lens.x - gl_FragCoord.x) + face_plane.z * (lens.y - gl_FragCoord.y);
}
void main() {shade(face_colour, face_anchor > 0.0 ? face_anchor : face_depth(), face_bias);}
)",
    {"position", "plane", "anchor", "bias", "colour"},
  },
  {
    // A wide stroke is a quad around its centre line, a pixel wider all round than the CPU renderer's stroke; its
    // fragments keep only the pixels that stroke lights, at the depths it gives them. A wide stroke with no length is a
    // detail point, placed on whole pixels. Thin strokes are walked on the CPU, as gather() says.
    R"(
in vec3 position;
in vec3 other;
in vec2 corner;
in float anchor;
in float bias;
in uint colour;
flat out vec4 stroke_ends;
flat out vec2 stroke_depths;
flat out float stroke_bias;
flat out uint stroke_colour;
void main() {
  vec3 p = orient(position);
  vec3 o = orient(other);
  vec2 a = screen(p);
  vec2 d = screen(o) - a;
  float near = anchor > 0.0 ? anchor : 1.0 / p.x;
  float far = anchor > 0.0 ? anchor : 1.0 / o.x;
  float widest = max(detail_width(near, 1.0), detail_width(far, 1.0));
  if(widest > 1.0 && abs(d.x) + abs(d.y) < 1e-8) {
    float size = floor(detail_width(max(near, far), 1.0) + 0.5);
    gl_Position = place(floor(a) - floor(size * 0.5) + (corner * 0.5 + 0.5) * size, p.x);
  } else {
    float radius = widest * 0.5;
    bool steep = abs(d.y) > abs(d.x);
    float major = steep ? d.y : d.x;
    float minor = steep ? d.x : d.y;
    float slope = major != 0.0 ? minor / major : 0.0;
    // A stroke's width is at least a pixel, so its radius is at least half of one.
    float ribbon = radius * sqrt(1.0 + slope * slope) + 1.0;
    float reach = radius + 1.0;
    vec2 along = major != 0.0 ? -d * (reach / abs(major)) : vec2(corner.x * reach, 0.0);
    vec2 across = steep ? vec2(corner.y * ribbon, 0.0) : vec2(0.0, corner.y * ribbon);
    gl_Position = place(a + along + across, p.x);
  }
  // Each end of the quad has its own end first; the fragments treat both orders alike.
  stroke_ends = vec4(a, a + d);
  stroke_depths = vec2(near, far);
  stroke_bias = bias;
  stroke_colour = colour;
}
)",
    R"(
uniform vec4 lens;
uniform float pixel_scale;
flat in vec4 stroke_ends;
flat in vec2 stroke_depths;
flat in float stroke_bias;
flat in uint stroke_colour;
float detail_width(float reciprocal) {return clamp(50.0 * lens.z * reciprocal, 1.0, max(1.0, pixel_scale));}
// Whether the CPU renderer's stroke lights this pixel, and the depth it gives it.
bool covers(out float depth) {
  vec2 p = gl_FragCoord.xy;
  vec2 a = stroke_ends.xy;
  vec2 d = stroke_ends.zw - a;
  float widest = max(detail_width(stroke_depths.x), detail_width(stroke_depths.y));
  if(abs(d.x) + abs(d.y) < 1e-8) {
    depth = max(stroke_depths.x, stroke_depths.y);
    return true;
  }
  // A wide stroke runs along its major axis, first end first.
  bool steep = abs(d.y) > abs(d.x);
  vec2 first = steep ? a.yx : a;
  vec2 last = steep ? stroke_ends.wz : stroke_ends.zw;
  vec2 depths = stroke_depths;
  if(first.x > last.x) {
    vec2 swapped = first;
    first = last;
    last = swapped;
    depths = depths.yx;
  }
  vec2 q = steep ? p.yx : p;
  float dx = last.x - first.x;
  float dy = last.y - first.y;
  float radius = widest * 0.5;
  float major = q.x - 0.5;
  if(major < floor(first.x - radius) || major >= ceil(last.x + radius)) return false;
  float t = clamp((q.x - first.x) / dx, 0.0, 1.0);
  float centre = first.y + dy * t;
  float reciprocal = mix(depths.x, depths.y, t);
  // Where it is under a pixel and a half wide, one pixel a column.
  if(detail_width(reciprocal) < 1.5) {
    if(major + 1.0 < first.x || major > last.x || q.y - 0.5 != floor(centre)) return false;
    depth = reciprocal;
    return true;
  }
  float ribbon = radius * sqrt(1.0 + dy * dy / (dx * dx));
  if(q.y - 0.5 < floor(centre - ribbon) || q.y - 0.5 >= ceil(centre + ribbon)) return false;
  float along = clamp(((q.x - first.x) * dx + (q.y - first.y) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
  depth = mix(depths.x, depths.y, along);
  float width = detail_width(depth);
  float x = q.x - first.x - dx * along;
  float y = q.y - first.y - dy * along;
  float distance = x * x + y * y;
  float limit = width * width * 0.25;
  return distance < limit || (distance == limit && y < 0.0);
}
void main() {
  float depth;
  if(!covers(depth)) discard;
  shade(stroke_colour, depth, stroke_bias);
}
)",
    {"position", "other", "corner", "anchor", "bias", "colour"},
  },
  {
    // A square footprint placed on whole pixels, as the CPU renderer's detail_point places it. It is a quad rather than
    // a sized point, since core profiles need only support points a pixel across.
    R"(
in vec3 position;
in vec2 corner;
in float footprint;
in float bias;
in uint colour;
flat out float point_bias;
flat out uint point_colour;
void main() {
  vec3 p = orient(position);
  if(p.x < 1.0) {
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
  } else {
    vec2 s = screen(p);
    float size = floor(detail_width(1.0 / p.x, footprint) + 0.5);
    vec2 first = floor(s) - floor(size * 0.5);
    gl_Position = place(first + corner * size, p.x);
  }
  point_bias = bias;
  point_colour = colour;
}
)",
    R"(
flat in float point_bias;
flat in uint point_colour;
void main() {shade(point_colour, gl_FragCoord.w, point_bias);}
)",
    {"position", "corner", "footprint", "bias", "colour"},
  },
  {
    // The pixels whose centres the disc covers, or the one under its centre while it is smaller than a pixel.
    R"(
in vec3 position;
in vec2 corner;
in float diameter;
in float anchor;
in float bias;
in uint colour;
flat out vec2 disc_centre;
flat out float disc_radius;
flat out float disc_depth;
flat out float disc_bias;
flat out uint disc_colour;
void main() {
  vec3 p = orient(position);
  if(p.x < 1.0) {
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
  } else {
    disc_centre = screen(p);
    disc_radius = max(0.5, diameter * lens.z / p.x * 0.5);
    gl_Position = place(disc_centre + corner * (disc_radius + 1.0), p.x);
  }
  disc_depth = anchor > 0.0 ? anchor : 1.0 / p.x;
  disc_bias = bias;
  disc_colour = colour;
}
)",
    R"(
flat in vec2 disc_centre;
flat in float disc_radius;
flat in float disc_depth;
flat in float disc_bias;
flat in uint disc_colour;
void main() {
  vec2 offset = gl_FragCoord.xy - disc_centre;
  if(disc_radius <= 0.5 ? floor(gl_FragCoord.xy) != trunc(disc_centre) : dot(offset, offset) > disc_radius * disc_radius) discard;
  shade(disc_colour, disc_depth, disc_bias);
}
)",
    {"position", "corner", "diameter", "anchor", "bias", "colour"},
  },
  {
    R"(
in vec2 pixel;
in uint colour;
flat out uint star_colour;
void main() {
  gl_Position = vec4(2.0 * (pixel + 0.5) / frame_size - 1.0, 0.0, 1.0);
  star_colour = colour;
}
)",
    R"(
flat in uint star_colour;
void main() {result = palette[star_colour & 15u];}
)",
    {"pixel", "colour"},
  },
}};

GLuint compile(gl_api const &api, GLenum const kind, std::string_view const prelude, std::string_view const body) {
  GLuint const shader{api.CreateShader(kind)};
  std::array<GLchar const *, 2> const parts{prelude.data(), body.data()};
  std::array<GLint, 2> const lengths{static_cast<GLint>(prelude.size()), static_cast<GLint>(body.size())};
  api.ShaderSource(shader, 2, parts.data(), lengths.data());
  api.CompileShader(shader);
  GLint status{0};
  api.GetShaderiv(shader, gl::compile_status, &status);
  if(status == 0) {
    GLint length{0};
    api.GetShaderiv(shader, gl::info_log_length, &length);
    std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
    api.GetShaderInfoLog(shader, length, nullptr, log.data());
    api.DeleteShader(shader);
    throw std::runtime_error{"a GPU renderer shader did not compile: " + log};
  }
  return shader;
}

template<typename vertex_type> void attribute(gl_api const &api, GLuint const index, GLint const size, std::size_t const offset, bool const integer = false) {
  api.EnableVertexAttribArray(index);
  auto const *const pointer{reinterpret_cast<void const *>(offset)};
  if(integer) {
    api.VertexAttribIPointer(index, size, gl::unsigned_int_type, sizeof(vertex_type), pointer);
  } else {
    api.VertexAttribPointer(index, size, gl::float_type, 0, sizeof(vertex_type), pointer);
  }
}

void set(float (&target)[3], view_point const &source) {
  target[0] = static_cast<float>(source.x);
  target[1] = static_cast<float>(source.y);
  target[2] = static_cast<float>(source.z);
}

// Makes a context current for its lifetime.
struct current {
  gl_context &context;
  explicit current(gl_context &context) : context{context} {context.make_current();}
  ~current() {context.release();}
  current(current const &) = delete;
  current &operator=(current const &) = delete;
};

// What a recorded shape is drawn as, and so by which shader.
enum class drawn_shape : uint8_t {
  polygon,
  line,
  point,
  disc,
  star,
};

// What one view draws, in paint order: each run is a range of one shape's vertices, in one pass of the recording, each
// of which starts with a cleared depth buffer.
struct view_geometry {
  struct run {
    drawn_shape shape;
    unsigned int pass;
    GLint first;
    GLsizei count;
  };
  std::vector<solid_vertex> polygons;
  std::vector<line_vertex> lines;
  std::vector<point_vertex> points;
  std::vector<disc_vertex> discs;
  std::vector<star_vertex> stars;
  std::vector<run> runs;
  unsigned int passes{1};

  void clear() noexcept {
    polygons.clear();
    lines.clear();
    points.clear();
    discs.clear();
    stars.clear();
    runs.clear();
    passes = 1;
  }
  std::size_t size(drawn_shape const shape) const noexcept {
    switch(shape) {
    case drawn_shape::polygon:
      return polygons.size();
    case drawn_shape::line:
      return lines.size();
    case drawn_shape::point:
      return points.size();
    case drawn_shape::disc:
      return discs.size();
    default:
      return stars.size();
    }
  }
  void extend(drawn_shape const shape, unsigned int const pass, std::size_t const before) {
    auto const added{static_cast<GLsizei>(size(shape) - before)};
    if(added == 0) return;
    if(!runs.empty() && runs.back().shape == shape && runs.back().pass == pass) {
      runs.back().count += added;
    } else {
      runs.push_back({shape, pass, static_cast<GLint>(before), added});
    }
  }
};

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

void gather(view_drawing const &drawing, unsigned int const view_index, graphics::perspective_view const &view, view_geometry &result) {
  /// Polygons and strokes are clipped here as the CPU renderer clips them, so that they fill the same pixels; points and
  /// discs, and polygons, that light no pixel of the view are left out, by the CPU renderer's own pixel rules, since
  /// something that lights none must not raise later artwork. Paint order counts only what the view draws.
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
  auto disc_shows{[&](view_point const &p, double const diameter){
    if(p.x < 1.0) return false;
    auto const centre{graphics::project(view, p)};
    double const radius{graphics::disc_radius(view, p.x, diameter)};
    // The CPU renderer first leaves out a disc whose radius doesn't reach the view, even one whose centre truncates into it.
    if(centre.x + radius < view.bounds.left || centre.x - radius >= view.bounds.right || centre.y + radius < view.bounds.top || centre.y - radius >= view.bounds.bottom) return false;
    if(radius <= 0.5) return inside(std::trunc(centre.x), std::trunc(centre.y));
    if(view.bounds.left >= view.bounds.right || view.bounds.top >= view.bounds.bottom) return false;
    // The view's pixel centre nearest the disc's centre.
    double const x{std::clamp(std::floor(centre.x) + 0.5, view.bounds.left + 0.5, view.bounds.right - 0.5)};
    double const y{std::clamp(std::floor(centre.y) + 0.5, view.bounds.top + 0.5, view.bounds.bottom - 0.5)};
    return (x - centre.x) * (x - centre.x) + (y - centre.y) * (y - centre.y) <= radius * radius;
  }};
  // Whether a polygon's fan, clipped and oriented, fills a pixel by the CPU renderer's triangle rows.
  auto polygon_shows{[&](std::span<view_point const> const clipped){
    auto const a{graphics::project(view, clipped[0])};
    for(std::size_t i{1}; i + 1 < clipped.size(); ++i) {
      auto const b{graphics::project(view, clipped[i])};
      auto const c{graphics::project(view, clipped[i + 1])};
      if(std::abs(graphics::triangle_area(a, b, c)) < 1e-12) continue;
      auto const [top, bottom]{graphics::triangle_rows(view, a, b, c)};
      for(int y{top}; y < bottom; ++y) {
        auto const [first, last]{graphics::triangle_row(view, a, b, c, y)};
        if(first <= last) return true;
      }
    }
    return false;
  }};
  // Each pass starts with a cleared depth buffer, and so with no raise.
  unsigned int pass{0};
  uint32_t painted{0};
  bool after_stroke{false};                                                    // Whether the last that drew was a stroke.
  for(auto const &command : drawing.recorded()) {
    if(std::holds_alternative<view_drawing::clear_depth>(command)) {
      ++pass;
      result.passes = pass + 1;
      painted = 0;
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
    uint32_t steps{1};                                                         // Of paint order, if it draws.
    bool stroke{false};
    auto draw_as{[&](drawn_shape const shape){
      drawn = shape;
      before = result.size(shape);
    }};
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
        if(clipped.size() < 3 || !polygon_shows(clipped)) return;
        auto const apex{graphics::project(view, clipped[0])};
        for(std::size_t i{1}; i + 1 < clipped.size(); ++i) {
          // The CPU leaves out a triangle of the fan with no area, which single precision may not see as having none.
          if(std::abs(graphics::triangle_area(apex, graphics::project(view, clipped[i]), graphics::project(view, clipped[i + 1]))) < 1e-12) continue;
          // Each triangle of the fan takes its own plane, as the CPU interpolates each across its own corners: a face
          // that animation has bent is not one plane.
          std::array<view_point, 3> const triangle{view_point{clipped[0]}, view_point{clipped[i]}, view_point{clipped[i + 1]}};
          auto const plane{depth_plane(triangle, view)};
          for(auto const &corner : triangle) {
            solid_vertex &added{result.polygons.emplace_back()};
            // Back into camera space, which the shader orients again.
            set(added.position, view_point{corner.x * orientation, corner.y, corner.z});
            std::ranges::copy(plane, added.plane);
            added.anchor = static_cast<float>(*anchor);
            added.bias = bias;
            added.colour = item.colour;
          }
        }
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
        if(std::max(graphics::detail_width(view, first.depth), graphics::detail_width(view, last.depth)) <= 1.0) {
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
              added.colour = item.colour;
            }
          });
          return;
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
          added.colour = item.colour;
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
          added.colour = item.colour;
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::disc> || std::is_same_v<item_type, view_drawing::ball>) {
        // A ball is a disc lit as a sphere by sun lighting, which the GPU doesn't draw yet: without it, the CPU draws
        // it as a disc with no billboard depth.
        if(item.view != view_index) return;
        std::optional<double> anchor{0.0};
        if constexpr(std::is_same_v<item_type, view_drawing::disc>) anchor = anchored(item.surface_depth);
        if(!anchor) return;
        draw_as(drawn_shape::disc);
        if(!disc_shows({item.centre.x * orientation, item.centre.y, item.centre.z}, item.diameter)) return;
        for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}}) {
          disc_vertex &added{result.discs.emplace_back()};
          set(added.position, item.centre);
          added.corner[0] = x;
          added.corner[1] = y;
          added.diameter = static_cast<float>(item.diameter);
          added.anchor = static_cast<float>(*anchor);
          added.bias = bias;
          added.colour = item.colour;
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::flat_point>) {
        if(item.view != view_index) return;
        draw_as(drawn_shape::star);
        result.stars.push_back({{static_cast<float>(item.position.x), static_cast<float>(item.position.y)}, item.colour});
      }
      // Haze, lighting and glow belong to the full-colour looks, which the GPU doesn't draw yet.
    }, command);
    if(!drawn) continue;
    // Stars are drawn without depth, so take no part in paint order.
    if(*drawn != drawn_shape::star && result.size(*drawn) != before) {
      painted += steps;
      after_stroke = stroke;
    }
    result.extend(*drawn, pass, before);
  }
}

} // anonymous namespace

world_renderer::world_renderer(gl_context &context) :
  context{context} {
  current const made_current{context};
  api = load_gl(context.loader());
  GLint major{0};
  GLint minor{0};
  api.GetIntegerv(gl::major_version, &major);
  api.GetIntegerv(gl::minor_version, &minor);
  auto text{[this](GLenum const name){
    auto const *const value{reinterpret_cast<char const *>(api.GetString(name))};
    return std::string{value ? value : "unknown"};
  }};
  description = text(gl::renderer) + ", OpenGL " + text(gl::version);
  if(major < 3 || (major == 3 && minor < 3)) throw std::runtime_error{"the GPU renderer needs OpenGL 3.3, but " + description + " is older"};
  try {
    for(unsigned int kind{0}; kind != shader_count; ++kind) {
      auto const &source{sources[kind]};
      GLuint const vertex{compile(api, gl::vertex_shader, common_source, source.vertex)};
      GLuint const fragment{compile(api, gl::fragment_shader, fragment_common, source.fragment)};
      GLuint const id{api.CreateProgram()};
      programs[kind].id = id;
      api.AttachShader(id, vertex);
      api.AttachShader(id, fragment);
      for(unsigned int index{0}; index != source.attributes.size() && source.attributes[index]; ++index) api.BindAttribLocation(id, index, source.attributes[index]);
      api.BindFragDataLocation(id, 0, "result");
      api.LinkProgram(id);
      api.DeleteShader(vertex);
      api.DeleteShader(fragment);
      GLint status{0};
      api.GetProgramiv(id, gl::link_status, &status);
      if(status == 0) {
        GLint length{0};
        api.GetProgramiv(id, gl::info_log_length, &length);
        std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
        api.GetProgramInfoLog(id, length, nullptr, log.data());
        throw std::runtime_error{"a GPU renderer shader did not link: " + log};
      }
      auto &uniforms{programs[kind]};
      uniforms.frame_size = api.GetUniformLocation(id, "frame_size");
      uniforms.lens = api.GetUniformLocation(id, "lens");
      uniforms.rear = api.GetUniformLocation(id, "rear");
      uniforms.pixel_scale = api.GetUniformLocation(id, "pixel_scale");
      uniforms.palette = api.GetUniformLocation(id, "palette");
      uniforms.frame = api.GetUniformLocation(id, "frame");
      uniforms.horizon = api.GetUniformLocation(id, "horizon");
    }
    api.GenVertexArrays(static_cast<GLsizei>(arrays.size()), arrays.data());
    api.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    auto layout{[&](shader_kind const kind, auto &&describe){
      api.BindVertexArray(arrays[kind]);
      api.BindBuffer(gl::array_buffer, buffers[kind]);
      describe();
    }};
    layout(polygon_shader, [&]{
      attribute<solid_vertex>(api, 0, 3, offsetof(solid_vertex, position));
      attribute<solid_vertex>(api, 1, 3, offsetof(solid_vertex, plane));
      attribute<solid_vertex>(api, 2, 1, offsetof(solid_vertex, anchor));
      attribute<solid_vertex>(api, 3, 1, offsetof(solid_vertex, bias));
      attribute<solid_vertex>(api, 4, 1, offsetof(solid_vertex, colour), true);
    });
    layout(line_shader, [&]{
      attribute<line_vertex>(api, 0, 3, offsetof(line_vertex, position));
      attribute<line_vertex>(api, 1, 3, offsetof(line_vertex, other));
      attribute<line_vertex>(api, 2, 2, offsetof(line_vertex, corner));
      attribute<line_vertex>(api, 3, 1, offsetof(line_vertex, anchor));
      attribute<line_vertex>(api, 4, 1, offsetof(line_vertex, bias));
      attribute<line_vertex>(api, 5, 1, offsetof(line_vertex, colour), true);
    });
    layout(point_shader, [&]{
      attribute<point_vertex>(api, 0, 3, offsetof(point_vertex, position));
      attribute<point_vertex>(api, 1, 2, offsetof(point_vertex, corner));
      attribute<point_vertex>(api, 2, 1, offsetof(point_vertex, footprint));
      attribute<point_vertex>(api, 3, 1, offsetof(point_vertex, bias));
      attribute<point_vertex>(api, 4, 1, offsetof(point_vertex, colour), true);
    });
    layout(disc_shader, [&]{
      attribute<disc_vertex>(api, 0, 3, offsetof(disc_vertex, position));
      attribute<disc_vertex>(api, 1, 2, offsetof(disc_vertex, corner));
      attribute<disc_vertex>(api, 2, 1, offsetof(disc_vertex, diameter));
      attribute<disc_vertex>(api, 3, 1, offsetof(disc_vertex, anchor));
      attribute<disc_vertex>(api, 4, 1, offsetof(disc_vertex, bias));
      attribute<disc_vertex>(api, 5, 1, offsetof(disc_vertex, colour), true);
    });
    layout(star_shader, [&]{
      attribute<star_vertex>(api, 0, 2, offsetof(star_vertex, pixel));
      attribute<star_vertex>(api, 1, 1, offsetof(star_vertex, colour), true);
    });
    api.BindVertexArray(0);
    api.BindBuffer(gl::array_buffer, 0);
    api.GenFramebuffers(1, &framebuffer);
    api.GenRenderbuffers(1, &colour);
    api.GenRenderbuffers(1, &depth);
    check_gl(api, "preparing the GPU renderer");
  } catch(...) {
    release();
    throw;
  }
}

world_renderer::~world_renderer() {
  /// Should the context be lost, destroying it frees what was made in it
  try {
    context.make_current();
  } catch(...) {
    return;
  }
  release();
  context.release();
}

void world_renderer::release() noexcept {
  /// Delete what was made; zero names are ignored
  for(auto &program : programs) {
    if(program.id != 0) api.DeleteProgram(program.id);
    program.id = 0;
  }
  if(api.DeleteVertexArrays) api.DeleteVertexArrays(static_cast<GLsizei>(arrays.size()), arrays.data());
  if(api.DeleteBuffers) api.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
  if(api.DeleteFramebuffers) api.DeleteFramebuffers(1, &framebuffer);
  if(api.DeleteRenderbuffers) {
    api.DeleteRenderbuffers(1, &colour);
    api.DeleteRenderbuffers(1, &depth);
  }
  arrays = {};
  buffers = {};
  framebuffer = colour = depth = 0;
}

void world_renderer::resize(render::video_size const size) {
  if(size.width == target.width && size.height == target.height) return;
  GLint limit{0};
  api.GetIntegerv(gl::max_renderbuffer_size, &limit);
  if(static_cast<GLint>(std::max(size.width, size.height)) > limit) {
    throw std::runtime_error{std::format("the GPU renderer cannot draw {}x{}: {} allows at most {} pixels across", size.width, size.height, description, limit)};
  }
  auto const width{static_cast<GLsizei>(size.width)};
  auto const height{static_cast<GLsizei>(size.height)};
  api.BindRenderbuffer(gl::renderbuffer, colour);
  api.RenderbufferStorage(gl::renderbuffer, gl::rgba8, width, height);
  api.BindRenderbuffer(gl::renderbuffer, depth);
  api.RenderbufferStorage(gl::renderbuffer, gl::depth_component32f, width, height);
  api.BindRenderbuffer(gl::renderbuffer, 0);
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  api.FramebufferRenderbuffer(gl::framebuffer, gl::colour_attachment0, gl::renderbuffer, colour);
  api.FramebufferRenderbuffer(gl::framebuffer, gl::depth_attachment, gl::renderbuffer, depth);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's offscreen target is incomplete on " + description};
  check_gl(api, "sizing the GPU renderer's target");
  target = size;
}

void world_renderer::render(graphics::world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) {
  current const made_current{context};
  resize(frame.size);
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  api.Viewport(0, 0, static_cast<GLsizei>(frame.size.width), static_cast<GLsizei>(frame.size.height));
  api.Disable(gl::dither);
  api.Enable(gl::scissor_test);
  api.ClearDepth(0.0);
  api.DepthFunc(gl::gequal);
  std::array<GLfloat, 64> palette{};
  for(unsigned int i{0}; i != frame.colours.size(); ++i) {
    auto const &colour{frame.colours[i]};
    palette[i * 4] = colour.red / 255.0f;
    palette[i * 4 + 1] = colour.green / 255.0f;
    palette[i * 4 + 2] = colour.blue / 255.0f;
    palette[i * 4 + 3] = 1.0f;
  }
  view_geometry geometry;
  for(unsigned int index{0}; index != frame.views.size(); ++index) {
    auto const &view{frame.views[index]};
    auto const &bounds{view.bounds};
    if(bounds.right <= bounds.left || bounds.bottom <= bounds.top) continue;
    gather(drawing, index, view, geometry);
    auto upload{[&](shader_kind const kind, auto const &vertices){
      api.BindBuffer(gl::array_buffer, buffers[kind]);
      api.BufferData(gl::array_buffer, static_cast<GLsizeiptr>(vertices.size() * sizeof(vertices[0])), vertices.empty() ? nullptr : vertices.data(), gl::stream_draw);
    }};
    upload(polygon_shader, geometry.polygons);
    upload(line_shader, geometry.lines);
    upload(point_shader, geometry.points);
    upload(disc_shader, geometry.discs);
    upload(star_shader, geometry.stars);
    for(unsigned int kind{0}; kind != shader_count; ++kind) {
      auto const &uniforms{programs[kind]};
      api.UseProgram(uniforms.id);
      api.Uniform2f(uniforms.frame_size, static_cast<GLfloat>(frame.size.width), static_cast<GLfloat>(frame.size.height));
      api.Uniform4fv(uniforms.lens, 1, std::array{static_cast<GLfloat>(view.centre_x), static_cast<GLfloat>(view.centre_y),
                                                  static_cast<GLfloat>(view.focal_x), static_cast<GLfloat>(view.focal_y)}.data());
      api.Uniform1f(uniforms.rear, view.rear ? -1.0f : 1.0f);
      api.Uniform1f(uniforms.pixel_scale, static_cast<GLfloat>(view.pixel_scale));
      api.Uniform4fv(uniforms.palette, 16, palette.data());
      api.Uniform1ui(uniforms.frame, frame.frame);
      api.Uniform3f(uniforms.horizon, frame.rotation.rows[0].z / 32768.0f, frame.rotation.rows[1].z / 32768.0f, frame.rotation.rows[2].z / 32768.0f);
    }
    // Rows are stored top first, so a view's top row is its lowest in OpenGL's terms.
    api.Scissor(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
    api.Disable(gl::depth_test);
    api.UseProgram(programs[background_shader].id);
    api.BindVertexArray(arrays[background_shader]);
    api.DrawArrays(gl::triangles, 0, 3);
    for(unsigned int pass{0}; pass != geometry.passes; ++pass) {
      api.Clear(gl::depth_buffer_bit);
      for(auto const &run : geometry.runs) {
        if(run.pass != pass) continue;
        auto const kind{run.shape == drawn_shape::polygon ? polygon_shader
          : run.shape == drawn_shape::line ? line_shader
          : run.shape == drawn_shape::point ? point_shader
          : run.shape == drawn_shape::disc ? disc_shader : star_shader};
        if(kind == star_shader) {
          api.Disable(gl::depth_test);
        } else {
          api.Enable(gl::depth_test);
        }
        api.UseProgram(programs[kind].id);
        api.BindVertexArray(arrays[kind]);
        api.DrawArrays(kind == star_shader ? gl::points : gl::triangles, run.first, run.count);
      }
    }
  }
  api.BindVertexArray(0);
  api.UseProgram(0);
  api.PixelStorei(gl::pack_alignment, 4);
  api.PixelStorei(gl::pack_row_length, static_cast<GLint>(frame.size.width));
  for(auto const &view : frame.views) {
    auto const &bounds{view.bounds};
    if(bounds.right <= bounds.left || bounds.bottom <= bounds.top) continue;
    auto *const first{output.pixels.data() + static_cast<std::size_t>(bounds.top) * frame.size.width + static_cast<unsigned int>(bounds.left)};
    api.ReadPixels(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, gl::rgba, gl::unsigned_byte_type, first);
  }
  api.PixelStorei(gl::pack_row_length, 0);
  api.BindFramebuffer(gl::framebuffer, 0);
  check_gl(api, "drawing the 3D views");
}

} // namespace corncob::gpu
