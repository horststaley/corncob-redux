#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/front_end.h"
#include "graphics/page_canvas.h"
#include "ports/ios/src/menu_settings.h"
#include "resources/assets.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace ios = corncob::ios;
namespace render = corncob::render;
namespace resources = corncob::resources;

unsigned int failures{0};

void check(bool const passed, std::string const &what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

void check_guard() {
  /// Made-up touches: when each began and lifted, with the menu up at 100 seconds
  ios::settings_guard guard;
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
  ios::tilt_steps steps;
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

// A screen, and the part of it clear of its notch and corners, in points.
struct screen {
  std::string_view name;
  double across;
  double down;
  double left;
  double top;
  double width;
  double height;
};
std::array<screen, 9> constexpr screens{{{"iPhone", 874, 402, 62, 0, 750, 381}, {"iPhone Duo", 594, 432, 0, 0, 594, 432}, {"unfolded iPhone Duo", 951, 669, 0, 0, 951, 635},
                                         {"iPad", 1210, 834, 0, 24, 1210, 790}, {"small iPhone", 844, 390, 47, 0, 750, 369}, {"smallest iPhone", 667, 375, 0, 0, 667, 375},
                                         // With Display Zoom.
                                         {"zoomed iPhone", 693, 320, 62, 0, 569, 299}, {"zoomed small iPhone", 693, 320, 47, 0, 599, 299}, {"zoomed smallest iPhone", 568, 320, 0, 0, 568, 320}}};

bool apart(ios::menu_place const &one, ios::menu_place const &other, double const by) {
  return one.left + one.width + by <= other.left || other.left + other.width + by <= one.left || one.top + one.height + by <= other.top || other.top + other.height + by <= one.top;
}

void check_places() {
  /// On each kind of screen every button is on it, clear of the menu and of whatever shows with it. An original page's words
  /// are too small to read only on an iPhone with Display Zoom, and only there is a setting in the half where MENU is
  for(auto const &area : screens) {
    std::string const on{" on the " + std::string{area.name}};
    auto const places{ios::lay_out_menus({area.left, area.top, area.width, area.height})};
    double const right{area.left + area.width};
    double const foot{area.top + area.height};
    bool const zoomed{area.down <= 320};
    check(zoomed || ios::unit_of(places.menu) >= 0.75, "the menu is too small to read" + on);
    std::vector<std::pair<std::string_view, ios::menu_place>> const always{{"the menu", places.menu}, {"up", places.up}, {"down", places.down}, {"OK", places.accept}, {"BACK", places.back}, {"ABC", places.keyboard}};
    auto with_settings{always};
    for(auto const &[name, place] : {std::pair{"TILT", places.settings[0]}, {"LOG", places.settings[1]}, {"SEND", places.settings[2]}}) with_settings.emplace_back(name, place);
    auto with_arrows{always};
    with_arrows.emplace_back("left", places.left);
    with_arrows.emplace_back("right", places.right);
    for(auto const &shown : {with_settings, with_arrows}) {
      for(size_t index{0}; index < shown.size(); ++index) {
        auto const &[name, place]{shown[index]};
        check(place.left >= area.left && place.top >= area.top && place.left + place.width <= right + 1e-9 && place.top + place.height <= foot + 1e-9, std::string{name} + " is off the screen" + on);
        check(place.width >= 44.0 && place.height >= 44.0, std::string{name} + " is too small for a thumb" + on);
        for(size_t other{index + 1}; other < shown.size(); ++other) {
          check(apart(place, shown[other].second, index == 0 ? 4.0 : 8.0), std::format("{} and {} are too near{}", name, shown[other].first, on));
        }
      }
    }
    // MENU's place in play, where a finger may still be tapping as the menu opens.
    ios::menu_place const menu{right - 60, area.top, 60, 60};
    for(auto const &place : places.settings) check(apart(place, menu, zoomed ? 60 : area.width / 2), "a setting is near MENU" + on);
  }
}

void check_pages(std::filesystem::path const &folder) {
  /// Each new page has each whole screen's shape, and all it has to tap is a thumb's size and clear of the buttons
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  for(auto const &each : screens) {
    std::string const on{" on the " + std::string{each.name}};
    ios::menu_place const area{each.left, each.top, each.width, each.height};
    auto const pad{ios::lay_out_menus(area)};
    double const unit{each.across / ios::fill_screen(each.across, each.down, area).across};
    check(unit >= 0.74, "a page's letters are too small to read" + on);
    std::string rows_shown;
    double lowest{each.down};
    // Each page's letters from the main menu, ! beginning a flight and ^ pausing it, and how many of its rows show at the least on the unfolded iPhone Duo and on
    // the others.
    struct shown_page {
      std::string_view letters;
      std::string_view name;
      size_t unfolded;
      size_t others;
    };
    for(auto const &shown : std::initializer_list<shown_page>{{"", "main menu", 5, 5}, {"r", "more", 12, 12}, {"rx", "leaving", 2, 2}, {"oc", "controls", 2, 2}, {"og", "graphics", 7, 4}, {"os", "sound", 3, 3},
                                                              {"oa", "game", 5, 4}, {"mt", "training", 1, 1}, {"me", "missions on Earth", 4, 4}, {"mo", "other worlds", 9, 5}, {"mp", "practice", 3, 3},
                                                              {"me\n", "a mission's buttons", 4, 4}, {"mo\n", "a mission's buttons in the other worlds", 9, 5}, {"mt\n", "the training's buttons", 1, 1}, {"!^", "a paused flight", 4, 4}, {"!^e", "the question before ending a flight", 2, 2}}) {
      std::string const at{" of " + std::string{shown.name} + on};
      game::front_end front{assets, career, true};
      front.use_screen(ios::fill_screen(each.across, each.down, area));
      for(char const letter : shown.letters) {
        if(letter == '!') front.begin_flight();
        else if(letter == '^') front.show_menu();
        else if(letter == '\n') front.command(game::interface_command::accept);
        else front.character(static_cast<unsigned char>(letter));
      }
      render::framebuffer frame;
      front.render(frame);
      auto const size{front.page_size()};
      check(front.fills_screen() && std::abs(size.width * unit - each.across) <= unit && std::abs(size.height * unit - each.down) <= unit, "the page doesn't fill the screen" + at);
      check(frame.width == 2 * size.width && frame.height == 2 * size.height, "the page is drawn in another shape" + at);
      for(auto const corner : {size_t{0}, size_t{frame.width} - 1, frame.pixels.size() - frame.width, frame.pixels.size() - 1}) {
        auto const &colour{frame.pixels[corner]};
        auto const &paper{graphics::page_canvas::paper};
        check(colour.red == paper.red && colour.green == paper.green && colour.blue == paper.blue, "the blue stops short of a corner" + at);
      }
      std::set<unsigned int> rows;
      for(auto const &spot : front.tappable()) {
        double const high{(spot.bottom - spot.top) * unit};
        lowest = std::min(lowest, high);
        check(high >= 44.0 && (spot.right - spot.left) * unit >= 44.0, std::format("something to tap is {:.1f} by {:.1f} points{}", (spot.right - spot.left) * unit, high, at));
        ios::menu_place const place{spot.left * unit, spot.top * unit, (spot.right - spot.left) * unit, high};
        check(place.left >= area.left - unit && place.left + place.width <= area.left + area.width + unit && place.top >= area.top - unit && place.top + place.height <= area.top + area.height + unit,
              "something to tap is under the notch or a corner" + at);
        // The settings' buttons show on the main menu and a paused flight's alone, and the others on neither.
        if(front.current_page() == game::interface_page::menu) check(std::ranges::all_of(pad.settings, [&](auto const &button){return apart(place, button, 4.0 - unit);}), "something to tap is under the settings' buttons" + at);
        if(auto const *const choice{std::get_if<unsigned int>(&spot.act)}) rows.insert(*choice);
      }
      check(rows.size() >= (each.name == "unfolded iPhone Duo" ? shown.unfolded : each.down <= 320 ? std::min<size_t>(shown.others, shown.letters == "r" ? 12 : 4) : shown.others), std::format("only {} rows show{}", rows.size(), at));
      if(shown.letters == "og" || shown.letters == "mo") rows_shown += std::format("{} rows of {}, ", rows.size(), shown.name);
      // The mouse's own options, and the window's, do nothing here.
      if(shown.letters == "oc") check(rows.size() == 2, "options that do nothing on a phone show" + at);
      if(shown.letters == "og") {
        front.drag(100);
        front.render(frame);
        unsigned int last{0};
        for(auto const &spot : front.tappable()) if(auto const *const choice{std::get_if<unsigned int>(&spot.act)}) last = std::max(last, *choice);
        check(last + 1 == 21, std::format("{} rows, not all but the window's, are{}", last + 1, at));
      }
    }
    game::front_end original{assets, career, true};
    original.options().classic_menus = true;
    original.use_screen(ios::fill_screen(each.across, each.down, area));
    check(!original.fills_screen() && original.page_size().width == 640 && original.page_size().height == 400, "an original page has another shape" + on);
    std::cout << std::format("{}: {}and nothing to tap is less than {:.1f} points high\n", each.name, rows_shown, lowest);
  }
}

void check_ending(std::filesystem::path const &folder) {
  /// A thumb that rests on End sortie asks nothing, and one that taps there twice, or anywhere at all as it rests, keeps flying
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  for(auto const &each : screens) {
    std::string const on{" on the " + std::string{each.name}};
    game::front_end front{assets, career, true};
    front.use_screen(ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height}));
    front.begin_flight();
    front.show_menu();
    render::framebuffer frame;
    auto place{[&](unsigned int const choice){
      front.render(frame);
      auto const spots{front.tappable()};
      return *std::ranges::find(spots, decltype(game::menu_spot::act){choice}, &game::menu_spot::act);
    }};
    auto const end{place(3)};
    double const x{(end.left + end.right) / 2.0};
    double const y{(end.top + end.bottom) / 2.0};
    front.tap(x, y, 1.5);
    check(front.current_page() == game::interface_page::menu, "a thumb at rest asks to end the sortie" + on);
    front.tap(x, y, 0.2);
    check(front.current_page() == game::interface_page::quit_confirmation, "a tap doesn't ask to end the sortie" + on);
    for(int const corner_x : {end.left, end.right - 1}) {
      for(int const corner_y : {end.top, end.bottom - 1}) {
        auto const keep{place(1)};
        check(corner_x >= keep.left && corner_x < keep.right && corner_y >= keep.top && corner_y < keep.bottom, "a second tap where End sortie was may end it" + on);
      }
    }
    auto const sure{place(0)};
    front.tap((sure.left + sure.right) / 2.0, (sure.top + sure.bottom) / 2.0, 1.5);
    check(!front.take_finish(), "a thumb at rest ends the sortie" + on);
    front.tap(x, y, 0.2);
    check(front.in_flight() && !front.take_finish(), "a second tap doesn't keep flying" + on);
  }
}

