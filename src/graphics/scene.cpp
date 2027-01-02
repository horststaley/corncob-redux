#include "scene.h"
#include <algorithm>
#include <ranges>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <numeric>
#include <numbers>
#include <optional>
#include <ranges>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#include "flight/landing.h"
#include "graphics/clouds.h"
#include "graphics/dust_smoke.h"
#include "graphics/full_colour.h"
#include "graphics/ground_shadow.h"
#include "graphics/ground_texture.h"
#include "graphics/homing.h"
#include "graphics/radar.h"
#include "graphics/runway_detail.h"
#include "graphics/screens.h"
#include "graphics/strollers.h"
#include "graphics/time_of_day.h"
#include "maths/integer.h"
#include "render/frame_timing.h"
#include "render/palette.h"
#include "resources/replacement_models.h"
#include "resources/world_scenery.h"
#ifdef N64
#include "claim_lines.h"
#endif

namespace corncob::graphics {

namespace {

// How strongly the night's ground lights glow, out of 255.
uint8_t constexpr night_light_glow{160};

view_parameters constexpr cockpit_view{
  .bounds{
    .left{8},
    .top{4},
    .right{631},
    .bottom{199},
  },
  .focal_x{300},
  .focal_y{200},
  .centre_x{319},
  .centre_y{101},
  .rear{false},
};
view_parameters constexpr rear_view{
  .bounds{
    .left{168},
    .top{254},
    .right{471},
    .bottom{344},
  },
  .focal_x{150},
  .focal_y{100},
  .centre_x{320},
  .centre_y{299},
  .rear{true},
};
view_parameters constexpr full_view{
  .bounds{
    .left{8},
    .top{4},
    .right{631},
    .bottom{345},
  },
  .focal_x{300},
  .focal_y{200},
  .centre_x{319},
  .centre_y{174},
  .rear{false},
};

view_point rotate(maths::rotation const &matrix, view_point const &point) {
  view_point result;
  for(unsigned int i{0}; i != 3; ++i) result[i] = (matrix.rows[i].x * point.x + matrix.rows[i].y * point.y + matrix.rows[i].z * point.z) / 32768.0;
  return result;
}
// The same for a model's point: in doubles, its products and sums are whole numbers well within their 53 bits, and so
// exact, as they are in 64-bit integers. Only a sum of zero may differ, being -0 in doubles when every product is -0.
view_point rotate(maths::rotation const &matrix, maths::fixed_vector const &point) {
  view_point result;
  for(unsigned int i{0}; i != 3; ++i) {
    auto const &row{matrix.rows[i]};
    // Each product fits 32 bits; only their sum may need more.
    int32_t const x{row.x * point.x};
    int32_t const y{row.y * point.y};
    int32_t const z{row.z * point.z};
    int64_t const sum{int64_t{x} + y + z};
    result[i] = sum != 0 ? static_cast<double>(sum) / 32768.0
                         : (row.x * static_cast<double>(point.x) + row.y * static_cast<double>(point.y) + row.z * static_cast<double>(point.z)) / 32768.0;
  }
  return result;
}
unsigned int model_octant(view_point const &relative, maths::rotation const &inverse) {
  unsigned int result{0};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    double sum{0};
    for(unsigned int component{0}; component != 3; ++component) sum += relative[component] * inverse.rows[component][axis];
    result = (result << 1) | (sum < 0 ? 1u : 0u);
  }
  return result;
}
// An original model's painter list as its shapes.
auto painter_list(resources::geometry_bank const &geometry, std::span<resources::draw_command const> const commands) {
  return commands | std::views::transform([&geometry](resources::draw_command const &command)->resources::primitive const & {
    return geometry.drawing(command.primitive_index);
  });
}
struct visible_object {
  world::placed_object const *object;
  resources::model_address model;
  double distance;
  bool ground_first;
  view_point relative;
};
std::optional<visible_object> visibility(world::placed_object const &object, resources::object_definition const &definition,
                                       maths::world_position const &observer, resources::model_levels const &models) {
  auto delta{view_point{object.position} - view_point{observer}};
  return visible_object{
    .object{&object},
    .model{object.type == world::object_type::aircraft && (object.flags & 0x2000u) != 0 ? resources::geometry_bank::experimental_model : models.near},
    .distance{delta.length_sq()},
    .ground_first{object.position.z == 0 && (definition.properties & std::to_underlying(world::object_property::runway)) != 0},
    .relative{delta * 0.5},
  };
}

// Bands of rows per drawing thread: more bands than threads keeps every thread busy where some rows take longer.
unsigned int constexpr bands_per_thread{4};
unsigned int band_count(band_workers const *const workers, unsigned int const height) {
  return workers ? std::max(1u, std::min(workers->threads() * bands_per_thread, height)) : 1u;
}
// Band `band` of `bands`: rows [first, second) of a frame `height` rows high.
std::pair<int, int> band_rows(unsigned int const band, unsigned int const bands, unsigned int const height) {
  auto row{[&](unsigned int const index){return static_cast<int>(uint64_t{height} * index / bands);}};
  return {row(band), row(band + 1)};
}
// A count that threads drawing a frame wait on. Waits between them are usually short, so a waiter spins a while before
// it sleeps; it sleeps on a condition variable, under whose lock the count is checked, so that no wake-up is lost.
class progress {
private:
  std::atomic<unsigned int> count{0};
  std::mutex mutex;
  std::condition_variable changed;

public:
  void advance(unsigned int const value) {
    count.store(value, std::memory_order_release);
    {
      // A waiter between checking the count and sleeping holds the lock, so it will be asleep, and woken, after this.
      std::lock_guard const lock{mutex};
    }
    changed.notify_all();
  }
  // Waits until the count is past `value`.
  void wait_past(unsigned int const value) {
    for(unsigned int spin{0}; spin != 1u << 14; ++spin) {
      if(count.load(std::memory_order_acquire) > value) return;
    }
    std::unique_lock lock{mutex};
    changed.wait(lock, [&]{return count.load(std::memory_order_acquire) > value;});
  }
};
void run_bands(band_workers *const workers, unsigned int const bands, std::function_ref<void(unsigned int)> const work) {
  if(workers) {
    workers->run(bands, work);
  } else {
    for(unsigned int band{0}; band != bands; ++band) work(band);
  }
}

} // anonymous namespace

glow_rule object_glow(world::object_type const type, resources::model_address const model) noexcept {
  /// The glow of an object's model, by what the object is
  using enum world::object_type;
  // Explosions and their burning fragments, in every pose, and a missile's distant dot.
  if(type == explosion || type == incendiary_fragment || type == shard || type == shard_2) return {.whole{true}};
  if(model == 0x3d64 || model == 0x3d3c || (type == missile && model == 0x3913)) return {.whole{true}};
  // Wrecks that burn: a fuel dump, a generator orb, a damaged aircraft, and the wreck a destroyed aircraft, radar dish
  // or control tower leaves.
  if(model == 0x3521 || model == 0x3569 || model == 0x3227 || model == 0x47a1 || model == 0x406a || model == 0x4132) return {.fires{true}};
  return {};
}

uint8_t glow_rule::colour(resources::colour_reference const reference, bool const disc) const noexcept {
  // Colours that flicker between yellow and red are flames, such as a missile's exhaust and burning debris; the
  // radar dish's and the orbs' blinking lamps are lights.
  bool const flame{reference == 0x2dc3 || reference == 0x2dc4};
  bool const lamp{reference == 0x2dc2 || reference == 0x31b8};
  bool const fire{fires && disc && (reference == 12 || reference == 14)};
  return whole || flame || lamp || fire ? 255 : 0;
}

unsigned int scene_settings::drawing_threads() const noexcept {
  if(render_threads != 0) return std::min(render_threads, maximum_render_threads);
  // A small frame draws faster on one thread than shared out, since handing each thread its share costs more than drawing it.
  uint64_t const pixels{uint64_t{resolution.width} * resolution.height};
  auto const useful{static_cast<unsigned int>(std::min<uint64_t>(pixels / pixels_per_automatic_thread, automatic_render_threads))};
  return std::max(1u, std::min(std::thread::hardware_concurrency(), useful));
}

void scene_renderer::set_palette(world::theatre const &theatre, maths::world_position const &position) {
  /// Restore EGA colours, then unpack the theatre's native six-bit sky and ground RGB values
  palette = render::ega_palette;
  auto eight_bits{[](unsigned int const six_bits){return static_cast<uint8_t>((six_bits << 2) | (six_bits >> 4));}};
  // in 64 bits: a position within the origin's distance of the world's edge would overflow 32
  auto tile{[](int64_t const coordinate){return static_cast<int>(std::clamp<int64_t>((coordinate - world::theatre::origin) / world::theatre::tile_size, 0, 7));}};
  int const tile_x{tile(position.x)};
  int const tile_y{tile(position.y)};
  uint64_t packed{0};
  for(auto const byte : theatre.tiles[static_cast<unsigned int>(tile_y) * world::theatre::columns + static_cast<unsigned int>(tile_x)].packed_colours) packed = (packed << 8) | byte;
  if(packed != 0) {
    auto component{[&](unsigned int const shift){return eight_bits(static_cast<unsigned int>((packed >> shift) & 63u));}};
    palette[2] = {
      .red{component(14)},
      .green{component(8)},
      .blue{component(2)},
    };
    palette[11] = {
      .red{component(32)},
      .green{component(26)},
      .blue{component(20)},
    };
  }
  // a world with its own scenery may set other colours for itself, such as the store's orange
  if(theatre.scenery) {
    for(size_t index{0}; index != palette.size(); ++index) {
      auto const &colour{theatre.scenery->colours[index]};
      if(!colour) continue;
      palette[index] = {
        .red{eight_bits((*colour)[0])},
        .green{eight_bits((*colour)[1])},
        .blue{eight_bits((*colour)[2])},
      };
    }
  }
}

void scene_renderer::background(view_parameters const &view, maths::rotation const &rotation) {
  // The horizon is a straight line in each scanline. Fill its two spans instead of testing every pixel ray.
  double const direction{view.rear ? -1.0 : 1.0};
  // The mirror reverses depth, but its horizontal axis matches the forward view.
  double const horizontal{-rotation.rows[1].z * view.focal_y};
  auto fill{[&](int y, int left, int right, uint8_t colour){
    auto first{indexed.pixels.begin() + static_cast<ptrdiff_t>(y) * indexed.width + left};
    if(!indexed.monochrome) {
      std::fill_n(first, right - left, colour);
    } else {
      for(int x{left}; x < right; ++x) indexed.pixels[static_cast<size_t>(y) * indexed.width + static_cast<unsigned int>(x)] = render::hercules_colour(colour, x);
    }
  }};
  for(int y{view.bounds.top}; y < view.bounds.bottom; ++y) {
    double const height{rotation.rows[0].z * view.focal_x * view.focal_y * direction
      - rotation.rows[2].z * (y - view.centre_y) * view.focal_x
      + horizontal * (view.bounds.left - view.centre_x)};
    if(horizontal == 0) {
      fill(y, view.bounds.left, view.bounds.right, height >= 0 ? 11 : 2);
      continue;
    }
    double const crossing{view.bounds.left - height / horizontal};
    int const boundary{static_cast<int>(std::clamp(horizontal > 0 ? std::ceil(crossing) : std::floor(crossing) + 1.0, static_cast<double>(view.bounds.left), static_cast<double>(view.bounds.right)))};
    fill(y, view.bounds.left, boundary, horizontal > 0 ? 2 : 11);
    fill(y, boundary, view.bounds.right, horizontal > 0 ? 11 : 2);
  }
}

