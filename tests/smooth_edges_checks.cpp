#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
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

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool same_colour(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The setting is off by default, saves with the other display settings and toggles from Options
  require(!game::preferences{}.scene.smooth_edges, "smooth edges are not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrunway_detail 1\nhaze 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.smooth_edges, "an older settings file enabled smooth edges");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  for(unsigned int n{0}; n != 4; ++n) front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.smooth_edges && game::preferences::load(scratch / "redux.cfg").scene.smooth_edges, "Options did not turn smooth edges on and save it");
  require(!front.options().scene.haze && !front.options().scene.sun_lighting && !front.options().scene.runway_detail, "the smooth edges option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.smooth_edges && !game::preferences::load(scratch / "redux.cfg").scene.smooth_edges, "Options did not turn smooth edges off again");
  for(unsigned int n{0}; n != 4; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

struct drawing {
  graphics::indexed_framebuffer indexed;
  std::vector<float> depth;
  render::framebuffer output;
  uint16_t random_after{0};
};

template<typename draw_type> drawing draw_alone(bool const smooth, draw_type const &draw, std::optional<graphics::sun_light> const &light = {}) {
  /// One primitive over a plain background, drawn as the scene renderer draws a view
  unsigned int constexpr size{64};
  render::rgba_pixel constexpr background{40, 90, 200};
  drawing result;
  result.indexed.width = result.indexed.height = size;
  result.indexed.pixels.assign(size * size, 0);
  result.depth.assign(size * size, 0.0f);
  result.output.width = result.output.height = size;
  result.output.pixels.assign(size * size, background);
  graphics::colour_table palette{render::ega_palette};
  // Haze into the background over the depths drawn here, so that a fringe hazed at the wrong depth shows.
  graphics::haze_profile const air{.horizon{background}, .sky{background}, .zenith{background}, .distance{1500}};
  graphics::colour_target colour{result.output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false, air, smooth};
  colour.light = light;
  result.indexed.colour = &colour;
  graphics::perspective_view const view{
    .bounds{0, 0, static_cast<int>(size), static_cast<int>(size)},
    .focal_x{32},
    .focal_y{32},
    .centre_x{32},
    .centre_y{32},
    .rear{false},
    .pixel_scale{2.0},
  };
  maths::random_source random{11};
  graphics::depth_raster raster{result.indexed, result.depth, view, random};
  draw(raster);
  result.random_after = random.next();
  result.indexed.colour = nullptr;
  return result;
}

template<typename draw_type> void fringe_check(draw_type const &draw, char const *what, bool const expect_fringe = true, std::vector<float> const *extent = nullptr) {
  /// Smooth edges blend only pixels the 16-colour rasteriser left alone, within two pixels of what it drew (or of
  /// `extent`, the depth of the same shape drawn solid), and leave its pixels, its depth and the random stream as they were
  auto const hard{draw_alone(false, draw)};
  auto const smooth{draw_alone(true, draw)};
  auto const &drawn{extent ? *extent : hard.depth};
  require(hard.indexed.pixels == smooth.indexed.pixels && hard.depth == smooth.depth, "smooth edges changed the indexed frame or depth");
  require(hard.random_after == smooth.random_after, "smooth edges used the random stream");
  unsigned int constexpr size{64};
  unsigned int blended{0};
  for(unsigned int y{0}; y != size; ++y) {
    for(unsigned int x{0}; x != size; ++x) {
      auto const i{y * size + x};
      if(same_colour(hard.output.pixels[i], smooth.output.pixels[i])) continue;
      ++blended;
      if(hard.depth[i] != 0.0f) throw std::runtime_error{std::string{"smooth edges recoloured a drawn pixel of a "} + what};
      bool near{false};
      for(unsigned int v{y > 2 ? y - 2 : 0}; v <= std::min(size - 1, y + 2); ++v) {
        for(unsigned int u{x > 2 ? x - 2 : 0}; u <= std::min(size - 1, x + 2); ++u) near = near || drawn[v * size + u] != 0.0f;
      }
      if(!near) throw std::runtime_error{std::string{"smooth edges blended a pixel far from a "} + what + " at " + std::to_string(x) + "," + std::to_string(y)};
    }
  }
  if(expect_fringe && blended == 0) throw std::runtime_error{std::string{"smooth edges left a "} + what + " hard"};
  if(!expect_fringe && blended != 0) throw std::runtime_error{std::string{"smooth edges changed a "} + what};
}

template<typename draw_type> void beside_check(draw_type const &draw, char const *what, bool const slivers = false) {
  /// Every pixel beside a shape's fill, the pixels the 16-colour rasteriser drew, takes some of its fringe. With
  /// `slivers`, the shape has parts too thin to draw any pixel, whose faint fringe may lie away from what it drew.
  std::vector<float> const anywhere(64 * 64, 1.0f);
  fringe_check(draw, what, true, slivers ? &anywhere : nullptr);
  auto const hard{draw_alone(false, draw)};
  auto const smooth{draw_alone(true, draw)};
  unsigned int beside{0};
  for(unsigned int y{1}; y != 63; ++y) {
    for(unsigned int x{1}; x != 63; ++x) {
      auto const i{y * 64 + x};
      auto const &d{hard.depth};
      if(d[i] != 0.0f || (d[i - 1] == 0.0f && d[i + 1] == 0.0f && d[i - 64] == 0.0f && d[i + 64] == 0.0f)) continue;
      ++beside;
      if(same_colour(hard.output.pixels[i], smooth.output.pixels[i])) {
        throw std::runtime_error{std::string{"a pixel beside a "} + what + "'s fill kept a hard edge at " + std::to_string(x) + "," + std::to_string(y)};
      }
    }
  }
  if(beside < 4) throw std::runtime_error{std::string{"the "} + what + " drew too little to check"};
}

void raster_checks() {
  /// Polygons, strokes and discs gain a fringe; ground dots and model points keep their square pixel footprints
  using point = graphics::view_point;
  std::array<point, 4> const quad{point{10, 3.1, 2.3}, point{10, -2.7, 3.4}, point{10, -3.3, -2.9}, point{10, 2.4, -2.2}};
  fringe_check([&](graphics::depth_raster &raster){raster.polygon(quad, 4);}, "polygon");
  auto const solid{draw_alone(false, [&](graphics::depth_raster &raster){raster.polygon(quad, 4);})};
  fringe_check([&](graphics::depth_raster &raster){raster.polygon(quad, 4 | 16);}, "stippled polygon", true, &solid.depth);
  // A polygon fills as the union of its fan of triangles; every pixel beside that fill takes a fringe, whether the
  // outline is concave (rows cross its notch as two spans), crosses itself with no area left over, or winds twice.
  std::array<point, 8> const notched{point{10, -3, -3}, point{10, 3, -3}, point{10, 3, 3}, point{10, 1, 3},
                                     point{10, 1, -1}, point{10, -1, -1}, point{10, -1, 3}, point{10, -3, 3}};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(notched, 4);}, "concave polygon");
  // Not flat: it projects to a bow tie whose two halves cancel, though its fan fills both.
  std::array<point, 4> const twisted{point{32, 12, 12}, point{40, -15, -15}, point{28, 10.5, -10.5}, point{36, -13.5, 13.5}};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(twisted, 4);}, "polygon with no outline area");
  std::array<point, 5> star;
  for(unsigned int i{0}; i != star.size(); ++i) {
    double const angle{std::numbers::pi / 2 + i * 4 * std::numbers::pi / 5};
    star[i] = point{10, 3 * std::cos(angle), 3 * std::sin(angle)};
  }
  beside_check([&](graphics::depth_raster &raster){raster.polygon(star, 4);}, "star polygon");
  // Not flat either: its outline crosses itself on screen, though every corner turns the same way, and its fan has
  // a sliver too thin to draw a pixel.
  std::array<point, 5> const crossing{point{41, -2.82, 2.80}, point{18, 14, -2.88}, point{41, -3.58, -1.13}, point{39, 18, 2.70}, point{36, -4.33, -5.07}};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(crossing, 4);}, "self-crossing polygon", true);
  // Flat, winding twice, with a corner exactly on the view's lower edge, which clipping repeats.
  auto const at{[](double const x, double const y){return point{10, (32 - x) * 10 / 32, (32 - y) * 10 / 32};}};
  std::array<point, 7> const clipped_twice{at(73, 60), at(48, 0), at(-10, 58), at(14, 69), at(54, 64), at(-9, 19), at(-6, 50)};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(clipped_twice, 4);}, "clipped polygon winding twice", true);
  // An edge exactly along a row of pixel centres, which the fill leaves to neither side; its sharp tip fills no centre.
  std::array<point, 3> const on_centres{at(17.6778, 12.4968), at(58, 19.5), at(33, 19.5)};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(on_centres, 4);}, "polygon with an edge through pixel centres", true);
  // A convex pentagon whose fan diagonal from its first point runs through pixel centres, a few units in the last
  // place off; rounding leaves the centre at 27,36 to neither triangle beside it, a pinhole in the fill.
  double const ulp{std::ldexp(1.0, -48)};
  std::array<point, 5> const diagonal_gap{at(16 - ulp, 48), at(16, 20.705576860606003), at(20.493726392901515, 16), at(48 + 2 * ulp, 16 + ulp), at(48, 48)};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(diagonal_gap, 4);}, "convex polygon with a pinhole on a fan diagonal");
  // A convex quad whose first three corners lie along row 44's centres, straddling them by an ulp or two: the fan
  // triangle between them is too thin to fill, and the next triangle stops just short of the row, which stays empty.
  std::array<point, 4> const flat_run{point{32, 32 - (39.5 - 2 * ulp), 32 - (44.5 - 2 * ulp)}, point{32, 32 - 27.5, 32 - (44.5 + 2 * ulp)},
                                      point{32, 32 - 22.5, 32 - (44.5 - 2 * ulp)}, point{32, 32 - 30.25, 32 - 16.25}};
  beside_check([&](graphics::depth_raster &raster){raster.polygon(flat_run, 4);}, "convex polygon with a row along a straight run of its outline");
  // Strokes taper to a pixel wide beyond about 1600 units at this focal length.
  fringe_check([](graphics::depth_raster &raster){raster.line(point{2000, 820, 660}, point{2400, -1104, -408}, 14);}, "thin stroke");
  fringe_check([](graphics::depth_raster &raster){raster.line(point{1.2, 0.5, 0.4}, point{1.3, -0.6, -0.3}, 14);}, "wide stroke");
  fringe_check([](graphics::depth_raster &raster){raster.disc(point{10, 0.3, -0.2}, 3.7, 12);}, "disc");
  // A disc a pixel across or less stays a one-pixel dot; just over that size its ring is faint, and it grows with the disc.
  fringe_check([](graphics::depth_raster &raster){raster.disc(point{100, 0.25, -0.125}, 2.5, 12);}, "one-pixel disc", false);
  auto const ring{[&](double const radius){
    // Centred on a pixel's centre, so that the smallest of them still draws that pixel.
    auto const draw{[&](graphics::depth_raster &raster){raster.disc(point{100, 1.5625, 1.5625}, radius * 2 * 100 / 32, 12);}};
    fringe_check(draw, "small disc");
    auto const hard{draw_alone(false, draw)};
    auto const smooth{draw_alone(true, draw)};
    int strongest{0};
    for(unsigned int i{0}; i != hard.output.pixels.size(); ++i) {
      auto const &a{hard.output.pixels[i]};
      auto const &b{smooth.output.pixels[i]};
      strongest = std::max({strongest, std::abs(a.red - b.red), std::abs(a.green - b.green), std::abs(a.blue - b.blue)});
    }
    return strongest;
  }};
  int const faint{ring(0.51)};
  int const stronger{ring(0.75)};
  require(faint < 24 && faint < stronger && stronger < ring(1.5), "a small disc's ring did not grow from faint with the disc");
  fringe_check([](graphics::depth_raster &raster){raster.point(point{4, 0.3, -0.2}, 15);}, "model point", false);
  fringe_check([](graphics::depth_raster &raster){raster.point(point{400, 0.3, -0.2}, 15, 0.5);}, "ground dot", false);
  // A fringe blends between the background and the polygon's colour, a little of it at least half way.
  auto const smooth{draw_alone(true, [&](graphics::depth_raster &raster){raster.polygon(quad, 4);})};
  auto const &red{render::ega_palette[4]};
  bool between{true};
  bool strong{false};
  for(unsigned int i{0}; i != smooth.output.pixels.size(); ++i) {
    if(smooth.depth[i] != 0.0f) continue;
    auto const &p{smooth.output.pixels[i]};
    between = between && p.red >= std::min<uint8_t>(40, red.red) && p.red <= std::max<uint8_t>(40, red.red) && p.blue >= std::min<uint8_t>(200, red.blue)
      && p.blue <= std::max<uint8_t>(200, red.blue);
    strong = strong || p.blue < 100;
  }
  require(between, "a fringe left the range between background and polygon");
  require(strong, "the polygon's fringe is faint everywhere");
  // A thin receding sliver behind a nearer disc: its fringe takes the depth of its own edge, so it stays behind the disc.
  std::array<point, 4> const sliver{point{55, -10, -2}, point{55, 10, -2}, point{140, 10, -2}, point{140, -10, -2}};
  auto const disc{[](graphics::depth_raster &raster){raster.disc(point{45, 0, -2}, 8, 10);}};
  auto const alone{draw_alone(true, disc)};
  auto const behind{draw_alone(true, [&](graphics::depth_raster &raster){
    disc(raster);
    raster.polygon(sliver, 4);
  })};
  unsigned int covered{0};
  for(unsigned int i{0}; i != alone.output.pixels.size(); ++i) {
    if(alone.depth[i] == 0.0f) continue;
    ++covered;
    require(same_colour(alone.output.pixels[i], behind.output.pixels[i]), "a farther polygon's fringe showed over a nearer disc");
  }
  require(covered > 10, "the nearer disc drew too little to check");

  // With sun lighting, a polygon's fringe blends its lit colour: here a third of red, so an unlit fringe would show
  // brighter red than the face itself. Lines and discs stay unlit, fringes included, even drawn after a lit face.
  graphics::sun_light const dim{.ambient{0.3, 0.3, 0.3}};
  auto const lit{draw_alone(true, [&](graphics::depth_raster &raster){raster.polygon(quad, 4);}, dim)};
  auto const face{lit.output.pixels[32 * 64 + 32]};
  require(lit.depth[32 * 64 + 32] != 0.0f && face.red < 70 && face.red > 40, "the lit polygon's face was not dimmed");
  unsigned int lit_fringe{0};
  for(unsigned int i{0}; i != lit.output.pixels.size(); ++i) {
    if(lit.depth[i] != 0.0f || same_colour(lit.output.pixels[i], render::rgba_pixel{40, 90, 200})) continue;
    ++lit_fringe;
    auto const &p{lit.output.pixels[i]};
    require(p.red >= 40 && p.red <= face.red && p.blue <= 200 && p.blue >= face.blue, "a lit polygon's fringe was not between background and its lit face");
  }
  require(lit_fringe > 20, "the lit polygon drew too little fringe to check");
  std::array<point, 4> const side{point{5, 3.0, 3.0}, point{5, 0.5, 3.0}, point{5, 0.5, -3.0}, point{5, 3.0, -3.0}};
  auto const face_only{draw_alone(true, [&](graphics::depth_raster &raster){raster.polygon(side, 4);}, dim)};
  auto const strokes{[&](graphics::depth_raster &raster){
    raster.polygon(side, 4);
    raster.line(point{5, -1.5, 2.5}, point{5, -2.5, -2.5}, 14);
    raster.disc(point{5, -3.6, 2.4}, 1.0, 12);
  }};
  auto const unlit{draw_alone(true, strokes)};
  auto const sunlit{draw_alone(true, strokes, dim)};
  unsigned int right{0};
  for(unsigned int i{0}; i != sunlit.output.pixels.size(); ++i) {
    if(!same_colour(face_only.output.pixels[i], render::rgba_pixel{40, 90, 200})) continue;
    right += !same_colour(unlit.output.pixels[i], render::rgba_pixel{40, 90, 200});
    require(same_colour(unlit.output.pixels[i], sunlit.output.pixels[i]), "sun lighting changed a line or disc, or its fringe");
  }
  require(right > 30, "the line and disc drew too little to check");
}

