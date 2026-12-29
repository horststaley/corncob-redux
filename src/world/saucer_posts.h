#pragma once

#include "world.h"

namespace corncob::world {

// Puts a saved world's objective saucers back at their posts for the next flight, asleep and whole: as many as are left take
// the first posts of the world's own, `original`'s. A save from before the world had them is given them all, once. Changes
// nothing in a world whose saucers have no posts.
void settle_saucers(theatre &saved, theatre const &original);

} // namespace corncob::world
