#pragma once

#include <optional>
#include "world.h"

namespace corncob::world {

// A fork world's errands: missions on foot, each won by itself, in any order. What stands for them is among the world's
// objects: its presents are its survey markers and its parked saucer its one plain saucer, which that world has no others
// of. Which are done is in its second tile's storage byte, a bit for each, which nothing else reads and every save keeps.
// A world whose errands aren't set has none, and nothing here finds or changes anything in it.

bool errand_done(theatre const &theatre, errand which) noexcept;
unsigned int errands_left(theatre const &theatre) noexcept;
// Marks an errand done, for good, and takes what is left of it out of the world.
void finish_errand(theatre &theatre, errand which) noexcept;

// The errand an object stands for; none for every other object.
errand errand_of(theatre const &theatre, placed_object const &object) noexcept;

unsigned int presents_left(theatre const &theatre) noexcept;
// The present nearest to a place, by its index; the first of them if two are as near. None once none is left.
std::optional<unsigned int> nearest_present(theatre const &theatre, maths::world_position const &position) noexcept;
// Picks up the nearest present, if it is within reach of this place.
bool take_present(theatre &theatre, maths::world_position const &position) noexcept;
// Whether a place is at the tree, whatever its height.
bool at_tree(theatre const &theatre, maths::world_position const &position) noexcept;

// The parked saucer's index, while it stands.
std::optional<unsigned int> parked_saucer(theatre const &theatre) noexcept;
// Whether a charge set off at a place bursts the parked saucer.
bool blast_reaches(theatre const &theatre, maths::world_position const &position) noexcept;

// Puts a saved world's errands in order for the next flight: those not done are as they began, as `original` has them,
// and of those done nothing is left. A save from before the world had them is given them all.
void settle_errands(theatre &saved, theatre const &original);

} // namespace corncob::world
