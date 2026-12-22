#pragma once

#include <optional>
#include "tilt.h"

namespace corncob::ios {

// A screen mounted a whole number of quarter turns from the device's own axes, in which Core Motion measures gravity, as
// the iPhone Duo's inner screen is from the phone's body: unfolded, the game's landscape is the body held upright.

// Gravity in the device's axes as it is in those of a screen mounted quarters quarter turns anticlockwise from them, any
// whole number, seen from in front of the screen.
tilt_vec3 screen_gravity(tilt_vec3 gravity, int quarters);

// The quarter turns, 0 to 3, of the screen held as on recentring, in landscape and upright enough that gravity runs
// towards its foot. A screen that can't be turned, as every screen but a foldable's inner one is, has none: gravity alone
// can't tell a turned screen from one rolled on its side, as by a player lying down. One that can, has those that put
// gravity nearest its foot, and none to tell when gravity lies within 25 degrees of its face or isn't usable.
std::optional<int> screen_quarters(tilt_vec3 gravity, tilt_orientation orientation, bool turnable);

} // namespace corncob::ios
