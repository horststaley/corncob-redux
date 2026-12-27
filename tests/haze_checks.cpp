#include <algorithm>
#include <bit>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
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
  require(!game::preferences{}.scene.haze && !game::preferences{}.scene.full_colour(), "haze is not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrunway_detail 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.haze, "an older settings file enabled haze");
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
  front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.haze && game::preferences::load(scratch / "redux.cfg").scene.haze, "Options did not turn haze on and save it");
  require(!front.options().scene.runway_detail, "the haze option changed runway detail");
  front.command(game::interface_command::accept);
  require(!front.options().scene.haze && !game::preferences::load(scratch / "redux.cfg").scene.haze, "Options did not turn haze off again");
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void effect_checks() {
  /// The full-colour view's lookups match the palette's own fades and cycling at every palette colour, and fill between them
  auto exact{[](auto const &effect){
    auto const tables{graphics::palette_effect_tables(effect)};
    for(unsigned int level{0}; level != 64; ++level) {
      auto const value{static_cast<uint8_t>((level << 2) | (level >> 4))};
      graphics::colour_table colours{};
      colours.fill({value, value, value});
      effect(colours);
      if(tables[0][value] != colours[0].red || tables[1][value] != colours[0].green || tables[2][value] != colours[0].blue) return false;
    }
    return true;
  }};
  for(uint8_t const brightness : {uint8_t{0}, uint8_t{64}, uint8_t{200}, uint8_t{255}}) {
    auto const fade{[brightness](graphics::colour_table &colours){render::fade_palette(colours, brightness);}};
    require(exact(fade), "a fade's lookup differs from the faded palette");
    auto const tables{graphics::palette_effect_tables(fade)};
    require(std::ranges::is_sorted(tables[0]), "a fade's lookup is not monotonic between palette colours");
  }
  require(graphics::palette_effect_tables([](graphics::colour_table &colours){render::fade_palette(colours, 0);})[1][200] == 0, "a fade to black left colour");
  auto const identity{graphics::palette_effect_tables([](graphics::colour_table &){})};
  for(unsigned int value{0}; value != 256; ++value) require(identity[2][value] == value, "the lookup without effects changed a colour");
}

struct frame_pair {
  render::framebuffer plain;
  render::framebuffer hazed;
  graphics::indexed_framebuffer plain_indexed;
  graphics::indexed_framebuffer hazed_indexed;
};

frame_pair render_both(world::theatre const &theatre, graphics::camera const &eye, render::video_mode const video = render::video_mode::ega) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  frame_pair result;
  for(bool const haze : {false, true}) {
    graphics::scene_settings settings;
    settings.resolution = {1280, 700};
    settings.haze = haze;
    graphics::scene_renderer renderer{geometry, cockpit, video};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(eye.position, random);
    renderer.render(theatre, eye, 0, 0, random, haze ? result.hazed : result.plain);
    (haze ? result.hazed_indexed : result.plain_indexed) = renderer.indexed_frame();
    require(renderer.indexed_frame().colour == nullptr, "the indexed frame kept its full-colour target after rendering");
  }
  return result;
}

void rendering_checks() {
  /// Haze recolours only the 3D views: the indexed frame, the cockpit panel and the map are untouched
  auto const theatre{world::load_theatre("white_sands")};
  graphics::camera eye{
    .position{-510'000, -8'000, 5'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
  };
  auto const frames{render_both(theatre, eye)};
  require(frames.plain_indexed.pixels == frames.hazed_indexed.pixels, "haze changed the indexed frame");
  // At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
  unsigned int panel_changes{0};
  unsigned int view_changes{0};
  for(unsigned int y{0}; y != 700; ++y) {
    for(unsigned int x{0}; x != 1280; ++x) {
      auto const i{y * 1280 + x};
      bool const view{y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690)};
      if(!same_colour(frames.plain.pixels[i], frames.hazed.pixels[i])) ++(view ? view_changes : panel_changes);
    }
  }
  require(panel_changes == 0, "haze changed the cockpit panel");
  require(view_changes > 100'000, "haze barely changed the 3D views");
  // The sky deepens upwards from the horizon colour; the far ground reaches the horizon colour.
  auto const air{graphics::theatre_haze(theatre, [&]{
    graphics::colour_table colours{render::ega_palette};
    return colours;
  }())};
  require(air.distance > 0, "haze has no distance");
  auto const &top{frames.hazed.pixels[640]};
  auto const &horizon_row{frames.hazed.pixels[199 * 1280 + 640]};
  require(!same_colour(top, horizon_row), "the sky has no gradient");

  graphics::camera map{eye};
  map.map_mode = true;
  map.cockpit = false;
  map.position.z = 3'000'000;
  map.attitude.pitch = 16'384;
  auto const maps{render_both(theatre, map)};
  require(std::ranges::equal(maps.plain.pixels, maps.hazed.pixels, same_colour), "haze changed the map");

  auto const mono{render_both(theatre, eye, render::video_mode::hercules)};
  require(std::ranges::all_of(mono.hazed.pixels, [](auto const &p){return p.red == p.green && p.green == p.blue;}), "the monochrome display showed colour");
  require(mono.plain_indexed.pixels == mono.hazed_indexed.pixels, "haze changed the monochrome indexed frame");

  graphics::camera dark{eye};
  dark.palette_brightness = 0;
  auto const black{render_both(theatre, dark)};
  require(std::ranges::all_of(black.hazed.pixels, [](auto const &p){return p.red == 0 && p.green == 0 && p.blue == 0;}), "a fade to black left haze showing");

  // Every theatre's air differs from its sky, so the horizon shows.
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto const other{world::load_theatre(definition.name)};
      graphics::colour_table colours{render::ega_palette};
      auto const profile{graphics::theatre_haze(other, colours)};
      require(profile.distance > 0 && !same_colour(profile.horizon, profile.sky), "a theatre has no haze");
    }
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
  /// Drawing every step with haze on leaves an approach, turn and arrival exactly as with it off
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
  game::session hazed{geometry, theatre()};
  graphics::scene_settings settings;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.haze = true;
  graphics::scene_renderer hazed_renderer{geometry, cockpit};
  hazed_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  hazed_renderer.initialise(hazed.camera().position, hazed.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer hazed_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_hazed{[&]{draw(hazed, hazed_renderer, hazed_frame);}};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{draw_plain});
    hazed.advance(input, std::function_ref<void()>{draw_hazed});
    require(same_simulation(plain, hazed), "haze changed the simulation");
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "haze fixture pilot could not board");
  // A descending approach from the east towards the home airfield, turning, down to the ground.
  world::mission_start const approach{
    .title{"Dusk approach"},
    .position{maths::world_position{-500'000, -8'000, 20'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  hazed.relocate(approach);
  require(same_simulation(plain, hazed), "relocation diverged");
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    hazed.press(game::action::throttle_down);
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
    if(!std::ranges::equal(plain_frame.pixels, hazed_frame.pixels, same_colour)) ++differing_frames;
  }
  std::cout << "Dusk approach: " << differing_frames << " hazed frames, " << grounded << " steps on the ground, final z=" << plain.craft().position.z << '\n';
  require(differing_frames != 0, "haze drew nothing on the approach");
  require(grounded != 0, "haze fixture never reached the ground");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"scratch directory required"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  preference_checks(scratch);
  effect_checks();
  rendering_checks();
  simulation_checks();
  std::filesystem::remove_all(scratch);
  std::cout << "Haze settings, colour, rendering and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