void check_no_screen() {
  /// Until the app's view has a size, the pages keep a window's
  check(ios::fill_screen(0, 0, {}) == corncob::graphics::menu_screen{}, "a view of no size gives the pages one");
}

void check_folding(std::filesystem::path const &folder) {
  /// Unfolding shows more of the list, with the same mission chosen and none of the page left empty
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  game::front_end front{assets, career, true};
  auto shape{[&](screen const &each){front.use_screen(ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height}));}};
  auto rows{[&]{
    render::framebuffer frame;
    front.render(frame);
    return std::ranges::count_if(front.tappable(), [](auto const &spot){return std::holds_alternative<unsigned int>(spot.act);});
  }};
  shape(screens[1]);
  front.character('m');
  front.character('o');
  auto const folded{rows()};
  front.drag(100);
  check(rows() == folded, "a folded list dragged to its end is as long");
  shape(screens[2]);
  check(front.tappable().empty(), "what the folded screen drew can still be tapped");
  auto const unfolded{rows()};
  check(unfolded > folded, std::format("unfolding shows {} missions after {}", unfolded, folded));
}

} // anonymous namespace

int main(int const count, char const *const *const arguments) {
  if(count != 2) {
    std::cerr << "Usage: menu_settings_checks FOLDER\n";
    return EXIT_FAILURE;
  }
  check_guard();
  check_steps();
  check_places();
  check_pages(arguments[1]);
  check_ending(arguments[1]);
  check_no_screen();
  check_folding(arguments[1]);
  if(failures == 0) std::cout << "the menus' settings buttons: all checks passed\n";
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
