#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include "flight_controls.h"
#include "tilt.h"

namespace corncob::game {
struct input_state;
struct person_state;
struct walking_keys;
}

namespace corncob::ios {

// The tilt from the centre, steadied, and the sensitivity the player chose for it: shaped into the stick in flight, and
// into a turn and a look up or down on foot.
struct tilt_reading {
  tilt_angles deflection{};
  double sensitivity{1};
  bool measured{true};                                                         // False, with no deflection, while a centre is due or
                                                                               // which way the screen is held isn't known: in flight a
                                                                               // centred stick, on foot nothing to walk by.
  tilt_walk_tilt walk{};                                                       // On foot, the tilt to a side that turns the pilot.
  double swung{0};                                                             // How far the device swung about the vertical since
                                                                               // the last reading, in degrees, positive clockwise from above,
  double kept{0};                                                              // and how much of its swings strengthens a lean still.
  // On foot the view's own middle: the pitch from the centre at which it is level, once the hold has settled after a new
  // centre. Until then the tilt holds the view level, whatever the pitch.
  double middle{0};
  bool looks{true};
};

// The degrees the device is held forward or back of the view's middle that look nowhere, on foot.
double constexpr look_zone{5.0};
// Where the tilt holds the view, in degrees, positive up: no further than the session lets the pilot look.
double look_by_tilt(tilt_reading const &tilt);

// The furthest the session lets the pilot look up or down, in its angle's units.
int constexpr walking_look_limit{16'000};

// The stick's roll that turns the pilot at degrees a second, positive right: the session turns by it each of its steps.
int16_t walking_turn(double degrees_per_second);

// The pilot's pitch, in the session's units, positive looking down as the session has it, for the view to look up by
// degrees: within the session's limits.
int walking_pitch(double degrees_up);

// The session's strafe, positive left, for the pad's stick pushed to a side or the keys held.
int16_t walking_strafe(bool left, bool right);

// Whether the pilot has something to drop through: what they are on, at least a metre up, and then for as long as they go on
// dropping, also once they are on the ground. The session lifts a pilot under a low platform back onto it as soon as they no
// longer drop, so DROP's button has to stay under the finger. before is whether they had in the frame before.
bool can_drop_through(game::person_state const &pilot, bool before, bool dropping) noexcept;

// On foot, the tilt to a side turns the pilot at a rate for as long as it is held, and the tilt forward or back holds the
// view at a pitch set by its pitch, rather than moving the pitch at a rate, so that a
// device held level gives a level view however long it is held. The view's pitch is left to the session while the pilot
// tumbles from an ejection, and while the pilot swings under a parachute just opened, as the original's is, until the
// tilt moves the stick. Keys that looked up or down leave the view raised by so many degrees from where the tilt holds it.
void walk_by_tilt(game::input_state &input, tilt_reading const &tilt, game::person_state const &pilot, double raised = 0);

// What turned the pilot in a frame on foot: a key, a finger's drag, the tilt, or several; and how fast the tilt did by the
// device's lean alone, and by what its swing about the vertical added, in degrees a second, positive right.
struct walking_turned {
  bool by_key{false};
  bool by_tilt{false};
  double by_lean{0};
  double by_swing{0};
  view_drag dragged{};                                                         // How far a finger turned the view, in degrees.
  view_drag heeded{};                                                          // What it asked for, but for what keys go before: a look key before
                                                                               // its look up or down, and Ctrl before all of it.
};

// What fingers ask of the view in a frame: how far to turn it, whether one drags it still, and, as a number that has grown since the
// frame before, that LEVEL was pressed.
struct walking_drag {
  view_drag by{};
  bool held{false};
  unsigned int levels{0};
};

// What the steering below remembers from frame to frame.
struct walking_memory {
  std::optional<double> key_turned;                                            // When a turning key was last held.
  // While a look key is held, where the tilt then held the view, in degrees, or without a tilt the pilot's pitch before it.
  std::optional<double> looked_from;
  std::optional<int> looked_at;
  bool unheld{true};                                                           // Whether the tilt is yet to hold the view, as after a centre or a tumble,
  bool moved{false};                                                           // whether keys or a finger have moved the view while no tilt held it,
  double raised{0};                                                            // and the degrees they left it raised by, from where a tilt holds it.
  unsigned int centre{0};                                                      // The centres taken when those were last so.
  struct by_finger {
    bool looked{false};                                                        // Whether a finger has looked up or down since LEVEL,
    std::optional<unsigned int> levels{};                                      // pressed so often by then, none before the first frame.
  };
  by_finger finger;
};

// On foot, the keys held, a finger's drag and the tilt together. The drag turns the pilot by as much as it asks, besides what the
// tilt turns them. Up and down it moves the view on from where it is; the tilt holds still for as long as the finger drags,
// and from then on adds only its change since. While a key turns the pilot, and for a moment after, the tilt
// doesn't. A key that looks up or down moves the view on from where it is, and the tilt then holds it from there,
// until the next centre, or LEVEL, levels it again. Where no tilt is to hold the view, LEVEL levels one that a finger looked up or
// down, and leaves one that only keys or a stick moved.
class walking_steering : walking_memory {
public:
  // Seconds after a turning key is let go before the tilt turns the pilot again.
  static double constexpr rest{0.5};
  // Steers a frame on foot at now, in seconds, with so many centres but LEVEL's taken by then, whether or not the tilt walked
  // meanwhile; without a tilt, or by one not measured in this frame, by the keys alone. Looking around, as with Ctrl held, the
  // session takes no turn or look from the stick: the keys then do nothing, and the tilt turns nothing.
  walking_turned steer(game::input_state &input, game::walking_keys const &keys, std::optional<tilt_reading> const &reading, unsigned int centres, game::person_state const &pilot, double now,
                       bool looking_around = false, walking_drag const &drag = {});
  // After the session's frame by that input: of what steer returned, what turned the pilot in the seconds it took, walking
  // freely or captured by a vehicle throughout. In no time, as while paused, nothing did, and the steering forgets the frame:
  // LEVEL, for one, is yet to level the view.
  walking_turned took(walking_turned const &asked, double seconds, bool freely) noexcept;

private:
  walking_memory before;                                                       // As it was before this frame.
  bool holding{false};                                                         // Whether the tilt holds the view in this frame.
};

// When to show the line that says how to turn on foot: on each walk until a few have counted, or until the player has
// turned by either of its ways.
class walking_hint {
public:
  static unsigned int constexpr walks{5};                                      // How many walks count, after which it shows no more,
  static double constexpr counts{2.0};                                         // the seconds on foot after which one counts, as some end at once,
  static double constexpr enough{15.0};                                        // and the degrees, by a finger or the tilt, that end it.

private:
  unsigned int seen;                                                           // The walks that have counted, all of them once it was learnt.
  bool walking{false};
  double walked{0};                                                            // The seconds of this walk, up to those that count it.
  double dragged{0};
  double tilted{0};

public:
  explicit walking_hint(unsigned int walks_seen) : seen{walks_seen} {}
  // A frame on foot that took seconds, none while paused, a walk's first or a later one, and the degrees a finger moved
  // the view and the tilt turned it in that. Whether the number of walks to keep changed, or the hint has just been learnt.
  bool frame(double seconds, bool begins, double by_drag, double by_tilt);
  bool shows() const {return walking;}
  unsigned int walks_seen() const {return seen;}
};

// The session's turn lines: one each time the tilt starts or stops turning the pilot, or turns them to the other side, so that
// a turn nobody meant shows between the walk lines of two seconds.
class walking_turn_notes {
public:
  // Seconds between two lines at least: of what changes sooner, only what is still so by then is told, then.
  static double constexpr apart{0.25};
  // A frame on foot at now, in seconds, in which the tilt turned the pilot at degrees a second, positive right.
  std::optional<std::string> frame(double now, double degrees_per_second, tilt_reading const &tilt);

private:
  int side{0};                                                                 // As last told: 1 right, -1 left, 0 not turning;
  std::optional<double> told;                                                  // when,
  double fastest{0};                                                           // and how fast at most the tilt turned the pilot in that turn.
  int turning{0};                                                              // The side in the last frame, whether or not told yet,
  double reached{0};                                                           // and how fast at most since it began.
};

} // namespace corncob::ios
