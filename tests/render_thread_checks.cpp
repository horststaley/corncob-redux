#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "game/session.h"
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "graphics/scene.h"
#include "render/palette.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}

bool same_pixels(std::vector<render::rgba_pixel> const &a, std::vector<render::rgba_pixel> const &b) {
  return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(render::rgba_pixel)) == 0);
}

void thread_count_checks() {
  /// Automatic picks the machine's cores, up to eight; an explicit count is kept, up to 64
  graphics::scene_settings settings;
  require(settings.render_threads == 0, "render threads are not automatic by default");
  // A thread for each 128k pixels at most: 1 for the original 640x350, 6 for 1280x700, and the most for 4K.
  auto const cores{std::thread::hardware_concurrency()};
  for(auto const &[size, useful] : std::array<std::pair<corncob::render::video_size, unsigned int>, 5>{{
        {{160, 100}, 1}, {{640, 350}, 1}, {{960, 540}, 3}, {{1280, 700}, 6}, {{3840, 2160}, 8}}}) {
    settings.resolution = size;
    require(settings.drawing_threads() == std::clamp(std::min(cores, useful), 1u, graphics::scene_settings::automatic_render_threads),
            "automatic render threads did not follow the machine's cores and the frame's size");
  }
  for(unsigned int const threads : {1u, 2u, 3u, 8u, 13u, 64u}) {
    settings.render_threads = threads;
    require(settings.drawing_threads() == threads, "an explicit render thread count was not kept");
  }
  settings.render_threads = 1000;
  require(settings.drawing_threads() == graphics::scene_settings::maximum_render_threads, "render threads were not capped");
}

// One shape drawn over a plain frame, either whole or band by band.
struct painting {
  std::vector<graphics::colour_index> indexed;
  std::vector<float> depth;
  std::vector<render::rgba_pixel> output;
  std::vector<uint8_t> glow;
  graphics::clip_rectangle glow_marked{};
  uint16_t random_after{0};
};

unsigned int constexpr canvas_width{160};
unsigned int constexpr canvas_height{120};
graphics::colour_index constexpr untouched{0xee};
render::rgba_pixel constexpr background{40, 90, 200};

struct shape {
  unsigned int kind;                                                           // Polygon, line, point or disc.
  std::vector<graphics::view_point> vertices;
  double size;
  graphics::colour_index colour;
  std::optional<double> surface_depth;
};

struct look {
  bool full_colour;
  bool smooth;
  std::optional<graphics::sun_light> light;
  bool haze{true};
  // With glow, the shape is drawn at this glow over a far, glowing lamp that fills the middle of the view.
  std::optional<uint8_t> glow{};
};

painting paint(graphics::perspective_view const &view, look const &style, shape const &drawn, std::vector<std::pair<int, int>> const &bands) {
  painting result;
  graphics::indexed_framebuffer target;
  target.width = canvas_width;
  target.height = canvas_height;
  target.pixels.assign(canvas_width * canvas_height, untouched);
  result.depth.assign(canvas_width * canvas_height, 0.0f);
  render::framebuffer output;
  output.width = canvas_width;
  output.height = canvas_height;
  output.pixels.assign(canvas_width * canvas_height, background);
  graphics::colour_table palette{render::ega_palette};
  graphics::haze_profile const air{.horizon{background}, .sky{background}, .zenith{background}, .distance{1500}};
  graphics::colour_target colour{output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false, air, style.smooth};
  colour.light = style.light;
  colour.haze = style.haze;
  target.colour = style.full_colour ? &colour : nullptr;
  maths::random_source random{11};
  graphics::glow_sources sources;
  if(style.glow) {
    colour.record_glow(sources);
    colour.glow = 255;
    std::array<graphics::view_point, 4> const lamp{graphics::view_point{1000, 300, 250}, graphics::view_point{1000, -300, 250},
                                                   graphics::view_point{1000, -300, -250}, graphics::view_point{1000, 300, -250}};
    graphics::depth_raster{target, result.depth, view, random}.polygon(lamp, 9);
    colour.glow = *style.glow;
  }
  auto const draw{[&](graphics::depth_raster &raster){
    switch(drawn.kind) {
    case 0: raster.polygon(drawn.vertices, drawn.colour, drawn.surface_depth); break;
    case 1: raster.line(graphics::view_point{drawn.vertices[0]}, graphics::view_point{drawn.vertices[1]}, drawn.colour, drawn.surface_depth); break;
    case 2: raster.point(drawn.vertices[0], drawn.colour, drawn.size); break;
    default: raster.disc(graphics::view_point{drawn.vertices[0]}, drawn.size, drawn.colour, drawn.surface_depth); break;
    }
  }};
  if(bands.empty()) {
    graphics::depth_raster raster{target, result.depth, view, random};
    draw(raster);
  } else {
    // As the renderer does, each band draws through its own copy of the full-colour target, keeping its own glow marks.
    for(auto const &[top, bottom] : bands) {
      graphics::colour_target copy{colour};
      graphics::clip_rectangle marks{};
      copy.mark_glow_in(marks);
      graphics::depth_raster raster{target, result.depth, view, random, graphics::row_band{top, bottom, target.colour ? &copy : nullptr}};
      draw(raster);
      colour.add_glow_marks(marks);
    }
  }
  result.indexed = std::move(target.pixels);
  result.output = std::move(output.pixels);
  result.glow = std::move(sources.strengths);
  result.glow_marked = sources.marked;
  result.random_after = random.next();
  return result;
}

