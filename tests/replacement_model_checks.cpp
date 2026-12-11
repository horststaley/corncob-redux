#include <algorithm>
#include <array>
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
  embedded_checks();
  std::cout << "Replacement model format and embedded model checks passed\n";
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
