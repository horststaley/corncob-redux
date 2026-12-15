#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>
#include "graphics/control_surfaces.h"
#include "graphics/runway_detail.h"
#include "resources/assets.h"
#include "resources/geometry_bank.h"
#include "resources/replacement_models.h"

namespace {

namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

void refused(std::string_view const text, std::string_view const reason) {
  try {
    resources::parse_replacement_model(text);
  } catch(std::invalid_argument const &error) {
    if(!std::string_view{error.what()}.contains(reason)) throw std::runtime_error{std::string{"a malformed model was refused for another reason: "} + error.what()};
    return;
  }
  throw std::runtime_error{std::string{"a malformed model was accepted: "} + std::string{text}};
}

void format_checks() {
  /// Statements one to a line, with comments, decimal and hexadecimal numbers, and each mistake refused with its line
  auto const model{resources::parse_replacement_model(
    "# A test model\n"
    "model 1  # version\n"
    "\ttype 6\n"
    "type 0x22\n"
    "replaces 0x4256\n"
    "polygon 7  -1 -2 -3  4 5 6  7 8 9\n"
    "line 0x31b6  1 2 3  4 5 6  7 8 9\n"
    "point 14  -32768 32767 0\n"
    "disc 12 120  0 0 9000\n")};
  require(model.types.size() == 2 && model.types[0] == world::object_type::control_tower && model.types[1] == world::object_type::tower_doorway,
          "a model's types were misread");
  require(model.replaces.size() == 1 && model.replaces[0] == 0x4256, "a model's original was misread");
  require(model.shapes.size() == 4, "a model's shapes were misread");
  auto const &face{std::get<resources::polygon>(model.shapes[0])};
  require(face.colour == 7 && face.vertices.size() == 3 && face.vertices[0] == maths::fixed_vector{-1, -2, -3} && face.vertices[2] == maths::fixed_vector{7, 8, 9},
          "a polygon was misread");
  auto const &stroke{std::get<resources::wireframe>(model.shapes[1])};
  require(stroke.lines.size() == 1 && stroke.lines[0].colour == 0x31b6 && stroke.lines[0].vertices.size() == 3, "a line was misread");
  auto const &dot{std::get<resources::point_cloud>(model.shapes[2])};
  require(dot.points.size() == 1 && dot.points[0].colour == 14 && dot.points[0].position == maths::fixed_vector{-32'768, 32'767, 0}, "a point was misread");
  auto const &round{std::get<resources::disc_cloud>(model.shapes[3])};
  require(round.discs.size() == 1 && round.discs[0].diameter == 120 && round.discs[0].colour == 12 && round.discs[0].position == maths::fixed_vector{0, 0, 9000},
          "a disc was misread");

  std::string const head{"model 1\ntype 6\nreplaces 0x4256\n"};
  refused("", "empty");
  refused("# nothing but a comment\n", "empty");
  refused("model 2\n", "line 1: a model starts with \"model 1\"");
  refused("type 6\nmodel 1\n", "line 1: a model starts");
  refused("model 1\ntype 61\n", "line 2: an object type");
  refused("model 1\ntype 6\ntype 6\n", "line 3: the type is named twice");
  refused("model 1\ntype six\n", "line 2: an object type");
  refused("model 1\ntype 6\nreplaces 0\n", "line 3: an original model address");
  refused("model 1\ntype 6\nreplaces 0x10000\n", "line 3: an original model address");
  refused("model 1\ntype 6\nreplaces 1\nreplaces 1\n", "line 4: the original model is named twice");
  refused(head + "polygon 7  1 2 3  4 5 6\n", "line 4: polygon needs at least 3 corners");
  refused(head + "polygon 7  1 2 3  4 5 6  7 8\n", "line 4: corners take three numbers each");
  refused(head + "polygon 7  1 2 3  4 5 6  7 8 32768\n", "line 4: a coordinate");
  refused(head + "polygon 7  1 2 3  4 5 6  7 8 -32769\n", "line 4: a coordinate");
  refused(head + "polygon 7  1 2 3  4 5 6  7 8 1.5\n", "line 4: a coordinate");
  refused(head + "polygon\n", "line 4: a shape needs a colour");
  refused(head + "polygon 0x10000  1 2 3  4 5 6  7 8 9\n", "line 4: a colour");
  refused(head + "polygon -1  1 2 3  4 5 6  7 8 9\n", "line 4: a colour");
  refused(head + "line 0  1 2 3\n", "line 4: line needs at least 2 corners");
  refused(head + "point 0  1 2 3  4 5 6\n", "line 4: point takes");
  refused(head + "disc 0 0  1 2 3\n", "line 4: a diameter");
  refused(head + "disc 0 10  1 2\n", "line 4: disc takes");
  refused(head + "sphere 0 10  1 2 3\n", "line 4: unknown statement \"sphere\"");
  refused("model 1\nreplaces 0x4256\npoint 0  1 2 3\n", "names no object type");
  refused("model 1\ntype 6\npoint 0  1 2 3\n", "names no original model");
  refused(head, "has no shapes");

  auto const other{resources::parse_replacement_model("model 1\ntype 6\nreplaces 0x431e\nreplaces 0x4256\npoint 0  1 2 3\n")};
  bool shared{false};
  try {
    resources::replacement_bank{{model, other}};
  } catch(std::invalid_argument const &) {
    shared = true;
  }
  require(shared, "two models for the same original model of one type were accepted");
  resources::replacement_bank const bank{{model}};
  require(bank.find(world::object_type::control_tower, 0x4256) == &bank.all()[0] && bank.find(world::object_type::tower_doorway, 0x4256) == &bank.all()[0],
          "a model was not found by its types");
  require(bank.find(world::object_type::control_tower, 0x431e) == nullptr && bank.find(world::object_type::aircraft, 0x4256) == nullptr,
          "a model was found for an original model or type it does not name");
}

// Every corner, point and disc centre of a shape, in order.
std::vector<maths::fixed_vector> corners(resources::primitive const &shape) {
  std::vector<maths::fixed_vector> result;
  resources::for_each_extent(shape, [&](maths::fixed_vector const &point, int){result.push_back(point);});
  return result;
}

// A model's controls with one of them moved.
resources::control_positions moved(resources::model_control const control, double const position) {
  resources::control_positions result{};
  result[std::to_underlying(control)] = position;
  return result;
}

void hinge_checks() {
  /// A hinge's shapes, up to its end, turn about its line with its control; the rest of the model stays as written
  std::string const head{"model 1\ntype 2\nreplaces 0x4aa9\n"};
  auto const model{resources::parse_replacement_model(head
    + "point 0  5 5 5\n"
    "hinge elevator 90  0 0 0  0 10 0  # a pull raises it\n"
    "polygon 7  -10 0 0  -10 10 0  0 10 0\n"
    "line 0  -10 0 1  -10 10 1\n"
    "point 14  -20 5 0\n"
    "disc 12 4  -30 5 0\n"
    "end\n"
    "hinge rudder -90  0 0 0  0 0 10\n"
    "point 7  -10 0 3\n"
    "end\n"
    "hinge flaps 45  100 0 0  100 -10 0\n"
    "point 7  90 -5 0\n"
    "end\n"
    "point 0  6 6 6\n")};
  using enum resources::model_control;
  require(model.shapes.size() == 8 && model.parts.size() == 3, "a model's hinged parts were misread");
  auto const &elevator_part{model.parts[0]};
  require(elevator_part.control == elevator && elevator_part.travel == 90 && elevator_part.from == maths::fixed_vector{0, 0, 0}
            && elevator_part.to == maths::fixed_vector{0, 10, 0} && elevator_part.first == 1 && elevator_part.count == 4,
          "a hinge was misread");
  require(model.parts[1].control == rudder && model.parts[1].travel == -90 && model.parts[1].first == 5 && model.parts[1].count == 1
            && model.parts[2].control == flaps && model.parts[2].first == 6 && model.parts[2].count == 1,
          "a later hinge was misread");
  // The disc reaches half its diameter past its centre.
  require(model.bounds.low == maths::fixed_vector{-32, -5, -2} && model.bounds.high == maths::fixed_vector{90, 10, 6}, "a model's bounds are not its shapes' at rest");
  auto same{[&](std::vector<resources::primitive> const &posed, size_t const index){return corners(posed[index]) == corners(model.shapes[index]);}};
  auto const rest{resources::posed_shapes(model, {})};
  for(size_t index{0}; index != model.shapes.size(); ++index) require(same(rest, index), "a control at rest moved a shape");

  // A whole turn of a quarter, right-handed about +y, raises what lies behind the hinge.
  auto const pulled{resources::posed_shapes(model, moved(elevator, 1))};
  require(corners(pulled[1]) == std::vector{maths::fixed_vector{0, 0, 10}, maths::fixed_vector{0, 10, 10}, maths::fixed_vector{0, 10, 0}}, "a polygon did not turn about its hinge");
  require(corners(pulled[2]) == std::vector{maths::fixed_vector{1, 0, 10}, maths::fixed_vector{1, 10, 10}}, "a line did not turn about its hinge");
  require(corners(pulled[3]) == std::vector{maths::fixed_vector{0, 5, 20}} && corners(pulled[4]) == std::vector{maths::fixed_vector{0, 5, 30}},
          "a point or a disc did not turn about its hinge");
  require(std::get<resources::disc_cloud>(pulled[4]).discs[0].diameter == 4 && std::get<resources::polygon>(pulled[1]).colour == 7, "turning a shape changed more than where it is");
  for(size_t const index : {0u, 5u, 6u, 7u}) require(same(pulled, index), "a control moved a shape that is not its own");
  // Part of the way, and the other way; past its full travel it goes no further.
  require(corners(resources::posed_shapes(model, moved(elevator, 0.5))[3]) == std::vector{maths::fixed_vector{-14, 5, 14}}, "half a control's travel did not turn its part half as far");
  require(corners(resources::posed_shapes(model, moved(elevator, -1))[3]) == std::vector{maths::fixed_vector{0, 5, -20}}, "a control moved the other way did not turn its part the other way");
  require(corners(resources::posed_shapes(model, moved(elevator, 3))[3]) == corners(pulled[3]), "a control turned its part past its full travel");
  // Negative degrees turn the other way round the line: left rudder swings a rudder hinged about +z to the left, +y.
  require(corners(resources::posed_shapes(model, moved(rudder, 1))[5]) == std::vector{maths::fixed_vector{0, 10, 3}}, "negative degrees did not turn a part the other way");
  // About the line where it lies, not the model's middle: an eighth of a turn about a line pointing right lowers what lies behind it.
  require(corners(resources::posed_shapes(model, moved(flaps, 1))[6]) == std::vector{maths::fixed_vector{93, -5, -7}}, "a part did not turn about its own hinge line");
  // Every control at once, each its own parts.
  auto const all{resources::posed_shapes(model, {1, 1, 1, 1})};
  require(corners(all[3]) == corners(pulled[3]) && corners(all[5]) == std::vector{maths::fixed_vector{0, 10, 3}} && corners(all[6]) == std::vector{maths::fixed_vector{93, -5, -7}}
            && same(all, 0) && same(all, 7), "the controls together did not each turn their own parts");

  std::string const hinge{"hinge elevator 25  0 0 0  0 10 0\n"};
  refused(head + hinge + "point 0  1 2 3\n", "replacement model line 4: hinge has no end");
  // The unclosed hinge is named, not the last line or an earlier, closed one.
  refused(head + hinge + "point 0  1 2 3\nend\n\n" + hinge + "point 0  1 2 3\npoint 0  4 5 6\n", "replacement model line 8: hinge has no end");
  refused(head + "point 0  1 2 3\nend\n", "line 5: end without a hinge");
  refused(head + hinge + "end\n", "line 5: a hinge turns no shapes");
  refused(head + hinge + "point 0  1 2 3\n" + hinge, "line 6: a hinge starts before the last one's end");
  refused(head + hinge + "point 0  1 2 3\nend now\n", "line 6: end takes nothing");
  refused(head + "hinge flap 25  0 0 0  0 10 0\n", "line 4: a control is aileron, elevator, rudder or flaps");
  refused(head + "hinge elevator 0  0 0 0  0 10 0\n", "line 4: a hinge turns by some degrees");
  refused(head + "hinge elevator 91  0 0 0  0 10 0\n", "line 4: the degrees a hinge turns");
  refused(head + "hinge elevator 2.5  0 0 0  0 10 0\n", "line 4: the degrees a hinge turns");
  refused(head + "hinge elevator 25  0 0 0  0 0 0\n", "line 4: the two ends of a hinge's line are one point");
  refused(head + "hinge elevator 25  0 0 0  0 10\n", "line 4: hinge takes");
  refused(head + "hinge elevator 25  0 0 0  0 10 40000\n", "line 4: a coordinate");
  require(resources::named_control("aileron") == aileron && resources::named_control("flaps") == flaps && !resources::named_control("Flaps") && !resources::named_control(""),
          "a control's name was misread");
}

void motion_checks() {
  /// The surfaces follow the stick, pedals and flaps at a steady rate on the frames' own clock, and start where the controls are
  using enum resources::model_control;
  auto at{[](resources::control_positions const &positions, resources::model_control const control){return positions[std::to_underlying(control)];}};
  auto near{[](double const a, double const b){return std::abs(a - b) < 1e-9;}};
  auto const held{graphics::held_controls(512, -256, 128, true)};
  require(at(held, aileron) == 1 && at(held, elevator) == -0.5 && at(held, rudder) == 0.25 && at(held, flaps) == 1, "the stick, pedals and flaps were misread as controls");
  auto const beyond{graphics::held_controls(-2000, 2000, 0, false)};
  require(at(beyond, aileron) == -1 && at(beyond, elevator) == 1 && at(beyond, rudder) == 0 && at(beyond, flaps) == 0, "a control went past its full travel");

  graphics::surface_demand const over{.controls{held}, .object{3}};
  graphics::surface_demand const centred{.controls{}, .object{3}};
  graphics::surface_motion motion;
  require(motion.follow(over, 10) == held, "the first frame's surfaces are not where the controls are");
  // A twentieth of a second: the stick's surfaces close by 0.3 of their travel, or as far as there is to go, and the flaps by 0.05.
  auto const soon{motion.follow(centred, 10.05)};
  require(near(at(soon, aileron), 0.7) && near(at(soon, elevator), -0.2) && at(soon, rudder) == 0 && near(at(soon, flaps), 0.95), "the surfaces did not follow their controls at their rates");
  require(motion.follow(centred, 10.05) == soon, "a frame drawn twice moved the surfaces");
  // Back the other way before they arrive, then all the way: never past the control, at any frame rate.
  auto const back{motion.follow(over, 10.1)};
  require(near(at(back, aileron), 1) && near(at(back, elevator), -0.5) && near(at(back, rudder), 0.25) && near(at(back, flaps), 1), "the surfaces passed their controls");
  graphics::surface_motion coarse;
  graphics::surface_motion fine;
  static_cast<void>(coarse.follow(over, 0));
  static_cast<void>(fine.follow(over, 0));
  auto const one_step{coarse.follow(centred, 0.1)};
  resources::control_positions many_steps{};
  for(unsigned int frame{1}; frame <= 10; ++frame) many_steps = fine.follow(centred, frame * 0.01);
  for(size_t control{0}; control != one_step.size(); ++control) require(near(one_step[control], many_steps[control]), "the surfaces moved differently at another frame rate");
  require(near(at(one_step, aileron), 0.4) && near(at(one_step, flaps), 0.9), "the surfaces did not keep their rates over a longer frame");
  for(unsigned int frame{2}; frame <= 12; ++frame) static_cast<void>(coarse.follow(centred, frame * 0.1));
  require(coarse.follow(centred, 1.3) == resources::control_positions{}, "the surfaces never came to rest at their controls");
  // After a long gap, a clock that went back, another aircraft or a reset, they are simply where the controls are.
  static_cast<void>(motion.follow(centred, 20));
  require(motion.follow(over, 20 + graphics::surface_motion::longest_gap + 0.1) == held, "the surfaces crept across a long gap between frames");
  static_cast<void>(motion.follow(centred, 30));
  require(motion.follow(over, 29) == held, "the surfaces moved against a clock that went back");
  static_cast<void>(motion.follow(centred, 29.01));
  require(motion.follow({.controls{held}, .object{4}}, 29.02) == held, "another aircraft's surfaces started from the last one's");
  static_cast<void>(motion.follow({.controls{}, .object{4}}, 29.03));
  motion.reset();
  require(motion.follow({.controls{held}, .object{4}}, 29.04) == held, "the surfaces remembered a frame they were told to forget");
}

// Each axis's least and greatest coordinate over a model's shapes.
struct extent {
  std::array<int, 3> least{std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), std::numeric_limits<int>::max()};
  std::array<int, 3> most{std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), std::numeric_limits<int>::min()};
  std::set<resources::colour_reference> colours;

  void add(maths::fixed_vector const &point) {
    for(unsigned int axis{0}; axis != 3; ++axis) {
      least[axis] = std::min(least[axis], static_cast<int>(point[axis]));
      most[axis] = std::max(most[axis], static_cast<int>(point[axis]));
    }
  }
  void add(resources::primitive const &shape) {
    std::visit([&](auto const &value){
      using shape_type = std::remove_cvref_t<decltype(value)>;
      if constexpr(std::is_same_v<shape_type, resources::polygon>) {
        for(auto const &point : value.vertices) add(point);
        colours.insert(value.colour);
      } else if constexpr(std::is_same_v<shape_type, resources::wireframe>) {
        for(auto const &line : value.lines) {
          for(auto const &point : line.vertices) add(point);
          colours.insert(line.colour);
        }
      } else if constexpr(std::is_same_v<shape_type, resources::point_cloud>) {
        for(auto const &point : value.points) {
          add(point.position);
          colours.insert(point.colour);
        }
      } else {
        for(auto const &disc : value.discs) {
          add(disc.position);
          colours.insert(disc.colour);
        }
      }
    }, shape);
  }
};

