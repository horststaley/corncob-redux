#pragma once

#include <cstdint>
#include <optional>
#include "flight_controls.h"

namespace corncob::game {
struct input_state;
struct person_state;
struct walking_keys;
}

namespace corncob::ios {

// The furthest the session lets the pilot look up or down, in its angle's units.
int constexpr walking_look_limit{16'000};

// The session's strafe, positive left, for the pad's stick pushed to a side or the keys held.
int16_t walking_strafe(bool left, bool right);

// Whether the pilot has something to drop through: what they are on, at least a metre up, and then for as long as they go on
// dropping, also once they are on the ground. The session lifts a pilot under a low platform back onto it as soon as they no
// longer drop, so DROP's button has to stay under the finger. before is whether they had in the frame before.
bool can_drop_through(game::person_state const &pilot, bool before, bool dropping) noexcept;

// What turned the pilot in a frame on foot: a key, or a finger's drag.
struct walking_turned {
  bool by_key{false};
  view_drag dragged{};                                                         // How far a finger turned the view, in degrees.
  view_drag heeded{};                                                          // What it asked for, but for what keys go before: a look key before
                                                                               // its look up or down, and Ctrl before all of it.
};

// What fingers ask of the view in a frame: how far to turn it, and, as a number that has grown since the frame before, that
// LEVEL was pressed.
struct walking_drag {
  view_drag by{};
  unsigned int levels{0};
};

// What the steering below remembers from frame to frame.
struct walking_memory {
  bool to_level{false};                                                        // Whether the view is still to be levelled after stepping out,
  bool looked{false};                                                          // whether a finger has looked up or down since LEVEL,
  std::optional<unsigned int> levels{};                                        // pressed so often by then, none before the first frame.
};

// On foot, the keys held and a finger's drag together; how the device is held does nothing. The drag turns the pilot by as much
// as it asks, and moves the view up or down from where it is. LEVEL levels a view that a finger looked up or down, and leaves
// one that only keys or a stick moved.
class walking_steering : walking_memory {
public:
  walking_steering() = default;
  // A walk begun out of an aircraft, whose attitude the session gives the pilot. Flown by tilt, the view is levelled, once the
  // pilot no longer tumbles or swings: the device is held as it was to fly, and no stick is about to look back.
  explicit walking_steering(bool const flown_by_tilt) : walking_memory{.to_level{flown_by_tilt}} {}
  // Steers a frame on foot. Looking around, as with Ctrl held, the session takes no turn or look from the stick: the keys and
  // the drag then do nothing.
  walking_turned steer(game::input_state &input, game::walking_keys const &keys, game::person_state const &pilot, bool looking_around = false, walking_drag const &drag = {});
  // After the session's frame by that input: of what steer returned, what turned the pilot in the seconds it took, walking
  // freely or captured by a vehicle throughout. In no time, as while paused, nothing did, and the steering forgets the frame:
  // LEVEL, for one, is yet to level the view.
  walking_turned took(walking_turned const &asked, double seconds, bool freely) noexcept;

private:
  walking_memory before;                                                       // As it was before this frame.
};

// When to show the line that says how to turn on foot: on each walk until a few have counted, or until the player has
// turned by it.
class walking_hint {
public:
  static unsigned int constexpr walks{5};                                      // How many walks count, after which it shows no more,
  static double constexpr counts{2.0};                                         // the seconds on foot after which one counts, as some end at once,
  static double constexpr enough{15.0};                                        // and the degrees by a finger that end it.

private:
  unsigned int seen;                                                           // The walks that have counted, all of them once it was learnt.
  bool walking{false};
  double walked{0};                                                            // The seconds of this walk, up to those that count it.
  double dragged{0};

public:
  explicit walking_hint(unsigned int walks_seen) : seen{walks_seen} {}
  // A frame on foot that took seconds, none while paused, a walk's first or a later one, and the degrees a finger moved
  // the view in that. Whether the number of walks to keep changed, or the hint has just been learnt.
  bool frame(double seconds, bool begins, double by_drag);
  bool shows() const {return walking;}
  unsigned int walks_seen() const {return seen;}
};

} // namespace corncob::ios
