#pragma once

#include <span>
#include <vector>
#include "graphics/depth_raster.h"
#include "maths/fixed.h"
#include "resources/world_scenery.h"

namespace corncob::graphics {

// A world's screens as one eye sees them: boxes of its scenery that nothing can be seen through, so that a piece wholly
// behind them is left out before it is drawn. That changes no picture: what they hide, the depth buffer hides too.
class screened_view {
public:
  struct box {
    view_point low;                                                            // from the eye, in model units along the world's axes
    view_point high;
  };

private:
  std::vector<box> screens;
  double spread;

public:
  // `spread` is how far past a shape's edges it may draw, a smooth edge's fringe or a stroke's width, for each unit of
  // its distance. A screen that the eye is in, or all but touches, hides nothing.
  screened_view(std::span<resources::solid_box const> standing, maths::world_position const &eye, double spread);
  // Whether everything drawn within this box is behind the screens: each part of it behind one of them.
  bool hides(box const &extent) const;
};

} // namespace corncob::graphics
