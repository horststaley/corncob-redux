#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include "ports/ios/src/menu_settings.h"

namespace {

using namespace corncob::ios;

unsigned int failures{0};

void check(bool const passed, std::string const &what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

void check_guard() {
  /// Made-up touches: when each began and lifted, with the menu up at 100 seconds
  settings_guard guard;
  check(!guard.meant(5.0, 5.1), "a touch before the buttons ever showed changes nothing");
  guard.shown(100.0);
  check(!guard.meant(99.5, 100.4), "a touch held as the page opens changes nothing, however short");
  check(!guard.meant(98.5, 103.0), "nor when it lifts long after");
  check(!guard.meant(98.5, 99.0), "nor does one over before it");
  check(!guard.meant(100.25, 100.5), "a quick second tap after MENU's changes nothing");
  check(!guard.meant(100.9, 101.5), "nor one that lifts once the page has settled");
  check(!guard.meant(104.5, 116.0), "a finger at rest changes nothing");
  check(!guard.meant(103.0, 104.25), "nor one at rest a little over a second");
  check(guard.meant(101.0, 101.1), "a tap as soon as the page has settled counts");
  check(guard.meant(130.0, 130.25), "so does a tap later");
  check(guard.meant(130.0, 131.0), "and a slow one");
  guard.shown(200.0);
  check(!guard.meant(200.5, 200.6), "the page opening again settles again");
  check(guard.meant(202.0, 202.1), "and then takes a tap");
}

void check_steps() {
  tilt_steps steps;
  double now{10.0};
  double sensitivity{0.0};
  for(double const next : {0.5, 0.75, 1.0, 1.5, 2.0}) {
    auto const chosen{steps.tap(sensitivity, now += 0.25)};
    check(chosen == next, "TILT steps up to " + std::to_string(next));
    sensitivity = next;
  }
  check(!steps.tap(2.0, 20.0), "one tap at the highest changes nothing");
  check(!steps.tap(2.0, 24.5), "nor does one long after it");
  check(steps.tap(2.0, 26.0) == 0.0, "a second tap soon after turns tilt off");
  check(!steps.tap(2.0, 27.0), "which the next tap at the highest asks for again");
  check(steps.tap(1.5, 28.0) == 2.0 && !steps.tap(2.0, 29.0), "a step up forgets the tap before it");
  check(steps.tap(1.2, 40.0) == 1.5, "a sensitivity between two steps goes up to the next");
  check(!steps.tap(3.0, 50.0), "one over the highest is taken as the highest");
}

// The part of a screen clear of its notch and corners, in points.
struct screen {
  std::string_view name;
  double left;
  double top;
  double width;
  double height;
};

bool apart(settings_place const &one, settings_place const &other, double const by) {
  return one.left + one.width + by <= other.left || other.left + other.width + by <= one.left || one.top + one.height + by <= other.top || other.top + other.height + by <= one.top;
}

void check_places() {
  /// On each kind of screen, clear of each other, of MENU's place in play, of the arrows and of the menu's title and choices
  for(screen const &area : {screen{"iPhone", 62, 0, 750, 381}, {"iPhone Duo", 0, 0, 594, 432}, {"unfolded iPhone Duo", 0, 0, 951, 635}, {"iPad", 0, 24, 1210, 790},
                            {"small iPhone", 47, 0, 750, 369}, {"smallest iPhone", 0, 0, 667, 375}}) {
    std::string const on{" on the " + std::string{area.name}};
    double const size{std::clamp(area.height / 6.0, 44.0, 76.0)};              // As the pad's buttons are.
    double const gap{size * 0.2};
    double const right{area.left + area.width};
    double const foot{area.top + area.height};
    settings_place const menu{right - gap - size, area.top + gap, size, size};
    settings_place const up{area.left + 2 * gap + size, foot - 2 * (gap + size), size, size};
    settings_place const across{area.left + gap, foot - gap - size, 3 * size + 2 * gap, size};
    // The menu, 640 by 400, is as large as fits, in the middle; its title's box is from 168 to 464 across, and 80 high.
    double const scale{std::min(area.width / 640.0, area.height / 400.0)};
    settings_place const title{area.left + (area.width - 640.0 * scale) / 2 + 168.0 * scale, area.top + (area.height - 400.0 * scale) / 2, 296.0 * scale, 80.0 * scale};
    // The choices' text, the paused menu's further left, starts 112 across and as far down.
    settings_place const choices{title.left - 56.0 * scale, title.top + 112.0 * scale, 488.0 * scale, 192.0 * scale};
    auto const places{settings_places(area.left, area.top, size)};
    for(std::size_t index{0}; index < places.size(); ++index) {
      auto const &place{places[index]};
      check(place.left >= area.left && place.top >= area.top && place.left + place.width <= right && place.top + place.height <= foot, "a button is on the screen" + on);
      check(place.height >= 44.0, "a button is tall enough for a thumb" + on);
      check(apart(place, up, gap) && apart(place, across, gap), "a button is clear of the arrows" + on);
      check(apart(place, title, 8.0), "a button is clear of the title" + on);
      check(apart(place, choices, 2.0), "a button is clear of the menu's choices" + on);
      check(apart(place, menu, area.width / 2), "a button is far from MENU" + on);
      for(std::size_t other{index + 1}; other < places.size(); ++other) check(apart(place, places[other], gap - 1e-9), "the buttons are clear of each other" + on);
    }
  }
}

} // anonymous namespace

int main() {
  check_guard();
  check_steps();
  check_places();
  if(failures == 0) std::cout << "the menus' settings buttons: all checks passed\n";
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
