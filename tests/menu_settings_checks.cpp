#include <algorithm>
#include <array>
#include <cstdlib>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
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

bool apart(menu_place const &one, menu_place const &other, double const by) {
  return one.left + one.width + by <= other.left || other.left + other.width + by <= one.left || one.top + one.height + by <= other.top || other.top + other.height + by <= one.top;
}

void check_places() {
  /// On each kind of screen every button is on it, clear of the menu and of whatever shows with it
  for(screen const &area : {screen{"iPhone", 62, 0, 750, 381}, {"iPhone Duo", 0, 0, 594, 432}, {"unfolded iPhone Duo", 0, 0, 951, 635}, {"iPad", 0, 24, 1210, 790},
                            {"small iPhone", 47, 0, 750, 369}, {"smallest iPhone", 0, 0, 667, 375}}) {
    std::string const on{" on the " + std::string{area.name}};
    auto const places{lay_out_menus({area.left, area.top, area.width, area.height})};
    double const right{area.left + area.width};
    double const foot{area.top + area.height};
    // The menu, 640 by 400, is as large as fits; the mission picker's rows are 46 high.
    double const scale{std::min(places.menu.width / 640.0, places.menu.height / 400.0)};
    check(46.0 * scale >= 36.0, std::format("a row of the menu is {:.1f} high{}", 46.0 * scale, on));
    std::vector<std::pair<std::string_view, menu_place>> const always{{"the menu", places.menu}, {"up", places.up}, {"down", places.down}, {"OK", places.accept}, {"BACK", places.back}, {"ABC", places.keyboard}};
    auto with_settings{always};
    for(auto const &[name, place] : {std::pair{"TILT", places.settings[0]}, {"LOG", places.settings[1]}, {"SEND", places.settings[2]}}) with_settings.emplace_back(name, place);
    auto with_arrows{always};
    with_arrows.emplace_back("left", places.left);
    with_arrows.emplace_back("right", places.right);
    for(auto const &shown : {with_settings, with_arrows}) {
      for(std::size_t index{0}; index < shown.size(); ++index) {
        auto const &[name, place]{shown[index]};
        check(place.left >= area.left && place.top >= area.top && place.left + place.width <= right + 1e-9 && place.top + place.height <= foot + 1e-9, std::string{name} + " is off the screen" + on);
        check(place.width >= 44.0 && place.height >= 44.0, std::string{name} + " is too small for a thumb" + on);
        for(std::size_t other{index + 1}; other < shown.size(); ++other) {
          check(apart(place, shown[other].second, index == 0 ? 4.0 : 8.0), std::format("{} and {} are too near{}", name, shown[other].first, on));
        }
      }
    }
    // MENU's place in play, where a finger may still be tapping as the menu opens.
    menu_place const menu{right - 60, area.top, 60, 60};
    for(auto const &place : places.settings) check(apart(place, menu, area.width / 2), "a setting is near MENU" + on);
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
