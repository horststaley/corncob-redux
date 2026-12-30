#include "menu_touch.h"
#include <algorithm>
#include <utility>

namespace corncob::game {

menu_touch::menu_touch(front_end &front) :
  front{front} {
}

menu_touch::view menu_touch::current() const {
  return {.page{front.current_page()}, .part{front.current_part()}};
}

bool menu_touch::follow() {
  /// What is held was on what a key, or another page, has since changed
  bool const same{seen()};
  if(!same) {
    cancel();
  } else if(front.acts() != acts) {
    pointer.cancel();
  }
  acts = front.acts();
  return same;
}

bool menu_touch::seen() const {
  return shown == current();
}

void menu_touch::frame(double const now) {
  /// Every page settles before it takes a tap, as one meant for the page before may still be on its way. A flight's outcome,
  /// however the flight ended, and the report after it settle as long as what follows a flight does; so does a question about
  /// what can't be undone, whose answer may stand where a slow double tap led to it
  seen_at = now;
  if(follow()) return;
  bool const flown{front.current_page() == interface_page::outcome || (shown && (shown->page == interface_page::flight || shown->page == interface_page::outcome))};
  pointer.opened(now, flown || front.asks_to_end() ? menu_pointer::settling_longer : menu_pointer::settling);
  shown = current();
}

void menu_touch::press(render::frame_point const at, double const now) {
  pressed_at = now;
  if(follow() && shown->page != interface_page::flight) pointer.press(at.x, at.y, now, front.drag_row());
}

void menu_touch::move(render::frame_point const at) {
  /// A drag from a mission's buttons goes on in the list beside them, seen along with them
  bool const same{follow()};
  scrolled += front.drag(pointer.move(at.x, at.y));
  if(same) shown = current();
  acts = front.acts();
}

std::optional<menu_gesture> menu_touch::release(render::frame_point const at, double const now) {
  move(at);
  menu_gesture gesture{.page{front.current_page()}, .item{}, .rows{std::exchange(scrolled, 0)}};
  if(!pointer.release(at.x, at.y)) return gesture.rows == 0 ? std::nullopt : std::optional{gesture};
  gesture.item = front.tap(at.x, at.y, std::max(seen_at, now) - pressed_at).value_or("none");
  return gesture;
}

void menu_touch::cancel() {
  pointer.cancel();
  scrolled = 0;
}

void menu_touch::unseen() {
  /// Whatever shows next settles as a page after flight does
  cancel();
  shown = view{.page{interface_page::flight}};
}

void menu_touch::resized() {
  if(shown) unseen();
}

} // namespace corncob::game
