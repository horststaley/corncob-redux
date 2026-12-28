#pragma once

#include <vector>
#include "graphics/depth_raster.h"
#include "maths/fixed.h"
#include "resources/world_scenery.h"

namespace corncob::graphics {

// Snow falling round the eye, in a world whose scenery has it. Each flake has its own place, fall and size by a hash of
// its number alone, and stands in the world at a time, so that an eye moving through the snow passes it at the eye's own
// speed. Three boxes of flakes, each centred on the eye and repeating through the world, make it denser near the eye.
struct snowflake {
  view_point offset;                                                           // from the eye, in model units along the world's axes
  double diameter;                                                             // model units
};
// The flakes round `eye`, `seconds` into the session: none below the ground, over the snow's top, under a shelter or
// within `clear` world units of the eye.
std::vector<snowflake> falling_snow(resources::snowfall const &snow, maths::world_position const &eye, double seconds, double clear);

} // namespace corncob::graphics