void scene_renderer::draw_ground_and_stars(world::theatre const &theatre, camera const &observer, maths::rotation const &rotation,
                                          std::span<view_parameters const> const views, random_source &random, bool const time_of_day) {
  detail.update(observer.position, random, observer.ground_detail);
  if(!observer.ground_detail) return;
  bool const dark{dark_sky()};
  // On snow the dots are its grey dimples; elsewhere they are black by day.
  bool const on_snow{theatre.scenery && theatre.scenery->snow};
  colour_index const by_day{static_cast<colour_index>(on_snow ? 7 : 0)};
  colour_index const dot{dark ? colour_index{14} : by_day};
  // These are procedural motion cues: their field shrinks and expands with height, from a metre up.
  // Their footprint does too, a metre across at 200 metres up, so that they look the same from the runway as from altitude:
  // only the few within three heights or so are wider than the far dots.
  double const ground_footprint{std::max(observer.position.z, 100) / 20'000.0};
  // Far ground dots keep part of an original-mode pixel's width rather than taper to one physical pixel, which is too
  // faint on a large frame to show the ground receding to the horizon. A whole number of pixels, so that both renderers round it alike.
  // The square root of an original-mode pixel's width: two pixels from about 1500 to 4000 pixels across.
  double const far_width{std::max(1.0, std::round(std::sqrt(views[0].pixel_scale)))};
  auto draw_point{[&](maths::world_position const &position, bool const star, colour_index const colour = 15){
    // World positions wrap, and the field's dots with them: the shorter way round is where each one is.
    view_point delta{static_cast<double>(maths::dword(static_cast<int64_t>(position.x) - observer.position.x)),
                     static_cast<double>(maths::dword(static_cast<int64_t>(position.y) - observer.position.y)),
                     static_cast<double>(position.z) - observer.position.z};
    if(star) {
      delta = delta / 256.0;
    } else {
      // Most ground dots are behind the view, which their depth's sign shows without working out the rest of their place.
      auto const &forward{rotation.rows[0]};
      double const ahead{forward.x * delta.x + forward.y * delta.y + forward.z * delta.z};
      if(views[0].rear ? ahead > 0 : ahead < 0) return;
    }
    auto const transformed{rotate(rotation, delta * 0.5)};
    for(auto const &view : views.first(star ? views.size() : 1)) {
      auto point{transformed};
      if(view.rear) point.x = -point.x;
      if(point.x < 1.0) continue;
      double const x{view.centre_x - point.y * view.focal_x / point.x};
      double const y{view.centre_y - point.z * view.focal_y / point.x};
      if(x < view.bounds.left || x >= view.bounds.right || y < view.bounds.top || y >= view.bounds.bottom) continue;
      if(star) {
        drawing.star(view, {static_cast<int>(x), static_cast<int>(y)}, colour);
      } else {
        // At night the ground's points are lights.
        if(indexed.colour) drawing.set_glow(dark ? night_light_glow : 0);
        drawing.in(view).point(transformed, dot, std::max(ground_footprint, detail_footprint(view, point.x, far_width)));
        if(indexed.colour) drawing.set_glow(0);
      }
    }
  }};
  for(auto const &point : detail.points()) draw_point(point, false);
  if(time_of_day && (theatre.sky.stars || dark)) {
    auto const stars{detail.stars()};
    for(size_t i{0}; i != stars.size(); ++i) draw_point(stars[i], true, star_colour(i));
  } else if(theatre.sky.stars) {
    for(auto const &star : detail.stars()) draw_point(star, true);
  }
}

#ifdef N64
double scene_renderer::model_radius(resources::model_address const address) {
  /// How far a model reaches from its origin, whatever its animation, and a little more, for rounding
  auto const [entry, first]{model_radii.try_emplace(address, 0.0)};
  if(first) entry->second = geometry.reach(address) * (1 + 1.0 / 1024) + 1;
  return entry->second;
}
bool scene_renderer::out_of_view(double const radius, view_point const &origin, std::span<view_parameters const> const views) noexcept {
  /// Whether nothing of a model can show: the ball round it is outside each view, wider by a few pixels for its lines and dots
  return std::ranges::all_of(views, [&](view_parameters const &view){
    double constexpr edge{4};
    double const ahead{(view.rear ? -origin.x : origin.x) + radius};
    if(ahead <= 0) return true;
    // a ball beside the view's side plane, by its slope alone: the plane's length is at most its two parts' sum
    double const across{std::max(view.centre_x - view.bounds.left, view.bounds.right - view.centre_x) + edge};
    double const down{std::max(view.centre_y - view.bounds.top, view.bounds.bottom - view.centre_y) + edge};
    return (std::abs(origin.y) - radius) * view.focal_x > ahead * across || (std::abs(origin.z) - radius) * view.focal_y > ahead * down;
  });
}
#endif
void scene_renderer::draw_model(resources::model_address const address, unsigned int const octant, maths::rotation const &matrix,
                                view_point const &origin, std::span<view_parameters const> const views, glow_rule const &glows) {
  draw_shapes(painter_list(geometry, geometry.commands(address, octant)), matrix, origin, views, glows);
}

void scene_renderer::draw_shapes(auto const &shapes, maths::rotation const &matrix, view_point const &origin,
                                 std::span<view_parameters const> const views, glow_rule const &glows) {
  // Only the full-colour view records what glows. A lamp blinks between white and black, and black is a lamp that's off.
  auto glow{[&](resources::colour_reference const reference, bool const disc){
    if(indexed.colour) drawing.set_glow(geometry.colour(reference) == 0 ? 0 : glows.colour(reference, disc));
  }};
#ifdef N64
  drawing.transform(matrix, origin);
#endif
  for(resources::primitive const &model_shape : shapes) {
    std::visit([&](auto const &shape){
      using shape_type = std::remove_cvref_t<decltype(shape)>;
#ifdef N64
      // The RSP turns and projects a model's polygons itself (rdp_backend.cpp).
      if constexpr(std::is_same_v<shape_type, resources::polygon>) {
        auto const *const anchor{shape.surface_anchor ? &*shape.surface_anchor : nullptr};
        drawing.reach(shape.vertices, anchor);
        for(auto const &view : views) {
          glow(shape.colour, false);
          drawing.in(view).model_polygon(shape.vertices, geometry.colour(shape.colour), anchor);
          ++statistics.polygons;
        }
        return;
      }
#endif
      auto vertex{[&](maths::fixed_vector const &point){return rotate(matrix, point) + origin;}};
      // A shape's corners, points and depths are the same in every view: worked out once, into buffers kept from shape to
      // shape.
      shape_points.clear();
      shape_depths.clear();
      auto depth_of{[&](std::optional<maths::fixed_vector> const &anchor){
        return anchor ? std::optional{vertex(*anchor).x} : std::nullopt;
      }};
      if constexpr(std::is_same_v<shape_type, resources::polygon>) {
        for(auto const &point : shape.vertices) shape_points.push_back(vertex(point));
        shape_depths.push_back(depth_of(shape.surface_anchor));
      } else if constexpr(std::is_same_v<shape_type, resources::wireframe>) {
        for(auto const &line : shape.lines) {
          for(auto const &point : line.vertices) shape_points.push_back(vertex(point));
          shape_depths.push_back(depth_of(line.surface_anchor));
        }
      } else if constexpr(std::is_same_v<shape_type, resources::point_cloud>) {
        for(auto const &point : shape.points) shape_points.push_back(vertex(point.position));
      } else if constexpr(std::is_same_v<shape_type, resources::disc_cloud>) {
        for(auto const &disc : shape.discs) {
          shape_points.push_back(vertex(disc.position));
          shape_depths.push_back(depth_of(disc.surface_anchor));
        }
      }
      for(auto const &view : views) {
        auto draw{drawing.in(view)};
        if constexpr(std::is_same_v<shape_type, resources::polygon>) {
          glow(shape.colour, false);
          draw.polygon(shape_points, geometry.colour(shape.colour), shape_depths[0]);
          ++statistics.polygons;
        } else if constexpr(std::is_same_v<shape_type, resources::wireframe>) {
          size_t first{0};
          for(size_t n{0}; n != shape.lines.size(); ++n) {
            auto const &line{shape.lines[n]};
            glow(line.colour, false);
            for(size_t i{1}; i < line.vertices.size(); ++i) {
              draw.line(view_point{shape_points[first + i - 1]}, view_point{shape_points[first + i]}, geometry.colour(line.colour), shape_depths[n]);
              ++statistics.lines;
            }
            first += line.vertices.size();
          }
        } else if constexpr(std::is_same_v<shape_type, resources::point_cloud>) {
          for(size_t n{0}; n != shape.points.size(); ++n) {
            auto const &point{shape.points[n]};
            glow(point.colour, false);
            draw.point(shape_points[n], geometry.colour(point.colour));
          }
        } else if constexpr(std::is_same_v<shape_type, resources::disc_cloud>) {
          for(size_t n{0}; n != shape.discs.size(); ++n) {
            auto const &disc{shape.discs[n]};
            glow(disc.colour, true);
            draw.disc(view_point{shape_points[n]}, disc.diameter, geometry.colour(disc.colour), shape_depths[n]);
            ++statistics.discs;
          }
        }
      }
    }, model_shape);
  }
#ifdef N64
  drawing.end_model();
#endif
  if(indexed.colour) drawing.set_glow(0);
}

void scene_renderer::draw_scenery(resources::world_scenery const &scenery, camera const &observer, maths::rotation const &rotation,
                                  std::span<view_parameters const> const views) {
  /// A world's own buildings and fittings, each piece turned by its heading; the depth buffer sorts them from the objects
  // Whether a sphere round a piece, in camera space, reaches into a view: the view's own clipping planes, as
  // depth_raster's clip_distance gives them, moved out by a margin of pixels that covers what is drawn past a shape's
  // edge, a smooth edge's fringe, a stroke's width or a point's or a small disc's least size. A disc is as wide on the
  // screen as across, by the horizontal focal length, which the orb's distortion can make the longer.
  auto reaches{[](view_parameters const &view, view_point const &centre, double const radius){
    double const margin{8 * std::max(1.0, view.pixel_scale)};
    double const upright{std::max(view.focal_x, view.focal_y)};
    view_point const oriented{view.rear ? -centre.x : centre.x, centre.y, centre.z};
    double const left{view.centre_x - view.bounds.left + margin};
    double const right{view.bounds.right - view.centre_x + margin};
    double const top{view.centre_y - view.bounds.top + margin};
    double const bottom{view.bounds.bottom - view.centre_y + margin};
    return oriented.x - 1.0 >= -radius
      && left * oriented.x - view.focal_x * oriented.y >= -radius * std::hypot(left, view.focal_x)
      && right * oriented.x + view.focal_x * oriented.y >= -radius * std::hypot(right, view.focal_x)
      && top * oriented.x - view.focal_y * oriented.z >= -radius * std::hypot(top, upright)
      && bottom * oriented.x + view.focal_y * oriented.z >= -radius * std::hypot(bottom, upright);
  }};
  // As wide a margin round what a screen hides, in the view that shows a pixel the widest.
  double spread{0};
  for(auto const &view : views) spread = std::max(spread, 8 * std::max(1.0, view.pixel_scale) / std::min(view.focal_x, view.focal_y));
  // To an eye that has got into a building, whose walls are hollow, every face shows and no screen hides anything.
  bool const indoors{!scenery.screens.empty() && in_solid(scenery, observer.position)};
  screened_view const screened{indoors ? std::span<resources::solid_box const>{} : scenery.screens, observer.position, spread};
  std::vector<resources::primitive const *> seen;                              // a piece's shapes that face the eye
  auto draw_piece{[&](unsigned int const index, maths::world_position const &position, maths::angles const &attitude){
    // the short way from the eye, across the world's ends where they lie between, as a piece's boxes are met
    view_point const offset{static_cast<double>(maths::dword(static_cast<int64_t>(position.x) - observer.position.x)),
                            static_cast<double>(maths::dword(static_cast<int64_t>(position.y) - observer.position.y)),
                            static_cast<double>(maths::dword(static_cast<int64_t>(position.z) - observer.position.z))};
    auto const relative{offset * 0.5};
    // model units are two world units; a piece whose nearest shape can be no nearer than its model's far distance draws
    // the far model, and that model's own from further
    double const distance{relative.length()};
    auto const *model{&scenery.models[index]};
    // the draw distance is in kilometres, 50,000 model units each, and holds the piece's own model, whatever stands in
    // its place from afar
    if(settings.draw_distance > 0 && distance - model->reach > settings.draw_distance * 50'000) return;
    while(model->far_model && (distance - model->reach) * 2 >= model->far_distance) model = &scenery.models[*model->far_model];
    if(model->shapes.empty()) return;
    auto const origin{rotate(rotation, relative)};
    // A piece out of every view draws nothing; one in any is offered to them all, each recording in its own.
    if(std::ranges::none_of(views, [&](view_parameters const &view){return reaches(view, origin, model->reach);})) return;
    auto const upright{maths::make_inverse_rotation(attitude)};
    // Nor does one wholly behind the world's screens, by a box around its shapes along the world's axes.
    if(!scenery.screens.empty()) {
      auto const &[low, high]{model->bounds};
      view_point const middle{rotate(upright, view_point{(low.x + high.x) * 0.5, (low.y + high.y) * 0.5, (low.z + high.z) * 0.5}) + relative};
      view_point const half{(high.x - low.x) * 0.5, (high.y - low.y) * 0.5, (high.z - low.z) * 0.5};
      auto across{[&](unsigned int const axis){
        auto const &row{upright.rows[axis]};
        return (std::abs(row.x * half.x) + std::abs(row.y * half.y) + std::abs(row.z * half.z)) / 32768.0 + 1;
      }};
      view_point const size{across(0), across(1), across(2)};
      if(screened.hides({view_point{middle - size}, view_point{middle + size}})) return;
    }
    // A face is drawn only to an eye in front of it, placed here in the model's own axes, or to one among the shapes, as in a parked car.
    view_point eye{0, 0, 0};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      auto const &row{upright.rows[axis]};
      eye -= view_point{static_cast<double>(row.x), static_cast<double>(row.y), static_cast<double>(row.z)} * (relative[axis] / 32768.0);
    }
    // Turning a piece rounds its rotation, which opens gaps a pixel or two wide between a wall's pieces, and what is behind
    // a screen isn't there to fill them. So an unturned piece takes the view's own rotation where there are screens.
    bool const as_viewed{!scenery.screens.empty() && attitude.heading == 0};
    double constexpr margin{4};
    auto const &[low, high]{model->bounds};
    bool const among{indoors || (eye.x > low.x - margin && eye.x < high.x + margin && eye.y > low.y - margin && eye.y < high.y + margin
                                 && eye.z > low.z - margin && eye.z < high.z + margin)};
    seen.clear();
    for(auto const &[shape, face] : std::views::zip(model->shapes, model->faces)) {
      if(among || !face || face->normal.x * eye.x + face->normal.y * eye.y + face->normal.z * eye.z > face->offset) seen.push_back(&shape);
    }
    draw_shapes(seen | std::views::transform([](resources::primitive const *const shape)->resources::primitive const &{return *shape;}),
                as_viewed ? rotation : maths::compose(rotation, upright), origin, views);
  }};
  for(auto const &piece : scenery.pieces) draw_piece(piece.model, piece.position, piece.attitude);
  for(auto const &stroller : scenery.strollers) {
    auto const now{stroll(stroller, observer.elapsed)};
    draw_piece(stroller.frames[now.frame], now.position, {.heading{now.heading}});
  }
}

void scene_renderer::draw_snow(resources::snowfall const &snow, camera const &observer, maths::rotation const &rotation,
                               std::span<view_parameters const> const views) {
  /// Flakes as plain white discs, which take nothing from any random stream; the depth buffer hides those behind anything
  // None shows inside the aircraft for an eye in it, or against any other eye: a camera may be anywhere while the player sits in one.
  double constexpr cabin{4'000};
  auto from_eye{[&](unsigned int const axis){
    return static_cast<double>(maths::dword(static_cast<int64_t>(observer.body->position[axis]) - observer.position[axis]));
  }};
  bool const seated{observer.body && observer.body->type == world::object_type::aircraft && std::hypot(from_eye(0), from_eye(1), from_eye(2)) < cabin};
  drawing.set_glow(0);
  for(auto const &flake : falling_snow(snow, observer.position, observer.elapsed, seated ? cabin : 400)) {
    auto const centre{rotate(rotation, flake.offset)};
    for(auto const &view : views) {
      double const ahead{view.rear ? -centre.x : centre.x};
      // Those well outside the view, by its whole width and height either side of its middle, are left out.
      bool const beside{std::abs(centre.y) * view.focal_x > (view.bounds.right - view.bounds.left) * ahead};
      bool const above_or_below{std::abs(centre.z) * view.focal_y > (view.bounds.bottom - view.bounds.top) * ahead};
      if(ahead < 1 || beside || above_or_below) continue;
      drawing.in(view).disc(view_point{centre}, flake.diameter, 15);
      ++statistics.discs;
    }
  }
}

void scene_renderer::draw_runway(auto const &shapes, maths::rotation const &matrix, view_point const &origin,
                                 std::span<view_parameters const> const views) {
  /// Joints go between the authored slab and its markings; side stripes and edge lines go on top
  auto const slab{std::ranges::empty(shapes) ? std::nullopt : runway_surface(*std::ranges::begin(shapes))};
  if(!slab) {
    draw_shapes(shapes, matrix, origin, views);
    return;
  }
  auto const artwork{runway_detail(*slab)};
  auto vertex{[&](view_point const &point){return rotate(matrix, point) + origin;}};
  // A model point's depth and screen offset in one view. A rear-view mirror reverses depth, as depth_raster does.
  auto screen{[&](perspective_view const &view, view_point const &point){
    auto const camera{vertex(point)};
    double const distance{view.rear ? -camera.x : camera.x};
    return view_point{distance, -camera.y * view.focal_x / distance, -camera.z * view.focal_y / distance};
  }};
  // Screen offset in pixels between two model points, or nothing where either is behind the view.
  auto offset{[&](perspective_view const &view, view_point const &from, view_point const &to)->std::optional<std::pair<double, double>> {
    auto const first{screen(view, from)};
    auto const second{screen(view, to)};
    if(first.x < 1.0 || second.x < 1.0) return std::nullopt;
    return std::pair{second.y - first.y, second.z - first.z};
  }};
  // Strokes are quads in the slab's plane, so they share its exact depth and keep the authored paint order.
  // In each view, each end widens to keep the stroke at least minimum_pixels thick on screen, measured
  // square to the stroke as drawn. Seen almost edge-on, widening stops at four times what distance alone
  // would need. A stroke is omitted from a view where the model-space step from its midpoint spans fewer
  // than minimum_spacing pixels: in the distance, joints would only blur the slab.
  auto strokes{[&](std::span<runway_stroke const> const lines, double const width, double const minimum_pixels, colour_index const colour,
                   view_point const &step = {}, double const minimum_spacing = 0.0){
    for(auto const &view : views) {
      auto draw{drawing.in(view)};
      for(auto const &line : lines) {
        view_point const from{line.from};
        view_point const to{line.to};
        auto const along{to - from};
        double const length{along.length()};
        if(length == 0.0) continue;
        if(minimum_spacing > 0.0) {
          auto const middle{(from + to) * 0.5};
          auto const spacing{offset(view, middle, middle + step)};
          if(spacing && std::hypot(spacing->first, spacing->second) < minimum_spacing) continue;
        }
        auto const forward{along * (1.0 / length)};
        view_point const left{-forward.y, forward.x, 0.0};
        auto extent{[&](view_point const &point){
          double span{width};
          if(auto const across{offset(view, point, point + left * width)}) {
            double thickness{std::hypot(across->first, across->second)};
            if(auto const ahead{offset(view, point, point + forward * width)}) {
              double const run{std::hypot(ahead->first, ahead->second)};
              if(run > 0.0) thickness = std::abs(across->first * ahead->second - across->second * ahead->first) / run;
            }
            double const limit{4.0 * minimum_pixels * screen(view, point).x / view.focal_x};
            span = std::max(width, thickness > 0.0 ? std::min(minimum_pixels * width / thickness, limit) : limit);
          }
          // Offsets of the stroke's right and left sides along `left`.
          return line.side == 0 ? std::pair{-span * 0.5, span * 0.5} : std::pair{0.0, span * line.side};
        }};
        auto const [first_right, first_left]{extent(from)};
        auto const [last_right, last_left]{extent(to)};
        std::array const quad{vertex(from + left * first_right), vertex(to + left * last_right), vertex(to + left * last_left), vertex(from + left * first_left)};
        draw.polygon(quad, colour);
        ++statistics.polygons;
      }
    }
  }};
  double constexpr minimum_joint_spacing{6.0};
  double constexpr minimum_stripe_spacing{4.0};
  draw_shapes(shapes | std::views::take(1), matrix, origin, views);
  strokes(artwork.transverse_joints, runway_artwork::joint_width, 1.0, runway_artwork::joint_colour,
          {static_cast<double>(runway_artwork::joint_spacing), 0.0, 0.0}, minimum_joint_spacing);
  strokes(artwork.longitudinal_joints, runway_artwork::joint_width, 1.0, runway_artwork::joint_colour,
          {0.0, static_cast<double>(runway_artwork::lane_width), 0.0}, minimum_joint_spacing);
  draw_shapes(shapes | std::views::drop(1), matrix, origin, views);
  // Side stripes stay inside the slab and edge lines outside it, so neither hides the other at any distance.
  // Stripes are omitted only where they would cover most of a distant slab.
  strokes(artwork.side_stripes, runway_artwork::stripe_width, 1.0, runway_artwork::stripe_colour,
          {0.0, (slab->y_max - slab->y_min) * 0.5, 0.0}, minimum_stripe_spacing);
  strokes(artwork.edges, runway_artwork::edge_width, 1.5, runway_edge_colour(palette[2]));
}

void scene_renderer::draw_views(std::span<view_parameters const> const views, maths::rotation const &rotation, colour_target *const view_colour,
                                std::span<render::rgba_pixel const> const sky) {
  /// Every thread draws the whole recording into its own bands of rows. Stippled colours take a random number for each pixel
  /// they reach, so each is drawn whole, in turn, by this thread, once the threads whose rows it reaches have drawn up to it
  int const height{static_cast<int>(indexed.height)};
  auto start{[&](row_band const &band){
    auto const first{static_cast<ptrdiff_t>(band.top) * indexed.width};
    auto const count{static_cast<ptrdiff_t>(band.bottom - band.top) * indexed.width};
    std::fill_n(indexed.pixels.begin() + first, count, uint8_t{0});
    std::fill_n(depth.begin() + first, count, 0.0f);
    for(auto view : views) {
      view.bounds.top = std::max(view.bounds.top, band.top);
      view.bounds.bottom = std::min(view.bounds.bottom, band.bottom);
      if(view.bounds.top >= view.bounds.bottom) continue;
      background(view, rotation);
      if(band.colour) band.colour->sky_and_ground(view, rotation, sky);
    }
  }};
  std::array<row_band, 1> const whole{row_band{0, height, view_colour}};
  if(!workers) {
    start(whole[0]);
    drawing.draw(0, drawing.size(), indexed, depth, whole, visual_random);
    return;
  }
  unsigned int const jobs{workers->threads()};
  unsigned int const bands{band_count(workers.get(), indexed.height)};
  // Each band draws through its own copy of the full-colour target, whose haze, lighting and glow the recording sets as
  // it goes, and keeps the bounds of the glowing pixels it marks apart from the others'.
  std::vector<colour_target> colours(view_colour ? bands : 0, view_colour ? *view_colour : colour_target{});
  std::vector<clip_rectangle> glow_marks(colours.size());
  for(size_t band{0}; band != colours.size(); ++band) colours[band].mark_glow_in(glow_marks[band]);
  // Job `job` draws bands job, job + jobs, ...: thin bands spread down the frame share out its busy rows.
  std::vector<std::vector<row_band>> job_bands(jobs);
  for(unsigned int band{0}; band != bands; ++band) {
    auto const [top, bottom]{band_rows(band, bands, indexed.height)};
    job_bands[band % jobs].push_back({top, bottom, view_colour ? &colours[band] : nullptr});
  }
  auto reaches{[](std::span<row_band const> const rows, std::pair<int, int> const &reach){
    return std::ranges::any_of(rows, [&](row_band const &band){return reach.first < band.bottom && band.top < reach.second;});
  }};
  // Nothing drawn in bands takes random numbers.
  std::vector<random_source> unused(jobs, visual_random);
  // Each job starts its bands, and works out the rows a share of the commands can reach.
  std::vector<std::pair<int, int>> reach(drawing.size());
  workers->run(jobs, [&](unsigned int const job){
    for(auto const &band : job_bands[job]) start(band);
    for(size_t i{drawing.size() * job / jobs}; i != drawing.size() * (job + 1) / jobs; ++i) reach[i] = drawing.rows(i, indexed, depth, unused[job]);
  });
  std::vector<size_t> turns;
  for(size_t i{0}; i != drawing.size(); ++i) {
    if(drawing.stippled(i)) turns.push_back(i);
  }
  std::vector<progress> arrived(jobs);                                         // How many turns each job has come to.
  progress taken;                                                              // How many turns have been drawn.
  workers->run(jobs, [&](unsigned int const job){
    auto const &mine{job_bands[job]};
    size_t first{0};
    for(unsigned int t{0}; t != turns.size(); ++t) {
      drawing.draw(first, turns[t], indexed, depth, mine, unused[job], reach);
      first = turns[t] + 1;
      if(!reaches(mine, reach[turns[t]])) continue;
      arrived[job].advance(t + 1);
      taken.wait_past(t);
    }
    drawing.draw(first, drawing.size(), indexed, depth, mine, unused[job], reach);
  }, [&]{
    size_t next{0};
    for(unsigned int t{0}; t != turns.size(); ++t) {
      // view_colour follows the recording's haze and lighting too.
      for(; next != turns[t]; ++next) {
        if(drawing.setting(next)) drawing.draw(next, next + 1, indexed, depth, whole, visual_random);
      }
      ++next;
      for(unsigned int job{0}; job != jobs; ++job) {
        if(reaches(job_bands[job], reach[turns[t]])) arrived[job].wait_past(t);
      }
      drawing.draw(turns[t], turns[t] + 1, indexed, depth, whole, visual_random);
      taken.advance(t + 1);
    }
  });
  for(auto const &marks : glow_marks) view_colour->add_glow_marks(marks);
}

void scene_renderer::draw_figure(figure_shapes const &shapes, maths::rotation const &rotation, view_point const &origin,
                                 std::span<view_parameters const> const views) {
  /// Every panel shows from both sides, and the face on the head from in front and behind, as on the original's figure
  auto place{[&](view_point const &point){return rotate(rotation, point) + origin;}};
  struct placed_panel {
    std::array<view_point, 4> corners;
    colour_index colour;
  };
  std::vector<placed_panel> panels;
  panels.reserve(shapes.panels.size());
  for(auto const &panel : shapes.panels) {
    placed_panel placed{.corners{}, .colour{geometry.colour(panel.colour)}};
    for(size_t i{0}; i != placed.corners.size(); ++i) placed.corners[i] = place(panel.corners[i]);
    panels.push_back(placed);
  }
  auto const head{place(shapes.head.centre)};
  for(auto const &view : views) {
    auto draw{drawing.in(view)};
    for(auto const &panel : panels) {
      draw.polygon(panel.corners, panel.colour);
      ++statistics.polygons;
    }
    draw.disc(view_point{head}, shapes.head.diameter, geometry.colour(shapes.head.colour));
    ++statistics.discs;
    for(auto const &mark : shapes.marks) {
      draw.disc(place(mark.centre), mark.diameter, geometry.colour(mark.colour), head.x);
      ++statistics.discs;
    }
    for(auto const &stroke : shapes.strokes) {
      // A line on a panel is drawn a hair nearer the eye, along its own sight lines, so that the panel never hides it.
      double const nearer{stroke.on_body ? 0.999 : 1.0};
      draw.line(place(stroke.from) * nearer, place(stroke.to) * nearer, geometry.colour(stroke.colour), stroke.on_head ? std::optional{head.x} : std::nullopt);
      ++statistics.lines;
    }
  }
}

void scene_renderer::attach(world_backend *const value) noexcept {
  /// A frame left drawing is never finished, and the old backend is told so
  if(value != backend) drop_waiting();
  backend = value;
}

bool gpu_draws(renderer_kind const chosen, world_backend const *const backend, render::video_mode const video) noexcept {
  /// The monochrome display keeps the CPU renderer's indexed look
  return backend && backend->failure().empty() && chosen == renderer_kind::gpu && video != render::video_mode::hercules;
}

bool scene_renderer::gpu_active(camera const &observer) const noexcept {
  /// The map keeps the CPU renderer's indexed look too
  return gpu_draws(settings.renderer, backend, video) && !observer.map_mode;
}

bool scene_renderer::dark_sky() const noexcept {
  /// Night: the sky colour is dark enough to show the stars, darken the sun and cast no shadows
  return (palette[11].red >> 2) + (palette[11].green >> 2) + (palette[11].blue >> 2) <= 48;
}

bool scene_renderer::beyond_draw_distance(world::placed_object const &object, camera const &observer) const noexcept {
  /// Objects past the configured draw distance are neither drawn nor shadowed
  double const distance{(view_point{object.position} - view_point{observer.position}).length_sq()};
  return settings.draw_distance > 0 && distance > settings.draw_distance * settings.draw_distance * 1e10;
}

scene_renderer::shadow_plan scene_renderer::plan_shadows(world::theatre const &theatre, camera const &observer,
                                                        std::span<shadow_caster const> const casters, bool const fading) const {
  /// Where each caster's shadow lands, if anywhere; with `fading`, as while the GPU draws, static shadows fade out along the ground
  shadow_plan plan;
  auto const sunlight{shadow_direction(theatre.sky, dark_sky())};
  if(!sunlight || casters.empty()) return plan;
  plan.sunlight = *sunlight;
  // Raised runways and walkable tops are platforms, with the world-aligned extents and heights that landing and walking use.
  for(auto const &object : theatre.objects) {
    if(!object.has(world::object_flag::present) || object.type == world::object_type::crater || beyond_draw_distance(object, observer)) continue;
    auto const &definition{geometry.definition(object.type)};
    auto const has{[&](world::object_property const property){return (definition.properties & std::to_underlying(property)) != 0;}};
    if(!has(world::object_property::runway) && !has(world::object_property::walkable)) continue;
    int32_t top{object.position.z};
    if(has(world::object_property::walkable) && has(world::object_property::raised_walking_surface)) {
      top = flight::raised_walking_height(object.position.z, object.collision_extents.z);
    }
    if(top <= 0) continue;
    view_point const centre{object.position};
    view_point const extents{object.collision_extents};
    plan.platforms.push_back({static_cast<double>(top), centre.x - extents.x, centre.x + extents.x, centre.y - extents.y, centre.y + extents.y});
  }
  // Each caster lands on the highest surface the sunlight through its origin reaches. A static object stands on the
  // ground, whatever the height of its origin, which may be its middle, and casts there in full, fading out far off,
  // and while fading, along the ground too.
  view_point const eye{observer.position};
  for(auto const &caster : casters) {
    view_point const position{caster.object.position};
    if(caster.fixed) {
      double const strength{static_shadow_reach(std::hypot(position.x - eye.x, position.y - eye.y) / 100.0)};
      unsigned int const coverage{shadow_coverage(strength)};
      if(coverage != 0) plan.landings.push_back({&caster, std::nullopt, coverage, fading ? long_shadow_steps(strength, *sunlight) : std::vector<shadow_step>{}});
      continue;
    }
    std::optional<double> surface;
    for(auto const &top : plan.platforms) {
      if(top.z > position.z || (surface && top.z <= *surface)) continue;
      auto const hit{flatten(position, *sunlight, top.z)};
      if(hit.x >= top.x_min && hit.x <= top.x_max && hit.y >= top.y_min && hit.y <= top.y_max) surface = top.z;
    }
    // A platform at or above the eye catches the shadow on a top that cannot be seen.
    if(surface && *surface >= observer.position.z) continue;
    unsigned int const coverage{shadow_coverage(shadow_strength((position.z - surface.value_or(0.0)) / 100.0))};
    if(coverage != 0) plan.landings.push_back({&caster, surface, coverage});
  }
  // A pixel darkens once, so the strongest shadow claims it first.
  std::ranges::stable_sort(plan.landings, std::ranges::greater{}, &shadow_plan::landing::coverage);
  return plan;
}

std::vector<scene_renderer::shadow_cast> scene_renderer::cast_shadows(shadow_plan const &plan, camera const &observer, maths::rotation const &rotation) const {
  /// Flatten each landing caster's polygons onto the surface below along the sunlight, from the models as this frame poses them
  std::vector<shadow_cast> casts;
  auto const &sunlight{plan.sunlight};
  auto const &platforms{plan.platforms};
  view_point const eye{observer.position};
  for(auto const &[caster_pointer, surface, coverage, fade] : plan.landings) {
    auto const &caster{*caster_pointer};
    // In the same steps as the indexed frame's levels, so that full colour shades a partial shadow as sixteen colours do.
    casts.emplace_back(level_strength(shadow_level(coverage)), coverage);
    view_point const position{caster.object.position};
    double const surface_z{surface.value_or(0.0)};
    auto const inverse{maths::make_inverse_rotation(caster.object.attitude)};
    bool const rotates{geometry.definition(caster.object.type).rotate_below_tier != 0};
    // Model units are two world centimetres, relative to the eye.
    auto const origin{(position - eye) * 0.5};
    double const plane{(surface_z - eye.z) * 0.5};
    auto placed{[&](maths::fixed_vector const &vertex){
      return (rotates ? rotate(inverse, view_point{vertex}) : view_point{vertex}) + origin;
    }};
    auto on_surface{[&](maths::fixed_vector const &vertex){return flatten(placed(vertex), sunlight, plane);}};
    auto draw{[&](std::vector<view_point> points){
      for(auto &point : points) point = rotate(rotation, point);
      casts.back().polygons.push_back(std::move(points));
    }};
    // On a platform, the shadow covers every platform top at that height, so it carries on across the seams between
    // runway pieces; the mask keeps overlapping tops from darkening a pixel twice. Tops wholly clear of it are skipped.
    auto cast{[&](std::vector<view_point> points){
      if(!surface) {
        draw(std::move(points));
        return;
      }
      if(points.empty()) return;
      auto const [x_low, x_high]{std::ranges::minmax(points | std::views::transform([](view_point const &point){return point.x;}))};
      auto const [y_low, y_high]{std::ranges::minmax(points | std::views::transform([](view_point const &point){return point.y;}))};
      for(auto const &top : platforms) {
        double const left{(top.x_min - eye.x) * 0.5};
        double const right{(top.x_max - eye.x) * 0.5};
        double const bottom{(top.y_min - eye.y) * 0.5};
        double const upper{(top.y_max - eye.y) * 0.5};
        if(top.z != *surface || x_high < left || x_low > right || y_high < bottom || y_low > upper) continue;
        draw(clip_to_rectangle(points, left, right, bottom, upper));
      }
    }};
    // A figure is placed along the world's axes; all its panels cast, and its head an ellipse.
    if(caster.figure) {
      auto on_ground{[&](view_point const &point){return flatten(point + origin, sunlight, plane);}};
      for(auto const &panel : caster.figure->panels) {
        std::vector<view_point> points;
        for(auto const &corner : panel.corners) points.push_back(on_ground(corner));
        cast(std::move(points));
      }
      cast(disc_shadow(on_ground(caster.figure->head.centre), caster.figure->head.diameter * 0.5, sunlight));
      continue;
    }
    // What of a static object lies on or below the surface, such as its markings and footings, casts nothing.
    double const resting{ground_shadow::resting_height * 50.0};
    // A static object's disc, round from every side, casts while its top stands above the surface, as do a fuel dump's
    // and an anti-aircraft site's resting on the ground; the survey marker's, which stands for its flat square far off,
    // never does.
    auto standing{[&](auto const &disc){
      return caster.object.type != world::object_type::survey_marker && placed(disc.position).z + disc.diameter * 0.5 > plane + resting;
    }};
    // A fading shadow's steps, each cast once the caster's shapes are sliced, in its own strength: each step's slice of
    // a face lies between its top and the step before's, the higher the farther along the ground.
    std::vector<std::vector<std::vector<view_point>>> steps(fade.size());
    auto step_top{[&](size_t const step){return plane + fade[step].top * 50.0;}};
    auto slice{[&](std::vector<view_point> points){
      for(size_t step{0}; step != fade.size() && !points.empty(); ++step) {
        auto part{clip_below(points, step_top(step))};
        points = clip_above(points, step_top(step));
        for(auto &point : part) point = flatten(point, sunlight, plane);
        if(!part.empty()) steps[step].push_back(std::move(part));
      }
    }};
    // Lines and points cast nothing; discs, such as heads, cast ellipses.
    auto cast_shape{[&](resources::primitive const &drawing){
      if(auto const *shape{std::get_if<resources::polygon>(&drawing)}) {
        std::vector<view_point> points;
        for(auto const &vertex : shape->vertices) points.push_back(placed(vertex));
        if(caster.fixed) {
          points = clip_above(points, plane);
          if(rests_on(points, plane, resting)) return;
        }
        if(!fade.empty()) {
          slice(std::move(points));
          return;
        }
        for(auto &point : points) point = flatten(point, sunlight, plane);
        cast(std::move(points));
      } else if(auto const *cloud{std::get_if<resources::disc_cloud>(&drawing)}) {
        for(auto const &disc : cloud->discs) {
          if(caster.fixed && !standing(disc)) continue;
          auto shadow{disc_shadow(on_surface(disc.position), disc.diameter * 0.5, sunlight)};
          if(fade.empty()) {
            cast(std::move(shadow));
            continue;
          }
          // A disc casts whole in the step it lies in; one across steps, its outline sliced as a face is.
          view_point const centre{placed(disc.position)};
          double const reach{disc.diameter * 0.5 * std::hypot(sunlight.x, sunlight.y)};
          size_t step{0};
          while(step != fade.size() && centre.z - reach > step_top(step)) ++step;
          if(step == fade.size()) continue;
          if(centre.z + reach <= step_top(step)) {
            steps[step].push_back(std::move(shadow));
          } else {
            slice(disc_outline(centre, disc.diameter * 0.5, sunlight));
          }
        }
      }
    }};
    if(caster.replacement) {
      for(auto const &shape : caster.replacement->shapes) cast_shape(shape);
    } else {
      for(auto const &command : geometry.commands(caster.model, model_octant(sunlight, inverse))) cast_shape(geometry.drawing(command.primitive_index));
    }
    for(size_t step{0}; step != steps.size(); ++step) {
      casts.emplace_back(level_strength(shadow_level(fade[step].coverage)), fade[step].coverage);
      for(auto &points : steps[step]) cast(std::move(points));
    }
  }
  // A fading shadow's far steps are cast after every stronger shadow, as the strongest claims a pixel first; the
  // landings come strongest first, so without a fade this keeps their order.
  std::ranges::stable_sort(casts, std::ranges::greater{}, &shadow_cast::coverage);
  return casts;
}

void scene_renderer::draw_shadows(std::span<shadow_cast const> const casts, std::span<view_parameters const> const views, bool const full_colour,
                                  std::vector<shadow_fragment> *const fragments) {
  /// Darken what the shadows cover, in each view, as its depth shows it, or record it for the backend to
  if(fragments) fragments->clear();
  if(casts.empty()) return;
  // The GPU's views in the palette's colours show through indexed.colour, but take the indexed frame's shades.
  shadows.resize(indexed.width, indexed.height, full_colour, fragments);
  shadows.veil(cloud_clearness);
  for(auto const &shadow : casts) {
    shadows.begin_caster(shadow.strength);
    for(auto const &points : shadow.polygons) {
      for(auto const &view : views) depth_raster{indexed, depth, view, visual_random}.shadow(points, shadow.coverage, shadows);
    }
  }
  // In full colour each shaded pixel darkens once, in the view that drew it; the mirror is drawn after the forward view.
  for(auto const &pixel : shadows.shaded_pixels()) {
    if(pixel.strength == 0) continue;
    int const x{static_cast<int>(pixel.index % indexed.width)};
    int const y{static_cast<int>(pixel.index / indexed.width)};
    auto const in_view{[&](view_parameters const &view){
      return x >= view.bounds.left && x < view.bounds.right && y >= view.bounds.top && y < view.bounds.bottom;
    }};
    auto const view{std::ranges::find_if(views.rbegin(), views.rend(), in_view)};
    if(view != views.rend()) indexed.colour->darken(*view, x, y, pixel.reciprocal_depth, pixel.strength, ground_shadow::shade);
  }
  shadows.clear();
}

void scene_renderer::configure(scene_settings const &value) {
  settings = value;
  fallback.reset();
  detail.density(settings.ground_points);
  detail.range(settings.ground_range);
  unsigned int const threads{settings.drawing_threads()};
  if(threads == 1) {
    workers.reset();
  } else if(!workers || workers->threads() != threads) {
    workers = std::make_shared<band_workers>(threads);
  }
}

void scene_renderer::configure_fallback(scene_settings const &value) {
  fallback = value;
}

void scene_renderer::fall_back() {
  if(fallback) configure(scene_settings{*fallback});
}

scene_renderer::scene_renderer(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, render::video_mode const video) :
  geometry{geometry},
  cockpit{cockpit},
  video{video} {
  settings.resolution = render::dimensions(video);
  /// Keep immutable world resources outside the renderer and own only frame-local display state
}

void scene_renderer::initialise(maths::world_position const &observer, random_source &/*random*/) {
  detail.density(settings.ground_points);
  detail.range(settings.ground_range);
  detail.update(observer, visual_random);
}

indexed_framebuffer const &scene_renderer::indexed_frame() const noexcept {
  /// The unified ending inherits the last indexed flight page without an RGBA quantization pass
  return indexed;
}
std::array<render::rgba_pixel, 16> const &scene_renderer::colours() const noexcept {
  /// Retain the actual flight palette, including theatre and mindbender changes, when handing off to SRATS
  return palette;
}
std::span<instrument_mark const> scene_renderer::instrument_marks() const noexcept {
  /// The marks as drawn, so that a capture can show what each needle read
  return panel_marks;
}
// What a frame keeps from drawing its views to finishing it.
struct scene_renderer::frame_state {
  // Its own output, deferred, and its buffers, exchanged with the renderer's while it waits; the GPU's ticket for it.
  render::framebuffer target{.pixels{}};
  indexed_framebuffer indexed;
  std::vector<float> depth;
  std::vector<uint8_t> cloud_clearness;
  std::uint64_t ticket{0};
  bool deferred{false};
  bool kept{false};                                                            // Kept on the GPU, to be finished there.
  bool backend_cockpit{false};                                                 // Kept, with the cockpit drawn by the backend too.
  bool read{false};                                                            // Deferred, whether its views are back.
  glow_sources glow;
  colour_target view_colour;
  std::array<view_parameters, 2> view_storage{};
  size_t views{0};
  colour_table palette{};                                                      // Before the palette's effects.
  vec3<uint16_t> palette_phase{0, 0, 0};
  uint8_t palette_brightness{255};
  bool cockpit{false};
  bool composite{false};
  bool full_colour{false};                                                     // The look's, whichever renderer draws it.
  bool glowing{false};
  glow_profile glow_spread{};
  std::vector<shadow_cast> casts;
  std::optional<screen_point> gunsight;
  double gunsight_scale{1.0};
  // Alternative cockpit bitmaps were not preserved: adapt the normal panel while rendering the world at its real selected resolution.
  indexed_framebuffer panel{.pixels{}};                                        // Empty until a cockpit is shown.
  bool panel_from_mask{false};                                                 // The panel is the mask's but for the pixels written since.
  drawn_rows panel_written;
  std::optional<std::vector<sharp_instruments::shape>> sharp_marks;
  std::shared_ptr<sharp_instruments const> sharp_dials;
  hud_drawing hud;                                                             // The third-person view's HUD, if the frame shows it.
#ifndef N64
  render::rgba_pixel hud_colour{hud_green};
#endif
  std::optional<clip_rectangle> mirror_bounds;                                 // Where its rear-view mirror goes, if it shows one,
  render::framebuffer mirror{.pixels{}};                                       // and the mirror's picture, exactly that size.
  double scale{1.0};
  double panel_top{0};
  double panel_left{0};
};

scene_renderer::frame_slots::frame_slots() noexcept = default;
scene_renderer::frame_slots::frame_slots(frame_slots const &) noexcept {}
scene_renderer::frame_slots &scene_renderer::frame_slots::operator=(frame_slots const &) noexcept {
  waiting.reset();
  spare.reset();
  return *this;
}
scene_renderer::frame_slots::~frame_slots() = default;

scene_renderer::mirror_view::mirror_view() noexcept = default;
scene_renderer::mirror_view::mirror_view(mirror_view const &other) : renderer{other.renderer ? std::make_unique<scene_renderer>(*other.renderer) : nullptr} {}
scene_renderer::mirror_view &scene_renderer::mirror_view::operator=(mirror_view const &other) {
  if(this != &other) renderer = other.renderer ? std::make_unique<scene_renderer>(*other.renderer) : nullptr;
  return *this;
}
scene_renderer::mirror_view::~mirror_view() = default;

void scene_renderer::draw_mirror(world::theatre const &theatre, camera const &observer, flight::aircraft_state const &aircraft, unsigned int const frame,
                                 uint16_t const timer, render::video_size const size, render::framebuffer &output) {
  /// As the cockpit's rear view shows it: from the pilot's seat, looking back along the aircraft, mirrored. The views of a
  /// frame share one camera and may not overlap, so the mirror, which lies over the third-person view, is a frame of
  /// its own, drawn here by the processor with the looks the processor draws, whichever renderer draws the view
  auto chosen{settings};
  chosen.resolution = size;
  chosen.horizontal_fov = hud_mirror_fov;
  chosen.renderer = renderer_kind::cpu;
  // Threads of its own gain it little, small as it is.
  chosen.render_threads = 1;
  chosen.chase_hud = false;
  bool const made{!mirror.renderer};
  if(made) mirror.renderer = std::make_unique<scene_renderer>(geometry, cockpit, video);
  mirror.renderer->configure(chosen);
  random_source unused{visual_random};
  if(made) mirror.renderer->initialise(aircraft.position, unused);
  camera eye{observer};
  eye.position = aircraft.position;
  eye.attitude = aircraft.attitude;
  eye.cockpit = eye.rear_view = eye.gunsight = eye.external = eye.mirror = false;
  eye.rearward = true;
  eye.subject.reset();
  eye.aim_point.reset();
  mirror.renderer->render(theatre, eye, frame, timer, unused, output);
}

void scene_renderer::drop_waiting() noexcept {
  if(slots.waiting && backend) backend->abandon(slots.waiting->ticket);
  slots.waiting.reset();
}

scene_renderer::frame_state &scene_renderer::spare_frame() {
  if(!slots.spare) slots.spare = std::make_unique<frame_state>();
  return *slots.spare;
}

void scene_renderer::exchange_buffers(frame_state &state) noexcept {
  std::swap(indexed, state.indexed);
  std::swap(depth, state.depth);
  std::swap(cloud_clearness, state.cloud_clearness);
}

render_statistics scene_renderer::render(world::theatre const &theatre, camera const &observer, unsigned int const frame,
                                        uint16_t const timer, random_source &simulation_random, render::framebuffer &output, instrument_telemetry const *const telemetry) {
  drop_waiting();
  // Finished on the GPU, the frame is read back whole, as the processor would have finished it.
  if(keeps(observer)) {
    if(render_kept(theatre, observer, frame, timer, simulation_random, output, telemetry) && !read_kept(output)) {
      // Lost on its way back, the frame is drawn again from where it began, as the CPU draws it.
      lose_kept();
      return render(theatre, observer, frame, timer, simulation_random, output, telemetry);
    }
    return statistics;
  }
  auto &state{spare_frame()};
  if(!draw_frame(theatre, observer, frame, timer, state, output, telemetry, false)) {
    // Should the GPU fail, this frame and the rest are drawn as the CPU draws them; only presentation state differs.
    indexed.colour = nullptr;
    fall_back();
    return render(theatre, observer, frame, timer, simulation_random, output, telemetry);
  }
  static_cast<void>(finish_frame(state, output));
  return statistics;
}

void scene_renderer::finish_on_gpu(bool const value) noexcept {
  finishing_on_gpu = value;
}

bool scene_renderer::keeps(camera const &observer) const noexcept {
  return finishing_on_gpu && gpu_active(observer) && backend->finishes_frames();
}

bool scene_renderer::render_kept(world::theatre const &theatre, camera const &observer, unsigned int const frame, uint16_t const timer,
                                 random_source &simulation_random, render::framebuffer &output, instrument_telemetry const *const telemetry) {
  if(!keeps(observer)) {
    render(theatre, observer, frame, timer, simulation_random, output, telemetry);
    return false;
  }
  drop_waiting();
  // Should the GPU fail to finish it, the CPU draws it again from where it began, as render_deferred does.
  kept_random = visual_random;
  kept_detail = detail;
  auto &state{spare_frame()};
  if(!draw_frame(theatre, observer, frame, timer, state, output, telemetry, false, true) || !finish_frame(state, output)) {
    lose_kept();
    render(theatre, observer, frame, timer, simulation_random, output, telemetry);
    return false;
  }
  return true;
}

void scene_renderer::lose_kept() {
  visual_random = kept_random;
  detail = kept_detail;
  indexed.colour = nullptr;
  fall_back();
}

bool scene_renderer::read_kept(render::framebuffer &output) {
  bool const read{backend && backend->read_finished(output)};
  render::mark_frame(render::frame_part::readback);
  return read;
}

render_statistics scene_renderer::render_deferred(world::theatre const &theatre, camera const &observer, unsigned int const frame,
                                                 uint16_t const timer, random_source &simulation_random, render::framebuffer &output, instrument_telemetry const *const telemetry) {
  if(!gpu_active(observer)) return render(theatre, observer, frame, timer, simulation_random, output, telemetry);
  // Should the frame before fail to come back, the CPU redraws this one from the state it began it in: the random stream,
  // and the ground's dots, which take from it when they are chosen afresh.
  auto const visual_before{visual_random};
  auto const detail_before{detail};
  auto drawn{std::move(slots.spare)};
  if(!drawn) drawn = std::make_unique<frame_state>();
  if(!draw_frame(theatre, observer, frame, timer, *drawn, output, telemetry, true)) {
    indexed.colour = nullptr;
    slots.spare = std::move(drawn);
    if(slots.waiting && !slots.waiting->read) {
      // The frame before is lost, with whatever came back of it; the CPU draws this one at once, as when the GPU gives
      // up before it. Failing to begin this one, the GPU had already taken from the stream, as when it fails to draw one.
      visual_random = visual_before;
      detail = detail_before;
    }
    fall_back();
    return render(theatre, observer, frame, timer, simulation_random, output, telemetry);
  }
  // The frame just begun keeps its buffers while it waits, and the one before it, read back as this one was begun, is
  // finished in them.
  exchange_buffers(*drawn);
  indexed.colour = nullptr;
  auto finishing{std::exchange(slots.waiting, std::move(drawn))};
  if(finishing) {
    exchange_buffers(*finishing);
    static_cast<void>(finish_frame(*finishing, output));
  }
  slots.spare = std::move(finishing);
  return statistics;
}

namespace {

// The palette as the frame shows it: cycled, as the mindbender cycles it, or else faded.
void show_palette(colour_table &colours, vec3<uint16_t> const &phase, uint8_t const brightness) {
  if(phase != vec3<uint16_t>{0, 0, 0}) {
    for(auto &colour : colours) {
      for(unsigned int axis{0}; axis != 3; ++axis) {
        auto &channel{axis == 0 ? colour.red : axis == 1 ? colour.green : colour.blue};
        uint8_t const cycled{static_cast<uint8_t>((channel >> 2) + (phase[axis] >> 8))};
        uint8_t const value{static_cast<uint8_t>((cycled & 64u) != 0 ? 63u - (cycled & 63u) : cycled & 63u)};
        channel = static_cast<uint8_t>((value << 2) | (value >> 4));
      }
    }
  }
  if(phase == vec3<uint16_t>{0, 0, 0}) render::fade_palette(colours, brightness);
}

} // anonymous namespace

bool scene_renderer::draw_frame(world::theatre const &theatre, camera const &observer, unsigned int const frame, uint16_t const timer,
                                frame_state &state, render::framebuffer &output, instrument_telemetry const *const telemetry, bool const deferred,
                                bool const kept) {
  /// Keep authored indexed artwork separate from the configurable 3D rendering surface.
  auto &random{visual_random};
  auto const size{settings.resolution};
  // A deferred frame draws into its own output, which reaches the caller's when it is finished; a kept frame's own
  // output takes what the processor draws over and around its views, which stay on the GPU.
  state.deferred = deferred;
  state.kept = kept;
  state.backend_cockpit = false;
  auto &target{deferred || kept ? state.target : output};
  indexed.width = target.width = size.width;
  indexed.height = target.height = size.height;
  indexed.monochrome = video == render::video_mode::hercules;
  indexed.pixels.resize(size.width * size.height);
  // Each band of rows clears its own part of both.
  depth.resize(indexed.pixels.size());
  target.pixels.resize(indexed.pixels.size());
  auto &panel{state.panel};
  auto &sharp_marks{state.sharp_marks};
  sharp_marks.reset();
  panel_marks.clear();
  // The third-person view of an aircraft flown shows what its panel would, as a HUD over the view: its mirror's picture
  // is drawn first, a frame of its own.
  bool const hud{telemetry && settings.chase_hud && observer.external && !observer.cockpit && !observer.map_mode};
  state.mirror_bounds.reset();
  if(hud && observer.mirror) {
    auto const bounds{hud_mirror_bounds({0, 0, static_cast<int>(size.width), static_cast<int>(size.height)})};
    if(bounds.left < bounds.right && bounds.top < bounds.bottom && bounds.top >= 0) {
      draw_mirror(theatre, observer, telemetry->aircraft, frame, timer,
                  {static_cast<unsigned int>(bounds.right - bounds.left), static_cast<unsigned int>(bounds.bottom - bounds.top)}, state.mirror);
      state.mirror_bounds = bounds;
    }
  }
  statistics = {};
  geometry.animate(frame);
  if(observer.particles) geometry.animate_particles(*observer.particles);
  set_palette(theatre, observer.position);
  state.palette_phase = observer.palette_phase;
  state.palette_brightness = observer.palette_brightness;
  auto palette_effects{[&observer](colour_table &colours){show_palette(colours, observer.palette_phase, observer.palette_brightness);}};
  bool const gpu{gpu_active(observer)};
  // The map keeps its indexed look. The full-colour view draws straight into the output, which the end skips for it.
  // The GPU's views reach the output first, as the full-colour view's do, in full colour when a modern look is on.
  bool const look{settings.full_colour() && !observer.map_mode};
  bool const full_colour{look && !gpu};
  bool const gpu_colour{look && gpu};
  // Time-of-day skies are the GPU renderer's alone, and colour haze's sky gradient: the CPU renderer never draws them.
  bool const skies{gpu_colour && settings.haze && settings.time_of_day_skies};
  bool const composite{full_colour || gpu};
  state.composite = composite;
  auto &view_colour{state.view_colour};
  view_colour = {};
  if(composite) view_colour = {target, palette, palette_effect_tables(palette_effects), indexed.monochrome, theatre_haze(theatre, palette), settings.smooth_edges};
  view_colour.haze = settings.haze;
  // The full-colour views' sky and ground, seen from the eye's height, whichever renderer draws them.
  // With time-of-day skies the GPU warms them before it shows them through the palette's effects.
  auto const sky_colours{look ? view_colour.sky_colours(observer.position.z * 0.5, palette[2], !skies) : std::vector<render::rgba_pixel>{}};
  indexed.colour = composite ? &view_colour : nullptr;
  // Either renderer marks the glowing pixels, and the frame's glow is spread from them on the CPU.
  bool const glowing{look && settings.glow};
  state.glowing = glowing;
  if(glowing) view_colour.record_glow(state.glow);
  state.cockpit = observer.cockpit;
  if(observer.cockpit) {
    // Each frame's panel starts from its own pixels, worked out from the mask once.
    if(!cockpit_panel) {
      indexed_framebuffer made;
      for(unsigned int i{0}; i != made.pixels.size(); ++i) made.pixels[i] = (cockpit[i / 8] & (0x80u >> (i & 7))) != 0 ? 7 : 0;
      // The original scene overwrites the raw mask's diagonal construction line; adapt only the actual lower panel.
      std::fill_n(made.pixels.begin(), cockpit_view.bounds.bottom * made.width, 0);
      cockpit_panel = std::make_shared<indexed_framebuffer const>(std::move(made));
    }
    // The last frame drew into it only where its log says, so those pixels are put back.
    if(state.panel_from_mask) {
      auto const &drawn{state.panel_written};
      for(size_t y{0}; y != drawn.blocks.size(); ++y) {
        auto const row{static_cast<ptrdiff_t>(y * panel.width)};
        drawn.runs(drawn.blocks[y], panel.width, [&](unsigned int const left, unsigned int const right){
#ifdef N64
          // Each run is written whole, so the lines wholly inside it needn't be read first.
          n64::claim_range(panel.pixels.data() + row + left, panel.pixels.data() + row + right);
#endif
          std::copy(cockpit_panel->pixels.begin() + row + left, cockpit_panel->pixels.begin() + row + right, panel.pixels.begin() + row + left);
        });
      }
    } else {
      panel = *cockpit_panel;
    }
    state.panel_from_mask = true;
    state.panel_written.clear(panel.width, panel.height);
  }
  auto &view_storage{state.view_storage};
  view_storage = {observer.cockpit ? cockpit_view : full_view, rear_view};
  view_storage[0].rear = observer.rearward;
  double const available{std::min(size.width / 640.0, size.height / 350.0)};
  double const scale{available >= 1.0 ? std::floor(available) : available};
  double const panel_top{size.height - 350.0 * scale};
  double const panel_left{(size.width - 640.0 * scale) * 0.5};
  state.scale = scale;
  state.panel_top = panel_top;
  state.panel_left = panel_left;
  auto scaled_x{[&](double const x){return static_cast<int>(std::lround(panel_left + x * scale));}};
  auto scaled_y{[&](double const y){return static_cast<int>(std::lround(panel_top + y * scale));}};
  int const cockpit_top{scaled_y(200)};
  view_storage[0].bounds = {0, 0, static_cast<int>(size.width), observer.cockpit ? cockpit_top : static_cast<int>(size.height)};
  double const focal{size.width * 0.5 / std::tan(settings.horizontal_fov * 3.141592653589793 / 360.0)};
  view_storage[0].focal_x = focal;
  // The render target uses square pixels; DOS's unequal focal lengths compensated for its display.
  view_storage[0].focal_y = focal;
  view_storage[0].centre_x = size.width * 0.5;
  view_storage[0].centre_y = view_storage[0].bounds.bottom * 0.5;
  double const native_width{static_cast<double>(render::dimensions(video).width)};
  view_storage[0].pixel_scale = size.width / native_width;
  view_storage[1] = {
    .bounds{std::max(0, scaled_x(168)), scaled_y(254), std::min(static_cast<int>(size.width), scaled_x(472)), scaled_y(345)},
    .focal_x{150 * scale},
    .focal_y{150 * scale},
    .centre_x{panel_left + 320 * scale},
    .centre_y{panel_top + 299 * scale},
    .rear{true},
    .pixel_scale{640.0 * scale / native_width},
  };
  if(observer.orb_distortion != 0) {
    int16_t const amount{maths::word(observer.orb_distortion)};
    auto const horizontal_phase{static_cast<maths::angle>(maths::cosine(static_cast<maths::angle>(frame * 3111u)))};
    double const distortion_scale{focal / 300.0};
    view_storage[0].focal_x += (maths::multiply(maths::sine(horizontal_phase), amount) - amount / 2) * distortion_scale;
    view_storage[0].focal_y += (maths::multiply(maths::sine(static_cast<maths::angle>(frame << 12)), amount) - amount / 2) * distortion_scale;
  }
  state.views = observer.cockpit && observer.rear_view ? 2u : 1u;
  std::span<view_parameters const> const views{view_storage.data(), state.views};
  auto const rotation{maths::make_rotation(observer.attitude)};
  drawing.begin(views);
#ifdef N64
  posed_kept.clear();
#endif

  draw_ground_and_stars(theatre, observer, rotation, views, random, skies);
  auto sky{theatre.sky};
  if(dark_sky()) sky.sun_colour = 15;
  geometry.configure_sun(sky);
  maths::angle const sun_angle{theatre.sky.sun_angle};
  maths::fixed_vector const sun_relative{0, maths::multiply(maths::negate(maths::sine(sun_angle)), 1000), maths::multiply(maths::cosine(sun_angle), 1000)};
  auto const sun_origin{rotate(rotation, view_point{sun_relative})};
  drawing.set_haze(false);
  draw_model(resources::geometry_bank::sun_model, 0, rotation, sun_origin, views, {.whole{true}});
  drawing.set_haze(true);
  if(look && settings.sun_lighting) drawing.set_light(theatre_light(theatre, palette, sun_origin));
  std::optional<sky_frame> time_of_day;
  if(skies) time_of_day = frame_sky(theatre, palette, sun_origin, observer.position.z * 0.5);

  // The sun is infinitely distant: its billboard must not occlude scenery.
  drawing.clear_depth_buffer();
  // Room for every object and the players, so that the list never moves as it grows; and the objects present, in order,
  // for the radar below, as the theatre doesn't change while the frame is drawn.
  std::vector<visible_object> visible;
  visible.reserve(theatre.objects.size() + 2);
  present_objects.clear();
  for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    auto const &object{theatre.objects[i]};
    if(!object.has(world::object_flag::present)) continue;
    present_objects.push_back(&object);
    if(beyond_draw_distance(object, observer)) continue;
    if(auto item{visibility(object, geometry.definition(object.type), observer.position, geometry.appearance(object))}) visible.push_back(std::move(*item));
  }
  // The player on foot is drawn with the player model.
  auto as_player{[&](world::placed_object const &object){
    auto appearance{geometry.appearance(object)};
    if(object.type == world::object_type::ground_crew) {
      appearance = {resources::geometry_bank::player_model, resources::geometry_bank::player_model, resources::geometry_bank::player_model};
    }
    return visibility(object, geometry.definition(object.type), observer.position, appearance);
  }};
  if(observer.subject) {
    if(auto item{as_player(*observer.subject)}) visible.push_back(*item);
  }
  if(observer.rival) {
    if(auto item{as_player(*observer.rival)}) visible.push_back(*item);
  }
  if(!observer.map_mode) {
    // Sorting the objects' places gives the order sorting the objects would, moving less.
    std::vector<uint32_t> order(visible.size());
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::stable_sort(order, [&visible](uint32_t const left, uint32_t const right){
      auto const &lhs{visible[left]};
      auto const &rhs{visible[right]};
      // Paint ground surfaces first; depth testing resolves solid intersections, while authored overlay order survives.
      if(lhs.ground_first != rhs.ground_first) return lhs.ground_first;
      return lhs.distance > rhs.distance;
    });
    std::vector<visible_object> sorted;
    sorted.reserve(visible.size());
    for(auto const index : order) sorted.push_back(visible[index]);
    visible.swap(sorted);
  }
  if(observer.map_mode) {
    // survey markers blink independently of the stopped actor timers
    geometry.set_map_colours(timer);
  }
  uint8_t const shared_random{observer.particles ? observer.particles->colour() : geometry.colour(0x31b6)};
  bool const radar_active{std::ranges::any_of(present_objects, [&observer](auto const *const present){
    auto const &object{*present};
    if(object.type != world::object_type::control_tower) return false;
    auto const delta{vec3<int64_t>{object.position} - vec3<int64_t>{observer.position}};
    if(std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)}) >= 1'048'576) return false;
    return maths::magnitude({maths::word(static_cast<int32_t>(delta.x >> 6)), maths::word(static_cast<int32_t>(delta.y >> 6)), maths::word(static_cast<int32_t>(delta.z >> 6))}) <= 5200;
  })};
  // Living people: crew and the pilot on foot as the original's flat figures, jointed and posed from what this frame shows.
  bool const living{settings.living_people && !observer.map_mode};
  std::vector<maths::world_position> runways;
  if(living) {
    // Crew undrawn for 256 frames, about four seconds, are forgotten: moved or removed, they leave nothing behind, and
    // seen again they turn as first seen.
    ++crew_frame;
    std::erase_if(crew_turns, [&](auto const &crew){return crew_frame - crew.second.frame > 256;});
    for(auto const &object : theatre.objects) {
      if(object.has(world::object_flag::present) && (geometry.definition(object.type).properties & std::to_underlying(world::object_property::runway)) != 0) runways.push_back(object.position);
    }
    auto const &player{observer.player};
    if(observer.subject && observer.subject->type == world::object_type::ground_crew && player && player->on_foot) {
      stride.advance(observer.subject->position, observer.subject->attitude.heading * 2 * std::numbers::pi / 65536,
                     player->walking && player->standing, timer);
    } else {
      stride.reset();
    }
    if(observer.rival && observer.rival->type == world::object_type::ground_crew && observer.rival_player) {
      rival_stride.advance(observer.rival->position, observer.rival->attitude.heading * 2 * std::numbers::pi / 65536,
                           observer.rival_player->walking && observer.rival_player->standing, timer);
    } else {
      rival_stride.reset();
    }
  } else {
    crew_turns.clear();
  }
  auto person{[&](world::placed_object const &object){
    double const heading{object.attitude.heading * 2 * std::numbers::pi / 65536};
    // The pilot is the chase camera's subject, or in first person the body that casts only a shadow; or the other player's.
    bool const followed{observer.subject && &object == &*observer.subject};
    bool const other{observer.rival && &object == &*observer.rival};
    auto const &player{other ? observer.rival_player : observer.player};
    if(followed || other || (observer.body && &object == &*observer.body)) {
      // The pilot's red shirt, and no face on the back of the head, as the on-foot player model has them.
      figure_colours const pilot{.shirt{12}, .trousers{0x6d13}, .face{false}};
      if(player && !player->standing) {
        std::optional<double> canopy;
        if(player->parachute) canopy = std::clamp(player->swing * 2 * std::numbers::pi / 65536, -0.5, 0.5);
        return build_figure(pose(airborne(player->climb, player->parachute)), heading, pilot, canopy);
      }
      // The stride steps only while the chase view shows the pilot, so in first person the body stands.
      stride_state const standing;
      auto const &steps{followed ? stride : other ? rival_stride : standing};
      return build_figure(pose(walking(steps.phase, steps.amplitude)), heading, pilot);
    }
    uint32_t const seed{(static_cast<uint32_t>(object.position.x) * 73'856'093u) ^ (static_cast<uint32_t>(object.position.y) * 19'349'663u)};
    // Crew within 500 metres of a runway wave aircraft in.
    bool const near_runway{std::ranges::any_of(runways, [&](maths::world_position const &runway){
      return std::hypot(static_cast<double>(runway.x) - object.position.x, static_cast<double>(runway.y) - object.position.y) < 50'000;
    })};
    auto const attention{player ? notice(object.position, *player, near_runway) : crew_attention{}};
    auto angles{crew_standing()};
    if(attention.wave > 0) angles = blend(angles, crew_waving(timer / 1024.0 + (seed & 1023u) / 1024.0), attention.wave);
    angles = blend(angles, crew_gesture(), object.pose == world::model_pose::gesture ? 1.0 : attention.gesture);
    angles = idle(angles, timer, seed);
    // The figure shows the same face on both sides, so first seen it turns from its own heading the short way to face
    // the player from either side, as far as their attention; after that, it turns from where it was drawn.
    double const aim{heading + attention.turn * std::remainder(attention.heading - heading, std::numbers::pi)};
    auto const [turning, first]{crew_turns.try_emplace({object.position.x, object.position.y, object.position.z, object.attitude.heading},
                                                       drawn_crew{.turn{.heading{aim}, .timer{timer}}})};
    turning->second.frame = crew_frame;
    double const drawn{first ? aim : turning->second.turn.follow(heading, attention.heading, attention.turn, timer)};
    return build_figure(pose(angles), drawn, {.shirt{0x6d15}, .trousers{0x6d13}});
  }};
  bool const aircraft_shadowed{settings.aircraft_shadows && !observer.map_mode};
  bool const building_shadowed{settings.building_shadows && !observer.map_mode};
  bool const shadowed{aircraft_shadowed || building_shadowed};
  std::vector<shadow_caster> casters;
  auto figured{[&](world::placed_object const &object){
    return living && object.type == world::object_type::ground_crew && (object.pose == world::model_pose::normal || object.pose == world::model_pose::gesture);
  }};
  // Replacement models are the GPU renderer's alone: the CPU renderer, collisions and gameplay keep the original models.
  auto const *const replacements{gpu && settings.replacement_models ? &resources::embedded_replacements() : nullptr};
  // A world's own models are drawn by both renderers, whatever the setting, in place of the original's or a replacement.
  auto drawn{[&](world::object_type const type, resources::model_address const model) -> resources::replacement_model const * {
    if(theatre.models) {
      if(auto const *const own{theatre.models->find(type, model)}) return own;
    }
    return replacements ? replacements->find(type, model) : nullptr;
  }};
  // The player's aircraft shows its controls on the model drawn for it, a world's own or a replacement, whose control
  // surfaces follow them from frame to frame, drawn or not, so that a change of view finds them where they are.
  std::optional<resources::control_positions> controls;
  if((replacements || theatre.models) && observer.surfaces) {
    controls = surface_positions.follow(*observer.surfaces, observer.elapsed);
  } else if(!theatre.models && (!settings.replacement_models || !gpu_draws(settings.renderer, backend, video))) {
    // With neither a world's own models nor replacements to draw, their being off or the CPU drawing, the surfaces are
    // forgotten. The map's and the mission builder's frames, or the player with no aircraft, leave them as they are, as
    // the wingtip vapour's path is left: they pick up again afterwards, and start at their controls if the clock has
    // moved on more than half a second.
    surface_positions.reset();
  }
  auto turned_by_controls{[&](world::placed_object const &object){
    if(!controls || std::ranges::all_of(*controls, [](double const position){return position == 0;})) return false;
    // Flown in person, the aircraft is the camera's subject; by remote control or left parked, one of the theatre's objects.
    if(observer.subject && &object == &*observer.subject) return object.type != world::object_type::ground_crew;
    return observer.surfaces->object < theatre.objects.size() && &object == &theatre.objects[observer.surfaces->object];
  }};
  // a world's own scenery is drawn by both renderers, before its objects; the map shows the objects alone
  if(theatre.scenery && !observer.map_mode) draw_scenery(*theatre.scenery, observer, rotation, views);
  if(!visible.empty()) geometry.prepare_frame_colours(frame, timer, shared_random, radar_active);
  for(auto const &item : visible) {
    auto const &object{*item.object};
    auto const origin{rotate(rotation, item.relative)};
    auto model{item.model};
    // A stage that no replacement names, such as damage or a wreck, keeps its original model.
    auto const *const replacement{drawn(object.type, model)};
#ifdef N64
    if(!replacement && !figured(object) && !aircraft_shadowed && !building_shadowed && !settings.glow) {
      // What no view shows is left out before its shapes are gone through. Its colours are the next object's to set, but for a
      // shard's or a portal's, which stay for those after it that have none.
      double const radius{model_radius(model)};
      if(out_of_view(radius, origin, views)) {
        if(object.shard_colour || object.portal_colour) geometry.prepare_object_colours(object, timer, shared_random);
        ++statistics.objects;
        continue;
      }
      if(settings.simple_models > 0 && radius * views[0].focal_x < settings.simple_models * std::abs(origin.x)) {
        auto const levels{geometry.appearance(object)};
        if(model == levels.near && levels.middle != 0) model = levels.middle;
      }
      // A round, a puff or an explosion is a single disc, the same however it is turned. No rule sets a round's colour.
      auto const shapes{geometry.commands(model, 0)};
      auto const *const discs{shapes.size() == 1 ? std::get_if<resources::disc_cloud>(&geometry.drawing(shapes.front().primitive_index)) : nullptr};
      if(discs && discs->discs.size() == 1 && discs->discs.front().position == maths::fixed_vector{0, 0, 0} && !discs->discs.front().surface_anchor) {
        if(object.type != world::object_type::bullets) geometry.prepare_object_colours(object, timer, shared_random);
        auto const &disc{discs->discs.front()};
        for(auto const &view : views) {
          drawing.in(view).disc(view_point{origin}, disc.diameter, geometry.colour(disc.colour), std::nullopt);
          ++statistics.discs;
        }
        ++statistics.objects;
        continue;
      }
    }
#endif
    geometry.prepare_object_colours(object, timer, shared_random);
    auto const inverse{maths::make_inverse_rotation(object.attitude)};
    auto const matrix{geometry.definition(object.type).rotate_below_tier != 0 ? maths::compose(rotation, inverse) : rotation};
    std::optional<figure_shapes> figure;
    if(figured(object)) {
      figure = person(object);
      draw_figure(*figure, rotation, origin, views);
    } else if(settings.runway_detail && item.ground_first && !observer.map_mode) {
      if(replacement) {
        draw_runway(std::span{replacement->shapes}, matrix, origin, views);
      } else {
        draw_runway(painter_list(geometry, geometry.commands(item.model, model_octant(item.relative, inverse))), matrix, origin, views);
      }
    } else if(replacement && !replacement->parts.empty() && turned_by_controls(object)) {
#ifdef N64
      // The recording keeps a model's corners where they are, for the backend to draw them from.
      draw_shapes(std::span{posed_kept.emplace_back(resources::posed_shapes(*replacement, *controls))}, matrix, origin, views,
                  object_glow(object.type, item.model));
#else
      draw_shapes(resources::posed_shapes(*replacement, *controls), matrix, origin, views, object_glow(object.type, item.model));
#endif
    } else if(replacement) {
      draw_shapes(std::span{replacement->shapes}, matrix, origin, views, object_glow(object.type, item.model));
    } else {
      draw_model(model, model_octant(item.relative, inverse), matrix, origin, views, object_glow(object.type, model));
    }
    ++statistics.objects;
    if(aircraft_shadowed && casts_shadow(object.type)) {
      casters.push_back({object, item.model, std::move(figure), replacement});
    } else if(building_shadowed && !item.ground_first && casts_static_shadow(object.type, theatre.slalom)) {
      // Runways on the ground lie flat and cast nothing.
      casters.push_back({object, item.model, std::nullopt, replacement, true});
    }
  }
  // In first person the player's own walker or aircraft is not drawn, but still casts its shadow.
  if(aircraft_shadowed && observer.body && !observer.external) {
    if(auto const item{as_player(*observer.body)}) {
      auto const *const own{drawn(observer.body->type, item->model)};
      casters.push_back({*observer.body, item->model, figured(*observer.body) ? std::optional{person(*observer.body)} : std::nullopt, own});
    }
  }
  if(observer.map_mode && (observer.position.z >> 16) >= 8) {
    world::placed_object const marker{
      .position{maths::world_position{observer.map_position}},
      .attitude{},
      .type{world::object_type::internal_aircraft},
      .flags{0x131},
    };
    auto definition{geometry.definition(world::object_type::internal_aircraft)};
    auto constexpr address{resources::geometry_bank::map_marker_model};
    definition.models = {address, address, address};
    if(auto const item{visibility(marker, definition, observer.position, definition.models)}) {
      draw_model(address, 0, rotation, rotate(rotation, item->relative), views.first(1));
    }
  }
  if(telemetry && !observer.external && telemetry->aircraft.throttle <= 50) {
    auto const &aircraft{telemetry->aircraft};
    auto const offset{maths::transform(maths::make_inverse_rotation(aircraft.attitude), maths::fixed_vector{10, 0, -900})};
    world::placed_object propeller{
      .position{aircraft.position + maths::world_position{offset}},
      .attitude{
        .heading{aircraft.attitude.heading},
        .pitch{aircraft.attitude.pitch},
        .roll{static_cast<maths::angle>(-static_cast<uint32_t>(timer) * (aircraft.throttle - 10) * 2)},
      },
      .type{world::object_type::propeller},
      .flags{1},
    };
    auto const &definition{geometry.definition(propeller.type)};
    if(auto const item{visibility(propeller, definition, observer.position, geometry.appearance(propeller))}) {
      auto const inverse{maths::make_inverse_rotation(propeller.attitude)};
      auto const matrix{maths::compose(rotation, inverse)};
      auto const origin{rotate(rotation, item->relative)};
      draw_model(item->model, model_octant(item->relative, inverse), matrix, origin, views.first(1));
    }
  }
  // nor does it snow round an eye that has got into a building
  if(theatre.scenery && theatre.scenery->snow && !observer.map_mode && !in_solid(*theatre.scenery, observer.position)) draw_snow(*theatre.scenery->snow, observer, rotation, views);
  auto const plan{shadowed ? plan_shadows(theatre, observer, casters, gpu) : shadow_plan{}};
  // Clouds are the GPU renderer's alone: the CPU renderer never draws them. They are shown through the palette's
  // effects, a fade or colour cycling, in the original colours as in full colour, where they are hazed as the view is.
  // They are made ready with the rest of the scene.
  std::optional<cloud_frame> clouds;
  if(gpu && settings.clouds) {
    clouds = frame_clouds(theatre, palette, view_colour.effect_tables(), observer.position, observer.elapsed, rotation, view_point{sun_relative},
                          look && settings.sun_lighting, settings.draw_distance);
  }
  // Propeller discs and wingtip vapour are the GPU renderer's alone too, on the aircraft the player flies wherever a view
  // shows it: the chase view's subject, or the object a camera outside shows it as, but not from its own cockpit. Its
  // propeller turns with its throttle, and its wingtips trail vapour along the path the frames have shown it on.
  std::optional<prop_vapour_frame> details;
  if(gpu && settings.prop_vapour && observer.flown) {
    auto const &flown{*observer.flown};
    vapour.advance(flown, observer.elapsed);
    // The aircraft by which object it is, never by where it is: the chase view's copy of it, or its own object as a
    // camera outside shows it. Another aircraft at the same place is not it.
    auto const *const own{flown.object < theatre.objects.size() ? &theatre.objects[flown.object] : nullptr};
    auto const *const subject{observer.subject ? &*observer.subject : nullptr};
    auto const shown{std::ranges::find_if(visible, [own, subject](visible_object const &item){
      auto const type{item.object->type};
      return (type == world::object_type::aircraft || type == world::object_type::internal_aircraft) && (item.object == own || item.object == subject);
    })};
    if(shown != visible.end()) {
      prop_vapour_frame added;
      added.colour(theatre, view_colour.effect_tables());
      added.add_trails(vapour, observer.position, rotation, observer.elapsed);
      if(shown->model == propeller_model && !flown.experimental) {
        added.add_disc(maths::compose(rotation, maths::make_inverse_rotation(shown->object->attitude)), rotate(rotation, shown->relative),
                       engine_speed(flown.throttle));
      }
      if(!added.triangles.empty()) details = std::move(added);
    }
  } else if(!settings.prop_vapour || !gpu_draws(settings.renderer, backend, video)) {
    // With the look off or the CPU drawing, the path goes. The map's frames, or the player out of the aircraft, leave it
    // as it is: the path picks up again after them, and starts again if the clock has moved on more than half a second.
    vapour.reset();
  }
  // Dust and smoke are the GPU renderer's alone too, drawn after the clouds. What they remember of touchdowns, explosions
  // and the aircraft's path is noted only in the frames that draw them, and a frame that does not breaks what follows on.
  // Plumes rise over the wrecks whose fires glow; vehicles raise no dust from runways' paving.
  std::optional<smoke_frame> smoke;
  if(gpu && settings.dust_smoke) {
    std::vector<unsigned int> burning;
    std::vector<paving> paved;
    for(unsigned int index{0}; index != theatre.objects.size(); ++index) {
      auto const &object{theatre.objects[index]};
      if(!object.has(world::object_flag::present)) continue;
      if(object_glow(object.type, geometry.appearance(object).near).fires) burning.push_back(index);
      auto const &definition{geometry.definition(object.type)};
      if((definition.properties & std::to_underlying(world::object_property::runway)) != 0) {
        paved.push_back({vec3<double>{object.position}, vec3<double>{definition.collision_extents}});
      }
    }
    smoke_history.observe(theatre, paved, observer.wake, observer.elapsed, burning);
    double const range{smoke_frame::visible(settings.draw_distance)};
    auto const puffs{dust_smoke_field(theatre, burning, smoke_history, observer.wake, view_point{observer.position}, observer.elapsed, range)};
    smoke = frame_dust_smoke(theatre, palette, view_colour.effect_tables(), puffs, observer.position, rotation, view_point{sun_relative},
                             look && settings.sun_lighting, settings.draw_distance);
  } else {
    smoke_history.lapse();
  }
  // So is the ground texture, lit as the clouds are.
  std::optional<ground_frame> ground;
  if(gpu && settings.ground_texture) {
    ground = frame_ground(theatre, palette, view_colour.effect_tables(), observer.position, view_point{sun_relative}, look && settings.sun_lighting);
  }
  render::mark_frame(render::frame_part::scene);
  cloud_clearness.clear();
  if(gpu && kept) {
    // The backend keeps the views, and with them what finishing the frame on the GPU needs of them; around and over them
    // the frame's own output shows only what the processor draws, and elsewhere nothing. A backend that draws the
    // cockpit too takes the panel's own pixels instead, when the processor draws nothing else around and over them.
    state.backend_cockpit = backend->draws_cockpit_itself() && !hud && !settings.sharp_instruments;
#ifndef N64
    state.backend_cockpit = state.backend_cockpit && !observer.guide;
#endif
    if(!state.backend_cockpit) {
      for(auto const &view : views) {
        for(int y{view.bounds.top}; y < view.bounds.bottom; ++y) {
          auto const row{target.pixels.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(y) * size.width)};
          std::fill(row + view.bounds.left, row + view.bounds.right, render::rgba_pixel{0, 0, 0, 0});
        }
      }
      std::ranges::fill(indexed.pixels, 0);
    }
    auto shown{palette};
    palette_effects(shown);
    bool const casting{!plan.landings.empty()};
    world_frame drawn{size, views, rotation, shown, frame, gpu_colour ? &view_colour : nullptr, sky_colours, glowing ? &state.glow : nullptr,
                      std::span<float>{}, std::span<uint8_t>{}, clouds ? &*clouds : nullptr, std::span<uint8_t>{},
                      time_of_day ? &*time_of_day : nullptr, details ? &*details : nullptr, smoke ? &*smoke : nullptr, ground ? &*ground : nullptr};
    drawn.keep_depths = casting;
    drawn.keep_indices = casting && !gpu_colour;
    drawn.keep_clearness = (clouds || smoke || details) && casting;
    if(!backend->draw_kept(drawn, drawing)) return false;
    render::mark_frame(render::frame_part::draw);
  } else if(gpu) {
    // The backend draws the views from the recording; the cockpit panel and gunsight go around and over them as ever.
    std::ranges::fill(indexed.pixels, 0);
    auto shown{palette};
    palette_effects(shown);
    // With shadows landing, the backend hands back the depth buffer they are cast on, and in the palette's colours the
    // indexed frame they shade; with none, draw_shadows reads neither, and in full colour it reads only the depths.
    bool const casting{!plan.landings.empty()};
    // Shadows land on the finished frame, after the clouds, dust, smoke, discs and vapour: the backend says how much of each
    // pixel they let show through, for the shadows to darken no more of it.
    if((clouds || smoke || details) && casting) cloud_clearness.resize(indexed.pixels.size());
    world_frame const drawn{size, views, rotation, shown, frame, gpu_colour ? &view_colour : nullptr, sky_colours, glowing ? &state.glow : nullptr,
                            casting ? std::span{depth} : std::span<float>{}, casting && !gpu_colour ? std::span{indexed.pixels} : std::span<uint8_t>{},
                            clouds ? &*clouds : nullptr, cloud_clearness, time_of_day ? &*time_of_day : nullptr, details ? &*details : nullptr,
                            smoke ? &*smoke : nullptr, ground ? &*ground : nullptr};
    if(deferred) {
      // The frame before is read back first, just before this one is drawn over it: the card has had all the time since
      // it was begun to finish it. This one's views come back in turn, just before the next is drawn.
      if(slots.waiting && !slots.waiting->read) {
        render::mark_frame(render::frame_part::scene);
        if(!backend->finish(slots.waiting->ticket)) return false;
        slots.waiting->read = true;
        render::mark_frame(render::frame_part::readback);
      }
      auto const ticket{backend->begin(drawn, drawing, target)};
      if(!ticket) return false;
      state.ticket = *ticket;
      state.read = false;
    } else if(!backend->draw(drawn, drawing, target)) {
      return false;
    }
    render::mark_frame(render::frame_part::readback);
  } else {
    draw_views(views, rotation, full_colour ? &view_colour : nullptr, sky_colours);
    render::mark_frame(render::frame_part::draw);
  }
  // Shadows go on the finished frame, on this thread alone, so that they come out the same however many threads drew it,
  // and whichever renderer drew it. They are cast here, from the models as this frame poses them, and darken the frame
  // once it is drawn.
  state.full_colour = settings.full_colour();
  state.casts.clear();
  if(shadowed) {
    // Shadows darken with the recording's last haze and lighting, which reach view_colour itself only up to the last
    // stippled command when several threads draw, and not at all when the GPU draws.
    if(look) {
      std::array<row_band, 1> const whole{row_band{0, static_cast<int>(indexed.height), &view_colour}};
      for(size_t i{0}; i != drawing.size(); ++i) {
        if(drawing.setting(i)) drawing.draw(i, i + 1, indexed, depth, whole, visual_random);
      }
    }
    state.casts = cast_shadows(plan, observer, rotation);
  }
  render::mark_frame(render::frame_part::shadows);
  // Glow spreads within each view, under the gunsight and the cockpit panel, once the views are drawn.
  if(glowing) state.glow_spread = theatre_glow(theatre, palette);
  render::mark_frame(render::frame_part::glow);
  state.gunsight.reset();
  state.gunsight_scale = available * settings.gunsight_size;
  // The HUD's own sight goes in the gunsight's place.
  std::optional<panel_point> hud_sight;
  if(observer.gunsight || (telemetry && !observer.external)) {
    auto const &view{views.front()};
    panel_point centre{view.centre_x, view.centre_y};
    bool visible{true};
    if(observer.aim_point) {
      auto const aim{rotate(rotation, view_point{*observer.aim_point} - view_point{observer.position})};
      visible = aim.x > 1.0;
      if(visible) {
        double const x{view.centre_x - aim.y * view.focal_x / aim.x};
        double const y{view.centre_y - aim.z * view.focal_y / aim.x};
        visible = x >= view.bounds.left && x < view.bounds.right && y >= view.bounds.top && y < view.bounds.bottom;
        if(visible) centre = {x, y};
      }
    }
    if(visible && hud) {
      hud_sight = centre;
    } else if(visible) {
      state.gunsight = screen_point{static_cast<int>(centre.x), static_cast<int>(centre.y)};
    }
  }
  // The panel takes from the drawing's random stream, so it is drawn now, in its own buffer; the gunsight and shadows,
  // drawn as the frame is finished, take nothing from it.
  if(telemetry) {
    if(observer.cockpit) {
      panel.written = &state.panel_written;
      for(auto const *const present : present_objects) {
        auto const &object{*present};
        if(!world::in_active_neighbourhood(object.position, observer.position)) continue;
        bool const kla{object.type == world::object_type::kla && object.timer < 23'900};
        bool const saucer{object.type == world::object_type::saucer || object.type == world::object_type::objective_saucer};
        if(!kla && !saucer) continue;
        if(auto const position{radar_position(object.position, telemetry->aircraft.position, telemetry->aircraft.attitude.heading)}) {
          geometry.prepare_colours(object, frame, timer, shared_random, radar_active);
          radar_dot(panel, random, *position, kla ? 10 : geometry.colour((timer & 512u) != 0 ? 0x68e0 : 0x68e2));
        }
      }
      // Sharp instruments draw the needles and marks themselves, at the frame's resolution, after the panel is shown.
      bool const shapes{settings.sharp_instruments};
      auto const readings{instruments.draw(panel, random, *telemetry, frame, !shapes)};
      panel_marks = graphics::instrument_marks(readings, shapes);
      if(shapes) {
        panel_placement const where{panel_left, panel_top, scale};
        if(!sharp_dials || !sharp_dials->fits(where, size.width, size.height)) sharp_dials = std::make_shared<sharp_instruments const>(where, size.width, size.height);
        sharp_marks = sharp_dials->marks(panel_marks, readings);
      }
      if(telemetry->slalom) {
        raster progress{panel, {0, 0, 640, 350}, random};
        std::array<screen_point, 6> const positions{
          screen_point{495, 214}, screen_point{502, 214}, screen_point{509, 214},
          screen_point{495, 225}, screen_point{502, 225}, screen_point{509, 225},
        };
        for(unsigned int i{0}; i != positions.size(); ++i) {
          auto const &p{positions[i]};
          std::array<screen_point, 4> const cell{screen_point{p.x, p.y}, screen_point{p.x + 6, p.y}, screen_point{p.x + 6, p.y + 9}, screen_point{p.x, p.y + 9}};
          progress.polygon(cell, static_cast<uint8_t>(i < telemetry->slalom_progress ? 12 : 0));
        }
      }
      panel.written = nullptr;
    }
  }
  state.sharp_dials = sharp_dials;
  state.hud = {};
  if(hud) state.hud = lay_out_hud(read_hud(telemetry->aircraft), views.front().bounds, hud_sight, settings.gunsight_size, state.mirror_bounds.has_value());
#ifndef N64
  if(observer.guide && !observer.map_mode) state.hud = lay_out_guide(*observer.guide, views.front().bounds);
  auto const &lettering{state.hud.guides ? guide_gold : hud_green};
  state.hud_colour = indexed.monochrome ? render::rgba_pixel{255, 255, 255} : lettering;
#endif
  state.palette = palette;
  render::mark_frame(render::frame_part::cockpit);
  return true;
}

