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
// Its solid boxes stop the player's aircraft and the walking pilot and keep the chase camera out; enemies and weapons
// never see scenery, and a saved world's file never holds it, the world taking it again from its theatre when loaded.
struct scenery_box {
  vec3<int32_t> low{0, 0, 0};                                                  // model units around the piece's position, before its heading
  vec3<int32_t> high{0, 0, 0};
  bool camera_only{false};                                                     // keeps the chase camera out, and nothing else
};
// A flat roof that no snow falls under, down to the ground: its corners in order round it, a convex shape seen from above.
struct snow_shelter {
  std::array<vec3<int32_t>, 4> corners;                                        // a model's in model units, as a box's; one placed in world units
};
// The plane of a polygon that is seen from one side alone: by an eye whose dot product with the normal is over the offset.
struct face_plane {
  vec3<double> normal{0, 0, 0};
  double offset{0};
};
struct scenery_model {
  std::string name;
  std::vector<primitive> shapes;                                               // in paint order, in model units around the piece's position
  std::vector<std::optional<face_plane>> faces;                                // of each shape: none where it is seen from anywhere
  std::vector<scenery_box> boxes;
  std::vector<snow_shelter> shelters;
  std::vector<scenery_box> screens;                                            // which nothing is seen through: what is wholly behind them isn't drawn
  model_bounds bounds;                                                         // around its shapes, in model units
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
// A piece's box where it stands in the world, in world units, its sides along the world's axes.
struct solid_box {
  maths::world_position low{0, 0, 0};
  maths::world_position high{0, 0, 0};
  bool camera_only{false};
};
// Snow falling over the whole world, all the time.
struct snowfall {
  int32_t top{0};                                                              // the height it falls from, in world units
  std::vector<snow_shelter> shelters;                                          // every placed shelter
};
// Something that moves by itself, such as a shopper: it goes round a loop of points at one speed, facing the way it goes,
// and shows its frames in turn. With one point or no speed it stays where it is and only its frames change. The reader
// holds each number to the bounds given here, which the arithmetic of graphics::stroll relies on.
struct scenery_stroller {
  std::vector<maths::world_position> loop;                                     // 1 to 64, neighbours, the last and first among them, within 1,000,000 on each axis
  double speed{0};                                                             // world units a second, 0 to 100,000
  double start{0};                                                             // how far into its round it is at first, in seconds, 0 to 1,000,000
  double frame_time{1};                                                        // seconds each frame shows for, 0.01 to 1,000
  std::vector<unsigned int> frames;                                            // 1 to 16 models, by index; none has a box
  maths::angle heading{0};                                                     // while it stands
};
struct world_scenery {
  std::vector<scenery_model> models;
  std::vector<scenery_piece> pieces;                                           // in the order they are drawn
  std::vector<scenery_stroller> strollers;                                     // drawn after the pieces
  // Palette colours the world sets for itself, as six-bit red, green and blue as a theatre's tile colours are; 2 and 11,
  // the tiles' own ground and sky, are never set.
  std::array<std::optional<std::array<uint8_t, 3>>, 16> colours;
  std::optional<snowfall> snow;
  std::vector<solid_box> screens;                                              // every placed screen
};

// Reads a world's scenery; throws std::invalid_argument naming the line and what is wrong with it.
world_scenery parse_world_scenery(std::string_view text);

// Every placed box, in the order the pieces are placed.
std::vector<solid_box> solid_boxes(world_scenery const &scenery);
// Whether a position is within a placed solid box or on its sides, where a building's boxes meet, as a pilot is who came down through a building's roof.
bool in_solid(world_scenery const &scenery, maths::world_position const &position);
// Where in a step, from 0 at its start to 1 at its end, and through which face its path first comes into a box.
struct path_entry {
  double time{0};
  unsigned int axis{0};
  bool low_side{false};                                                        // in through the box's low side on that axis
};
// A step from one position to the next, its travel wrapped as the game's arithmetic wraps it at the ends of the world, so
// that a step across those ends is the short step it is; boxes are tested in its frame.
struct step_path {
  using point = std::array<int64_t, 3>;
  struct bounds {
    point low{};
    point high{};
  };
  point start{};
  point travel{};
  point reached{};                                                             // start and travel, unwrapped
  step_path(maths::world_position const &before, maths::world_position const &after) noexcept;
  // A box's low and high corners taken into the step's frame, grown by `across` on x and y and by `up` on z.
  bounds frame(solid_box const &box, int64_t across, int64_t up) const noexcept;
  // When and through which face the path first comes into bounds it begins outside, if it does within the step.
  std::optional<path_entry> entry(point const &low, point const &high) const noexcept;
  // When and through which face the path first meets a box: its clearance, `across` on x and y and `up` on z, from
  // outside it; the box itself from within the clearance; nothing from inside the box.
  std::optional<path_entry> meets(solid_box const &box, int64_t across, int64_t up) const noexcept;
};
// Whether a point is strictly inside bounds; one on a face is outside.
bool inside(step_path::point const &position, step_path::point const &low, step_path::point const &high) noexcept;
// Whether a walker going from `before` to `after` steps into a solid box, coming closer than `clearance` to its sides.
// One already that close may walk on beside it or away, but not into it or across a corner; one already in it, as a pilot who has come down
// on shelving is, may walk on, and so out of it.
bool steps_into(std::span<solid_box const> boxes, maths::world_position const &before, maths::world_position const &after, int32_t clearance);

} // namespace corncob::resources
