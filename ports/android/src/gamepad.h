#pragma once

#include <optional>
#include "controller.h"

namespace corncob::android {

// A game controller, or all there are as one, from Android's events: a button as it goes down and up, by its key code, and
// the sticks, triggers and D-pad together as any of them moves.
class gamepad {
public:
  struct axes {
    float x{0};                                                                // The left stick, right
    float y{0};                                                                // and down.
    float z{0};                                                                // The right stick's x.
    float left_trigger{0};                                                     // 0 to 1.
    float right_trigger{0};
    float hat_x{0};                                                            // The D-pad, where it is an axis: -1, 0 or 1.
    float hat_y{0};
  };
  // How far a stick may rest from its middle, and a trigger from its start, for it to be there still.
  static float constexpr slack{0.12F};

private:
  int connected{0};
  ios::controller_state buttons;                                               // The buttons alone, as they were last pressed.
  axes moved;

public:
  // How many are connected. As one goes, nothing stays held: what it held can't be told from another's, and its releases
  // never come.
  void connect(int count);
  // Whether it is a controller's button, which the app then keeps from Android: an unanswered B is taken for Back.
  bool button(int code, bool down);
  // The same, with nothing pressed or let go.
  static bool has(int const code) {return gamepad{}.button(code, false);}
  void move(axes const &now);
  // As the app is left: the releases may never come.
  void let_go();
  std::optional<ios::controller_state> state() const;
};

} // namespace corncob::android