bool scene_renderer::finish_frame(frame_state &state, render::framebuffer &output) {
  auto &target{state.deferred || state.kept ? state.target : output};
  std::span<view_parameters const> const views{state.view_storage.data(), state.views};
  palette = state.palette;
  // Kept on the GPU, the shadows' pixels are recorded for it to darken where its views show them, by the colours they
  // darken towards, worked out now, before the palette's effects are applied to the palette below; it spreads the glow.
  frame_finish finished{};
  std::array<render::rgba_pixel, 257> shadow_floors{};
  std::array<render::rgba_pixel, 257> shadow_blacks{};
  std::array<render::rgba_pixel, 17> shown_colours{};
  std::array<render::rgba_pixel, 256> shaded_colours{};
  std::vector<float> glow_levels;
  draw_shadows(state.casts, views, state.full_colour, state.kept ? &shadow_fragments : nullptr);
  if(state.kept) {
    finished.shadows = shadow_fragments;
    finished.full_colour = state.full_colour;
    if(state.full_colour) {
      state.view_colour.shadow_tones(ground_shadow::shade, shadow_floors, shadow_blacks);
      finished.shadow_floors = shadow_floors;
      finished.shadow_blacks = shadow_blacks;
    } else if(!state.backend_cockpit || !shadow_fragments.empty()) {
      // A backend drawing the cockpit itself takes the shades for its shadows alone.
      state.view_colour.shaded_palette(shown_colours, shaded_colours);
      finished.shown = shown_colours;
      finished.shaded = shaded_colours;
    }
  }
  render::mark_frame(render::frame_part::shadows);
  if(state.glowing) {
    if(state.kept) {
      glow_levels = glow_spread::levels(state.glow_spread);
      finished.glow_levels = glow_levels;
    } else {
      for(auto const &view : views) state.view_colour.bloom(view, state.glow_spread);
    }
  }
  render::mark_frame(render::frame_part::glow);
  if(state.backend_cockpit) {
    // The backend draws the panel and the gunsight around and over the views it keeps, from their own pixels.
    show_palette(palette, state.palette_phase, state.palette_brightness);
    auto const sight{state.gunsight ? gunsight_strokes(views.front().bounds, *state.gunsight, state.gunsight_scale) : std::vector<clip_rectangle>{}};
    cockpit_finish const cockpit{
      .panel{state.cockpit ? &state.panel : nullptr},
      .left{state.panel_left},
      .top{state.panel_top},
      .scale{state.scale},
      .colours{palette},
      .gunsight{sight},
      .base{state.cockpit ? cockpit_panel : nullptr},
      .drawn{state.cockpit ? &state.panel_written : nullptr},
    };
    finished.cockpit = &cockpit;
    render::mark_frame(render::frame_part::cockpit);
    indexed.colour = nullptr;
    bool const done{backend->finish_kept(finished)};
    render::mark_frame(render::frame_part::readback);
    return done;
  }
  if(state.gunsight) draw_gunsight(indexed, visual_random, views.front().bounds, *state.gunsight, state.gunsight_scale);
  auto const &panel{state.panel};
  auto const &sharp_marks{state.sharp_marks};
  auto const composite{state.composite};
  auto const scale{state.scale};
  auto const panel_top{state.panel_top};
  auto const panel_left{state.panel_left};
  show_palette(palette, state.palette_phase, state.palette_brightness);
  // Shadows darken towards black as the palette's effects, a fade or its cycling, show it, as full colour's do.
  colour_table blacks{};
  show_palette(blacks, state.palette_phase, state.palette_brightness);
  // A pixel under a shadow shows its colour's shade, and then keeps its colour alone, as every indexed pixel does.
  auto show{[&](unsigned int const i){
    auto &pixel{indexed.pixels[i]};
    if(pixel > 15u) {
      target.pixels[i] = shaded_colour(palette[pixel & 15u], level_strength(pixel >> 4), palette[ground_shadow::shade], blacks[0]);
      pixel &= 15u;
      return;
    }
    target.pixels[i] = indexed.monochrome ? (pixel != 0 ? render::rgba_pixel{255, 255, 255} : render::rgba_pixel{0, 0, 0}) : palette[pixel];
  }};
  // The panel's column under each column of the frame.
  std::vector<int> panel_columns(state.cockpit ? indexed.width : 0);
  for(unsigned int x{0}; x != panel_columns.size(); ++x) panel_columns[x] = static_cast<int>(std::floor((x - panel_left) / scale));
  // Rows are finished independently: the cockpit panel goes around the views, then the indexed frame is shown, but for
  // the views in full colour, which already hold their colours.
  auto finish{[&](unsigned int const y){
    std::array<std::pair<unsigned int, unsigned int>, 2> covered{};
    size_t count{0};
    for(auto const &view : views) {
      if(static_cast<int>(y) >= view.bounds.top && static_cast<int>(y) < view.bounds.bottom) {
        covered[count++] = {static_cast<unsigned int>(view.bounds.left), static_cast<unsigned int>(view.bounds.right)};
      }
    }
    std::sort(covered.begin(), covered.begin() + static_cast<ptrdiff_t>(count));
    // Calls visit(x) for each column of the row outside the views, left to right.
    auto outside{[&](auto const &visit){
      unsigned int x{0};
      for(size_t n{0}; n <= count; ++n) {
        unsigned int const end{n < count ? covered[n].first : indexed.width};
        for(; x < end; ++x) visit(x);
        if(n < count) x = std::max(x, covered[n].second);
      }
    }};
    auto *const row{indexed.pixels.data() + static_cast<size_t>(y) * indexed.width};
    if(state.cockpit) {
      int const py{static_cast<int>(std::floor((y - panel_top) / scale))};
      outside([&](unsigned int const x){
        int const px{panel_columns[x]};
        uint8_t const colour{px >= 0 && px < 640 && py >= 200 && py < 350 ? panel.pixels[static_cast<unsigned int>(py) * 640 + static_cast<unsigned int>(px)] : uint8_t{0}};
        row[x] = indexed.monochrome ? static_cast<uint8_t>(colour == 0 ? 0 : 15) : colour;
      });
    }
    if(!composite) {
      for(unsigned int x{0}; x != indexed.width; ++x) show(y * indexed.width + x);
    } else {
      outside([&](unsigned int const x){show(y * indexed.width + x);});
    }
  }};
  unsigned int const bands{band_count(workers.get(), indexed.height)};
  run_bands(workers.get(), bands, [&](unsigned int const band){
    auto const [top, bottom]{band_rows(band, bands, indexed.height)};
    for(auto y{static_cast<unsigned int>(top)}; y != static_cast<unsigned int>(bottom); ++y) finish(y);
    if(sharp_marks) state.sharp_dials->draw(target, panel, palette, indexed.monochrome, *sharp_marks, top, bottom);
    // The mirror's picture lies over the view, every pixel of it, so a kept frame's layer shows it in the views' stead.
    if(state.mirror_bounds && state.mirror.width == static_cast<unsigned int>(state.mirror_bounds->right - state.mirror_bounds->left)) {
      auto const &glass{*state.mirror_bounds};
      for(int y{std::max(top, glass.top)}; y < std::min(bottom, glass.bottom); ++y) {
        auto const *const from{state.mirror.pixels.data() + static_cast<size_t>(y - glass.top) * state.mirror.width};
        auto *const to{target.pixels.data() + static_cast<size_t>(y) * target.width + static_cast<size_t>(glass.left)};
        for(unsigned int x{0}; x != state.mirror.width; ++x) to[x] = {from[x].red, from[x].green, from[x].blue, 255};
      }
    }
    // The HUD goes over everything, fading with the palette; a kept frame's goes into its layer, for the card to blend.
#ifdef N64
    draw_hud(target, state.hud, indexed.monochrome ? render::rgba_pixel{255, 255, 255} : hud_green, state.palette_brightness, state.kept, top, bottom);
#else
    draw_hud(target, state.hud, state.hud_colour, state.palette_brightness, state.kept, top, bottom);
#endif
  });
  render::mark_frame(render::frame_part::cockpit);
  // The indexed frame outlives the frame, and is handed on; it must not keep pointing at its view_colour.
  indexed.colour = nullptr;
  if(state.kept) {
    finished.layer = &target;
    bool const done{backend->finish_kept(finished)};
    render::mark_frame(render::frame_part::readback);
    return done;
  }
  if(state.deferred) {
    std::swap(output.pixels, target.pixels);
    output.width = target.width;
    output.height = target.height;
  }
  return true;
}

render_statistics scene_renderer::preview(world::theatre const &theatre, camera const &observer, unsigned int const frame,
                                         uint16_t const timer, random_source const &random, render::framebuffer &output, instrument_telemetry const *const telemetry) const {
  /// Paused and developer previews must not move ground points, damp instruments or consume the simulation's random stream
  scene_renderer preview{*this};
  random_source continuation{random};
  return preview.render(theatre, observer, frame, timer, continuation, output, telemetry);
}

} // namespace corncob::graphics
