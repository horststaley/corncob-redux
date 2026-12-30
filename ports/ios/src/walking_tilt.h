#pragma once

#include <cstdint>
#include <optional>
#include <string>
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
};

// The furthest the session lets the pilot look up or down, in its angle's units.
int constexpr walking_look_limit{16'000};

// The stick's roll that turns the pilot at degrees a second, positive right: the session turns by it each of its steps.
int16_t walking_turn(double degrees_per_second);

// The pilot's pitch, in the session's units, positive looking down as the session has it, for the view to look up by
// degrees: within the session's limits.
int walking_pitch(double degrees_up);

// The session's strafe, positive left, for the pad's two strafe buttons or their keys held.
int16_t walking_strafe(bool left, bool right);

// On foot, the tilt to a side turns the pilot at a rate for as long as it is held, and the tilt forward or back holds the
// view at a pitch set by its pitch, rather than moving the pitch at a rate, so that a
// device held level gives a level view however long it is held. The view's pitch is left to the session while the pilot
// tumbles from an ejection, and while the pilot swings under a parachute just opened, as the original's is, until the
// tilt moves the stick. Keys that looked up or down leave the view raised by so many degrees from where the tilt holds it.
void walk_by_tilt(game::input_state &input, tilt_reading const &tilt, game::person_state const &pilot, double raised = 0);

// What turned the pilot in a frame on foot: a key, the tilt, or both; and how fast the tilt did by the device's lean alone, and
// by what its swing about the vertical added, in degrees a second, positive right.
struct walking_turned {
  bool by_key{false};
  bool by_tilt{false};
  double by_lean{0};
  double by_swing{0};
};

// On foot, the keys held and the tilt together. While a key turns the pilot, and for a moment after, the tilt
// doesn't. A key that looks up or down moves the view on from where it is, and the tilt then holds it from there,
// until the next centre, which LEVEL takes too, levels it again.
class walking_steering {
public:
  // Seconds after a turning key is let go before the tilt turns the pilot again.
  static double constexpr rest{0.5};
  // Steers a frame on foot at now, in seconds, with so many centres taken by then, whether or not the tilt walked meanwhile;
  // without a tilt, by the keys alone. Looking around, as with Ctrl held, the session takes no turn or look from the stick:
  // the keys then do nothing, and the tilt turns nothing.
  walking_turned steer(game::input_state &input, game::walking_keys const &keys, std::optional<tilt_reading> const &tilt, unsigned int centres, game::person_state const &pilot, double now,
                       bool looking_around = false);
  // After the session's frame by that input: of what steer returned, what turned the pilot in the seconds it took, walking
  // freely or captured by a vehicle throughout. In no time, as while paused, nothing did, and LEVEL is yet to level the view.
  walking_turned took(walking_turned const &asked, double seconds, bool freely) noexcept;

private:
  std::optional<double> key_turned;                                            // When a turning key was last held.
  // While a look key is held, where the tilt then held the view, in degrees, or without a tilt the pilot's pitch before it.
  std::optional<double> looked_from;
  std::optional<int> looked_at;
  bool unheld{true};                                                           // Whether the tilt is yet to hold the view, as after a centre or a tumble,
  bool holding{false};                                                         // and whether it does in this frame.
  bool moved{false};                                                           // Whether keys have moved the view while no tilt held it,
  double raised{0};                                                            // and the degrees they left it raised by, from where a tilt holds it.
  unsigned int centre{0};                                                      // The centres taken when those were last so.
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