void embedded_checks() {
  /// The fork's models stand in for the normal look of White Sands' objects and aircraft, keeping their shapes and colours
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  auto const &bank{resources::embedded_replacements()};
  using enum world::object_type;
  std::array const expected{
    std::pair{control_tower, resources::model_address{0x4256}},
    std::pair{aircraft, resources::model_address{0x4aa9}},
    std::pair{internal_aircraft, resources::model_address{0x4aa9}},
    std::pair{generator_orb, resources::model_address{0x55aa}},
    std::pair{radar_dish, resources::model_address{0x57dc}},
    std::pair{radar_base, resources::model_address{0x5884}},
    std::pair{filled_small_step_forcefield, resources::model_address{0x6753}},
    std::pair{survey_marker, resources::model_address{0x73cb}},
    std::pair{tower_doorway, resources::model_address{0x445c}},
    std::pair{aircraft, resources::geometry_bank::experimental_model},
    std::pair{internal_aircraft, resources::geometry_bank::experimental_model},
    std::pair{rescue_van, resources::model_address{0x304e}},
  };
  unsigned int pairs{0};
  for(auto const &model : bank.all()) pairs += static_cast<unsigned int>(model.types.size() * model.replaces.size());
  require(pairs == expected.size(), "the embedded models stand in for other models than White Sands' objects and aircraft");
  for(auto const &[type, address] : expected) {
    auto const *model{bank.find(type, address)};
    require(model != nullptr, "an embedded model is missing");
    // Each replaces its type's normal model, or the experimental aircraft's; damage, wrecks and other stages keep their originals.
    require(geometry.definition(type).models.near == address || address == resources::geometry_bank::experimental_model,
            "an embedded model replaces another stage than its type's normal look");
    extent original;
    size_t original_shapes{0};
    for(unsigned int octant{0}; octant != 8; ++octant) {
      auto const commands{geometry.commands(address, octant)};
      for(auto const &command : commands) original.add(geometry.drawing(command.primitive_index));
      original_shapes = std::max(original_shapes, commands.size());
    }
    extent replacement;
    for(auto const &shape : model->shapes) replacement.add(shape);
    require(model->shapes.size() > original_shapes, "an embedded model has no more shapes than the original");
    require(std::ranges::includes(replacement.colours, original.colours), "an embedded model leaves out one of the original's colours");
    for(unsigned int axis{0}; axis != 3; ++axis) {
      // Within a fifth of the original's size of each of its sides, so that it keeps the original's shape.
      int const allowance{std::max(original.most[axis] - original.least[axis], 1000) / 5};
      require(std::abs(replacement.least[axis] - original.least[axis]) <= allowance && std::abs(replacement.most[axis] - original.most[axis]) <= allowance,
              "an embedded model is not the original's size");
    }
    if((geometry.definition(type).properties & std::to_underlying(world::object_property::runway)) != 0) {
      // A runway's replacement starts with the original's slab, so runway detail draws its joints and edges on it the same way.
      auto const replaced_slab{graphics::runway_surface(model->shapes.front())};
      auto const original_slab{graphics::runway_surface(geometry.drawing(geometry.commands(address, 0).front().primitive_index))};
      require(replaced_slab && original_slab && replaced_slab->x_min == original_slab->x_min && replaced_slab->x_max == original_slab->x_max
                && replaced_slab->y_min == original_slab->y_min && replaced_slab->y_max == original_slab->y_max,
              "a runway's replacement does not start with the original's slab");
      require(std::ranges::all_of(model->shapes, [](auto const &shape){
        auto const *face{std::get_if<resources::polygon>(&shape)};
        return face && std::ranges::all_of(face->vertices, [](auto const &point){return point.z == 0;});
      }), "a runway's replacement is not flat on the ground");
    }
  }
  // The player's aircraft alone has control surfaces: two ailerons, two elevators, a rudder and two flaps, each behind
  // its hinge, which runs out from the aircraft's middle or up its fin.
  for(auto const &model : bank.all()) {
    require(model.parts.empty() == (&model != bank.find(aircraft, 0x4aa9)), "another model than the player's aircraft has hinged parts, or it has none");
  }
  auto const &flown{*bank.find(aircraft, 0x4aa9)};
  // A part's middle: the mean of its shapes' corners, with these controls.
  auto middle{[&](resources::hinged_part const &part, resources::control_positions const &positions){
    auto const posed{resources::posed_shapes(flown, positions)};
    vec3<double> sum{0, 0, 0};
    unsigned int count{0};
    for(size_t index{part.first}; index != part.first + part.count; ++index) {
      for(auto const &point : corners(posed[index])) {
        sum += vec3<double>{point};
        ++count;
      }
    }
    return sum / static_cast<double>(count);
  }};
  std::array<unsigned int, std::to_underlying(resources::model_control::count)> surfaces{};
  int sides{0};
  for(auto const &part : flown.parts) {
    ++surfaces[std::to_underlying(part.control)];
    auto const rest{middle(part, {})};
    auto const full{middle(part, moved(part.control, 1))};
    bool const left{part.from.y > 0};
    require(rest.x < std::min(part.from.x, part.to.x) + 20, "a control surface is not behind its hinge");
    using enum resources::model_control;
    switch(part.control) {
    case aileron:
      // A stick to the right rolls right: the left aileron goes down and the right one up.
      require(left ? full.z < rest.z - 10 : full.z > rest.z + 10, "an aileron moves the wrong way");
      sides += left ? 1 : -1;
      break;
    case elevator:
      require(full.z > rest.z + 4, "a pull on the stick does not raise an elevator");
      sides += left ? 1 : -1;
      break;
    case rudder:
      require(part.from.y == 0 && part.to.y == 0 && full.y > rest.y + 10, "left rudder does not swing the rudder to the left");
      break;
    case flaps:
      require(full.z < rest.z - 10, "a flap does not go down");
      sides += left ? 1 : -1;
      break;
    case count:
      break;
    }
    // Only its own control moves it.
    for(unsigned int other{0}; other != surfaces.size(); ++other) {
      if(other != std::to_underlying(part.control)) {
        require(middle(part, moved(static_cast<resources::model_control>(other), 1)) == rest, "a control surface moves with another control");
      }
    }
  }
  require(surfaces == std::array{2u, 2u, 1u, 2u} && sides == 0, "the player's aircraft does not have each control surface on both sides");
  // With every control hard over, it is still the original's size.
  for(auto const &positions : {resources::control_positions{1, 1, 1, 1}, resources::control_positions{-1, -1, -1, 1}}) {
    auto const &original{geometry.bounds(0x4aa9)};
    auto const turned{resources::shape_bounds(resources::posed_shapes(flown, positions))};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      int const allowance{std::max(original.high[axis] - original.low[axis], 1000) / 5};
      require(std::abs(turned.low[axis] - original.low[axis]) <= allowance && std::abs(turned.high[axis] - original.high[axis]) <= allowance,
              "the player's aircraft outgrows the original with its controls hard over");
    }
  }
  // Burning wrecks keep their originals, whose smoke and flames the original animates.
  require(bank.find(aircraft, 0x47a1) == nullptr && bank.find(internal_aircraft, 0x47a1) == nullptr, "a damaged aircraft has a replacement");
  require(bank.find(generator_orb, 0x3227) == nullptr && bank.find(destroyed_generator_orb, 0x3227) == nullptr, "a damaged generator orb has a replacement");
  for(auto const type : {radar_dish, radar_base}) {
    require(bank.find(type, 0x406a) == nullptr && bank.find(type, 0x4132) == nullptr, "a radar's wreck has a replacement");
  }
  require(bank.find(runway_piece, geometry.definition(runway_piece).models.near) == nullptr, "a plain runway piece has a replacement");
  // The runway ends keep the original's threshold bars (GEN-74).
  for(auto const type : {runway_end, runway_end_1}) {
    require(bank.find(type, geometry.definition(type).models.near) == nullptr, "a runway end has a replacement");
  }
}

} // anonymous namespace

int main() try {
  format_checks();
  hinge_checks();
  motion_checks();
  embedded_checks();
  std::cout << "Replacement model format, hinged part, control surface and embedded model checks passed\n";
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
