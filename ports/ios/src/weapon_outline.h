#pragma once

#include <vector>

namespace corncob::ios {

enum class weapon_drawing {
  guns,
  missile,
  cannon,
  bomb,
  // The pilot's actions, but for the pistol's, which is the guns'.
  jump,
  drop,
  charge,
  blast,
  // FAST's, in flight and on foot.
  fast,
};

// A step of a button's drawing, each point in the button's sides from the drawing's middle, across and down.
struct outline_step {
  enum class kind {
    move,
    line,
    quadratic,                                                                 // By a control point, to its end.
    cubic,                                                                     // By two.
    circle,                                                                    // About the first point, its radius the second's x.
  };
  struct point {
    double x;
    double y;
  };
  kind what;
  point points[3];                                                             // Its end last of those it has.
};

// The weapon's drawing, in the upper two thirds of its round button: the guns' sight as lines, the others as shapes to fill.
std::vector<outline_step> weapon_outline(weapon_drawing drawing);
// The drawing's middle, in the button's sides from its top left.
outline_step::point constexpr outline_middle{0.5, 0.4};

} // namespace corncob::ios
