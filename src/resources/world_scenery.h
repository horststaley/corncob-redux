#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "maths/fixed.h"
#include "resources/geometry_bank.h"

namespace corncob::resources {

// A world's own buildings and fittings, drawn by both renderers: docs/world-scenery.md describes its text format.
// Scenery is presentation alone: collisions, flight, enemies and saved worlds never see it.
struct scenery_model {
  std::string name;
  std::vector<primitive> shapes;                                               // in paint order, in model units around the piece's position
  double reach{0};                                                             // the furthest any shape reaches from the piece's position, in model units
};
struct scenery_piece {
  unsigned int model;                                                          // its index in world_scenery::models
  maths::world_position position{0, 0, 0};                                     // world units, as objects' positions
  maths::angles attitude;                                                      // turned by its heading alone
};
struct world_scenery {
  std::vector<scenery_model> models;
  std::vector<scenery_piece> pieces;                                           // in the order they are drawn
  // Palette colours the world sets for itself, as six-bit red, green and blue as a theatre's tile colours are; 2 and 11,
  // the tiles' own ground and sky, are never set.
  std::array<std::optional<std::array<uint8_t, 3>>, 16> colours;
};

// Reads a world's scenery; throws std::invalid_argument naming the line and what is wrong with it.
world_scenery parse_world_scenery(std::string_view text);

} // namespace corncob::resources
