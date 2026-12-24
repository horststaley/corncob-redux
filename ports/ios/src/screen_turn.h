#pragma once

#include "tilt.h"

namespace corncob::ios {

// A screen mounted a whole number of quarter turns from the device's own axes, in which Core Motion measures gravity, as
// the iPhone Duo's inner screen is from the phone's body: unfolded, the game's landscape is the body held upright.

// Gravity in the device's axes as it is in those of a screen mounted quarters quarter turns anticlockwise from them, any
// whole number, seen from in front of the screen.
tilt_vec3 screen_gravity(tilt_vec3 gravity, int quarters);

// The quarter turns the unfolded iPhone Duo's inner screen is mounted at: a fact of the device, and not found from gravity,
// which can't tell a turned screen from a player who lies on their side, or lies back and banks hard. Every other screen
// has none.
int constexpr duo_quarters{3};

} // namespace corncob::ios
