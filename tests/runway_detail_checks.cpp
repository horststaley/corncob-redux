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
#include "graphics/runway_detail.h"
#include "graphics/scene.h"
#include "resources/assets.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

void artwork_checks() {
  /// Every runway model's extra artwork stays flat and inside its authored slab
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  for(auto const type : {world::object_type::runway_piece, world::object_type::runway_end, world::object_type::runway_end_1}) {
    auto const &definition{geometry.definition(type)};
    require((definition.properties & std::to_underlying(world::object_property::runway)) != 0, "runway fixture lacks the runway property");
    for(unsigned int octant{0}; octant != 8; ++octant) {
      auto const commands{geometry.commands(definition.models.near, octant)};
      require(!commands.empty(), "runway model has no drawing");
      auto const slab{graphics::runway_surface(geometry.drawing(commands.front().primitive_index))};
      require(slab.has_value(), "runway model's base slab was not recognised");
      // Model units are two centimetres; the collision box is world centimetres either side of the centre.
      require(slab->x_min >= -definition.collision_extents.x / 2 && slab->x_max <= definition.collision_extents.x / 2
        && slab->y_min >= -definition.collision_extents.y / 2 && slab->y_max <= definition.collision_extents.y / 2, "runway slab exceeds its collision box");
      auto const artwork{graphics::runway_detail(*slab)};
      require(!artwork.transverse_joints.empty() && !artwork.longitudinal_joints.empty() && artwork.side_stripes.size() >= 2 && artwork.edges.size() == 2,
        "runway detail omitted a layer");
      auto inside{[&](maths::fixed_vector const &point){
        return point.z == 0 && point.x >= slab->x_min && point.x <= slab->x_max && point.y >= slab->y_min && point.y <= slab->y_max;
      }};
      for(auto const *strokes : {&artwork.transverse_joints, &artwork.longitudinal_joints, &artwork.side_stripes, &artwork.edges}) {
        for(auto const &stroke : *strokes) require(inside(stroke.from) && inside(stroke.to) && stroke.from != stroke.to, "runway artwork left the slab's plane or rectangle");
      }
      int const centre{(slab->y_min + slab->y_max) / 2};
      for(auto const &joint : artwork.longitudinal_joints) require(std::abs(joint.from.y - centre) > 200, "a lengthwise joint crosses the centreline markings");
      for(auto const &stripe : artwork.side_stripes) {
        bool const lower{stripe.side > 0};
        int const inner{stripe.from.y + stripe.side * graphics::runway_artwork::stripe_width};
        require(stripe.from.y == (lower ? slab->y_min : slab->y_max) + stripe.side * graphics::runway_artwork::stripe_margin && inner > slab->y_min && inner < slab->y_max,
          "a side stripe touches the runway edge or widens outwards");
      }
      require(artwork.edges[0].from.y == slab->y_min && artwork.edges[0].side < 0 && artwork.edges[1].from.y == slab->y_max && artwork.edges[1].side > 0,
        "edge lines are not on the long edges, widening outwards");
    }
  }
  require(!graphics::runway_surface(resources::polygon{.vertices{{0, 0, 0}, {10, 0, 0}, {10, 10, 5}}, .colour{0}}), "a sloping polygon was taken for a runway slab");
  require(!graphics::runway_surface(resources::wireframe{}), "a wireframe was taken for a runway slab");
  require(graphics::runway_edge_colour({.red{232}, .green{248}, .blue{208}}) == 0 && graphics::runway_edge_colour({.red{56}, .green{56}, .blue{0}}) == 15,
    "runway edges do not contrast with the ground");
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The setting is off by default, saves with the other display settings and toggles from Options
  require(!game::preferences{}.scene.runway_detail, "runway detail is not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.runway_detail, "an older settings file enabled runway detail");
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
  front.command(game::interface_command::next);
  require(front.options().scene.runway_detail && game::preferences::load(scratch / "redux.cfg").scene.runway_detail, "Options did not turn runway detail on and save it");
  front.command(game::interface_command::accept);
  require(!front.options().scene.runway_detail && !game::preferences::load(scratch / "redux.cfg").scene.runway_detail, "Options did not turn runway detail off again");
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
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
  /// Drawing every step with runway detail on leaves an approach, touchdown and rollout exactly as with it off
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::decode_theatre(resources::white_sands_asset())};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "White Sands has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session plain{geometry, theatre()};
  game::session detailed{geometry, theatre()};
  graphics::scene_settings settings;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.runway_detail = true;
  graphics::scene_renderer detailed_renderer{geometry, cockpit};
  detailed_renderer.configure(settings);
  plain_renderer.initialise(plain.camera().position, plain.random_stream());
  detailed_renderer.initialise(detailed.camera().position, detailed.random_stream());
  corncob::render::framebuffer plain_frame;
  corncob::render::framebuffer detailed_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, corncob::render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_detailed{[&]{draw(detailed, detailed_renderer, detailed_frame);}};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{draw_plain});
    detailed.advance(input, std::function_ref<void()>{draw_detailed});
    require(same_simulation(plain, detailed), "runway detail changed the simulation");
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "runway fixture pilot could not board");
  // Short final to the White Sands runway, which runs west from x = -5734 m along y = -80 m.
  world::mission_start const approach{
    .title{"Runway approach"},
    .position{maths::world_position{-520'000, -8'000, 3'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  detailed.relocate(approach);
  require(same_simulation(plain, detailed), "relocation diverged");
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    detailed.press(game::action::throttle_down);
  }
  unsigned int differing_frames{0};
  unsigned int runway_contacts{0};
  for(unsigned int n{0}; n != 900 && !plain.finished(); ++n) {
    int16_t const pitch{std::bit_cast<int16_t>(plain.craft().attitude.pitch)};
    step({
      .stick{
        .pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))},
        .brakes{plain.craft().on_ground},
      },
    });
    if(!std::ranges::equal(plain_frame.pixels, detailed_frame.pixels, [](auto const &a, auto const &b){
      return a.red == b.red && a.green == b.green && a.blue == b.blue;
    })) ++differing_frames;
    auto const &position{plain.craft().position};
    if(plain.craft().on_ground && position.x < -573'400 && position.x > -950'300 && position.y > -12'000 && position.y < -4'000) ++runway_contacts;
  }
  std::cout << "Runway approach: " << differing_frames << " detailed frames, " << runway_contacts << " steps on the runway, final z=" << plain.craft().position.z << '\n';
  require(differing_frames != 0, "runway detail drew nothing on the approach");
  require(runway_contacts != 0, "runway fixture never touched down on the runway");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"scratch directory required"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  artwork_checks();
  preference_checks(scratch);
  simulation_checks();
  std::filesystem::remove_all(scratch);
  std::cout << "Runway detail artwork, settings and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
