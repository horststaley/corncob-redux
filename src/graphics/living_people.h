#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>
#include "graphics/depth_raster.h"
#include "maths/fixed.h"
#include "resources/geometry_bank.h"

namespace corncob::graphics {

// The living people look: ground crew and the pilot on foot drawn as the original's flat figures, cut at the joints like
// paper dolls, that walk, turn and wave.
// Presentation only: every motion comes from what the renderer is shown, never from the simulation.

// The player as the renderer sees them, for the living people look only. Gameplay never reads it.
struct player_presence {
  maths::world_position position{0, 0, 0};                                     // The pilot's eye, or the aircraft.
  bool on_foot{false};
  bool walking{false};                                                         // A walking control is held.
  bool standing{true};
  bool parachute{false};
  int16_t climb{0};                                                            // The pilot's vertical velocity.
  int16_t swing{0};                                                            // The parachute's swing, as a pitch angle.
};

// One limb's segments, from a joint in the figure's own axes: x forward, y left, z up, in model units (two centimetres).
struct limb_pose {
  view_point upper{0, 0, -1};                                                  // Unit direction of the upper segment.
  view_point lower{0, 0, -1};                                                  // Unit direction of the lower segment.
};

struct figure_pose {
  std::array<limb_pose, 2> legs;                                               // Left (+y), then right.
  std::array<limb_pose, 2> arms;
  double lean{0};                                                              // Forward tilt about the feet, radians.
  double tilt{0};                                                              // Sideways tilt to the left, radians.
  double head_turn{0};                                                         // The head's turn to the left of the body, radians.
};

// Joint angles in radians, from which poses are built and blended.
struct limb_angles {
  double swing{0};                                                             // Forward from hanging straight down.
  double spread{0};                                                            // Outwards: a quarter turn is level, out to the side.
  double bend{0};                                                              // Elbow raises the forearm, or knee folds the shin back.
};
struct body_angles {
  std::array<limb_angles, 2> legs;
  std::array<limb_angles, 2> arms;
  double lean{0};
  double tilt{0};
  double head_turn{0};
};
body_angles blend(body_angles const &from, body_angles const &to, double weight) noexcept;
figure_pose pose(body_angles const &angles) noexcept;

// The ground crew's authored poses: arms out, and the gesture with its raised forearm, hand and finger.
body_angles crew_standing() noexcept;
body_angles crew_gesture() noexcept;
// Both forearms raised and lowered to wave an aircraft in; phase in turns.
body_angles crew_waving(double phase) noexcept;
// Slight seeded sway and weight shifts on top of a pose; timer in fast ticks, seed per person.
body_angles idle(body_angles const &base, uint16_t timer, uint32_t seed) noexcept;
// The pilot on foot: a stride at `phase` turns with `amplitude` from standing (0) to a full stride (1); the arms stay out
// as the original's, see-sawing against the legs.
body_angles walking(double phase, double amplitude) noexcept;
// Off the ground: tucked while rising from a jump, spread while falling, holding the risers under a parachute.
body_angles airborne(int16_t climb, bool parachute) noexcept;

// The distance a full stride, two steps, carries the pilot, in model units: feet stay planted.
double stride_length() noexcept;

struct figure_colours {
  resources::colour_reference shirt;
  resources::colour_reference trousers;
  bool face{true};                                                             // The pilot's head, seen from behind, has none.
};

// Flat shapes in the figure's world-aligned axes: x and y turned to the figure's heading, z up, model units.
struct figure_panel {
  std::array<view_point, 4> corners;                                           // A gore's tip repeats its last corner.
  resources::colour_reference colour;
};
struct figure_disc {
  view_point centre;
  double diameter;
  resources::colour_reference colour;
};
struct figure_stroke {
  view_point from;
  view_point to;
  resources::colour_reference colour;
  bool on_head{false};                                                         // Drawn at the head's depth, as the mouth.
  bool on_body{false};                                                         // Lies on a panel, as the belt.
};
struct figure_shapes {
  std::vector<figure_panel> panels;                                            // Seen from both sides: the body's pieces, then any canopy.
  figure_disc head;                                                            // Facing the eye, as the original's.
  std::vector<figure_disc> marks;                                              // The eyes, drawn at the head's depth.
  std::vector<figure_stroke> strokes;
};

// The figure standing at the origin facing `heading` radians from world x towards world y; its face shows from both sides.
figure_shapes build_figure(figure_pose const &pose, double heading, figure_colours const &colours, std::optional<double> canopy_swing = std::nullopt);

// How far a crew member turns towards the player, gestures, and waves, from 0 to 1, and the heading to turn to.
struct crew_attention {
  double turn{0};
  double gesture{0};
  double wave{0};
  double heading{0};                                                           // Radians, towards the player.
};
crew_attention notice(maths::world_position const &crew, player_presence const &player, bool near_runway) noexcept;

// Turns from `from` towards `to` by `weight`, the short way round; radians.
double turn_towards(double from, double to, double weight) noexcept;

// A crew member's heading as last drawn, carried from frame to frame by the renderer, so that they turn smoothly and
// never faster than a person can.
struct crew_turn {
  double heading{0};
  uint16_t timer{0};
  // Turns by `timer` from where it was drawn: towards `bearing` as far as `attention` draws it, and back towards `rest`
  // as far as the rest, each the short way for a figure that shows the same face on both sides, easing in and at most
  // half a turn a second; returns the heading to draw.
  double follow(double rest, double bearing, double attention, uint16_t timer) noexcept;
};

// The pilot's stride, carried from frame to frame by the renderer: it advances with the distance actually walked.
struct stride_state {
  std::optional<maths::world_position> last;
  double phase{0.25};
  double amplitude{0};
  uint16_t timer{0};
  // Follow the pilot to `position` at `timer`; walking and standing are as the presence says.
  void advance(maths::world_position const &position, double heading, bool walking, uint16_t timer) noexcept;
  void reset() noexcept {last.reset();}
};

} // namespace corncob::graphics
