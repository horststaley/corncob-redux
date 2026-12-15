#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>
#include "resources/geometry_bank.h"
#include "world/world.h"

namespace corncob::resources {

// A control of the aircraft the player flies, which turns a model's hinged parts.
enum class model_control : uint8_t {
  aileron,
  elevator,
  rudder,
  flaps,
  count,
};
// The control a model's text names, or none.
std::optional<model_control> named_control(std::string_view name) noexcept;
// How far each control is moved, by model_control: -1 to 1 of its full travel, and the flaps 0 to 1.
using control_positions = std::array<double, std::to_underlying(model_control::count)>;

// Shapes of a model that turn together about a hinge line as a control moves, such as an aileron.
struct hinged_part {
  model_control control{model_control::aileron};
  int16_t travel{0};                                                           // Degrees it turns at the control's full travel, right-handed about the line from `from` to `to`.
  maths::fixed_vector from{0, 0, 0};
  maths::fixed_vector to{0, 0, 0};
  size_t first{0};                                                             // Its shapes among the model's: `count` of them from this one.
  size_t count{0};
};

// A model drawn in place of an original one, for presentation only: collisions, hit boxes and gameplay keep the original.
// docs/replacement-models.md describes its text format.
struct replacement_model {
  std::vector<world::object_type> types;                                       // The object types it is drawn for.
  std::vector<model_address> replaces;                                         // The original models it stands in for.
  std::vector<primitive> shapes;                                               // In paint order, its hinged parts as they lie with every control at rest.
  std::vector<hinged_part> parts;                                              // In the order written; none share a shape.
  model_bounds bounds{};                                                       // Around all its shapes, at rest.
};

// Reads one model; throws std::invalid_argument naming the line and what is wrong with it.
replacement_model parse_replacement_model(std::string_view text);
// The model's shapes with each hinged part turned as far as its control is moved, to the nearest model unit: the shapes
// as they are for a model with no hinged parts, or with every control at rest.
std::vector<primitive> posed_shapes(replacement_model const &model, control_positions const &positions);

// Replacement models by object type, each drawn only in place of the original models it names.
class replacement_bank {
private:
  std::vector<replacement_model> models;

public:
  replacement_bank() = default;
  // Throws std::invalid_argument if a model is malformed, or two stand in for one original model of one type.
  explicit replacement_bank(std::vector<replacement_model> models);
  // The model drawn for an object of this type in place of this original model, or none.
  replacement_model const *find(world::object_type type, model_address original) const noexcept;
  std::span<replacement_model const> all() const noexcept {return models;}
};

// The models embedded in the game, read once.
replacement_bank const &embedded_replacements();

} // namespace corncob::resources
