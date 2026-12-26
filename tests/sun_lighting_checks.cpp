#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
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
  /// The setting is off by default, saves with the other display settings, toggles from Options
  require(!game::preferences{}.scene.sun_lighting, "sun lighting is not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.sun_lighting, "an older settings file enabled sun lighting");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.sun_lighting && game::preferences::load(scratch / "redux.cfg").scene.sun_lighting, "Options did not turn sun lighting on and save it");
  require(!front.options().scene.haze && !front.options().scene.runway_detail, "the sun lighting option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.sun_lighting && !game::preferences::load(scratch / "redux.cfg").scene.sun_lighting, "Options did not turn sun lighting off again");
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void light_checks() {
  /// Level faces keep their colour, no face goes black, faces turned to the light are brighter, and night stays night
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto const theatre{world::load_theatre(definition.name)};
      graphics::colour_table palette{render::ega_palette};
      for(auto const sky : {render::rgba_pixel{4, 100, 236}, render::rgba_pixel{20, 8, 0}}) {
        palette[11] = sky;
        bool const dark{sky.blue < 50};
        // The sun as scene_renderer places it, seen by a level camera: up is +z.
        double const angle{theatre.sky.sun_angle * 2 * 3.141592653589793 / 65536};
        vec3<double> const sun{0, -std::sin(angle), std::cos(angle)};
        auto const light{graphics::theatre_light(theatre, palette, sun * 1000.0)};
        auto shade{[&](vec3<double> const &normal, unsigned int const channel){
          return light.ambient[channel] + light.diffuse[channel] * (normal.x * light.direction.x + normal.y * light.direction.y + normal.z * light.direction.z + 1) / 2;
        }};
        for(unsigned int channel{0}; channel != 3; ++channel) {
          require(std::abs(shade({0, 0, 1}, channel) - 1) < 1e-9, "a level face changed colour");
          require(shade(-light.direction, channel) >= 0.4, "a face turned away from the light went too dark");
          require(shade(light.direction, channel) > shade({0, 0, 1}, channel) || sun.z > 0.999, "a face turned to the light was not brighter");
          require(light.brightest == (dark ? 1.0 : 2.0) && shade(light.direction, channel) < 1.5, "a face could brighten too far");
        }
      }
    }
  }
}

void raster_checks() {
  /// Faces are lit by their own plane, so coplanar markings match the surface under them; lines, points and discs stay unlit
  auto draw{[](bool const lit, bool const faces){
    graphics::indexed_framebuffer indexed;
    indexed.width = 200;
    indexed.height = 200;
    indexed.pixels.assign(200 * 200, 0);
    std::vector<float> depth(indexed.pixels.size(), 0.0f);
    render::framebuffer output;
    output.width = 200;
    output.height = 200;
    output.pixels.assign(200 * 200, {});
    graphics::colour_table const palette{render::ega_palette};
    graphics::colour_target colour{output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false,
                                   {.horizon{}, .sky{}, .zenith{}, .distance{1e12}}};
    if(lit) {
      colour.light = graphics::sun_light{
        .direction{vec3<double>{1, 1, 1} / std::sqrt(3.0)},
        .ambient{0.5, 0.5, 0.5},
        .diffuse{0.6, 0.6, 0.6},
      };
    }
    indexed.colour = &colour;
    graphics::perspective_view const view{
      .bounds{0, 0, 200, 200},
      .focal_x{100},
      .focal_y{100},
      .centre_x{100},
      .centre_y{100},
      .rear{false},
    };
    maths::random_source random{7};
    graphics::depth_raster raster{indexed, depth, view, random};
    if(faces) {
      // A level slab below the eye with a marking painted on it, and a sloping wall.
      std::array<graphics::view_point, 4> const slab{{{50, 60, -20}, {150, 60, -20}, {150, -60, -20}, {50, -60, -20}}};
      std::array<graphics::view_point, 4> const marking{{{70, 5, -20}, {90, 5, -20}, {90, -5, -20}, {70, -5, -20}}};
      std::array<graphics::view_point, 4> const wall{{{120, 60, 0}, {120, 20, 30}, {140, 20, 60}, {140, 60, 30}}};
      raster.polygon(slab, 7);
      raster.polygon(marking, 7);
      raster.polygon(wall, 7);
    } else {
      raster.line({60, -40, 20}, {60, -10, 40}, 7);
      raster.point({60, 20, 20}, 7, 4);
      raster.disc({80, -30, -5}, 8, 7);
    }
    indexed.colour = nullptr;
    return output;
  }};
  auto const plain{draw(false, true)};
  auto const lit{draw(true, true)};
  auto at{[](render::framebuffer const &frame, int const x, int const y){return frame.pixels[static_cast<size_t>(y) * 200 + static_cast<size_t>(x)];}};
  // The marking covers screen (100, 125); the slab around it covers (100, 135).
  require(same_colour(at(lit, 100, 125), at(lit, 100, 135)), "a coplanar marking was lit differently from its surface");
  require(!same_colour(at(lit, 100, 135), at(plain, 100, 135)), "the level slab was not lit");
  // The wall covers (69, 77), lit differently from the slab.
  require(same_colour(at(plain, 69, 77), at(plain, 100, 135)) && !same_colour(at(lit, 69, 77), at(lit, 100, 135)), "the wall was lit like the level slab");
  auto const others{draw(false, false)};
  require(std::ranges::count_if(others.pixels, [](auto const &p){return !same_colour(p, {});}) > 50, "the line, point and disc drew nothing");
  require(std::ranges::equal(others.pixels, draw(true, false).pixels, same_colour), "a line, point or disc was lit");
}

