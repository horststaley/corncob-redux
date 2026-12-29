#pragma once

#include <vector>
#include "touch_game.h"

namespace corncob::ios {

// A game controller's sticks and buttons, by what they do here, as the system reads them now.
struct controller_state {
  float stick_x{0};                                                            // The left stick, -1 to 1: right,
  float stick_y{0};                                                            // and down.
  float rudder{0};                                                             // The right stick's x.
  bool throttle_up{false};                                                     // The triggers, right
  bool throttle_down{false};                                                   // and left.
  bool a{false};
  bool b{false};
  bool x{false};
  bool y{false};
  bool menu{false};
  bool up{false};                                                              // The D-pad.
  bool down{false};
  bool left{false};
  bool right{false};
};

// The controller as the player's hands: its left stick flies, its right stick's x steers on the ground and yaws, the
// triggers work the throttle; A fires, B launches a missile, X brakes, Y changes the view and Menu opens the menu. In the
// menus, the D-pad, A and B work the arrows, OK and Back.
class controller {
private:
  controller_state was;                                                        // As last seen, to act on each press once.
  // A and B, pressed in the menus and still held: not the guns or a missile until let go.
  bool accept_held_over{false};
  bool back_held_over{false};

public:
  // What a frame's presses do at once, besides what is held.
  struct presses {
    std::vector<int> keys;                                                     // GLFW codes, in order.
    bool view{false};                                                          // The view changes.
  };
  presses work(controller_state const &now, bool flying, hands &held);
};

} // namespace corncob::ios
