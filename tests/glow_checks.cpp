#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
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
  require(!game::preferences{}.scene.glow, "glow is not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrunway_detail 1\nhaze 1\nsun_lighting 1\nsmooth_edges 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.glow, "an older settings file turned glow on");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  for(unsigned int n{0}; n != 8; ++n) front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.glow && game::preferences::load(scratch / "redux.cfg").scene.glow, "Options did not turn glow on and save it");
  auto const &scene{front.options().scene};
  require(!scene.haze && !scene.sun_lighting && !scene.smooth_edges && !scene.runway_detail, "the glow option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.glow && !game::preferences::load(scratch / "redux.cfg").scene.glow, "Options did not turn glow off again");
  for(unsigned int n{0}; n != 8; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void choice_checks() {
  /// What glows is chosen by what it is: no white aircraft, runway paint, buildings or crew glow, and only the
  /// objects that burn or carry a lamp glow at all
  resources::geometry_bank geometry{resources::engine_data_asset()};
  // Whether any primitive of the model glows when the object draws it.
  auto glows{[&](world::object_type const type, resources::model_address const model){
    auto const rule{graphics::object_glow(type, model)};
    bool result{false};
    for(unsigned int octant{0}; octant != 8; ++octant) {
      for(auto const &command : geometry.commands(model, octant)) {
        std::visit([&](auto const &shape){
          using shape_type = std::remove_cvref_t<decltype(shape)>;
          auto check{[&](resources::colour_reference const colour, bool const disc){result = result || rule.colour(colour, disc) != 0;}};
          if constexpr(std::is_same_v<shape_type, resources::polygon>) {
            check(shape.colour, false);
          } else if constexpr(std::is_same_v<shape_type, resources::wireframe>) {
            for(auto const &line : shape.lines) check(line.colour, false);
          } else if constexpr(std::is_same_v<shape_type, resources::point_cloud>) {
            for(auto const &point : shape.points) check(point.colour, false);
          } else {
            for(auto const &disc : shape.discs) check(disc.colour, true);
          }
        }, geometry.drawing(command.primitive_index));
      }
    }
    return result;
  }};
  std::set<world::object_type> glowing;
  using enum world::object_type;
  for(auto type{generator_orb}; type != count; type = static_cast<world::object_type>(std::to_underlying(type) + 1)) {
    auto const &models{geometry.definition(type).models};
    for(auto const model : {models.near, models.middle, models.far}) {
      if(glows(type, model)) glowing.insert(type);
    }
  }
  // The renderer also draws the experimental aircraft and the pilot on foot in their own models; neither glows.
  require(!glows(aircraft, resources::geometry_bank::experimental_model), "the experimental aircraft glowed");
  require(!glows(ground_crew, resources::geometry_bank::player_model), "the pilot on foot glowed");
  // Poses draw other models: every wreck's fire glows, whichever object left it, and the other poses don't glow.
  auto posed{[&](world::object_type const type, world::model_pose const pose, uint16_t const flags = 0){
    world::placed_object object{};
    object.type = type;
    object.pose = pose;
    object.flags = flags;
    auto const models{geometry.appearance(object)};
    return glows(type, models.near) || glows(type, models.middle) || glows(type, models.far);
  }};
  using enum world::model_pose;
  require(posed(destroyed_fuel_dump, radar_wreck) && posed(destroyed_fuel_dump, fuel_wreck) && posed(radar_dish, damaged) && posed(fuel_dump, damaged)
            && posed(generator_orb, damaged) && posed(aircraft, damaged) && posed(aircraft, normal, 0x100),
          "a burning wreck's fire did not glow");
  require(!posed(ground_crew, gesture) && !posed(ground_crew, shot) && !posed(runway_piece, paved) && !posed(crater, blast_crater),
          "a crew member, paved runway or crater glowed");
  std::set<world::object_type> const expected{generator_orb, radar_dish, shard_2, shard, incendiary_fragment, explosion, missile, flotsam_1, flotsam_2,
                                              destroyed_fuel_dump, destroyed_generator_orb};
  require(glowing == expected, "glow chose other objects than the sun's, fires', flames' and lamps'");
  // Within a missile, its exhaust glows and its white body does not; on a wreck, only its yellow and red discs burn.
  auto const missile_glow{graphics::object_glow(missile, geometry.definition(missile).models.near)};
  require(missile_glow.colour(0x2dc3, false) != 0 && missile_glow.colour(0x2dc4, true) != 0 && missile_glow.colour(15, false) == 0, "a missile's body glowed or its exhaust did not");
  auto const wreck{graphics::object_glow(destroyed_fuel_dump, 0x3521)};
  require(wreck.colour(12, true) != 0 && wreck.colour(14, true) != 0 && wreck.colour(0, true) == 0 && wreck.colour(14, false) == 0, "a wreck's fire was misjudged");
  // A damaged aircraft burns, but none of a whole aircraft's colours glow, white among them.
  auto const plane{graphics::object_glow(aircraft, geometry.definition(aircraft).models.near)};
  for(resources::colour_reference colour{0}; colour != 16; ++colour) require(plane.colour(colour, false) == 0 && plane.colour(colour, true) == 0, "an aircraft glowed");
  require(graphics::object_glow(aircraft, 0x47a1).colour(14, true) != 0, "a damaged aircraft's fire did not glow");
  require(graphics::object_glow(runway_piece, geometry.definition(runway_piece).models.near).colour(15, false) == 0, "runway paint glowed");
}

graphics::perspective_view constexpr main_view{
  .bounds{0, 0, 96, 64},
  .focal_x{48},
  .focal_y{48},
  .centre_x{48},
  .centre_y{32},
  .rear{false},
  .pixel_scale{2.0},
};
graphics::perspective_view constexpr mirror{
  .bounds{100, 0, 132, 32},
  .focal_x{16},
  .focal_y{16},
  .centre_x{116},
  .centre_y{16},
  .rear{true},
  .pixel_scale{1.0},
};
unsigned int constexpr frame_width{140};
unsigned int constexpr frame_height{72};
render::rgba_pixel constexpr background{30, 60, 120};

struct drawing {
  graphics::indexed_framebuffer indexed;
  std::vector<float> depth;
  render::framebuffer output;
  uint16_t random_after{0};
};

template<typename draw_type> drawing draw_views(bool const glow, draw_type const &draw, double const haze_distance = 1e9, double const strength = 0.6,
                                                graphics::glow_sources *const reused = nullptr, bool const haze = true) {
  /// Primitives drawn into a forward view and a mirror over a plain background, as the scene renderer draws them
  drawing result;
  result.indexed.width = frame_width;
  result.indexed.height = frame_height;
  result.indexed.pixels.assign(frame_width * frame_height, 0);
  result.depth.assign(frame_width * frame_height, 0.0f);
  result.output.width = frame_width;
  result.output.height = frame_height;
  result.output.pixels.assign(frame_width * frame_height, background);
  graphics::colour_table palette{render::ega_palette};
  graphics::haze_profile const air{.horizon{background}, .sky{background}, .zenith{background}, .distance{haze_distance}};
  graphics::colour_target colour{result.output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false, air};
  colour.haze = haze;
  graphics::glow_sources fresh;
  if(glow) colour.record_glow(reused ? *reused : fresh);
  result.indexed.colour = &colour;
  maths::random_source random{11};
  draw(colour, result.indexed, result.depth, random);
  if(glow) {
    for(auto const &view : {main_view, mirror}) colour.bloom(view, {.strength{strength}});
  }
  result.random_after = random.next();
  result.indexed.colour = nullptr;
  return result;
}

bool inside(graphics::perspective_view const &view, unsigned int const x, unsigned int const y) {
  return static_cast<int>(x) >= view.bounds.left && static_cast<int>(x) < view.bounds.right && static_cast<int>(y) >= view.bounds.top && static_cast<int>(y) < view.bounds.bottom;
}

void bloom_checks() {
  /// Glow brightens around its sources within their own view, never darkens, and leaves the indexed frame, depth and
  /// the random stream alone
  using point = graphics::view_point;
  auto lamp{[](graphics::colour_target &colour, graphics::indexed_framebuffer &indexed, std::vector<float> &depth, maths::random_source &random){
    graphics::depth_raster forward{indexed, depth, main_view, random};
    colour.glow = 255;
    forward.disc(point{20, 0, 0}, 1.0, 14);
    colour.glow = 0;
    forward.polygon(std::array{point{20, -6, -2}, point{20, -4, -2}, point{20, -4, 0}, point{20, -6, 0}}, 15);
  }};
  auto const plain{draw_views(false, lamp)};
  auto const glowing{draw_views(true, lamp)};
  require(plain.indexed.pixels == glowing.indexed.pixels && plain.depth == glowing.depth, "glow changed the indexed frame or depth");
  require(plain.random_after == glowing.random_after, "glow used the random stream");
  unsigned int brightened{0};
  for(unsigned int y{0}; y != frame_height; ++y) {
    for(unsigned int x{0}; x != frame_width; ++x) {
      auto const &before{plain.output.pixels[y * frame_width + x]};
      auto const &after{glowing.output.pixels[y * frame_width + x]};
      require(after.red >= before.red && after.green >= before.green && after.blue >= before.blue, "glow darkened a pixel");
      if(same_colour(before, after)) continue;
      require(inside(main_view, x, y), "glow spread out of its view");
      ++brightened;
    }
  }
  require(brightened > 200, "the lamp barely glowed");
  // Its white neighbour, drawn without glow, adds none of its own: away from the white shape's own pixels, the lamp
  // glows exactly as it does alone.
  auto lamp_alone{[](graphics::colour_target &colour, graphics::indexed_framebuffer &indexed, std::vector<float> &depth, maths::random_source &random){
    graphics::depth_raster forward{indexed, depth, main_view, random};
    colour.glow = 255;
    forward.disc(point{20, 0, 0}, 1.0, 14);
    colour.glow = 0;
  }};
  auto const alone_plain{draw_views(false, lamp_alone)};
  auto const alone_glowing{draw_views(true, lamp_alone)};
  unsigned int compared{0};
  for(unsigned int i{0}; i != plain.output.pixels.size(); ++i) {
    if(!same_colour(plain.output.pixels[i], alone_plain.output.pixels[i])) continue;
    ++compared;
    require(same_colour(glowing.output.pixels[i], alone_glowing.output.pixels[i]), "a white shape glowed");
  }
  require(compared + 10 < plain.output.pixels.size(), "the white shape drew too little to check");

  // The same lamp in the mirror glows there, mirrored, and only there.
  auto mirrored{[](graphics::colour_target &colour, graphics::indexed_framebuffer &indexed, std::vector<float> &depth, maths::random_source &random){
    graphics::depth_raster rear{indexed, depth, mirror, random};
    colour.glow = 255;
    // Behind the aircraft and to its left, which the mirror shows on its left.
    rear.disc(point{-20, 8, 0}, 4.0, 14);
    colour.glow = 0;
  }};
  auto const mirror_plain{draw_views(false, mirrored)};
  auto const mirror_glow{draw_views(true, mirrored)};
  // Its glow is strongest about the lamp, on the mirror's left.
  unsigned int left{0};
  unsigned int right{0};
  for(unsigned int y{0}; y != frame_height; ++y) {
    for(unsigned int x{0}; x != frame_width; ++x) {
      auto const i{y * frame_width + x};
      if(same_colour(mirror_plain.output.pixels[i], mirror_glow.output.pixels[i])) continue;
      require(inside(mirror, x, y), "the mirror's glow spread out of the mirror");
      unsigned int const gain(mirror_glow.output.pixels[i].red - mirror_plain.output.pixels[i].red);
      (x < 116 ? left : right) += gain;
    }
  }
  require(left > 2 * right && right != 0, "the mirror's glow was not about its lamp, on the mirror's left");

  // Whatever is drawn nearer over a source hides its glow.
  auto covered{[&](graphics::colour_target &colour, graphics::indexed_framebuffer &indexed, std::vector<float> &depth, maths::random_source &random){
    graphics::depth_raster forward{indexed, depth, main_view, random};
    colour.glow = 255;
    forward.disc(point{20, 0, 0}, 1.0, 14);
    colour.glow = 0;
    forward.polygon(std::array{point{10, -2, -2}, point{10, 2, -2}, point{10, 2, 2}, point{10, -2, 2}}, 1);
  }};
  require(std::ranges::equal(draw_views(false, covered).output.pixels, draw_views(true, covered).output.pixels, same_colour), "a hidden source still glowed");

  // A star drawn over a light, as stars are over the ground's lights, hides it too.
  auto starred{[&](graphics::colour_target &colour, graphics::indexed_framebuffer &indexed, std::vector<float> &depth, maths::random_source &random){
    graphics::depth_raster forward{indexed, depth, main_view, random};
    colour.glow = 255;
    forward.point(point{20, 0, 0}, 14, 2.0);
    colour.glow = 0;
    graphics::raster flat{indexed, main_view.bounds, random};
    for(unsigned int y{0}; y != frame_height; ++y) {
      for(unsigned int x{0}; x != frame_width; ++x) {
        if(depth[y * frame_width + x] != 0.0f) flat.point({static_cast<int>(x), static_cast<int>(y)}, 15);
      }
    }
  }};
  require(std::ranges::equal(draw_views(false, starred).output.pixels, draw_views(true, starred).output.pixels, same_colour), "a star over a light glowed");

  // A source lost in the haze has no glow left.
  require(std::ranges::equal(draw_views(false, lamp, 1.0).output.pixels, draw_views(true, lamp, 1.0).output.pixels, same_colour), "a source hazed away still glowed");

  // Each frame clears what the last one marked: a lamp drawn in one frame leaves no glow in the next, which draws
  // only the white shape there.
  graphics::glow_sources record;
  require(!std::ranges::equal(plain.output.pixels, draw_views(true, lamp, 1e9, 0.6, &record).output.pixels, same_colour), "the reused record drew no glow");
  auto white{[](graphics::colour_target &, graphics::indexed_framebuffer &indexed, std::vector<float> &depth, maths::random_source &random){
    graphics::depth_raster forward{indexed, depth, main_view, random};
    forward.polygon(std::array{point{20, 2, -2}, point{20, 4, -2}, point{20, 4, 0}, point{20, 2, 0}}, 15);
  }};
  require(std::ranges::equal(draw_views(false, white).output.pixels, draw_views(true, white, 1e9, 0.6, &record).output.pixels, same_colour),
          "a lamp's glow outlasted its frame");
  require(std::ranges::equal(glowing.output.pixels, draw_views(true, lamp, 1e9, 0.6, &record).output.pixels, same_colour), "a reused record glowed differently");

  // Without haze, the same far-off source keeps its glow.
  require(!std::ranges::equal(draw_views(false, lamp, 1.0, 0.6, nullptr, false).output.pixels, draw_views(true, lamp, 1.0, 0.6, nullptr, false).output.pixels, same_colour),
          "a source lost its glow to haze that was off");

  // A stronger glow brightens more.
  auto const faint{draw_views(true, lamp, 1e9, 0.25)};
  auto const centre{[](drawing const &d, unsigned int const x){return d.output.pixels[32 * frame_width + x].blue;}};
  require(centre(faint, 56) > centre(plain, 56) && centre(glowing, 56) > centre(faint, 56), "glow did not grow with its strength");
}

void independence_checks() {
  /// A source's glow is the same whatever other sources lie beyond its reach, even when they move the area blurred
  unsigned int constexpr width{400};
  unsigned int constexpr height{100};
  graphics::perspective_view constexpr wide{
    .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
    .focal_x{100},
    .focal_y{100},
    .centre_x{200},
    .centre_y{50},
    .rear{false},
    .pixel_scale{1.0},
  };
  auto render{[&](bool const second){
    graphics::indexed_framebuffer indexed;
    indexed.width = width;
    indexed.height = height;
    indexed.pixels.assign(width * height, 0);
    std::vector<float> depth(width * height, 0.0f);
    render::framebuffer output;
    output.width = width;
    output.height = height;
    output.pixels.assign(width * height, background);
    graphics::colour_table palette{render::ega_palette};
    graphics::haze_profile const air{.horizon{background}, .sky{background}, .zenith{background}, .distance{1e9}};
    graphics::colour_target colour{output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false, air};
    graphics::glow_sources sources;
    colour.record_glow(sources);
    indexed.colour = &colour;
    maths::random_source random{11};
    graphics::depth_raster raster{indexed, depth, wide, random};
    colour.glow = 255;
    // One lamp left of centre, and another far to the right and a little higher, which starts the blurred area on
    // another row.
    raster.disc(graphics::view_point{20, 30, -3}, 1.0, 14);
    if(second) raster.disc(graphics::view_point{20, -36, 3.1}, 1.0, 14);
    colour.glow = 0;
    colour.bloom(wide, {.strength{0.6}});
    return output;
  }};
  auto const alone{render(false)};
  auto const both{render(true)};
  unsigned int lit{0};
  for(unsigned int y{0}; y != height; ++y) {
    for(unsigned int x{0}; x != 200; ++x) {
      auto const i{y * width + x};
      require(same_colour(alone.pixels[i], both.pixels[i]), "a lamp's glow changed with another lamp out of its reach");
      lit += !same_colour(alone.pixels[i], background);
    }
  }
  require(lit > 200, "the lamp barely glowed");
}

void profile_checks() {
  /// Glow is subtle by day, stronger at dusk and strongest at night
  auto strength{[](char const *const name){
    auto const theatre{world::load_theatre(name)};
    graphics::colour_table palette{render::ega_palette};
    // The scene renderer's sky colour for the theatre's first tile.
    uint64_t packed{0};
    for(auto const byte : theatre.tiles.front().packed_colours) packed = (packed << 8) | byte;
    if(packed != 0) {
      auto component{[packed](unsigned int const shift){
        unsigned int const value{static_cast<unsigned int>((packed >> shift) & 63u)};
        return static_cast<uint8_t>((value << 2) | (value >> 4));
      }};
      palette[11] = {component(32), component(26), component(20)};
    }
    return graphics::theatre_glow(theatre, palette).strength;
  }};
  double const day{strength("morning")};
  double const dusk{strength("dusk")};
  double const night{strength("other_worlds/midnight")};
  require(day > 0 && day < dusk && dusk < night && night < 1, "glow did not grow from day to dusk to night");
}

struct rendered {
  render::framebuffer output;
  graphics::indexed_framebuffer indexed;
};

rendered render_with(resources::geometry_bank &geometry, resources::cockpit_mask const &cockpit, world::theatre const &theatre, graphics::camera const &eye,
                     graphics::scene_settings settings, render::video_mode const video = render::video_mode::ega) {
  settings.resolution = {1280, 700};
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
  /// Glow changes only the full-colour 3D views, with haze or without, and only brightens them
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const theatre{world::load_theatre("other_worlds/midnight")};
  graphics::camera eye{
    .position{-460'000, -8'000, 12'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
  };
  // Without haze and with it, alone and with sun lighting and smooth edges too.
  for(auto const &[haze, others] : {std::pair{false, false}, std::pair{false, true}, std::pair{true, false}, std::pair{true, true}}) {
    graphics::scene_settings off;
    off.haze = haze;
    off.sun_lighting = off.smooth_edges = others;
    auto on{off};
    on.glow = true;
    auto const plain{render_with(geometry, cockpit, theatre, eye, off)};
    auto const glowing{render_with(geometry, cockpit, theatre, eye, on)};
    require(plain.indexed.pixels == glowing.indexed.pixels, "glow changed the indexed frame");
    // At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
    unsigned int panel_changes{0};
    unsigned int view_changes{0};
    for(unsigned int y{0}; y != 700; ++y) {
      for(unsigned int x{0}; x != 1280; ++x) {
        auto const i{y * 1280 + x};
        bool const view{y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690)};
        auto const &before{plain.output.pixels[i]};
        auto const &after{glowing.output.pixels[i]};
        if(same_colour(before, after)) continue;
        require(after.red >= before.red && after.green >= before.green && after.blue >= before.blue, "glow darkened the view");
        ++(view ? view_changes : panel_changes);
      }
    }
    std::cout << "Midnight " << (haze ? "with" : "without") << " haze" << (others ? ", sun lighting and smooth edges" : "") << ": " << view_changes << " glowing pixels\n";
    require(panel_changes == 0, "glow changed the cockpit panel");
    require(view_changes > 100, "the night's lights barely glowed");
  }

  for(bool const haze : {false, true}) {
    graphics::scene_settings off;
    off.haze = haze;
    auto on{off};
    on.glow = true;
    graphics::camera map{eye};
    map.map_mode = true;
    map.cockpit = false;
    map.position.z = 3'000'000;
    map.attitude.pitch = 16'384;
    require(std::ranges::equal(render_with(geometry, cockpit, theatre, map, off).output.pixels, render_with(geometry, cockpit, theatre, map, on).output.pixels, same_colour), "glow changed the map");

    auto const mono{render_with(geometry, cockpit, theatre, eye, on, render::video_mode::hercules)};
    require(std::ranges::all_of(mono.output.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed colour");

    graphics::camera dark{eye};
    dark.palette_brightness = 0;
    require(std::ranges::all_of(render_with(geometry, cockpit, theatre, dark, on).output.pixels, [](auto const &p){return p.red == 0 && p.green == 0 && p.blue == 0;}),
            "a fade to black left a glow showing");
  }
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

void simulation_checks(unsigned int const half) {
  /// Drawing every step with glow leaves a night approach, turn and arrival exactly as without it
  // Each half flies the whole approach and draws every other block of ten consecutive steps, so that between them
  // every step is drawn, most of them straight after a drawn step as in the game.
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::load_theatre("other_worlds/midnight")};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "Midnight has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session plain{geometry, theatre()};
  game::session glowing{geometry, theatre()};
  // One drawn in sixteen colours, the other with glow alone, which draws in full colour without haze, both at the
  // original 640x350 to keep the test fast on Debug builds, and on two threads as larger frames are.
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  settings.render_threads = 2;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.glow = true;
  graphics::scene_renderer glow_renderer{geometry, cockpit};
  glow_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  glow_renderer.initialise(glowing.camera().position, glowing.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer glow_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_glowing{[&]{draw(glowing, glow_renderer, glow_frame);}};
  unsigned int steps{0};
  bool drawn{false};
  auto step{[&](game::input_state const &input){
    drawn = steps++ / 10 % 2 == half;
    if(drawn) {
      plain.advance(input, std::function_ref<void()>{draw_plain});
      glowing.advance(input, std::function_ref<void()>{draw_glowing});
    } else {
      plain.advance(input);
      glowing.advance(input);
    }
    require(same_simulation(plain, glowing), "glow changed the simulation");
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "glow fixture pilot could not board");
  // A descending approach from the east towards the home airfield, turning, down to touch the ground.
  world::mission_start const approach{
    .title{"Midnight approach"},
    .position{maths::world_position{-500'000, -8'000, 8'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  glowing.relocate(approach);
  require(same_simulation(plain, glowing), "relocation diverged");
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    glowing.press(game::action::throttle_down);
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
    if(drawn && !std::ranges::equal(plain_frame.pixels, glow_frame.pixels, same_colour)) ++differing_frames;
  }
  std::cout << "Midnight approach: " << differing_frames << " glowing frames, " << grounded << " steps on the ground, final z=" << plain.craft().position.z << '\n';
  require(differing_frames != 0, "glow drew nothing on the approach");
  require(grounded != 0, "glow fixture never reached the ground");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  // Four parts, each its own ctest entry so that none runs long on slow Debug builds.
  std::string const part{argc > 1 ? argv[1] : ""};
  if(part == "settings" && argc == 3) {
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    preference_checks(scratch);
    choice_checks();
    bloom_checks();
    independence_checks();
    profile_checks();
    std::filesystem::remove_all(scratch);
    std::cout << "Glow settings, choice of sources and bloom checks passed\n";
  } else if(part == "rendering" && argc == 2) {
    rendering_checks();
    std::cout << "Glow rendering checks passed\n";
  } else if(part == "simulation" && argc == 3 && (argv[2] == std::string{"even"} || argv[2] == std::string{"odd"})) {
    simulation_checks(argv[2] == std::string{"odd"});
    std::cout << "Glow unchanged simulation checks passed on " << argv[2] << " blocks of steps\n";
  } else {
    throw std::invalid_argument{"usage: glow_checks settings <scratch directory> | rendering | simulation even|odd"};
  }
  return EXIT_SUCCESS;
}