struct frame_set {
  render::framebuffer frame;
  graphics::indexed_framebuffer indexed;
};

frame_set render_with(world::theatre const &theatre, graphics::camera const &eye, bool const haze, bool const lighting,
                      render::video_mode const video = render::video_mode::ega, double const draw_distance = 0) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.haze = haze;
  settings.sun_lighting = lighting;
  settings.draw_distance = draw_distance;
  graphics::scene_renderer renderer{geometry, cockpit, video};
  renderer.configure(settings);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  frame_set result;
  renderer.render(theatre, eye, 0, 0, random, result.frame);
  result.indexed = renderer.indexed_frame();
  require(renderer.indexed_frame().colour == nullptr, "the indexed frame kept its full-colour target after rendering");
  return result;
}

void rendering_checks() {
  /// Lighting changes only the views' faces, with haze or without, and leaves the indexed frame, panel and map alone
  auto const theatre{world::load_theatre("morning")};
  // West of the home airfield's parked aircraft, looking east past them to its control tower.
  graphics::camera eye{
    .position{-880'000, -4'000, 1'400},
    .attitude{.heading{0}, .pitch{0}, .roll{0}},
  };
  for(bool const haze : {false, true}) {
    auto const unlit{render_with(theatre, eye, haze, false)};
    auto const lit{render_with(theatre, eye, haze, true)};
    require(unlit.indexed.pixels == lit.indexed.pixels, "sun lighting changed the indexed frame");
    unsigned int panel_changes{0};
    unsigned int view_changes{0};
    for(unsigned int y{0}; y != 700; ++y) {
      for(unsigned int x{0}; x != 1280; ++x) {
        auto const i{y * 1280 + x};
        bool const view{y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690)};
        if(!same_colour(unlit.frame.pixels[i], lit.frame.pixels[i])) ++(view ? view_changes : panel_changes);
      }
    }
    std::cout << "Airfield " << (haze ? "with" : "without") << " haze: " << view_changes << " lit pixels\n";
    require(panel_changes == 0, "sun lighting changed the cockpit panel");
    require(view_changes > 500, "sun lighting barely changed the airfield");
    // The sky and the ground are not faces: the top row and the bottom of the view keep their colour.
    for(unsigned int x{0}; x != 1280; ++x) {
      require(same_colour(unlit.frame.pixels[x], lit.frame.pixels[x]), "sun lighting changed the sky");
      require(same_colour(unlit.frame.pixels[399 * 1280 + x], lit.frame.pixels[399 * 1280 + x]) || unlit.indexed.pixels[399 * 1280 + x] != 2,
              "sun lighting changed the ground");
    }
  }

  // Without haze, whatever is not a lit face looks exactly as with lighting off: with every object beyond the draw
  // distance, the views (mirror included) hold the sky, ground, ground dots, sun and stars alone, by day and by night,
  // faded and colour-cycled.
  for(auto const name : {"morning", "other_worlds/midnight"}) {
    auto const sky_theatre{world::load_theatre(name)};
    graphics::camera faded{eye};
    faded.palette_brightness = 100;
    graphics::camera cycled{eye};
    cycled.palette_phase = {9000, 20000, 40000};
    graphics::camera climbing{eye};
    climbing.attitude = {.heading{8'000}, .pitch{static_cast<maths::angle>(-1'500)}, .roll{3'000}};
    for(auto const &view : {eye, faded, cycled, climbing}) {
      auto const unlit{render_with(sky_theatre, view, false, false, render::video_mode::ega, 1e-6)};
      auto const lit{render_with(sky_theatre, view, false, true, render::video_mode::ega, 1e-6)};
      require(std::ranges::equal(unlit.frame.pixels, lit.frame.pixels, same_colour), "sun lighting without haze changed something other than a face");
    }
  }

  graphics::camera map{eye};
  map.map_mode = true;
  map.cockpit = false;
  map.position.z = 3'000'000;
  map.attitude.pitch = 16'384;
  for(bool const haze : {false, true}) {
    require(std::ranges::equal(render_with(theatre, map, haze, false).frame.pixels, render_with(theatre, map, haze, true).frame.pixels, same_colour),
            "sun lighting changed the map");

    auto const mono{render_with(theatre, eye, haze, true, render::video_mode::hercules)};
    require(std::ranges::all_of(mono.frame.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed colour");

    graphics::camera dark{eye};
    dark.palette_brightness = 0;
    require(std::ranges::all_of(render_with(theatre, dark, haze, true).frame.pixels, [](auto const &p){return p.red == 0 && p.green == 0 && p.blue == 0;}),
            "a fade to black left lit faces showing");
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

void simulation_checks() {
  /// Drawing every step with haze and sun lighting on leaves an approach, turn and arrival exactly as with both off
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
  game::session lit{geometry, theatre()};
  graphics::scene_settings settings;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.haze = true;
  settings.sun_lighting = true;
  graphics::scene_renderer lit_renderer{geometry, cockpit};
  lit_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  lit_renderer.initialise(lit.camera().position, lit.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer lit_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_lit{[&]{draw(lit, lit_renderer, lit_frame);}};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{draw_plain});
    lit.advance(input, std::function_ref<void()>{draw_lit});
    require(same_simulation(plain, lit), "sun lighting changed the simulation");
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "sun lighting fixture pilot could not board");
  // A descending approach from the east towards the home airfield, turning, down to the ground.
  world::mission_start const approach{
    .title{"Dusk approach"},
    .position{maths::world_position{-500'000, -8'000, 20'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  lit.relocate(approach);
  require(same_simulation(plain, lit), "relocation diverged");
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    lit.press(game::action::throttle_down);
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
    if(!std::ranges::equal(plain_frame.pixels, lit_frame.pixels, same_colour)) ++differing_frames;
  }
  std::cout << "Dusk approach: " << differing_frames << " lit frames, " << grounded << " steps on the ground, final z=" << plain.craft().position.z << '\n';
  require(differing_frames != 0, "sun lighting drew nothing on the approach");
  require(grounded != 0, "sun lighting fixture never reached the ground");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"scratch directory required"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  preference_checks(scratch);
  light_checks();
  raster_checks();
  rendering_checks();
  simulation_checks();
  std::filesystem::remove_all(scratch);
  std::cout << "Sun lighting settings, light, raster, rendering and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