std::pair<int, int> rows_of(graphics::perspective_view const &view, shape const &drawn) {
  std::vector<float> depth(canvas_width * canvas_height, 0.0f);
  graphics::indexed_framebuffer target;
  target.width = canvas_width;
  target.height = canvas_height;
  target.pixels.assign(canvas_width * canvas_height, untouched);
  maths::random_source random{11};
  graphics::depth_raster const raster{target, depth, view, random};
  switch(drawn.kind) {
  case 0: return raster.polygon_rows(drawn.vertices);
  case 1: return raster.line_rows(graphics::view_point{drawn.vertices[0]}, graphics::view_point{drawn.vertices[1]});
  case 2: return raster.point_rows(drawn.vertices[0]);
  default: return raster.disc_rows(graphics::view_point{drawn.vertices[0]}, drawn.size);
  }
}

void shape_checks() {
  /// Each shape draws only within the rows its extent gives, and drawing it band by band leaves every pixel as drawing it
  /// whole does, across views, the rear view, pixel scales, clipping and each full-colour look
  std::mt19937 generator{48};
  auto const uniform{[&](double const low, double const high){return std::uniform_real_distribution<double>{low, high}(generator);}};
  auto const below{[&](unsigned int const count){return std::uniform_int_distribution<unsigned int>{0, count - 1}(generator);}};
  std::array<graphics::perspective_view, 4> const views{{
    {.bounds{0, 0, canvas_width, canvas_height}, .focal_x{80}, .focal_y{70}, .centre_x{80}, .centre_y{60}, .rear{false}, .pixel_scale{1.0}},
    {.bounds{0, 0, canvas_width, 70}, .focal_x{60}, .focal_y{50}, .centre_x{80}, .centre_y{31}, .rear{false}, .pixel_scale{2.0}},
    // A rear-view mirror inside the frame, as the cockpit has.
    {.bounds{37, 75, 131, 113}, .focal_x{40}, .focal_y{20}, .centre_x{84}, .centre_y{94}, .rear{true}, .pixel_scale{3.0}},
    {.bounds{5, 9, 151, 117}, .focal_x{140}, .focal_y{130}, .centre_x{78.5}, .centre_y{63.25}, .rear{false}, .pixel_scale{0.5}},
  }};
  std::array<look, 9> const looks{{
    {false, false, std::nullopt},
    {true, false, std::nullopt},
    {true, true, std::nullopt},
    {true, false, graphics::sun_light{.direction{0.6, 0, 0.8}, .ambient{0.4, 0.5, 0.6}, .diffuse{0.9, 0.8, 0.7}}},
    {true, true, graphics::sun_light{.direction{-0.36, 0.48, 0.8}, .ambient{0.4, 0.5, 0.6}, .diffuse{0.9, 0.8, 0.7}}},
    // Sun lighting and smooth edges without haze.
    {true, false, graphics::sun_light{.direction{0.6, 0, 0.8}, .ambient{0.4, 0.5, 0.6}, .diffuse{0.9, 0.8, 0.7}}, false},
    {true, true, std::nullopt, false},
    // Glow: a shape that doesn't glow, drawn over glowing pixels, hides their glow; one that glows marks its own.
    {true, false, std::nullopt, true, 0},
    {true, true, graphics::sun_light{.direction{-0.36, 0.48, 0.8}, .ambient{0.4, 0.5, 0.6}, .diffuse{0.9, 0.8, 0.7}}, false, 160},
  }};
  unsigned int drew{0};
  unsigned int narrow{0};
  for(unsigned int n{0}; n != 5000; ++n) {
    auto const &view{views[n % views.size()]};
    look const &style{looks[(n / views.size()) % looks.size()]};
    shape drawn{.kind{n % 4}, .vertices{}, .size{1}, .colour{static_cast<graphics::colour_index>(1 + below(15))}, .surface_depth{}};
    // Some ahead, some behind or beside the eye, so that clipping cuts many of them.
    auto const vertex{[&]{
      double const depth{uniform(-40, 400)};
      double const spread{std::max(20.0, std::abs(depth)) * 1.6};
      return graphics::view_point{depth, uniform(-spread, spread), uniform(-spread, spread)};
    }};
    if(drawn.kind == 0) {
      unsigned int const corners{3 + below(5)};
      if(below(2) == 0) {
        // A small polygon around one point.
        auto const centre{vertex()};
        double const radius{uniform(0.1, 0.3) * std::max(5.0, centre.x)};
        for(unsigned int i{0}; i != corners; ++i) drawn.vertices.push_back(graphics::view_point{centre.x + uniform(-radius, radius), centre.y + uniform(-radius, radius), centre.z + uniform(-radius, radius)});
      } else {
        for(unsigned int i{0}; i != corners; ++i) drawn.vertices.push_back(vertex());
      }
    } else if(drawn.kind == 1) {
      drawn.vertices = {vertex(), vertex()};
      if(below(2) == 0) drawn.vertices[1] = graphics::view_point{drawn.vertices[0] + graphics::view_point{uniform(-8, 8), uniform(-8, 8), uniform(-8, 8)}};
    } else {
      drawn.vertices = {vertex()};
      drawn.size = drawn.kind == 2 ? uniform(0.25, 4) : uniform(0.2, 60);
    }
    if(drawn.kind != 2 && below(4) == 0) drawn.surface_depth = drawn.vertices[0].x + uniform(-5, 5);
    auto const [first, last]{rows_of(view, drawn)};
    // Stippled colours take numbers from the random stream as they draw, so they are drawn whole, never in bands.
    bool const stippled{below(4) == 0};
    if(stippled) drawn.colour = static_cast<graphics::colour_index>(drawn.colour | (1 + below(15)) << 4);
    auto const whole{paint(view, style, drawn, {})};
    // The lamp drawn first with glow changes pixels of its own, so only the other looks check the extent.
    int low{canvas_height};
    int high{-1};
    for(unsigned int y{0}; y != canvas_height; ++y) {
      for(unsigned int x{0}; x != canvas_width; ++x) {
        auto const i{y * canvas_width + x};
        bool const changed{!style.glow && (whole.indexed[i] != untouched || whole.depth[i] != 0.0f || std::memcmp(&whole.output[i], &background, sizeof background) != 0)};
        if(!changed) continue;
        low = std::min(low, static_cast<int>(y));
        high = std::max(high, static_cast<int>(y));
      }
    }
    if(high >= 0) {
      ++drew;
      require(low >= first && high < last, "shape " + std::to_string(n) + " drew rows " + std::to_string(low) + ".." + std::to_string(high)
              + " outside its extent " + std::to_string(first) + ".." + std::to_string(last - 1));
      if(last - first < static_cast<int>(canvas_height) / 2) ++narrow;
    }
    if(stippled) continue;
    std::vector<std::pair<int, int>> bands;
    for(int top{0}; top < static_cast<int>(canvas_height);) {
      int const bottom{std::min<int>(canvas_height, top + 1 + static_cast<int>(below(n % 3 == 0 ? 3 : 24)))};
      bands.emplace_back(top, bottom);
      top = bottom;
    }
    std::ranges::shuffle(bands, generator);
    auto const banded{paint(view, style, drawn, bands)};
    bool const same_glow{whole.glow == banded.glow && whole.glow_marked.left == banded.glow_marked.left && whole.glow_marked.top == banded.glow_marked.top
      && whole.glow_marked.right == banded.glow_marked.right && whole.glow_marked.bottom == banded.glow_marked.bottom};
    require(whole.indexed == banded.indexed && whole.depth == banded.depth && same_pixels(whole.output, banded.output) && whole.random_after == banded.random_after
            && same_glow,
            "shape " + std::to_string(n) + " drew differently band by band");
  }
  std::cout << "Shapes: " << drew << " of 5000 drew pixels, " << narrow << " with an extent under half the frame\n";
  require(drew > 1200 && narrow > 700, "too few shapes drew, or drew within a narrow extent, to check");
}

