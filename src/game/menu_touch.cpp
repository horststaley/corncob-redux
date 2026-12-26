#include "menu_touch.h"
#include <utility>

namespace corncob::game {

menu_touch::menu_touch(front_end &front) :
  front{front} {
}

void menu_touch::follow(double const now) {
  /// Every page settles before it takes a tap, as one meant for the page before may still be on its way
  if(auto const page{front.current_page()}; page != shown) {
    pointer.opened(now, shown == interface_page::flight ? menu_pointer::settling_after_flight : menu_pointer::settling);
    shown = page;
    scrolled = 0;
  } else if(front.acts() != acts) {
    pointer.cancel();                                                          // What is held was on what a key has since changed.
  }
  acts = front.acts();
}

void menu_touch::frame(double const now) {
  follow(now);
}

void menu_touch::press(render::frame_point const at, double const now) {
  follow(now);
  if(shown == interface_page::flight) return;
  pointer.press(at.x, at.y, now);
}

void menu_touch::move(render::frame_point const at, double const now) {
  follow(now);
  scrolled += front.drag(pointer.move(at.x, at.y));
  acts = front.acts();
}

std::optional<menu_gesture> menu_touch::release(render::frame_point const at, double const now) {
  move(at, now);
  menu_gesture gesture{.page{*shown}, .item{}, .rows{std::exchange(scrolled, 0)}};
  if(!pointer.release(at.x, at.y)) return gesture.rows == 0 ? std::nullopt : std::optional{gesture};
  gesture.item = front.tap(at.x, at.y).value_or("none");
  return gesture;
}

void menu_touch::cancel() {
  pointer.cancel();
  scrolled = 0;
}

void menu_touch::unseen() {
  /// Whatever shows next settles as a page after flight does
  cancel();
  shown = interface_page::flight;
}

} // namespace corncob::game
