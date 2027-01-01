#include "controller.h"
#include "platform/key_codes.h"

namespace corncob::ios {

namespace keys = platform::key;

controller::presses controller::work(controller_state const &now, bool const flying, hands &held) {
  auto pressed{[&](bool controller_state::*const button){return now.*button && !(was.*button);}};
  presses made;
  auto press{[&](bool controller_state::*const button, int const key){
    if(pressed(button)) made.keys.push_back(key);
  }};
  accept_held_over = accept_held_over && now.a;
  back_held_over = back_held_over && now.b;
  held.controller = true;
  if(flying) {
    held.stick_x = now.stick_x;
    held.stick_y = now.stick_y;
    held.rudder = now.rudder;
    held.throttle_up = held.throttle_up || now.throttle_up;
    held.throttle_down = held.throttle_down || now.throttle_down;
    held.gun = held.gun || (now.a && !accept_held_over);
    held.missile = held.missile || (now.b && !back_held_over);
    held.brakes = held.brakes || now.x;
    press(&controller_state::menu, keys::escape);
    made.view = pressed(&controller_state::y);
  } else {
    press(&controller_state::up, keys::up);
    press(&controller_state::down, keys::down);
    press(&controller_state::left, keys::left);
    press(&controller_state::right, keys::right);
    press(&controller_state::a, keys::enter);
    if(pressed(&controller_state::b) || pressed(&controller_state::menu)) made.keys.push_back(keys::escape);
    // Held in the menus, however they came to be held.
    accept_held_over = now.a;
    back_held_over = now.b;
  }
  was = now;
  return made;
}

} // namespace corncob::ios