struct frames {
  std::vector<std::vector<render::rgba_pixel>> output;
  std::vector<std::vector<graphics::colour_index>> indexed;
  std::vector<unsigned int> statistics;
  uint32_t random_after{0};
};

struct case_settings {
  char const *name;
  char const *theatre;
  graphics::camera eye;
  render::video_size size;
  render::video_mode video{render::video_mode::ega};
  bool haze{false};
  bool sun{false};
  bool smooth{false};
  bool runway{false};
  bool glow{false};
};

frames render_frames(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, world::theatre const &theatre, case_settings const &scene,
                     std::span<unsigned int const> threads) {
  /// Consecutive frames, the renderer drawing each with the next thread count, as the game would after a change
  graphics::scene_settings settings;
  settings.resolution = scene.size;
  settings.haze = scene.haze;
  settings.sun_lighting = scene.sun;
  settings.smooth_edges = scene.smooth;
  settings.runway_detail = scene.runway;
  settings.glow = scene.glow;
  graphics::scene_renderer renderer{geometry, cockpit, scene.video};
  maths::random_source random{7};
  renderer.initialise(scene.eye.position, random);
  frames result;
  graphics::camera eye{scene.eye};
  render::framebuffer output;
  for(unsigned int frame{0}; frame != threads.size(); ++frame) {
    settings.render_threads = threads[frame];
    renderer.configure(settings);
    auto const statistics{renderer.render(theatre, eye, frame, static_cast<uint16_t>(frame * 3), random, output)};
    result.output.push_back(output.pixels);
    result.indexed.push_back(renderer.indexed_frame().pixels);
    result.statistics.insert(result.statistics.end(), {statistics.objects, statistics.polygons, statistics.lines, statistics.discs});
    require(renderer.indexed_frame().colour == nullptr, "the indexed frame kept its full-colour target after rendering");
    eye.attitude.heading = static_cast<uint16_t>(eye.attitude.heading + 700);
    eye.position.x -= 900;
  }
  result.random_after = random.seed();
  return result;
}

