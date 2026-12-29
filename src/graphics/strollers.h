#pragma once

#include <cstddef>
#include "maths/fixed.h"
#include "resources/world_scenery.h"

namespace corncob::graphics {

// Where a stroller is, which way it faces and which of its frames it shows, `clock` seconds into the session: by the
// stroller and the clock alone, so that a flight played again shows the same. The properties it keeps are
// strollers.* in aristotle-spec.md; they hold for any stroller the scenery's reader takes and any clock from zero up.
// The hundredths of a unit there are world units, the least that a position can differ by.
struct stroll_moment {
  maths::world_position position{0, 0, 0};
  maths::angle heading{0};
  size_t frame{0};                                                             // an index into the stroller's frames
};
stroll_moment stroll(resources::scenery_stroller const &stroller, double clock);

} // namespace corncob::graphics
