#pragma once

#include <cstdint>
#include <optional>
#include "tilt.h"

namespace corncob::game {
struct input_state;
struct person_state;
struct walking_keys;
}

namespace corncob::ios {

// The tilt from the centre, steadied, and the sensitivity the player chose for it: shaped into the stick in flight, and
// into a turn and a look up or down on foot, where swivelling the device about the vertical turns the pilot too.
struct tilt_reading {
  tilt_angles deflection{};
  double sensitivity{1};
  bool measured{true};                                                         // False, with no deflection, while a centre is due or
                                                                               // which way the screen is held isn't known: in flight a
                                                                               // centred stick, on foot nothing to walk by.
  double swivelled{0};                                                         // How far the device swivelled since the last reading,
  double swivel{0};                                                            // and how far that turns the pilot, less tremor and
                                                                               // drift: in degrees, positive right.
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

// On foot, the tilt turns the pilot at a rate set by its roll, and as far as the device swivelled, one degree for one at
// any sensitivity, and holds the view at a pitch set by its pitch, rather than moving the pitch at a rate, so that a
// device held level gives a level view however long it is held. The view's pitch is left to the session while the pilot
// tumbles from an ejection, and while the pilot swings under a parachute just opened, as the original's is, until the
// tilt moves the stick. Keys that looked up or down leave the view raised by so many degrees from where the tilt holds it.
void walk_by_tilt(game::input_state &input, tilt_reading const &tilt, game::person_state const &pilot, double raised = 0);

// What turned the pilot in a frame on foot.
struct walking_turned {
  bool by_key{false};
  bool by_tilt{false};
  double swivel{0};                                                            // In degrees, by the device's swivel, positive right.
};

// On foot, the keys held and the tilt together. While a key turns the pilot, and for a moment after, the tilt and the
// swivel don't. A key that looks up or down moves the view on from where it is, and the tilt then holds it from there,
// until the next centre, which LEVEL takes too, levels it again.
class walking_steering {
public:
  // Seconds after a turning key is let go before the tilt turns the pilot again.
  static double constexpr rest{0.5};
  // Steers a frame on foot at now, in seconds, with so many centres taken by then, whether or not the tilt walked meanwhile;
  // without a tilt, by the keys alone. Looking around, as with Ctrl held, the session takes no turn or look from the stick:
  // the keys then do nothing, and of the tilt only a swivel turns the pilot.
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

} // namespace corncob::ios