void rendering_checks() {
  /// Every frame, indexed and in full colour, and its statistics are the same at any thread count, in every look and view
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::camera const ahead{
    .position{-460'000, -8'000, 12'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
  };
  graphics::camera banked{ahead};
  banked.position.z = 60'000;
  banked.attitude.roll = 6'000;
  banked.attitude.pitch = 1'500;
  graphics::camera clear{ahead};
  clear.cockpit = false;
  clear.rear_view = false;
  clear.gunsight = true;
  clear.aim_point = maths::world_position{-560'000, -8'000, 10'000};
  graphics::camera low{ahead};
  low.position = maths::world_position{-879'000, -13'000, 1'400};
  low.attitude.heading = 50'000;
  graphics::camera faded{ahead};
  faded.palette_brightness = 100;
  graphics::camera cycling{ahead};
  cycling.palette_phase = {9'000, 20'000, 40'000};
  graphics::camera map{ahead};
  map.map_mode = true;
  map.cockpit = false;
  map.position.z = 3'000'000;
  map.attitude.pitch = 16'384;
  std::vector<case_settings> const scenes{
    {"day", "morning", ahead, {1280, 700}},
    {"day haze", "morning", ahead, {1280, 700}, render::video_mode::ega, true},
    {"day all looks", "morning", ahead, {1280, 700}, render::video_mode::ega, true, true, true, true},
    {"airfield all looks", "morning", low, {997, 541}, render::video_mode::ega, true, true, true, true},
    {"banked dusk", "dusk", banked, {1023, 577}, render::video_mode::ega, true, true},
    {"night", "other_worlds/midnight", ahead, {1280, 700}, render::video_mode::ega, true, true, true},
    {"day lit without haze", "morning", ahead, {1280, 700}, render::video_mode::ega, false, true},
    {"dusk smooth without haze", "dusk", banked, {1023, 577}, render::video_mode::ega, false, false, true},
    {"night lit and smooth without haze", "other_worlds/midnight", low, {1280, 700}, render::video_mode::ega, false, true, true, true},
    {"night glow", "other_worlds/midnight", ahead, {1280, 700}, render::video_mode::ega, false, false, false, false, true},
    {"dusk glow with haze", "dusk", banked, {1023, 577}, render::video_mode::ega, true, false, false, false, true},
    {"airfield every look", "morning", low, {997, 541}, render::video_mode::ega, true, true, true, true, true},
    {"ice", "other_worlds/iceworld", ahead, {1280, 700}},
    {"ice all looks", "other_worlds/iceworld", banked, {1280, 700}, render::video_mode::ega, true, true, true, true},
    {"wasteland smooth", "wasteland", ahead, {641, 353}, render::video_mode::ega, true, false, true},
    {"clear gunsight", "white_sands", clear, {1280, 700}, render::video_mode::ega, true, true, true, true},
    {"tiny", "morning", ahead, {160, 100}, render::video_mode::ega, true, true, true},
    {"tall", "other_worlds/exp", banked, {331, 997}, render::video_mode::ega, true, false, true},
    {"faded", "morning", faded, {800, 450}, render::video_mode::ega, true, true, true},
    {"cycling", "morning", cycling, {800, 450}, render::video_mode::ega, true},
    {"monochrome", "morning", ahead, {720, 348}, render::video_mode::hercules, true, true, true},
    {"ega low", "dusk", ahead, {320, 200}, render::video_mode::ega_low},
    {"map", "morning", map, {1280, 700}, render::video_mode::ega, true, true, true},
  };
  std::array<unsigned int, 3> constexpr one{1, 1, 1};
  std::array<std::array<unsigned int, 3>, 6> constexpr counts{{{2, 2, 2}, {3, 3, 3}, {4, 4, 4}, {7, 7, 7}, {16, 16, 16}, {4, 1, 2}}};
  for(auto const &scene : scenes) {
    auto const theatre{world::load_theatre(scene.theatre)};
    auto const alone{render_frames(geometry, cockpit, theatre, scene, one)};
    require(alone.statistics[1] + alone.statistics[2] + alone.statistics[3] != 0 || std::string{scene.name} == "map", std::string{scene.name} + " drew nothing to check");
    for(auto const &threads : counts) {
      auto const shared{render_frames(geometry, cockpit, theatre, scene, threads)};
      for(unsigned int frame{0}; frame != one.size(); ++frame) {
        std::string const where{std::string{scene.name} + " frame " + std::to_string(frame) + " at " + std::to_string(threads[frame]) + " threads"};
        require(same_pixels(alone.output[frame], shared.output[frame]), where + " differed from one thread");
        require(alone.indexed[frame] == shared.indexed[frame], where + " left a different indexed frame");
      }
      require(alone.statistics == shared.statistics, std::string{scene.name} + " counted different statistics");
      require(alone.random_after == shared.random_after, std::string{scene.name} + " left the game's random stream elsewhere");
    }
  }
  // A preview copies the renderer, which then shares its threads.
  auto const theatre{world::load_theatre("morning")};
  graphics::scene_settings settings;
  settings.haze = settings.sun_lighting = settings.smooth_edges = true;
  settings.render_threads = 1;
  graphics::scene_renderer single{geometry, cockpit};
  single.configure(settings);
  settings.render_threads = 5;
  graphics::scene_renderer several{geometry, cockpit};
  several.configure(settings);
  maths::random_source const random{7};
  render::framebuffer expected;
  render::framebuffer previewed;
  single.preview(theatre, ahead, 0, 0, random, expected);
  several.preview(theatre, ahead, 0, 0, random, previewed);
  require(same_pixels(expected.pixels, previewed.pixels), "a preview differed with several threads");
  several.preview(theatre, ahead, 0, 0, random, previewed);
  require(same_pixels(expected.pixels, previewed.pixels), "a second preview differed with several threads");
}

bool same_angles(maths::angles const &a, maths::angles const &b) {
  return a.heading == b.heading && a.pitch == b.pitch && a.roll == b.roll;
}

bool same_simulation(game::session &a, game::session &b) {
  auto const &x{a.craft()};
  auto const &y{b.craft()};
  bool const aircraft{x.position == y.position && same_angles(x.attitude, y.attitude) && x.velocity == y.velocity && x.body_velocity == y.body_velocity
    && x.acceleration == y.acceleration && x.throttle == y.throttle && x.angle_of_attack == y.angle_of_attack && x.on_ground == y.on_ground && x.stalled == y.stalled};
  bool const objects{std::ranges::equal(a.world().objects, b.world().objects, [](world::placed_object const &p, world::placed_object const &q){
    return p.position == q.position && same_angles(p.attitude, q.attitude) && p.velocity == q.velocity && p.type == q.type && p.flags == q.flags
      && p.timer == q.timer && p.health == q.health && p.pose == q.pose && p.collision_extents == q.collision_extents;
  })};
  return aircraft && objects && a.player() == b.player() && a.pilot().position == b.pilot().position && a.random_stream().seed() == b.random_stream().seed()
    && a.timer() == b.timer() && a.frame_number() == b.frame_number() && a.results().encode() == b.results().encode()
    && a.aircraft_damage().total == b.aircraft_damage().total && a.finished() == b.finished();
}

void wait_checks() {
  /// Many small frames, each a few hundred waits between the threads that draw it, under the load of the tests run beside
  /// this one: a lost wake-up would hang it, and any frame drawn out of turn would differ
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const theatre{world::load_theatre("other_worlds/iceworld")};
  graphics::scene_settings settings;
  settings.resolution = {160, 100};
  settings.haze = settings.glow = true;
  settings.render_threads = 1;
  graphics::scene_renderer single{geometry, cockpit};
  single.configure(settings);
  settings.render_threads = 4;
  graphics::scene_renderer several{geometry, cockpit};
  several.configure(settings);
  graphics::camera eye{
    .position{-460'000, -8'000, 12'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
  };
  maths::random_source random{7};
  single.initialise(eye.position, random);
  several.initialise(eye.position, random);
  render::framebuffer expected;
  render::framebuffer drawn;
  for(unsigned int frame{0}; frame != 300; ++frame) {
    eye.attitude.heading = static_cast<uint16_t>(eye.attitude.heading + 97);
    eye.attitude.pitch = static_cast<uint16_t>((frame % 64) * 64);
    single.render(theatre, eye, frame, static_cast<uint16_t>(frame), random, expected);
    several.render(theatre, eye, frame, static_cast<uint16_t>(frame), random, drawn);
    require(same_pixels(expected.pixels, drawn.pixels), "small frame " + std::to_string(frame) + " differed on four threads");
  }
}

void simulation_checks() {
  /// A flight drawn every step on one thread and on several stays in lockstep, frame for frame
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::load_theatre("morning")};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "Morning has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session single{geometry, theatre()};
  game::session several{geometry, theatre()};
  graphics::scene_settings settings;
  settings.resolution = {960, 540};
  settings.haze = settings.sun_lighting = settings.smooth_edges = settings.runway_detail = settings.glow = true;
  settings.render_threads = 1;
  graphics::scene_renderer single_renderer{geometry, cockpit};
  single_renderer.configure(settings);
  settings.render_threads = 4;
  graphics::scene_renderer several_renderer{geometry, cockpit};
  several_renderer.configure(settings);
  single_renderer.initialise(single.camera().position, single.random_stream());
  several_renderer.initialise(several.camera().position, several.random_stream());
  render::framebuffer single_frame;
  render::framebuffer several_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_single{[&]{draw(single, single_renderer, single_frame);}};
  auto draw_several{[&]{draw(several, several_renderer, several_frame);}};
  unsigned int frames_drawn{0};
  auto step{[&](game::input_state const &input){
    single.advance(input, std::function_ref<void()>{draw_single});
    several.advance(input, std::function_ref<void()>{draw_several});
    require(same_simulation(single, several), "drawing on several threads changed the simulation");
    require(same_pixels(single_frame.pixels, several_frame.pixels), "a flight frame differed on several threads");
    ++frames_drawn;
  }};
  for(unsigned int ready{0}; ready != 8 && single.player() == game::player_mode::on_foot; ++ready) step({});
  require(single.player() == game::player_mode::in_aircraft, "render threads fixture pilot could not board");
  world::mission_start const approach{
    .title{"Morning approach"},
    .position{maths::world_position{-500'000, -8'000, 20'000}},
    .heading{32'768},
  };
  single.relocate(approach);
  several.relocate(approach);
  require(same_simulation(single, several), "relocation diverged");
  for(unsigned int n{0}; n != 240 && !single.finished(); ++n) {
    int16_t const pitch{std::bit_cast<int16_t>(single.craft().attitude.pitch)};
    step({
      .stick{
        .roll{static_cast<int16_t>(n > 60 && n < 120 ? 96 : 0)},
        .pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))},
      },
    });
  }
  std::cout << "Morning approach: " << frames_drawn << " frames identical on one and four threads\n";
}

} // anonymous namespace

int main() {
  thread_count_checks();
  shape_checks();
  rendering_checks();
  wait_checks();
  simulation_checks();
  std::cout << "Render thread counts, shape extents, banded drawing, identical frames, waits and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
