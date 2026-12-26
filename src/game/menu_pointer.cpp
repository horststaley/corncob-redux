#include "menu_pointer.h"
#include <cmath>
#include <utility>

namespace corncob::game {

void menu_pointer::opened(double const now, double const settle) {
  held.reset();
  ready_at = now + settle;
}

void menu_pointer::press(double const x, double const y, double const now, double const row) {
  /// One gesture at a time: a second finger does nothing
  if(!held) held = gesture{.x{x}, .y{y}, .row{row}, .settled{now >= ready_at}};
}

int menu_pointer::move(double const x, double const y) {
  if(!held) return 0;
  held->dragging = held->dragging || std::abs(x - held->x) > slop || std::abs(y - held->y) > slop;
  if(!held->dragging) return 0;
  // Counted from where it began, so that nothing is lost between calls.
  int const rows{static_cast<int>((held->y - y) / held->row)};
  return rows - std::exchange(held->rows, rows);
}

bool menu_pointer::release(double const x, double const y) {
  move(x, y);
  auto const ended{std::exchange(held, std::nullopt)};
  return ended && ended->settled && !ended->dragging;
}

void menu_pointer::cancel() {
  held.reset();
}

} // namespace corncob::game
