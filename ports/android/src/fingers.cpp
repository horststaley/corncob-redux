#include "fingers.h"
#include <utility>

namespace corncob::android {

namespace {

ios::pad::finger_id number(int const which) {
  return static_cast<ios::pad::finger_id>(which);
}

} // anonymous namespace

void fingers::cancel(int const which, double const at, double const now) {
  if(on_pad.erase(which) != 0) pad.cancel(number(which), at, now);
  if(on_menus.erase(which) != 0) app.cancel(number(which));
}

void fingers::down(int const which, double const x, double const y, double const at, double const now) {
  // One whose end never came.
  cancel(which, at, now);
  if(pad.takes(x, y)) {
    on_pad.insert(which);
    pad.touch(number(which), x, y, at, now);
  } else {
    on_menus.insert(which);
    app.touch(number(which), x, y, at);
  }
}

void fingers::move(int const which, double const x, double const y, double const at, double const now) {
  if(on_pad.contains(which)) pad.move(number(which), x, y, at, now);
  if(on_menus.contains(which)) app.move(number(which), x, y);
}

void fingers::lift(int const which, double const x, double const y, double const at, double const now) {
  // Android tells of each finger that lifts in an event of its own.
  if(on_pad.erase(which) != 0 && pad.lift(number(which), x, y, at, now)) pad.toggle_more(now);
  if(on_menus.erase(which) != 0) app.lift(number(which), x, y, at);
}

void fingers::cancel(double const at, double const now) {
  for(int const which : std::exchange(on_pad, {})) pad.cancel(number(which), at, now);
  for(int const which : std::exchange(on_menus, {})) app.cancel(number(which));
}

} // namespace corncob::android
