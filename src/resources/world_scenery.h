#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "maths/fixed.h"
#include "resources/geometry_bank.h"

namespace corncob::resources {

// A world's own buildings and fittings, drawn by both renderers: docs/world-scenery.md describes its text format.
// Its solid boxes stop the player's aircraft and the walking pilot and keep the chase camera out; enemies, weapons and
// saved worlds never see scenery.
struct scenery_box {
  vec3<int32_t> low{0, 0, 0};                                                  // model units around the piece's position, before its heading
  vec3<int32_t> high{0, 0, 0};
  bool camera_only{false};                                                     // keeps the chase camera out, and nothing else
};
struct scenery_model {
  std::string name;
  std::vector<primitive> shapes;                                               // in paint order, in model units around the piece's position
  std::vector<scenery_box> boxes;
  double reach{0};                                                             // the furthest any shape reaches from the piece's position, in model units
  // The simpler model drawn in its place once the eye is far_distance world units beyond the model's reach, as the
  // original's objects have far models.
  std::optional<unsigned int> far_model;
  double far_distance{0};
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

// A piece's box where it stands in the world, in world units, its sides along the world's axes.
struct solid_box {
  maths::world_position low{0, 0, 0};
  maths::world_position high{0, 0, 0};
  bool camera_only{false};
};
// Every placed box, in the order the pieces are placed.
std::vector<solid_box> solid_boxes(world_scenery const &scenery);
// Whether a walker going from `before` to `after` steps into a solid box, coming closer than `clearance` to its sides.
// One already that close may walk on beside it or away, but not into it or across a corner; one already in it, as a pilot who has come down
// on shelving is, may walk on, and so out of it.
bool steps_into(std::span<solid_box const> boxes, maths::world_position const &before, maths::world_position const &after, int32_t clearance);

} // namespace corncob::resources
