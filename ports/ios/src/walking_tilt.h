#pragma once

#include <cstdint>
#include "tilt.h"

namespace corncob::game {
struct input_state;
struct person_state;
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
// tilt moves the stick.
void walk_by_tilt(game::input_state &input, tilt_reading const &tilt, game::person_state const &pilot);

} // namespace corncob::ios