struct rendered {
  render::framebuffer output;
  graphics::indexed_framebuffer indexed;
};

rendered render_with(world::theatre const &theatre, graphics::camera const &eye, bool const haze, bool const smooth,
                     render::video_mode const video = render::video_mode::ega, bool const sun = false) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.haze = haze;
  settings.smooth_edges = smooth;
  settings.sun_lighting = sun;
  graphics::scene_renderer renderer{geometry, cockpit, video};
  renderer.configure(settings);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  rendered result;
  // Two frames, so that a change to the renderer's own random stream would show in the second.
  for(unsigned int frame{0}; frame != 2; ++frame) renderer.render(theatre, eye, frame, 0, random, result.output);
  result.indexed = renderer.indexed_frame();
  require(renderer.indexed_frame().colour == nullptr, "the indexed frame kept its full-colour target after rendering");
  return result;
}

void rendering_checks() {
  /// Smooth edges change only the full-colour 3D views, and nothing at all without haze
  auto const theatre{world::load_theatre("white_sands")};
  graphics::camera eye{
    .position{-510'000, -8'000, 5'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
  };
  auto const plain{render_with(theatre, eye, false, false)};
  require(std::ranges::equal(plain.output.pixels, render_with(theatre, eye, false, true).output.pixels, same_colour), "smooth edges changed the view without haze");
  // With haze alone and with sun lighting too.
  for(bool const sun : {false, true}) {
    auto const hazed{render_with(theatre, eye, true, false, render::video_mode::ega, sun)};
    auto const smooth{render_with(theatre, eye, true, true, render::video_mode::ega, sun)};
    require(hazed.indexed.pixels == smooth.indexed.pixels, "smooth edges changed the indexed frame");
    // At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
    unsigned int panel_changes{0};
    unsigned int view_changes{0};
    for(unsigned int y{0}; y != 700; ++y) {
      for(unsigned int x{0}; x != 1280; ++x) {
        auto const i{y * 1280 + x};
        bool const view{y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690)};
        if(!same_colour(hazed.output.pixels[i], smooth.output.pixels[i])) ++(view ? view_changes : panel_changes);
      }
    }
    require(panel_changes == 0, "smooth edges changed the cockpit panel");
    require(view_changes > 100, "smooth edges barely changed the 3D views");
  }

  graphics::camera map{eye};
  map.map_mode = true;
  map.cockpit = false;
  map.position.z = 3'000'000;
  map.attitude.pitch = 16'384;
  require(std::ranges::equal(render_with(theatre, map, true, false).output.pixels, render_with(theatre, map, true, true).output.pixels, same_colour),
          "smooth edges changed the map");

  auto const mono{render_with(theatre, eye, true, true, render::video_mode::hercules)};
  require(std::ranges::all_of(mono.output.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed colour");

  graphics::camera dark{eye};
  dark.palette_brightness = 0;
  require(std::ranges::all_of(render_with(theatre, dark, true, true).output.pixels, [](auto const &p){return p.red == 0 && p.green == 0 && p.blue == 0;}),
          "a fade to black left edges showing");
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

void simulation_checks() {
  /// Drawing every step with smooth edges leaves an approach, turn and arrival exactly as without them
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::load_theatre("dusk")};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "Dusk has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session plain{geometry, theatre()};
  game::session smooth{geometry, theatre()};
  graphics::scene_settings settings;
  settings.haze = true;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.smooth_edges = true;
  graphics::scene_renderer smooth_renderer{geometry, cockpit};
  smooth_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  smooth_renderer.initialise(smooth.camera().position, smooth.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer smooth_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_smooth{[&]{draw(smooth, smooth_renderer, smooth_frame);}};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{draw_plain});
    smooth.advance(input, std::function_ref<void()>{draw_smooth});
    require(same_simulation(plain, smooth), "smooth edges changed the simulation");
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "smooth edges fixture pilot could not board");
  // A descending approach from the east towards the home airfield, turning, down to the ground.
  world::mission_start const approach{
    .title{"Dusk approach"},
    .position{maths::world_position{-500'000, -8'000, 20'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  smooth.relocate(approach);
  require(same_simulation(plain, smooth), "relocation diverged");
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    smooth.press(game::action::throttle_down);
  }
  unsigned int differing_frames{0};
  unsigned int grounded{0};
  for(unsigned int n{0}; n != 900 && !plain.finished(); ++n) {
    int16_t const pitch{std::bit_cast<int16_t>(plain.craft().attitude.pitch)};
    step({
      .stick{
        .roll{static_cast<int16_t>(n > 200 && n < 260 ? 96 : 0)},
        .pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))},
        .brakes{plain.craft().on_ground},
      },
    });
    if(plain.craft().on_ground) ++grounded;
    if(!std::ranges::equal(plain_frame.pixels, smooth_frame.pixels, same_colour)) ++differing_frames;
  }
  std::cout << "Dusk approach: " << differing_frames << " smoothed frames, " << grounded << " steps on the ground, final z=" << plain.craft().position.z << '\n';
  require(differing_frames != 0, "smooth edges drew nothing on the approach");
  require(grounded != 0, "smooth edges fixture never reached the ground");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"scratch directory required"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  preference_checks(scratch);
  raster_checks();
  rendering_checks();
  simulation_checks();
  std::filesystem::remove_all(scratch);
  std::cout << "Smooth edges settings, fringes, rendering and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
