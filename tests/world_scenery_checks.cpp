#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include "graphics/scene.h"
#include "maths/random.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "resources/geometry_bank.h"
#include "resources/world_scenery.h"
#include "world/theatre_catalog.h"

namespace {

namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

void refused(std::string_view const text, std::string_view const reason) {
  try {
    resources::parse_world_scenery(text);
  } catch(std::invalid_argument const &error) {
    if(!std::string_view{error.what()}.contains(reason)) throw std::runtime_error{std::string{"malformed scenery was refused for another reason: "} + error.what()};
    return;
  }
  throw std::runtime_error{std::string{"malformed scenery was accepted: "} + std::string{text}};
}

void format_checks() {
  /// Colours, models with their shapes and the pieces that place them, each mistake refused with its line
  auto const scenery{resources::parse_world_scenery(
    "# A test store\n"
    "scenery 1\n"
    "colour 6 63 25 0\n"
    "model shelf  # a shelf\n"
    "polygon 6  0 0 0  100 0 0  100 0 100\n"
    "line 0  0 0 0  0 0 100\n"
    "model lamp\n"
    "disc 14 40  0 0 500\n"
    "place shelf 100 -200 0 0\n"
    "place lamp 300 400 500 90\n"
    "place shelf 0 0 0 -90\n")};
  require(scenery.models.size() == 2 && scenery.models[0].name == "shelf" && scenery.models[1].name == "lamp", "the models were misread");
  require(scenery.models[0].shapes.size() == 2 && std::holds_alternative<resources::polygon>(scenery.models[0].shapes[0]), "a model's shapes were misread");
  require(std::abs(scenery.models[0].reach - std::hypot(100.0, 0.0, 100.0)) < 1e-9 && scenery.models[1].reach == 520, "a model's reach was misread");
  // a disc reaches past what a model's 16-bit box holds; the draw distance must still see all of it
  auto const wide{resources::parse_world_scenery("scenery 1\nmodel wide\ndisc 14 20000  -30000 0 0\nplace wide 0 0 0 0\n")};
  require(wide.models[0].reach == 40'000, "a wide disc's reach was clamped");
  require(scenery.pieces.size() == 3, "the pieces were misread");
  require(scenery.pieces[1].model == 1 && scenery.pieces[1].position == maths::world_position{300, 400, 500}, "a piece was misread");
  require(scenery.pieces[1].attitude.heading == 16'384 && scenery.pieces[2].attitude.heading == 49'152, "a piece's heading was misread");
  require(scenery.colours[6] && (*scenery.colours[6])[0] == 63 && (*scenery.colours[6])[1] == 25 && (*scenery.colours[6])[2] == 0,
          "a colour was misread");
  require(std::ranges::count_if(scenery.colours, [](auto const &colour){return colour.has_value();}) == 1, "a colour was set that the scenery does not set");

  refused("", "scenery is empty");
  refused("model shelf\n", "scenery line 1: scenery starts with \"scenery 1\"");
  refused("scenery 2\n", "scenery starts with \"scenery 1\"");
  refused("scenery 1\ncolour 2 0 0 0\n", "scenery line 2: colours 2 and 11 are each tile's own ground and sky");
  refused("scenery 1\ncolour 11 0 0 0\n", "colours 2 and 11");
  refused("scenery 1\ncolour 16 0 0 0\n", "a palette colour must be a whole number from 0 to 15");
  refused("scenery 1\ncolour 6 64 0 0\n", "a colour's channel must be a whole number from 0 to 63");
  refused("scenery 1\ncolour 6 1 2\n", "colour takes a palette colour");
  refused("scenery 1\ncolour 6 1 2 3\ncolour 6 1 2 3\n", "scenery line 3: the colour is set twice");
  refused("scenery 1\npolygon 6  0 0 0  1 0 0  1 1 0\n", "scenery line 2: a shape follows the model it belongs to");
  refused("scenery 1\nmodel a\nmodel b\npoint 1  0 0 0\n", "scenery line 2: model \"a\" has no shapes");
  refused("scenery 1\nmodel a\n", "scenery line 2: model \"a\" has no shapes");
  refused("scenery 1\nmodel a\npolygon 0x44ce  0 0 0  1 0 0  0 1 0\n", "scenery line 3: scenery's colours are 0 to 255, never a colour variable");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nmodel a\n", "scenery line 4: the model is named twice");
  refused("scenery 1\nmodel a b\n", "model takes one name");
  refused("scenery 1\nplace a 0 0 0 0\n", "scenery line 2: no model is named \"a\" before it is placed");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nplace a 0 0 0\n", "place takes a model's name");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nplace a 0 0 0 361\n", "a heading in degrees must be a whole number from -360 to 360");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nplace a 2147483648 0 0 0\n", "a position must be a whole number");
  refused("scenery 1\nmodel a\npolygon 1  0 0 0  1 0 0\n", "polygon needs at least 3 corners");
  refused("scenery 1\nmodel a\npoint 1  0 0 40000\n", "a coordinate must be a whole number from -32768 to 32767");
  refused("scenery 1\nmodel a\ntype 6\n", "scenery line 3: unknown statement \"type\"");
  // a piece's model must come before it; shapes after a place statement belong to no model
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nplace a 0 0 0 0\npoint 2  0 0 0\n", "scenery line 5: a shape follows the model it belongs to");
}

void embedded_checks() {
  /// The original worlds have no scenery; COBWORKS, an Other World, has, with its orb, its UFOs and its roof of the original's
  /// forcefields
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto const forks_own{std::ranges::contains(world::fork_worlds_catalog, definition.name, &world::theatre_definition::name)};
      require(!world::load_theatre(definition.name).scenery == !forks_own, "an original world has scenery, or the fork's has none");
    }
  }
  auto const store{world::load_theatre("other_worlds/cobworks")};
  require(store.scenery && !store.scenery->pieces.empty() && store.expansion, "the store has no scenery");
  auto const &scenery{*store.scenery};
  require(std::ranges::all_of(scenery.pieces, [&](auto const &piece){return piece.model < scenery.models.size();}), "a piece places no model");
  require(scenery.colours[6] && !scenery.colours[2] && !scenery.colours[11], "the store's colours are not its own");
  auto const count{[&](world::object_type const type){return std::ranges::count(store.objects, type, &world::placed_object::type);}};
  require(count(world::object_type::generator_orb) == 1, "the store has not one orb");
  require(count(world::object_type::saucer) == 2, "the store has not two UFOs");
  // the roof: forcefield slabs edge to edge over the walls, at one height, every one of them high above the floor
  std::vector<world::placed_object> roof;
  std::ranges::copy_if(store.objects, std::back_inserter(roof), [](auto const &object){return object.type == world::object_type::forcefield_z;});
  require(roof.size() == 40, "the store's roof is not its forty slabs");
  require(std::ranges::all_of(roof, [&](auto const &object){return object.position.z == roof.front().position.z && object.position.z >= 100'000;}),
          "the store's roof is not level, over its walls");
  require(!std::ranges::contains(scenery.models, std::string{"roof"}, &resources::scenery_model::name), "the store's scenery has a roof of its own");
  require(world::load_theatre("other_worlds/cobworks").scenery == store.scenery, "the store's scenery is parsed again for every copy");
  require(world::find_theatre("other_worlds/cobworks").campaign == world::campaign_id::other_worlds && !world::find_theatre("other_worlds/cobworks").required,
          "the store is not an Other World, or completing the campaign needs it");
}

void rendering_checks() {
  /// The CPU renderer draws the store, in its orange, and the same world without its scenery draws as before
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const store{world::load_theatre("other_worlds/cobworks")};
  auto bare{store};
  bare.scenery.reset();
  // down the main aisle from inside the garden doors, 100 units up, looking east
  graphics::camera const eye{
    .position{820'000, 950'000, 10'000},
    .attitude{
      .heading{0},
      .pitch{0},
      .roll{0},
    },
    .cockpit{false},
  };
  auto draw{[&](world::theatre const &theatre, render::framebuffer &frame, std::array<render::rgba_pixel, 16> &colours){
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(eye.position, random);
    auto const statistics{renderer.render(theatre, eye, 0, 0, random, frame)};
    colours = renderer.colours();
    return statistics;
  }};
  render::framebuffer with;
  render::framebuffer without;
  std::array<render::rgba_pixel, 16> with_colours;
  std::array<render::rgba_pixel, 16> without_colours;
  auto const drawn{draw(store, with, with_colours)};
  auto const plain{draw(bare, without, without_colours)};
  require(drawn.objects == plain.objects, "the scenery changed the objects drawn");
  require(drawn.polygons > plain.polygons + 1000, "the store's scenery was not drawn");
  // the renderer hands on the palette as the display shows it, a touch darker than the set colours
  auto const &store_orange{with_colours[6]};
  require(store_orange.red > 240 && store_orange.green > 90 && store_orange.green < 105 && store_orange.blue == 0, "the store's orange is not in its palette");
  require(without_colours[6].red < 180 && without_colours[6].green < 90, "a world without scenery lost the EGA brown");
  for(unsigned int index{0}; index != 16; ++index) {
    if(index == 5 || index == 6) continue;
    require(with_colours[index].red == without_colours[index].red && with_colours[index].green == without_colours[index].green
            && with_colours[index].blue == without_colours[index].blue, "the store changed a colour it does not set");
  }
  auto const orange{std::ranges::count_if(with.pixels, [&](render::rgba_pixel const &pixel){
    return pixel.red == store_orange.red && pixel.green == store_orange.green && pixel.blue == store_orange.blue;
  })};
  require(orange > 1000, "the store's orange shelving is not in view");
  require(!std::ranges::equal(with.pixels, without.pixels, [](render::rgba_pixel const &a, render::rgba_pixel const &b){
    return a.red == b.red && a.green == b.green && a.blue == b.blue;
  }), "the store's scenery drew nothing");
}

} // anonymous namespace

int main() try {
  format_checks();
  embedded_checks();
  rendering_checks();
  std::cout << "World scenery format, COBWORKS and rendering checks passed\n";
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
