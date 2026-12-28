#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>
#include "game/flight_scene.h"
#include "game/session.h"
#include "game/tower_briefing.h"
#include "graphics/clouds.h"
#include "graphics/scene.h"
#include "maths/random.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "resources/geometry_bank.h"
#include "resources/replacement_models.h"
#include "resources/world_scenery.h"
#include "world/airfields.h"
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

void face_checks() {
  /// Faces and screens as they are read, and what of them is drawn: a face to an eye in front of it, however its piece is turned, and nothing wholly behind a screen
  auto const read{resources::parse_world_scenery(
    "scenery 1\n"
    "model sign\n"
    "line 0  0 0 0  0 0 100\n"
    "face 6  0 0 0  0 100 0  0 100 100  0 0 100\n"                             // anticlockwise to an eye in the east
    "model wall\n"
    "polygon 7  0 -500 0  0 500 0  0 500 500  0 -500 500\n"
    "screen -20 -490 0  -10 490 490\n"
    "place sign 10000 20000 300 0\n"
    "place wall 10000 20000 300 90\n")};
  auto const &sign{read.models[0]};
  require(sign.shapes.size() == 2 && sign.faces.size() == 2 && !sign.faces[0] && sign.faces[1], "a face was misread");
  require(sign.faces[1]->normal.x > 0 && sign.faces[1]->normal.y == 0 && sign.faces[1]->normal.z == 0 && sign.faces[1]->offset == 0, "a face's front was misread");
  require(sign.bounds.low.x == 0 && sign.bounds.high.y == 100 && sign.bounds.high.z == 100, "a model's box was misread");
  require(read.screens.size() == 1 && read.screens[0].low == maths::world_position{9'020, 19'960, 300} && read.screens[0].high == maths::world_position{10'980, 19'980, 1'280},
          "a turned screen was misplaced");
  require(resources::solid_boxes(read).empty(), "a screen is solid");
  require(resources::parse_world_scenery("scenery 1\nmodel wall\nscreen 0 0 0 1 1 1\nplace wall 0 0 0 0\n").screens.size() == 1, "a model of screens alone was misread");
  refused("scenery 1\nface 6  0 0 0  1 0 0  1 1 0\n", "a shape follows the model it belongs to");
  refused("scenery 1\nmodel a\nface 6  0 0 0  1 0 0  2 0 0\n", "a face's corners are not all on one line");
  refused("scenery 1\nmodel a\nface 6  0 0 0  1 0 0\n", "polygon needs at least 3 corners");
  refused("scenery 1\nmodel a\nface 0x44ce  0 0 0  1 0 0  0 1 0\n", "never a colour variable");
  refused("scenery 1\nscreen 0 0 0 1 1 1\n", "a box follows the model it belongs to");
  refused("scenery 1\nmodel a\nscreen 0 0 0 1 1\n", "screen takes its lowest corner x y z and its highest");
  refused("scenery 1\nmodel a\nscreen 0 0 0 1 1 1\nplace a 0 0 0 45\n", "a model with boxes or shelters turns by whole quarter turns alone");
  refused("scenery 1\nmodel a\nscreen 0 0 0 9 9 9\nplace a 2147483647 0 0 0\n", "the model's boxes or shelters reach past the world's ends");
  refused("scenery 1\nmodel a\nscreen 0 0 0 1 1 1\nmodel b\npoint 1  0 0 0\nfar a 100\n", "a far model has no boxes or shelters");

  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto world{world::load_theatre("morning")};
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  graphics::scene_renderer renderer{geometry, cockpit};
  renderer.configure(settings);
  // the polygons that scenery adds to a view from `side` world units east and `aside` north of the pieces, looking at them along the world's axis
  maths::world_position constexpr middle{3'000'000, 3'000'000, 20'000};
  auto added{[&](std::string const &scenery, int32_t const side, int32_t const aside, maths::angle const heading){
    graphics::camera const eye{.position{middle.x + side, middle.y + aside, middle.z}, .attitude{.heading{heading}}, .cockpit{false}};
    auto count{[&]{
      maths::random_source random{7};
      renderer.initialise(eye.position, random);
      render::framebuffer frame;
      return renderer.render(world, eye, 0, 0, random, frame).polygons;
    }};
    world.scenery.reset();
    auto const without{count()};
    world.scenery = std::make_shared<resources::world_scenery const>(resources::parse_world_scenery(scenery));
    return count() - without;
  }};
  maths::angle constexpr west{32'768};
  maths::angle constexpr north{16'384};
  auto card{[](std::string_view const shape, int const heading){
    return std::string{"scenery 1\nmodel card\n"} + std::string{shape} + " 6  0 -100 -100  0 100 -100  0 100 100  0 -100 100\nplace card 3000000 3000000 20000 " + std::to_string(heading) + "\n";
  }};
  require(added(card("face", 0), 2'000, 0, west) == 1 && added(card("face", 0), -2'000, 0, 0) == 0, "a face is not drawn from its front alone");
  require(added(card("face", 180), 2'000, 0, west) == 0 && added(card("face", 180), -2'000, 0, 0) == 1, "a turned face is not drawn from its front alone");
  require(added(card("face", 45), 2'000, 0, west) == 1 && added(card("face", 45), 0, -2'000, north) == 0 && added(card("face", -45), 0, -2'000, north) == 1,
          "a face turned part way is not drawn from its front alone");
  require(added(card("polygon", 0), 2'000, 0, west) == 1 && added(card("polygon", 0), -2'000, 0, 0) == 1, "a polygon is not drawn from both sides");
  // a screen before the card, seen from the east, and beside it
  std::string const wall{"model wall\nscreen 200 -200 -200  210 200 200\nplace wall 3000000 3000000 20000 0\n"};
  require(added(card("polygon", 0) + wall, 2'000, 0, west) == 0 && added(card("polygon", 0) + wall, -2'000, 0, 0) == 1, "a screen does not hide what is behind it alone");
  require(added(card("polygon", 0) + wall, 2'000, 2'000, west) == added(card("polygon", 0), 2'000, 2'000, west), "a screen hides what is beside it");
}

void box_checks() {
  /// Solid boxes and the camera's blocks: read in model units, placed in world units, turned by whole quarter turns
  auto const scenery{resources::parse_world_scenery(
    "scenery 1\n"
    "model rack\n"
    "polygon 6  0 0 0  100 0 0  100 0 100\n"
    "solid  -10 0 0  30 50 100000\n"                                           // boxes reach past a shape's 16 bits
    "model roof\n"
    "camera_block  -5 -5 -5  5 5 5\n"                                          // a model of boxes alone draws nothing
    "place rack 1000 2000 300 0\n"
    "place rack 1000 2000 300 90\n"
    "place rack 1000 2000 300 180\n"
    "place rack 1000 2000 300 -90\n"
    "place roof 0 0 0 0\n")};
  require(scenery.models[0].boxes.size() == 1 && !scenery.models[0].boxes[0].camera_only && scenery.models[1].boxes[0].camera_only
          && scenery.models[1].shapes.empty(), "a model's boxes were misread");
  require(scenery.models[0].reach == std::hypot(100.0, 0.0, 100.0), "a box counted toward a model's reach");
  auto const boxes{resources::solid_boxes(scenery)};
  require(boxes.size() == 5, "the placed boxes were misread");
  auto placed{[&](size_t const index, maths::world_position const &low, maths::world_position const &high){
    return boxes[index].low == low && boxes[index].high == high;
  }};
  // x -10 to 30 and y 0 to 50, doubled into world units and turned: a quarter turn takes x to y and y to minus x
  require(placed(0, {980, 2000, 300}, {1060, 2100, 200'300}), "an unturned box was misplaced");
  require(placed(1, {900, 1980, 300}, {1000, 2060, 200'300}), "a box turned a quarter was misplaced");
  require(placed(2, {940, 1900, 300}, {1020, 2000, 200'300}), "a box turned a half was misplaced");
  require(placed(3, {1000, 1940, 300}, {1100, 2020, 200'300}), "a box turned back a quarter was misplaced");
  require(placed(4, {-10, -10, -10}, {10, 10, 10}) && boxes[4].camera_only, "the camera's block was misplaced");
  // a box is whole where it stands: one that would reach past the world's ends is refused, not cut short there
  refused("scenery 1\nmodel wall\nsolid -10 0 0 10 10 10\nplace wall 2147483647 0 0 0\n", "line 4: the model's boxes or shelters reach past the world's ends");
  refused("scenery 1\nmodel wall\nsolid 0 0 0 10 10 10\nplace wall -2147483648 0 0 90\n", "line 4: the model's boxes or shelters reach past the world's ends");
  require(resources::solid_boxes(resources::parse_world_scenery("scenery 1\nmodel wall\nsolid -10 0 0 10 10 10\nplace wall 2147483627 0 0 0\n"))[0].high.x
            == std::numeric_limits<int32_t>::max(), "a box reaching just to the world's end was misplaced");
  // a walker stops 3 units (300) off a solid box's sides, but one already in it, as after coming down on it, walks on
  std::array const walls{boxes[0], boxes[4]};
  auto steps{[&](int32_t const from, int32_t const to){return resources::steps_into(walls, {from, 2050, 720}, {to, 2050, 720}, 300);}};
  require(steps(600, 700) && !steps(600, 650), "a walker went into a solid box, or stopped short of its clearance");
  require(!steps(1000, 1020) && !steps(1000, 1400) && !steps(1400, 1500), "a walker in a solid box could not walk out of it");
  // one within the clearance but outside the box, as after walking out of it and turning round, walks on beside it or
  // away, but not into it
  require(steps(700, 1000) && !steps(700, 750) && !steps(700, 650), "a walker by a solid box walked into it, or could not walk on beside it");
  require(!resources::steps_into(walls, {-50, 0, 0}, {0, 0, 0}, 300), "the camera's block stopped a walker");
  // nor across a corner of it, both ends of the step outside it
  std::array const corner{resources::solid_box{.low{0, 0, 0}, .high{10'000, 10'000, 10'000}}};
  require(resources::steps_into(corner, {-10, 20, 5000}, {20, -10, 5000}, 300) && !resources::steps_into(corner, {-10, 20, 5000}, {-10, -10, 5000}, 300),
          "a walker cut across a solid box's corner, or was stopped beside it");
  // nor across the clearance at its corner, from beyond the clearance to beyond it again
  require(resources::steps_into(corner, {-400, 100, 5000}, {100, -400, 5000}, 300) && !resources::steps_into(corner, {-400, 100, 5000}, {-301, -400, 5000}, 300),
          "a walker cut across a solid box's clearance at its corner, or was stopped clear of it");
  // a step across the world's ends, where the game's arithmetic wraps, is the short step it is: it meets a box just
  // across them, and none on the far side of the world
  int32_t constexpr end{std::numeric_limits<int32_t>::max()};
  int32_t constexpr start{std::numeric_limits<int32_t>::min()};
  std::array const far{resources::solid_box{.low{1'320'000, 0, 0}, .high{1'322'000, 10'000, 10'000}}};
  std::array const across{resources::solid_box{.low{start + 50, 0, 0}, .high{start + 1000, 10'000, 10'000}}};
  require(!resources::steps_into(far, {end - 5, 5000, 720}, {start + 94, 5000, 720}, 300)
          && resources::steps_into(across, {end - 5, 5000, 720}, {start + 94, 5000, 720}, 300), "a walker's step across the world's ends was misread");
  // a box as wide as a reader's box goes, half the world, is met from either side
  std::array const wide{resources::solid_box{.low{-(1 << 30), 0, 0}, .high{1 << 30, 10'000, 10'000}}};
  require(resources::steps_into(wide, {(1 << 30) + 400, 5000, 720}, {(1 << 30) - 100, 5000, 720}, 300)
          && resources::steps_into(wide, {-(1 << 30) - 400, 5000, 720}, {-(1 << 30) + 100, 5000, 720}, 300), "a box half the world wide was missed");
  // and by a long step, whose start is nearer the box's copy across the world's ends than the one it goes into
  std::array const ahead{resources::solid_box{.low{-500'000'000, 0, 0}, .high{1'647'483'648, 5000, 5000}}};
  require(resources::steps_into(ahead, {-2'000'000'000, 2500, 720}, {-100'000'000, 2500, 720}, 0), "a long step into a box half the world wide was missed");

  refused("scenery 1\nsolid  0 0 0  1 1 1\n", "scenery line 2: a box follows the model it belongs to");
  refused("scenery 1\nmodel a\nsolid  0 0 0  1 1\n", "solid takes its lowest corner x y z and its highest");
  refused("scenery 1\nmodel a\ncamera_block  0 0 0  1 1 1 1\n", "camera_block takes its lowest corner");
  refused("scenery 1\nmodel a\nsolid  0 0 1  1 1 1\n", "scenery line 3: a box's highest corner is above its lowest on every axis");
  refused("scenery 1\nmodel a\nsolid  0 0 0  1 1 1\nplace a 0 0 0 45\n", "scenery line 4: a model with boxes or shelters turns by whole quarter turns alone");
  refused("scenery 1\nmodel a\nsolid  0 0 0  1073741825 1 1\n", "a box's corner must be a whole number");
  refused("scenery 1\nmodel a\nsolid  -1073741824 0 0  1 1 1\n", "scenery line 3: a box is half the world across at most");
  require(resources::parse_world_scenery("scenery 1\nmodel a\nsolid  -536870912 0 0  536870912 1 1\n").models[0].boxes.size() == 1,
          "a box half the world across was refused");
}

void far_checks() {
  /// A model's far model, drawn in its place from afar: named before it, without boxes of its own
  auto const scenery{resources::parse_world_scenery(
    "scenery 1\n"
    "model shelf_far\n"
    "polygon 6  0 0 0  100 0 0  100 0 100\n"
    "model shelf\n"
    "polygon 6  0 0 0  100 0 0  100 0 100\n"
    "line 0  0 0 0  0 0 100\n"
    "far shelf_far 150000\n"
    "solid  0 0 0  100 10 100\n"
    "place shelf 0 0 0 0\n")};
  require(scenery.models[1].far_model == 0u && scenery.models[1].far_distance == 150'000 && !scenery.models[0].far_model, "a far model was misread");
  refused("scenery 1\nfar a 100\n", "scenery line 2: far follows the model it belongs to");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nfar b 100\n", "scenery line 4: no model is named \"b\" before this one");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nfar a 100\n", "no model is named \"a\" before this one");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nmodel b\npoint 1  0 0 0\nfar a 100\nfar a 200\n", "scenery line 7: the model has a far model already");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nsolid  0 0 0  1 1 1\nmodel b\npoint 1  0 0 0\nfar a 100\n", "scenery line 7: a far model has no boxes or shelters");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nmodel b\npoint 1  0 0 0\nfar a 0\n", "a distance in world units must be a whole number from 1");
  refused("scenery 1\nmodel a\npoint 1  0 0 0\nmodel b\npoint 1  0 0 0\nfar a\n", "far takes the name of the model drawn from afar");

  // down the main aisle from the garden doors, the store's far shelving and signs draw their far models: 2,079
  // polygons against 2,809 with every piece near
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto const store{world::load_theatre("other_worlds/cobworks")};
  auto near_only{store};
  auto plain_scenery{*store.scenery};
  for(auto &model : plain_scenery.models) model.far_model.reset();
  near_only.scenery = std::make_shared<resources::world_scenery const>(std::move(plain_scenery));
  auto polygons{[&](world::theatre const &theatre){
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    graphics::camera const eye{.position{820'000, 970'000, 10'000}, .attitude{}, .cockpit{false}};
    renderer.initialise(eye.position, random);
    render::framebuffer frame;
    return renderer.render(theatre, eye, 0, 0, random, frame).polygons;
  }};
  require(polygons(store) + 500 < polygons(near_only), "the store's far models were not drawn from afar");
  // the polygon budget: no view of the store and what is round it, inside or out, draws more than 3,000 polygons on the
  // CPU renderer, here from the overview, the road and down the main aisle, the views that draw the most
  auto viewed{[&](maths::world_position const &position, maths::angles const attitude){
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    graphics::camera const eye{.position{position.x, position.y, position.z}, .attitude{attitude}, .cockpit{false}};
    renderer.initialise(eye.position, random);
    render::framebuffer frame;
    return renderer.render(store, eye, 0, 0, random, frame).polygons;
  }};
  require(viewed({400'000, 250'000, 300'000}, {.heading{6'000}, .pitch{4'500}}) <= 3000, "the overview is over the polygon budget");
  require(viewed({1'060'000, 510'000, 6'000}, {.heading{16'384}}) <= 3000, "the approach from the road is over the polygon budget");
  require(viewed({815'000, 970'000, 15'000}, {}) <= 3000, "the main aisle is over the polygon budget");

  // the draw distance holds a piece's own model: a far model reaching less than it is drawn as far as the model would be
  auto const tiny{std::make_shared<resources::world_scenery const>(resources::parse_world_scenery(
    "scenery 1\nmodel dot\npolygon 6  -5 0 0  5 0 0  0 0 10\nmodel wide\npolygon 6  -1000 0 0  1000 0 0  0 0 1000\nfar dot 2\n"
    "place wide 0 0 0 0\n"))};
  auto far_drawn{[&](int32_t const x){
    world::theatre theatre;
    theatre.scenery = tiny;
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    settings.draw_distance = 1;
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    graphics::camera const eye{.position{x, 0, 400}, .attitude{.heading{32'768}}, .cockpit{false}};
    renderer.initialise(eye.position, random);
    render::framebuffer frame;
    auto const with{renderer.render(theatre, eye, 0, 0, random, frame).polygons};
    theatre.scenery.reset();
    return with - renderer.render(theatre, eye, 0, 0, random, frame).polygons;
  }};
  // 50,020 model units off, the wide model's nearest shape 49,020, within the kilometre; 52,000 off, 51,000, beyond it
  require(far_drawn(100'040) == 1 && far_drawn(104'000) == 0, "a far model was held to the draw distance by its own reach");

  // a piece just across the world's ends from the eye is drawn, as near as it is
  auto const across{std::make_shared<resources::world_scenery const>(resources::parse_world_scenery(
    "scenery 1\nmodel dot\npolygon 6  -5 0 0  5 0 0  0 0 10\nplace dot -2147483600 0 0 0\n"))};
  world::theatre seam;
  seam.scenery = across;
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  graphics::scene_renderer renderer{geometry, cockpit};
  renderer.configure(settings);
  maths::random_source random{7};
  graphics::camera const eye{.position{std::numeric_limits<int32_t>::max() - 48, 0, 10}, .attitude{}, .cockpit{false}};
  renderer.initialise(eye.position, random);
  render::framebuffer frame;
  auto const with{renderer.render(seam, eye, 0, 0, random, frame).polygons};
  seam.scenery.reset();
  require(with == renderer.render(seam, eye, 0, 0, random, frame).polygons + 1, "a piece across the world's ends was not drawn");

  // the orb's distortion draws a disc wider by its horizontal focal length than the view's height allows for: one just
  // above the view, reaching down into it, is still drawn
  auto const billboard{std::make_shared<resources::world_scenery const>(resources::parse_world_scenery(
    "scenery 1\nmodel billboard\ndisc 6 4000  0 0 0\nplace billboard 2000 0 5582 0\n"))};
  world::theatre distorted;
  distorted.scenery = billboard;
  graphics::camera const dazed{.position{0, 0, 0}, .attitude{}, .orb_distortion{35}};
  renderer.initialise(dazed.position, random);
  auto const discs{renderer.render(distorted, dazed, 172, 0, random, frame).discs};
  distorted.scenery.reset();
  require(discs > renderer.render(distorted, dazed, 172, 0, random, frame).discs, "a disc the orb's distortion widens into view was not drawn");
}

void solid_checks() {
  /// In the store, the walls stop the aircraft and keep the chase camera in, and the roof keeps the camera under it
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const store{world::load_theatre("other_worlds/cobworks")};
  int32_t constexpr east_wall{1'320'000};                                      // the east wall's inner face, 13,200 units east
  int32_t constexpr clearance{2000};
  auto fly{[&](world::theatre const &theatre, int32_t const start = 1'290'000, int16_t const speed = 5000, bool const experimental = false,
                bool const eject = false, bool const native = false){
    // east down the main aisle, 300 units short of the east wall, 500 up
    game::session sortie{geometry, theatre};
    sortie.begin_scripted_flight({start, 970'000, 50'000}, {}, speed, 160, false, 7, experimental);
    sortie.set_invincible(false);
    if(eject) sortie.press(game::action::eject);
    int32_t furthest{0};
    bool bounced{false};
    bool airflow_turned{false};
    for(unsigned int frame{0}; frame != 6 * 60; ++frame) {
      if(native) {
        sortie.advance({});
      } else {
        sortie.advance_time({}, 1.0 / 60);
      }
      furthest = std::max(furthest, sortie.craft().position.x);
      // the airflow the weapons read turns with the bounce in the same step
      if(!bounced && sortie.craft().velocity.x < 0) airflow_turned = sortie.craft().scaled_body_velocity.x < 0;
      bounced = bounced || sortie.craft().velocity.x < 0;
    }
    return std::tuple{furthest, bounced, sortie.aircraft_damage().total, airflow_turned};
  }};
  auto const [furthest, bounced, damage, airflow_turned]{fly(store)};
  require(furthest <= east_wall - clearance && bounced, "the east wall did not stop the aircraft");
  require(airflow_turned, "the aircraft's airflow did not turn with the wall's bounce");
  require(damage >= 75, "the east wall did not damage the aircraft as a building does");
  auto bare{store};
  bare.scenery.reset();
  require(std::get<0>(fly(bare)) > east_wall, "the aircraft stopped short of a wall that is not there");
  // the experimental aircraft at full speed, 10 units short of the wall, in the original's steps: each takes it about 81
  // units, further than the wall and the aircraft's clearance either side of it, 60, reach
  require(std::get<0>(fly(store, east_wall - clearance - 1000, 32'767, true, false, true)) <= east_wall - clearance, "a fast aircraft went through the east wall");
  // and from just inside the clearance, 19 units short of the wall, where the step begins already that close to it
  require(std::get<0>(fly(store, east_wall - clearance + 100, 32'767, true, false, true)) <= east_wall - clearance, "a fast aircraft near the east wall went through it");
  // one within those 20 units flying away from the wall flies on, neither set back nor damaged
  {
    game::session away{geometry, store};
    away.begin_scripted_flight({east_wall - 1000, 970'000, 50'000}, {.heading{32'768}}, 5000, 160, false, 7);
    away.set_invincible(false);
    away.advance({});
    require(away.craft().position.x > east_wall - clearance && away.craft().position.x < east_wall - 1000 && away.aircraft_damage().total == 0,
            "an aircraft flying away from a wall within its clearance was set back or damaged");
  }
  // an aircraft flying on after its pilot ejects meets the wall as one flown does, as with the original's buildings
  require(std::get<0>(fly(bare, 1'290'000, 5000, false, true)) > east_wall && std::get<0>(fly(store, 1'290'000, 5000, false, true)) <= east_wall - clearance,
          "an aircraft left to fly on went through the east wall");

  // and where it is set back to is where the aircraft left to fly on stands in the world, to be drawn and boarded
  {
    game::session sortie{geometry, store};
    sortie.begin_scripted_flight({1'290'000, 970'000, 50'000}, {}, 5000, 160, false, 7);
    sortie.press(game::action::eject);
    int32_t standing{0};
    for(unsigned int frame{0}; frame != 6 * 60; ++frame) {
      sortie.advance_time({}, 1.0 / 60);
      for(auto const &object : sortie.world().objects) {
        if(object.type == world::object_type::aircraft && object.has(world::object_flag::present)) standing = std::max(standing, object.position.x);
      }
    }
    require(standing > 1'290'000 && standing <= east_wall - clearance, "the aircraft left to fly on stood beyond where the east wall set it back");
  }

  // a fast step north-east meets a wall to the east first and a thin one to the north only beyond it: it stops where it
  // met the first, bounced off it alone, whichever box comes first in the scenery, and never passes the second
  {
    auto const walls{std::make_shared<resources::world_scenery const>(resources::parse_world_scenery(
      "scenery 1\n"
      "model north\n"
      "solid  -25000 0 -5000  25000 250 5000\n"
      "model east\n"
      "solid  0 -25000 -5000  1000 25000 5000\n"
      "place north -2000000 -1995500 50000 0\n"
      "place east -1996000 -2000000 50000 0\n"))};
    auto corner{store};
    corner.scenery = walls;
    game::session sortie{geometry, corner};
    sortie.begin_scripted_flight({-2'000'000, -2'000'000, 50'000}, {.heading{8192}}, 32'767, 160, false, 7, true);
    sortie.advance({});
    require(sortie.craft().velocity.x < 0 && sortie.craft().velocity.y > 0 && sortie.craft().position.x == -1'998'000
            && sortie.craft().position.y < -1'995'500, "a fast aircraft bounced off a wall beyond the one it met, or flew past it");
    int32_t north{sortie.craft().position.y};
    for(unsigned int step{0}; step != 60; ++step) {
      sortie.advance({});
      north = std::max(north, sortie.craft().position.y);
    }
    require(north < -1'995'000, "a fast aircraft went through the thin north wall");
  }
  // one step of an aircraft flying east from x along y 0, z 50,000, among boxes placed at x -2,000,000: where it ends,
  // and the damage it has taken
  auto pushed{[&](std::string const &boxes, int32_t const x, int16_t const speed, bool const invincible = true) {
    auto world{store};
    world.scenery = std::make_shared<resources::world_scenery const>(resources::parse_world_scenery("scenery 1\n" + boxes));
    game::session sortie{geometry, world};
    sortie.begin_scripted_flight({-2'000'000 + x, 0, 50'000}, {}, speed, 160, false, 7);
    if(!invincible) sortie.set_invincible(false);
    sortie.advance({});
    return std::pair{sortie.craft(), sortie.aircraft_damage().total};
  }};
  // two boxes, each spanning y and z round where it flies, from a low to a high x
  auto two{[](std::string const &first, std::string const &second) {
    return "model first\nsolid  " + first + "\nmodel second\nsolid  " + second +
           "\nplace first -2000000 0 50000 0\nplace second -2000000 0 50000 0\n";
  }};
  {
    // one lodged in a box, whose step goes on into a box overlapping it, is pushed out of the box it is in, not set back
    // to the other's face inside it
    auto const overlapping{pushed(two("0 -25000 -5000  5000 25000 5000", "2500 -25000 -5000  7500 25000 5000"), 2990, 5000).first};
    require(overlapping.position.x == -2'000'000 - clearance && overlapping.velocity.x < 0,
            "an aircraft lodged in a box was set back into it, to an overlapping box's face");
    // and one that leaves the box it began in, its step going on into the overlapping box, is not set back into it either
    auto const leaving{pushed(two("0 -25000 -5000  5000 25000 5000", "4998 -25000 -5000  7500 25000 5000"), 9990, 5000).first};
    require(leaving.position.x >= -2'000'000 + 10'000, "an aircraft leaving a box was set back into it, to an overlapping box's face");
    // one lodged in a box is pushed out of it the way that clears every box soonest, not into an overlapping box
    auto const near_low{pushed(two("0 -25000 -5000  2500 25000 5000", "2498 -25000 -5000  5000 25000 5000"), 1000, 32'767).first};
    require(near_low.position.x == -2'000'000 - clearance && near_low.velocity.x < 0,
            "an aircraft lodged in a box was pushed out of it into an overlapping box");
    // pushed out the way that clears the boxes it is in soonest, whatever order they are placed in: here west, past the
    // nearer of two faces, rather than through a third box beyond the farther, or up or down
    auto const ordered{pushed("model long\n"
                                    "solid  0 -25000 -5000  500000 25000 5000\n"
                                    "model short\n"
                                    "solid  500 -25000 -5000  250000 25000 5000\n"
                                    "model west\n"
                                    "solid  -200000 -25000 -5000  -500 25000 5000\n"
                                    "place long -2000000 0 50000 0\n"
                                    "place short -2000000 0 50000 0\n"
                                    "place west -2000000 0 50000 0\n",
                                    1000, 32'767).first};
    require(ordered.position.x == -2'000'000 - 1000 && ordered.velocity.x < 0,
            "an aircraft in overlapping boxes was pushed out by the order they are placed in, not the soonest way");
    // and its way out passes through no box: east, out of the first box, would jump a second just beyond it, so west
    auto const beyond{pushed(two("-1000 -25000 -5000  500 25000 5000", "1000 -25000 -5000  1250 25000 5000"), -100, 32'767).first};
    require(beyond.position.x == -2'000'000 - 4000 && beyond.velocity.x < 0,
            "an aircraft pushed out of a box was pushed through another beyond it");
    // and one whose step ends just on the face of a box's clearance flies on, undamaged: a full-speed step from here is
    // 2,022 east
    auto const [touching, damage]{
      pushed("model wall\nsolid  2511 -25000 -5000  5000 25000 5000\nplace wall -2000000 0 50000 0\n", 1000, 32'767, false)};
    require(touching.position.x == -2'000'000 + 3022 && touching.velocity.x > 0 && damage == 0,
            "an aircraft whose step ended just on the face of a box's clearance was set back or damaged");
    // and one that leaves the box it began in and meets a separate box stops at that box, as any other aircraft does
    auto const separate{pushed(two("0 -25000 -5000  5000 25000 5000", "6500 -25000 -5000  9000 25000 5000"), 9990, 32'767).first};
    require(separate.position.x == -2'000'000 + 13'000 - clearance && separate.velocity.x < 0,
            "an aircraft that left the box it began in went past a separate box, or was set back into the first");
  }
  // a step across the world's ends, where the flight's coordinates wrap, meets no wall on the far side of the world, but
  // does meet one just across them
  {
    game::session sortie{geometry, store};
    sortie.begin_scripted_flight({std::numeric_limits<int32_t>::max() - 2000, 970'000, 50'000}, {}, 32'767, 160, false, 7, true);
    sortie.advance({});
    require(sortie.craft().position.x < 0, "a step across the world's end met a wall on the far side of the world");
    auto seam{store};
    seam.scenery = std::make_shared<resources::world_scenery const>(resources::parse_world_scenery(
      "scenery 1\n"
      "model wall\n"
      "solid  0 -25000 -5000  1000 25000 5000\n"
      "place wall -2147482648 0 50000 0\n"));
    game::session across{geometry, seam};
    across.begin_scripted_flight({std::numeric_limits<int32_t>::max() - 2000, 0, 50'000}, {}, 32'767, 160, false, 7, true);
    across.advance({});
    require(across.craft().position.x == std::numeric_limits<int32_t>::max() - 999 && across.craft().velocity.x < 0,
            "a fast aircraft went through a wall just across the world's end");
  }

  auto chase{[&](maths::world_position const &position, maths::angles const attitude){
    game::session sortie{geometry, store};
    sortie.begin_scripted_flight(position, attitude, 5000, 160, false, 7);
    sortie.press(game::action::third_person);
    return sortie.render_camera().position;
  }};
  // heading west, 100 units from the east wall: the camera, 110 behind, stays inside
  require(chase({1'310'000, 970'000, 50'000}, {.heading{32'768}}).x < east_wall, "the chase camera went through the east wall");
  // nose down 30 degrees, 80 units under the roof: the camera, behind and above, stays under the roof's slabs at 1,200
  require(chase({1'100'000, 970'000, 112'000}, {.heading{32'768}, .pitch{5461}}).z < 117'000, "the chase camera went through the roof");
  // a parked aircraft where the camera would sit draws it back towards the subject alike away from the world's ends and
  // across them, the aircraft just across the end from the subject
  auto parked_behind{[&](maths::world_position const &position){
    auto chase_in{[&](world::theatre const &theatre){
      game::session sortie{geometry, theatre};
      sortie.begin_scripted_flight(position, {}, 5000, 160, false, 7);
      sortie.press(game::action::third_person);
      auto const camera{sortie.render_camera().position};
      return std::array{maths::dword(static_cast<int64_t>(camera.x) - position.x), camera.y - position.y, camera.z - position.z};
    }};
    auto const clear{chase_in(store)};
    auto crowded{store};
    crowded.objects.push_back({
      .position{maths::dword(static_cast<int64_t>(position.x) + clear[0]), position.y + clear[1], position.z + clear[2] - 300},
      .attitude{},
      .type{world::object_type::aircraft},
      .flags{1},
    });
    return std::pair{clear, chase_in(crowded)};
  }};
  auto const [away_clear, away_pulled]{parked_behind({1'000'000, 3'000'000, 50'000})};
  auto const [across_clear, across_pulled]{parked_behind({std::numeric_limits<int32_t>::min() + 5000, 3'000'000, 50'000})};
  require(away_pulled[0] > away_clear[0] + 100 && across_clear == away_clear && across_pulled == away_pulled,
          "a parked aircraft just across the world's end did not keep the chase camera out as it does elsewhere");
  // heading east just past the world's end: the camera, behind across the end, is not drawn back to the store far away
  require(chase({std::numeric_limits<int32_t>::min() + 48, 970'000, 50'000}, {}).x > std::numeric_limits<int32_t>::max() - 20'000,
          "the chase camera's line across the world's ends met the store");
}

void embedded_checks() {
  /// The original worlds have no scenery; COBWORKS, an Other World, has, with its orb, its UFOs and its roof of the original's
  /// forcefields
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      auto const forks_own{std::ranges::contains(world::fork_worlds_catalog, definition.name, &world::theatre_definition::name)};
      auto const loaded{world::load_theatre(definition.name)};
      require(!loaded.scenery == !forks_own, "an original world has scenery, or the fork's has none");
      require(!loaded.models == (definition.name != "other_worlds/cobworks"), "a world other than COBWORKS has models of its own, or COBWORKS has none");
      require(!loaded.scenery || !loaded.scenery->snow == (definition.name != "other_worlds/snowmall"), "it snows in a world other than the mall, or not in the mall");
    }
  }
  auto const store{world::load_theatre("other_worlds/cobworks")};
  require(store.scenery && !store.scenery->pieces.empty() && store.expansion, "the store has no scenery");
  auto const &scenery{*store.scenery};
  require(std::ranges::all_of(scenery.pieces, [&](auto const &piece){return piece.model < scenery.models.size();}), "a piece places no model");
  require(scenery.colours[6] && !scenery.colours[2] && !scenery.colours[11], "the store's colours are not its own");
  auto const count{[&](world::object_type const type){return std::ranges::count(store.objects, type, &world::placed_object::type);}};
  require(count(world::object_type::saucer) == 2, "the store has not two UFOs");
  // the missions: tool rental's orb, whose goal is itself and which the roof stands for, and one orb for each of the six
  // other goals, each with something to go after; the whole site is one neighbourhood to them, so one of each
  std::array<unsigned int, 8> orbs{};
  for(auto const &object : store.objects) {
    if(object.type == world::object_type::generator_orb) ++orbs[object.quality()];
    require(world::in_active_neighbourhood(object.position, store.objects.front().position), "an object is outside the store's neighbourhood");
  }
  require(orbs == std::array<unsigned int, 8>{1, 1, 1, 1, 0, 1, 1, 1}, "the store hasn't one orb for each of its goals");
  auto const all{[&](std::initializer_list<world::object_type> const types){
    return std::ranges::count_if(store.objects, [&](auto const &object){return std::ranges::contains(types, object.type);});
  }};
  using type = world::object_type;
  require(all({type::tet, type::fuel_dump}) > 0 && all({type::kla_site, type::aaa_site}) > 0 && all({type::ground_vehicle, type::vehicle_site}) > 0
    && all({type::saucer, type::saucer_site}) > 0 && all({type::mindbender}) > 0 && all({type::alien}) > 0, "a mission has nothing to go after");
  std::vector<std::string> titles;
  for(auto const &mission : store.missions) {
    titles.push_back(mission.title);
    require(world::in_active_neighbourhood(mission.position, store.objects.front().position), "a mission starts outside the store's neighbourhood");
  }
  require(titles == std::vector<std::string>{"Aisle Patrol", "Garden Party", "Gap Run", "Parking Enforcement", "Pest Control", "Next Door"},
    "the store's missions are not the six the owner chose");
  // the roof: forcefield slabs edge to edge over the walls, at one height, every one of them high above the floor
  std::vector<world::placed_object> roof;
  std::ranges::copy_if(store.objects, std::back_inserter(roof), [](auto const &object){return object.type == world::object_type::forcefield_z;});
  require(roof.size() == 40, "the store's roof is not its forty slabs");
  require(std::ranges::all_of(roof, [&](auto const &object){return object.position.z == roof.front().position.z && object.position.z >= 100'000;}),
          "the store's roof is not level, over its walls");
  require(!std::ranges::contains(scenery.models, std::string{"roof"}, &resources::scenery_model::name), "the store's scenery has a roof of its own");
  require(world::load_theatre("other_worlds/cobworks").scenery == store.scenery, "the store's scenery is parsed again for every copy");
  // its own models: a caged alien and a roaming vacuum, each drawn only in place of its original's model, near enough
  // to be drawn, and within about the original's size, which its hits keep
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  require(store.models && store.models->all().size() == 2, "the store has not its two models");
  auto const alien{geometry.definition(world::object_type::alien).models};
  auto const vehicle{geometry.definition(world::object_type::ground_vehicle).models};
  auto const *const caged{store.models->find(world::object_type::alien, alien.near)};
  auto const *const vacuum{store.models->find(world::object_type::ground_vehicle, vehicle.near)};
  require(caged && vacuum && caged != vacuum, "the store's aliens or vacuums are drawn with the original's models");
  require(!store.models->find(world::object_type::alien, alien.far) && !store.models->find(world::object_type::ground_vehicle, vehicle.far)
          && !store.models->find(world::object_type::vehicle_site, geometry.definition(world::object_type::vehicle_site).models.near),
          "the store's models stand in for more than the aliens and the vacuums");
  auto const within{[&](resources::replacement_model const &model, resources::model_address const original, int const margin){
    auto const &bounds{geometry.bounds(original)};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      if(model.bounds.low[axis] < bounds.low[axis] - margin || model.bounds.high[axis] > bounds.high[axis] + margin) return false;
    }
    return true;
  }};
  require(within(*caged, alien.near, 100) && within(*vacuum, vehicle.near, 100), "a model of the store's is not about its original's size");
  require(world::load_theatre("other_worlds/cobworks").models == store.models, "the store's models are parsed again for every copy");
  // a sortie's saved world, as a trainee's is kept, keeps the store's scenery, its models and the rule for its roof
  auto const saved{game::session{geometry, store}.snapshot()};
  require(saved.scenery == store.scenery && saved.models == store.models && saved.forcefields == world::forcefield_rule::target_orbs,
          "a saved store lost its scenery, its models or its roof's rule");
  // the airstrip is home: it has the one control tower, which each turn sets the world's start, here the airstrip's own
  require(count(world::object_type::control_tower) == 1 && !world::multiple_airfields(store), "the store's airstrip has not one tower");
  require(game::session{geometry, store}.results().has(game::sortie_status::home), "the store's airstrip is not home");
  auto moved{store};
  moved.start.x += 100'000;
  game::session turned{geometry, moved};
  turned.advance({});
  require(turned.snapshot().start == store.start, "the store's tower doesn't set its start to the airstrip's");
  // the tower's briefing: one airfield, so the central one's section, with the six missions and the first one's start
  game::tower_briefing const tower{store.briefing, world::central_airfield};
  auto const start{tower.selected_start()};
  require(std::ranges::count_if(tower.lines(), [](std::string const &line){return line.contains("Mission Code Name");}) == 6
          && start && start->title == "Aisle Patrol" && start->position == store.missions.front().position, "the tower doesn't show the store's missions");
  // Its clouds, with the modern look: their layer, from the world's sky and air, is the same in every session, and
  // each cloud's base is within 6,000 of it; the lowest stays over the walls' tops at 1,000, out of the store.
  auto const clouds{graphics::theatre_clouds(store)};
  require(clouds.cover > 0 && clouds.base - 6'000 > 100'000, "a cloud could drift into the store");
  require(world::find_theatre("other_worlds/cobworks").campaign == world::campaign_id::other_worlds && !world::find_theatre("other_worlds/cobworks").required,
          "the store is not an Other World, or completing the campaign needs it");
}

void free_flight_checks() {
  // A free flight in the store starts as the original's do: its pilot on foot at the world's start, beside the runway,
  // boards the aircraft parked there, which the original moves onto the runway's centre line, heading east for the
  // garden doors; with its throttle open and the stick a little back, it leaves the ground over the runway.
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const store{world::load_theatre("other_worlds/cobworks")};
  auto const end{[&](world::object_type const type){
    return maths::world_position{std::ranges::find(store.objects, type, &world::placed_object::type)->position};
  }};
  auto const east{end(world::object_type::runway_end)};
  auto const west{end(world::object_type::runway_end_1)};
  require(east.y == west.y && west.x < store.start.x && store.start.x < east.x && store.start.y == east.y + 8'000,
          "the store's start is not beside its runway, as the original's are");
  game::session flight{geometry, store};
  for(unsigned int frame{0}; frame != 8 && flight.player() == game::player_mode::on_foot; ++frame) flight.advance({});
  auto const &craft{flight.craft()};
  require(flight.player() == game::player_mode::in_aircraft && craft.on_ground && craft.attitude.heading == 0
          && craft.position.x == store.start.x && craft.position.y == east.y, "a free flight in the store does not start on its runway, lined up");
  game::input_state const takeoff{.stick{.pitch{100}}, .throttle_up{true}};
  for(unsigned int frame{0}; frame != 1200 && craft.on_ground; ++frame) flight.advance(takeoff);
  require(!craft.on_ground && craft.position.x < east.x && craft.position.y == east.y && flight.aircraft_damage().total == 0,
          "a free flight in the store does not take off down its runway");
}

void spare_checks() {
  // The airstrip's aircraft are parked as the original's airfields park theirs: west from the start along its line, 72
  // apart, nose to the south-east and tail down, beside the runway; the first is a free flight's, the others spares.
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const store{world::load_theatre("other_worlds/cobworks")};
  std::vector<maths::world_position> parked;
  for(auto const &object : store.objects) {
    if(object.type != world::object_type::aircraft) continue;
    require(object.flags == 0x11 && object.attitude.heading == 57'344 && object.attitude.pitch == 64'000 && object.attitude.roll == 0,
            "an aircraft by the store's airstrip is not parked as the original's are");
    parked.push_back(maths::world_position{object.position});
  }
  require(parked.size() == 4, "the store's airstrip has not its aircraft and three spares");
  for(unsigned int index{0}; index != parked.size(); ++index) {
    require(parked[index] == maths::world_position{store.start.x - static_cast<int32_t>(index) * 7'200, store.start.y, store.start.z},
            "an aircraft by the store's airstrip is not in the original's line from the start");
  }
  // a pilot who takes off, bails out over the runway and lands walks back to a spare, and boards it where it stands
  game::session flight{geometry, store};
  for(unsigned int frame{0}; frame != 8 && flight.player() == game::player_mode::on_foot; ++frame) flight.advance({});
  auto const &craft{flight.craft()};
  game::input_state const takeoff{.stick{.pitch{100}}, .throttle_up{true}};
  for(unsigned int frame{0}; frame != 1200 && craft.position.z < 6'000; ++frame) flight.advance(takeoff);
  flight.press(game::action::eject);
  flight.press(game::action::parachute);
  for(unsigned int frame{0}; frame != 1200 && !flight.pilot().standing; ++frame) flight.advance({});
  require(flight.player() == game::player_mode::on_foot && flight.pilot().standing && flight.pilot().position.x > parked.front().x,
          "the pilot did not bail out and land by the runway");
  auto const &spare{parked[1]};
  for(unsigned int frame{0}; frame != 3600 && flight.player() == game::player_mode::on_foot; ++frame) {
    auto const &pilot{flight.pilot()};
    double const bearing{std::atan2(spare.y - pilot.position.y, spare.x - pilot.position.x) * 32'768 / std::numbers::pi};
    auto const turn{static_cast<int16_t>(std::lround(bearing) - std::bit_cast<int16_t>(pilot.attitude.heading))};
    flight.advance({.walk_forward{true}, .look_yaw{turn}});
  }
  require(flight.player() == game::player_mode::in_aircraft && craft.position == spare, "the pilot could not walk to a spare and board it");
}

void flight_checks() {
  // The scripted store flight: in through the garden doors and down the main aisle's middle at about 150, unhurt, to
  // short of the east wall, as the game's --scene and CI's job fly it.
  auto const *const scene{game::find_flight_scene("cobworks-aisle")};
  require(scene && scene->world == "other_worlds/cobworks", "the store's scripted flight is missing");
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  game::session flown{geometry, world::load_theatre(std::string{scene->world})};
  game::scripted_flight scripted{*scene};
  scripted.start(flown);
  require(flown.craft().position.x < 800'000, "the scripted flight starts inside the store");
  while(!scripted.finished()) {
    scripted.advance(flown, game::scripted_flight::update_seconds);
    auto const &position{flown.craft().position};
    require(std::abs(position.y - 970'000) < 2'000 && position.z > 12'000 && position.z < 20'000,
            "the scripted flight left the main aisle's middle");
  }
  require(flown.aircraft_damage().total == 0 && flown.player() == game::player_mode::in_aircraft, "the scripted flight was hurt");
  require(flown.craft().position.x > 1'250'000 && flown.craft().position.x < 1'320'000 - 20'000, "the scripted flight ends short of the aisle's end, or past it");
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
  auto draw{[&](world::theatre const &theatre, render::framebuffer &frame, std::array<render::rgba_pixel, 16> &colours, graphics::camera const &view){
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(view.position, random);
    auto const statistics{renderer.render(theatre, view, 0, 0, random, frame)};
    colours = renderer.colours();
    return statistics;
  }};
  render::framebuffer with;
  render::framebuffer without;
  std::array<render::rgba_pixel, 16> with_colours;
  std::array<render::rgba_pixel, 16> without_colours;
  auto const drawn{draw(store, with, with_colours, eye)};
  auto const plain{draw(bare, without, without_colours, eye)};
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
  // 1,500 units east of the store, looking east, away from it: no piece is in view, so none is drawn
  graphics::camera const away{
    .position{1'470'000, 950'000, 10'000},
    .attitude{},
    .cockpit{false},
  };
  require(draw(store, with, with_colours, away).polygons == draw(bare, without, without_colours, away).polygons,
          "scenery out of view was drawn");
  // the CPU renderer draws the store's own aliens and vacuums, here from just outside a cage in tools, and without the
  // store's models the original's in their place, the alien's with no polygons; as every object in range is drawn
  // wherever the camera looks, the count holds all eight aliens and three vacuums
  graphics::camera const cage{
    .position{948'000, 1'007'000, 2'000},
    .attitude{.heading{static_cast<maths::angle>(16'384)}},
    .cockpit{false},
  };
  auto original{store};
  original.models.reset();
  auto const own{draw(store, with, with_colours, cage)};
  auto const theirs{draw(original, without, without_colours, cage)};
  require(own.objects == theirs.objects && own.polygons > theirs.polygons + 30, "the CPU renderer did not draw the store's own alien");
  // the livery inside, in the CPU renderer's palette: looking level at the east wall from the main aisle, 700 off, the
  // wall ahead is the store's orange at the band's height, 440, and white at the stripe's, 310
  auto const ahead{[&](int32_t const height){
    graphics::camera const view{.position{1'250'000, 970'000, height}, .attitude{}, .cockpit{false}};
    draw(store, with, with_colours, view);
    auto const &pixel{with.pixels[with.width * (with.height / 2) + with.width / 2]};
    return std::pair{pixel, std::array{with_colours[6], with_colours[15]}};
  }};
  auto const same{[](render::rgba_pixel const &a, render::rgba_pixel const &b){
    return a.red == b.red && a.green == b.green && a.blue == b.blue;
  }};
  auto const [band, band_colours]{ahead(44'000)};
  auto const [stripe, stripe_colours]{ahead(31'000)};
  require(same(band, band_colours[0]) && same(stripe, stripe_colours[1]), "the CPU renderer did not draw the livery on the inside walls");
}

} // anonymous namespace

int main() try {
  format_checks();
  face_checks();
  box_checks();
  far_checks();
  solid_checks();
  embedded_checks();
  rendering_checks();
  free_flight_checks();
  spare_checks();
  flight_checks();
  std::cout << "World scenery format, COBWORKS and rendering checks passed\n";
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
