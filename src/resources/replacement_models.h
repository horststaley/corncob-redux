#pragma once

#include <span>
#include <string_view>
#include <vector>
#include "resources/geometry_bank.h"
#include "world/world.h"

namespace corncob::resources {

// A model drawn in place of an original one, for presentation only: collisions, hit boxes and gameplay keep the original.
// docs/replacement-models.md describes its text format.
struct replacement_model {
  std::vector<world::object_type> types;                                       // The object types it is drawn for.
  std::vector<model_address> replaces;                                         // The original models it stands in for.
  std::vector<primitive> shapes;                                               // In paint order.
  model_bounds bounds{};                                                       // Around all its shapes.
};

// Reads one model; throws std::invalid_argument naming the line and what is wrong with it.
replacement_model parse_replacement_model(std::string_view text);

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
