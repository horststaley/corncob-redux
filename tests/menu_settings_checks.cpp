#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <regex>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/front_end.h"
#include "game/key_input.h"
#include "game/menu_touch.h"
#include "game/session.h"
#include "graphics/page_canvas.h"
#include "ports/ios/src/menu_settings.h"
#include "ports/ios/src/pad.h"
#include "ports/ios/src/pad_words.h"
#include "resources/assets.h"
#include "resources/geometry_bank.h"
#include "world/theatre_catalog.h"
#include "world/training.h"
#include "world/world.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace ios = corncob::ios;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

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
  guard.seen(100.0);
  guard.seen(100.9);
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
  guard.hidden();
  check(!guard.meant(180.0, 180.1), "nothing is meant of buttons that couldn't be seen, however long ago they were to show");
  guard.seen(200.0);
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
    for(auto const &shown : std::initializer_list<shown_page>{{"", "main menu", 5, 5}, {"r", "more", 12, 12}, {"rx", "leaving", 2, 2}, {"oc", "controls", 1, 1}, {"og", "graphics", 7, 4}, {"os", "sound", 3, 3},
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
      // The mouse's own options, the window's and the stick's do nothing here.
      if(shown.letters == "oc") check(rows.size() == 1, "options that do nothing on a phone show" + at);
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

// The keys that a text names, or a mouse, which none to do with a device that has only its screen should.
std::vector<std::string> named_keys(std::string_view const text) {
  static std::regex const keys{R"(\b(Enter|ENTER|Esc|ESC|Escape|[Aa]rrows?|[Kk]eys?|[Kk]eypad|[Pp]ress|Click|[Mm]ouse|[Kk]eyboard|[Jj]oystick|Delete (clears|or|and)|Insert|Space|Shift|Ctrl|[Cc]ntl)\b|\bF[1-9]\b|<[A-Za-z]+>|'[a-z0-9]')"};
  std::vector<std::string> found;
  for(std::cregex_iterator each{text.data(), text.data() + text.size(), keys}; each != std::cregex_iterator{}; ++each) found.push_back(each->str());
  return found;
}

// A page, and how a player with one pilot comes to it.
struct opened_page {
  std::string name;
  game::interface_page page;
  std::function<void(game::front_end &, game::campaign_store &)> open;
  bool original_words{false};                                                  // It has a text of 1992, which names keys, and says so.
  std::vector<std::string_view> names{};                                       // Those of its chapters that do.
};

void check_each_screen(std::filesystem::path const &folder, std::span<opened_page const> const pages) {
  /// Each page on each screen: what is to tap is a thumb's size, on the screen and not under another, there is a way on or
  /// back, everything written fits, and no page names a key unless a keyboard is connected
  resources::collection const assets{resources::front_end_asset()};
  render::framebuffer frame;                                                   // One for all, as a new one takes longer than drawing on it.
  for(auto const &each : screens) {
    ios::menu_place const area{each.left, each.top, each.width, each.height};
    auto const filled{ios::fill_screen(each.across, each.down, area)};
    double const unit{each.across / filled.across};
    for(auto const &shown : pages) {
      std::string const at{" of " + shown.name + " on the " + std::string{each.name}};
      std::filesystem::remove_all(folder);
      std::filesystem::create_directories(folder);
      game::campaign_store career{folder};
      career.create_pilot("Avery");
      game::front_end front{assets, career, true};
      front.tell_touch(ios::pad_words());
      front.use_screen(filled);
      shown.open(front, career);
      if(front.current_page() != shown.page) {
        check(false, std::format("page {} opened{}", std::to_underlying(front.current_page()), at));
        continue;
      }
      check(front.fills_screen(), "the page is the original's" + at);
      bool told{false};
      // To its end, each time by less than shows.
      for(int moved{1}, screens_read{0}; moved != 0 && screens_read != 1000; ++screens_read) {
        front.render(frame);
        auto const spots{front.tappable()};
        if(spots.empty()) {
          // A notice, which a tap anywhere puts away, and says so.
          bool const says{front.page_words().contains("Tap anywhere to continue")};
          check(says && front.tap(filled.across / 2, filled.down / 2) == "any" && front.current_page() != shown.page, "there is nothing to tap" + at);
          break;
        }
        for(auto const &spot : spots) {
          double const wide{(spot.right - spot.left) * unit};
          double const high{(spot.bottom - spot.top) * unit};
          check(wide >= 44.0 && high >= 44.0, std::format("something to tap is {:.1f} by {:.1f} points{}", wide, high, at));
          check(spot.left >= filled.left && spot.right <= filled.left + filled.width && spot.top >= filled.top && spot.bottom <= filled.top + filled.height, "something to tap is off the page" + at);
          for(auto const &other : spots) {
            check(&other == &spot || spot.right <= other.left || other.right <= spot.left || spot.bottom <= other.top || other.bottom <= spot.top, "two things to tap overlap" + at);
          }
        }
        // Nothing written in a box crosses its sides, which are of one colour from end to end.
        for(auto const &spot : spots) {
          for(double const x : {static_cast<double>(spot.left), spot.right - 0.5}) {
            auto colour_at{[&](double const y){
              auto const &pixel{frame.pixels[static_cast<size_t>(y * 2) * frame.width + static_cast<size_t>(x * 2)]};
              return std::tuple{pixel.red, pixel.green, pixel.blue};
            }};
            bool whole{true};
            for(double y{spot.top + 2.0}; whole && y < spot.bottom - 2; y += 0.5) whole = colour_at(y) == colour_at(spot.top + 2.0);
            check(whole, "something crosses the side of what is to tap" + at);
          }
        }
        // Beside Back is the heading, in white, and at the end of its line what stands beside it, in blue, which isn't over it.
        auto const back{std::ranges::find(spots, decltype(game::menu_spot::act){game::interface_command::cancel}, &game::menu_spot::act)};
        if(back != spots.end() && back->top < filled.top + 8) {
          unsigned int heading_ends{0};
          unsigned int aside_begins{frame.width};
          for(auto y{static_cast<unsigned int>(back->top * 2)}; y < static_cast<unsigned int>(back->bottom * 2); ++y) {
            for(auto x{static_cast<unsigned int>(back->right * 2)}; x < frame.width; ++x) {
              auto const &pixel{frame.pixels[y * frame.width + x]};
              if(pixel.red == 255 && pixel.blue == 255) heading_ends = std::max(heading_ends, x);
              if(pixel.red == 85 && pixel.green == 255) aside_begins = std::min(aside_begins, x);
            }
          }
          check(heading_ends < aside_begins, "the heading runs into what stands beside it" + at);
        }
        for(auto const line : front.page_words() | std::views::split('\n')) check(std::ranges::ssize(line) * 8 <= filled.width, "'" + std::string{line.begin(), line.end()} + "' is wider than the page" + at);
        told = told || front.page_words().contains("This was written for a computer, so it names keys.");
        std::string words{front.page_words()};
        for(auto const name : shown.names) {
          if(auto const found{words.find(name)}; found != std::string::npos) words.erase(found, name.size());
        }
        for(auto const &key : named_keys(words)) {
          check(key == "<enter>" || (told && shown.original_words), "the page names '" + key + "'" + at); // <enter> is on a button in one world's story.
        }
        moved = front.drag(4);
      }
      check(told == shown.original_words, "the page doesn't say whom it was written for, or does so for nothing" + at);
      if(shown.page != game::interface_page::sortie_summary && shown.page != game::interface_page::current_score) continue;
      std::string_view const said{front.page_words()};
      auto const sum{said.substr(0, said.find(" for targets")).rfind('\n') + 1};
      check(static_cast<int>(said.find('\n', sum) - sum) * 8 <= filled.width - 32, "what makes the score is cut off" + at);
      if(shown.page != game::interface_page::sortie_summary) continue;
      // How the flight ended leaves the time beside it its place, in letters of either size.
      std::string_view const words{front.page_words()};
      auto line{[&](std::string_view const part){
        auto const from{words.rfind('\n', words.find(part)) + 1};
        return words.substr(from, words.find('\n', from) - from);
      }};
      auto const ended{line("home")};
      auto const time{line(" in the air")};
      int const letter{filled.width >= 740 && filled.height >= 480 ? 12 : 8};
      check(ended.size() > 10 && time.contains("0:20:34") && static_cast<int>(ended.size() + time.size() + 1) * letter <= filled.width - 32, std::format("'{}' and '{}' overlap{}", ended, time, at));
    }
  }
}

void check_flight_pages(std::filesystem::path const &folder) {
  /// The pages of a flight and after it
  using enum game::interface_page;
  auto fly{[](game::front_end &front){
    front.character('m');
    front.character('e');
    front.character('f');
    auto const launch{front.take_launch()};
    front.begin_flight();
    return world::load_theatre(launch->theatre);
  }};
  game::sortie_statistics rich{.objectives_completed{2}, .maximum_damage{30}, .elapsed_seconds{1234}};
  rich.resource_kills = 4;
  rich.aaa_kills[3] = 5;
  rich.peak_aaa[3] = 2;
  auto badly{rich};
  for(auto const end : {game::sortie_status::killed, game::sortie_status::crashed_away, game::sortie_status::crashed_home, game::sortie_status::ejected, game::sortie_status::building_impact}) badly.mark(end);
  auto richest{badly};
  richest.aaa_kills[7] = 400;
  richest.peak_aaa[7] = 300;
  richest.aircraft_lost = 2;
  auto report{[&](game::front_end &front, game::campaign_store &career, game::interface_page const last, game::sortie_statistics result){
    auto const world{fly(front)};
    result.mark(game::sortie_status::home);
    result.mark(game::sortie_status::landed);
    game::pilot_record const before{*career.active_pilot()};
    career.finish_sortie("morning", world, result);
    front.finish_sortie(result, &before);
    for(int n{0}; n != 20 && front.current_page() != last; ++n) front.command(game::interface_command::accept);
  }};
  std::vector<opened_page> pages{
    {"the paused menu", menu, [&](auto &front, auto &){auto const world{fly(front)}; front.show_menu(&world, rich);}},
    {"the question before ending", quit_confirmation, [&](auto &front, auto &){auto const world{fly(front)}; front.show_menu(&world, rich); front.character('e');}},
    {"the options of a paused flight", control_setup, [&](auto &front, auto &){auto const world{fly(front)}; front.show_menu(&world, rich); front.character('o'); front.character('c');}},
    {"the controls in flight", bindings, [&](auto &front, auto &){fly(front); front.show_flight_help();}},
    {"the controls on foot", bindings, [&](auto &front, auto &){fly(front); front.set_walking(true); front.show_flight_help();}},
    {"the tower's briefing", briefing, [&](auto &front, auto &){front.show_intelligence(fly(front));}},
    {"the score so far", current_score, [&](auto &front, auto &){fly(front); front.show_current_score(rich);}},
    {"the sortie's report", sortie_summary, [&](auto &front, auto &career){report(front, career, sortie_summary, rich);}},
    {"the report of a flight that ended in every way", sortie_summary, [&](auto &front, auto &career){report(front, career, sortie_summary, badly);}},
    {"the report of a flight with a score of six figures", sortie_summary, [&](auto &front, auto &career){report(front, career, sortie_summary, richest);}},
    {"a promotion", career_announcement, [&](auto &front, auto &career){report(front, career, career_announcement, rich);}},
    {"the career's report", post_mission_report, [&](auto &front, auto &career){report(front, career, post_mission_report, rich);}},
  };
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &theatre : world::theatres(group)) {
      pages.push_back({"the briefing of " + std::string{theatre.name}, briefing, [name = std::string{theatre.name}](game::front_end &front, game::campaign_store &){
        front.begin_flight();
        front.show_intelligence(world::load_theatre(name));
      }});
    }
  }
  check_each_screen(folder, pages);
}

void check_ground_pages(std::filesystem::path const &folder) {
  /// The pages between flights
  using enum game::interface_page;
  using store = game::campaign_store;
  // Its letters, _ the row below, ~ back and ? what is told of the row.
  auto type{[](game::front_end &front, std::string_view const letters){
    for(char const letter : letters) {
      if(letter == '\n') front.command(game::interface_command::accept);
      else if(letter == '_') front.command(game::interface_command::down);
      else if(letter == '~') front.command(game::interface_command::cancel);
      else if(letter == '?') front.command(game::interface_command::details);
      else front.character(static_cast<unsigned char>(letter));
    }
  }};
  auto finish{[](store &career, std::string const &name, bool const grounded){
    auto left{world::load_theatre(name)};
    for(auto &object : left.objects) {
      if(!grounded) object.flags |= std::to_underlying(world::object_flag::objective_complete);
      else if(object.type == world::object_type::aircraft) object.flags |= 0x100; // None is left to fly.
    }
    game::sortie_statistics result{.objectives_completed{2}, .maximum_damage{30}, .elapsed_seconds{1234}};
    result.resource_kills = 4;
    result.mark(grounded ? game::sortie_status::invincible : game::sortie_status::home);
    career.open_theatre(name, world::load_theatre(name));
    career.finish_sortie(name, left, result);
  }};
  auto after{[type](std::string letters, std::function<void(store &)> prepare = {}){
    return [type, letters = std::move(letters), prepare = std::move(prepare)](game::front_end &front, store &career){
      if(prepare) prepare(career);
      type(front, letters);
    };
  }};
  auto const lost{[](store &career){
    game::sortie_statistics fatal;
    fatal.mark(game::sortie_status::killed);
    career.finish_sortie("training", world::load_theatre("morning"), fatal);
    career.deactivate();
  }};
  auto const several{[](store &career){for(std::string_view const name : {"WWWWWWWWWWWWWWWWWWWW", "Blake", "Casey", "Drew", "Emery", "Finley", "Gray", "Harper", "Jules", "Kit"}) career.create_pilot(name);}};
  auto const worlds{[finish](store &career){
    finish(career, "morning", false);
    career.open_theatre("dusk", world::load_theatre("dusk"));
    career.open_theatre("white_sands", world::load_theatre("white_sands"));
  }};
  auto const done{[finish](store &career){finish(career, "morning", false);}};
  std::vector<opened_page> pages{
    {"the pilots' menu", roster, after("p")},
    {"the pilots", pilots, after("pa", several)},
    {"the pilots to rename", pilots, after("pn", several)},
    {"a pilot's name", pilot_name, after("pcBla")},
    {"no pilot's name", pilot_name, after("pc")},
    {"a new pilot's duty", pilot_activate, after("pcBlake\n")},
    {"striking a pilot off", pilot_delete, after("pl\n")},
    {"a pilot who can't fly", unavailable_pilot, after("pa\n", lost)},
    {"bringing a pilot back", pilot_resurrect, after("pe\n", lost)},
    {"the duty of a pilot brought back", resurrect_activate, after("pe\n\n", lost)},
    {"a pilot's medals", records, after("pv", done)},
    {"a pilot's record", records, after("pv?", done)},
    {"the worlds' menu", theatres, after("mm", worlds)},
    {"a world to open", new_theatre, after("mmoo")},
    {"the worlds saved", open_theatre, after("mma", worlds)},
    {"deleting a world", completed_theatre, after("mmd\n", worlds)},
    {"deleting a world not finished", completed_theatre, after("mmd_\n", worlds)},
    {"a world's report", theatre_records, after("mmv\n", worlds)},
    {"the airfields to fly from", starting_airfield, after("mea")},
    {"the airfields of another world", starting_airfield, after("mo_a")},
    {"an airfield", airfield_information, after("moai")},
    {"no objectives left", no_objectives, after("mmf", done)},
    {"no aircraft left", no_aircraft, after("mmf\n", [finish](store &career){finish(career, "morning", true);})},
    {"the training", training, after("mtm")},
    {"the training's numbers", training_counts, after("mtmn")},
    {"the training's strengths", training_wickedness, after("mtmw")},
    {"the training's briefing", mission_briefing, after("mtmf")},
    {"the scores' menu", high_score_menu, after("rs")},
    {"the best sorties", high_scores, after("rss", worlds)},
    {"the best careers", high_scores, after("rsc", done)},
    {"the fastest careers", high_scores, after("rsf", done)},
    {"the scores to clear", score_delete, after("rsd")},
    {"clearing scores", score_delete_confirmation, after("rsds")},
    {"the campaigns", campaigns, after("rc")},
    {"the demonstrations", demonstrations, after("rd")},
    {"the manual's chapters", documentation, after("rm"), false, {"Inflight Keys", "Keyboard Play and How to Handle the Rudder"}},
    {"the chapters of Other Worlds' manual", documentation, after("mo~rm"), false, {"Keyboard Controls: Inflight & Standing on the Ground", "Keyboard Play and How to Handle the Rudder"}},
    {"the registration", registration, after("rr"), true},
    {"the hints", registration, after("rh"), true},
    {"the builder's manual", registration, after("ru"), true},
    {"the buttons, from More", bindings, after("ri")},
    {"a notice", notice, after("mma")},
  };
  for(int chapter{1}; chapter != 10; ++chapter) pages.push_back({std::format("chapter {} of the manual", chapter), documentation, after(std::format("rm{}\n", chapter)), true});
  check_each_screen(folder, pages);
}

void check_scores(std::filesystem::path const &folder) {
  /// The largest numbers of a career, and those that have run over, stand each in its own column, clear of a long name before
  /// them
  resources::collection const assets{resources::front_end_asset()};
  std::string const longest{std::ranges::max(world::theatres(world::theatre_group::earth), {}, [](auto const &each){return each.title.size();}).name};
  for(auto const &each : screens) {
    auto const filled{ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height})};
    for(unsigned int const kills : {22222, 40000}) {
      std::filesystem::remove_all(folder);
      std::filesystem::create_directories(folder);
      game::campaign_store career{folder};
      career.create_pilot("Avery");
      game::sortie_statistics result;
      result.objectives_completed = static_cast<decltype(result.objectives_completed)>(kills);
      result.vehicle_kills[1] = static_cast<uint16_t>(kills);
      result.mark(game::sortie_status::home);
      auto const world{world::load_theatre(longest)};
      career.open_theatre(longest, world);
      career.finish_sortie(longest, world, result);
      auto const number{std::to_string(static_cast<int16_t>(kills))};
      // A pilot's and a world's record tell the career's, which doesn't run over there.
      for(std::string_view const way : {"pa", "mma"}) {
        game::front_end front{assets, career, true};
        front.use_screen(filled);
        for(char const letter : way) front.character(static_cast<unsigned char>(letter));
        render::framebuffer frame;
        front.render(frame);
        check(front.page_words().contains(std::format("\n{} objectives destroyed\n", kills)), std::format("the record of {} objectives isn't told after '{}' on the {}", kills, way, each.name));
      }
      for(char const list : {'s', 'c'}) {
        std::string const at{std::format(" for {} in list {} on the {}", number, list, each.name)};
        game::front_end front{assets, career, true};
        front.use_screen(filled);
        for(char const letter : {'r', 's', list}) front.character(static_cast<unsigned char>(letter));
        render::framebuffer frame;
        front.render(frame);
        std::string_view words{front.page_words()};
        int told{0};
        for(auto found{words.find(number)}; found != std::string_view::npos; found = words.find(number, found + 1)) ++told;
        check(front.current_page() == game::interface_page::high_scores && told >= 3, "the scores don't tell" + at);
        // The row's white columns from its end: three numbers, each with paper before it.
        auto written{[&](unsigned int const x){
          for(auto y{static_cast<unsigned int>(filled.top + 60) * 2}; y != static_cast<unsigned int>(filled.top + 100) * 2; ++y) {
            auto const &pixel{frame.pixels[y * frame.width + x]};
            if(pixel.red == 255 && pixel.blue == 255) return true;
          }
          return false;
        }};
        unsigned int x{static_cast<unsigned int>(filled.left + filled.width - 9) * 2};
        for(int n{0}; n != 3; ++n) {
          while(x != 0 && !written(x)) --x;
          unsigned int const last{x};
          unsigned int first{x};
          for(; x != 0 && first - x < 6; --x) if(written(x)) first = x;
          double const wide{(last - first) / 2.0};
          double const small{8.0 * static_cast<double>(number.size())};        // Or half as wide again, in large letters.
          check((wide > small - 6 && wide <= small) || (wide > 1.5 * small - 9 && wide <= 1.5 * small), std::format("number {} from the end is {} wide{}", n, wide, at));
        }
      }
    }
  }
}

void check_training_told(std::filesystem::path const &folder) {
  /// The training's page tells of all its enemies, of any strength too
  resources::collection const assets{resources::front_end_asset()};
  std::filesystem::remove_all(folder);
  game::campaign_store career{folder};
  career.create_pilot("Avery");
  auto told{[&](std::optional<graphics::menu_screen> const &screen, std::string const &on){
    game::front_end front{assets, career, true};
    if(screen) front.use_screen(*screen);
    for(char const letter : {'m', 't', 'm', 'w'}) front.character(static_cast<unsigned char>(letter));
    check(front.current_page() == game::interface_page::training_wickedness, "the enemies' strengths aren't there" + on);
    for(int row{0}; row != 3; ++row) {
      for(int n{0}; n != 10; ++n) front.command(game::interface_command::previous); // As far down as it goes, below 1.
      front.command(game::interface_command::down);
    }
    front.command(game::interface_command::cancel);
    render::framebuffer frame;
    front.render(frame);
    check(front.page_words().contains("Missiles any, vehicles any, AAA any\n"), "the enemies of any strength are cut off" + on);
  }};
  told(std::nullopt, " on a desktop");
  for(auto const &each : screens) told(ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height}), " on the " + std::string{each.name});
}

void check_training_kept(std::filesystem::path const &folder) {
  /// The training's enemies are said to be saved only where they are: with a pilot on duty
  resources::collection const assets{resources::front_end_asset()};
  for(bool const pilot : {true, false}) {
    std::filesystem::remove_all(folder);
    game::campaign_store career{folder};
    if(pilot) career.create_pilot("Avery");
    // What the page of their strengths says as it opens, on a desktop, and then with one made stronger. The words are the
    // menus' own, which are gone by the end.
    auto told{[&](bool const change) -> std::string {
      game::front_end front{assets, career, true};
      for(char const letter : {'m', 't', 'm', 'w'}) front.character(static_cast<unsigned char>(letter));
      if(change) front.command(game::interface_command::next);
      render::framebuffer frame;
      front.render(frame);
      check(front.current_page() == game::interface_page::training_wickedness, "the enemies' strengths aren't there");
      return std::string{front.page_words()};
    }};
    std::string const before{told(false)};
    std::string const changed{told(true)};
    bool const kept{told(false) == changed};
    check(before != changed && kept == pilot, std::format("the training is {}kept with{} a pilot", kept ? "" : "not ", pilot ? "" : "out"));
    check(before.contains("Saved as you change them\n") == kept && before.contains("Not kept without a pilot\n") != kept, std::format("the page tells otherwise whether the training is kept with{} a pilot", pilot ? "" : "out"));
  }
}

void check_typing(std::filesystem::path const &folder) {
  /// A page where a name is typed asks once for the keys it takes, and no other page does
  std::filesystem::remove_all(folder);
  game::campaign_store career{folder};
  career.create_pilot("Avery");
  resources::collection const assets{resources::front_end_asset()};
  game::front_end front{assets, career, true};
  auto open{[&](std::string_view const letters){
    for(char const letter : letters) {
      if(letter == '\n') front.command(game::interface_command::accept);
      else front.character(static_cast<unsigned char>(letter));
    }
  }};
  check(!front.take_typing(), "the main menu asks for keys");
  open("pc");
  check(front.take_typing(), "a new pilot's name asks for no keys");
  check(!front.take_typing(), "a new pilot's name asks for keys twice");
  open("Bl");
  check(!front.take_typing(), "a letter asks for the keys again");
  render::framebuffer frame;
  front.render(frame);
  auto const spots{front.tappable()};
  auto const name{std::ranges::find_if(spots, [](auto const &spot){return spot.act == decltype(spot.act){game::interface_command::any_key};})};
  check(name != spots.end() && front.tap((name->left + name->right) / 2, (name->top + name->bottom) / 2) == "any" && front.take_typing(), "a tap on the name doesn't bring its keys back");
  front.command(game::interface_command::cancel);
  check(front.current_page() != game::interface_page::pilot_name && !front.take_typing(), "leaving the name asks for keys");
  open("n\n");
  check(front.current_page() == game::interface_page::pilot_name && front.take_typing(), "a pilot's other name asks for no keys");
}

void check_pictures(std::filesystem::path const &folder) {
  /// A flight's outcome is on the screen, no smaller than beside the buttons, and drawn evenly where it is larger. NEXT is over
  /// none of what it shows
  resources::collection const assets{resources::front_end_asset()};
  bool larger{false};
  for(auto const campaign : {world::campaign_id::earth, world::campaign_id::other_worlds}) {
    game::campaign_store career{folder};
    career.select_campaign(campaign);
    game::front_end front{assets, career, true};
    for(unsigned int n{0}; n != assets.outcomes().size(); ++n) {
      front.show_outcome(n);
      render::framebuffer frame;
      front.render(frame);
      check(front.shows_picture() && !front.skips(), std::format("outcome {} has more than NEXT", n));
      for(auto const &each : screens) {
        for(double const scale : {2.0, 3.0}) {
          std::string const at{std::format(" of outcome {} on the {} at {}x", n, each.name, scale)};
          ios::menu_place const area{each.left, each.top, each.width, each.height};
          auto const buttons{ios::lay_out_menus(area)};
          auto const place{ios::lay_out_picture(area, frame.width, frame.height, scale)};
          check(place.left >= area.left && place.top >= area.top && place.left + place.width <= area.left + area.width + 1e-9 && place.top + place.height <= area.top + area.height + 1e-9, "a part is off the screen" + at);
          double const size{std::min(place.width / frame.width, place.height / frame.height)};
          double const beside{std::min(buttons.menu.width / frame.width, buttons.menu.height / frame.height)};
          check(size >= beside - 1e-9, "the picture is smaller than beside the buttons" + at);
          if(size <= beside + 1e-9) continue;
          larger = true;
          check(std::abs(size * scale - std::round(size * scale)) < 1e-6, "the picture's pixels are uneven" + at);
          auto const &ground{frame.pixels[frame.pixels.size() - 1]};
          auto pixel{[&](double const from, double const start, unsigned int const count){return static_cast<unsigned int>(std::clamp((from - start) / size, 0.0, static_cast<double>(count)));}};
          bool covered{false};
          for(unsigned int y{pixel(buttons.accept.top, place.top, frame.height)}; y < pixel(buttons.accept.top + buttons.accept.height, place.top, frame.height); ++y) {
            for(unsigned int x{pixel(buttons.accept.left, place.left, frame.width)}; x < pixel(buttons.accept.left + buttons.accept.width, place.left, frame.width); ++x) {
              auto const &under{frame.pixels[y * frame.width + x]};
              covered = covered || under.red != ground.red || under.green != ground.green || under.blue != ground.blue;
            }
          }
          check(!covered, "NEXT covers a part" + at);
        }
      }
    }
  }
  check(larger, "no screen has room for a larger picture");
}

void check_radio(std::filesystem::path const &folder) {
  /// What the radio says on a device with only its screen: in its box, line under line, how to go on, and no key
  resources::collection const assets{resources::front_end_asset()};
  game::campaign_store career{folder};
  for(int n{0}; n != std::to_underlying(resources::radio_notice::count); ++n) {
    auto const notice{static_cast<resources::radio_notice>(n)};
    std::string const at{std::format(" of radio message {}", n)};
    game::front_end front{assets, career, true};
    front.tell_touch(ios::pad_words());
    front.use_screen(ios::fill_screen(874, 402, {62, 0, 750, 381}));
    front.begin_flight();
    front.show_radio(notice, {.width{640}, .height{350}, .pixels = std::vector<render::rgba_pixel>(640 * 350, render::rgba_pixel{1, 2, 3})});
    render::framebuffer frame;
    front.render(frame);
    std::string_view const words{front.page_words()};
    check(named_keys(words).empty(), "a key is named, '" + (named_keys(words).empty() ? "" : named_keys(words).front()) + "'," + at);
    check(words.ends_with("Tap to continue\n"), "nothing says how to go on" + at);
    auto const box{resources::read_radio_message(notice).background};
    auto const lines{std::ranges::count(words, '\n')};
    check(lines <= (box.top + box.height) / 14 - (box.top + 13) / 14, std::format("{} lines are more than the box holds{}", lines, at));
    for(auto const line : words | std::views::split('\n')) check(std::ranges::ssize(line) <= box.width / 8 - 1, std::format("a line of {} letters is cut off{}", std::ranges::ssize(line), at));
    // The box's own edge is whole, as nothing is written over it.
    auto const edge{resources::read_radio_message(notice).border};
    for(int x{edge.left}; x != edge.left + edge.width; ++x) {
      auto const &pixel{frame.pixels[static_cast<size_t>(edge.top + edge.height - 1) * frame.width + static_cast<size_t>(x)]};
      if(pixel.red == 170 && pixel.green == 0 && pixel.blue == 0) continue;
      check(false, "the box's edge is written over" + at);
      break;
    }
    check(front.shows_picture() && !front.skips(), "the radio isn't a picture to go on from" + at);
    check(front.tap(5, 5) == "any" && front.in_flight(), "a tap anywhere doesn't go on" + at);
  }
}

void check_keyboard(std::filesystem::path const &folder) {
  /// The controls show the keys only while a keyboard is connected
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  game::front_end front{assets, career, true};
  front.tell_touch(ios::pad_words());
  front.use_screen(ios::fill_screen(1210, 834, {0, 24, 1210, 790}));
  front.begin_flight();
  front.show_flight_help();
  render::framebuffer frame;
  auto says{[&](std::string_view const words){
    front.render(frame);
    return front.page_words().contains(words);
  }};
  check(says("THROTTLE") && !says("Keyboard") && !says("Roll left"), "the controls show the keys with no keyboard");
  front.character('k');
  check(says("THROTTLE") && !says("Roll left"), "a letter shows the keys with no keyboard");
  check(!front.tappable().empty(), "the controls have nothing to tap");
  front.set_keyboard_found(true);
  check(front.tappable().empty(), "a tap held while the tabs moved takes another");
  check(says("Keyboard") && says("THROTTLE"), "a keyboard connected isn't offered, or changes what shows");
  front.character('k');
  check(says("Roll left") && !says("THROTTLE"), "the keys don't show with a keyboard");
  front.command(game::interface_command::accept);
  check(front.capturing_binding(), "a key can't be changed");
  front.set_keyboard_found(false);
  check(!front.capturing_binding() && says("THROTTLE") && !says("Keyboard"), "the keys stay once their keyboard has gone");
  // Nor does the notice of keys that can't be bound.
  front.set_keyboard_found(true);
  front.character('k');
  front.command(game::interface_command::accept);
  front.bind_input(corncob::platform::key::function(1));
  check(front.current_page() == game::interface_page::notice && says("F1-F4"), "F1 can be bound");
  front.set_keyboard_found(false);
  check(front.current_page() == game::interface_page::bindings && says("THROTTLE") && !says("F1-F4"), "a notice names keys once their keyboard has gone");
  front.set_keyboard_found(true);
  front.character('w');
  check(says("FIRE"), "the controls on foot don't show");
  // The letter of a key just bound chooses no tab.
  front.character('k');
  std::unique_ptr<game::session> none;
  bool sound{true};
  game::key_state keys{.game{none}, .front{front}, .sound_enabled{sound}};
  // Held a while, as UIKit has it: each repeat another press.
  auto strike{[&](char const letter){
    int const code{corncob::platform::key::letter(static_cast<char>(letter - 'a' + 'A'))};
    for(int n{0}; n != 3; ++n) {
      game::handle_key(keys, code, corncob::platform::key_action::press, 0);
      game::handle_letter(keys, static_cast<uint32_t>(letter), code);
    }
    game::handle_key(keys, code, corncob::platform::key_action::release, 0);
  }};
  for(char const letter : {'w', 'f', 'k'}) {
    front.command(game::interface_command::down);
    front.command(game::interface_command::accept);
    check(front.capturing_binding(), "no key can be changed after another");
    strike(letter);
    check(!front.capturing_binding() && says("Roll left") && !says("FIRE") && !says("THROTTLE"), "a key's own letter chooses a tab once it is bound");
  }
  // Nor does a key bound and still held take the next control, asked for meanwhile by a finger.
  front.command(game::interface_command::accept);
  game::handle_key(keys, corncob::platform::key::enter, corncob::platform::key_action::press, 0);
  check(!front.capturing_binding(), "a control doesn't take the key pressed for it");
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  game::handle_key(keys, corncob::platform::key::enter, corncob::platform::key_action::press, 0);
  check(front.capturing_binding(), "a key held as it is bound changes the next too");
  game::handle_key(keys, corncob::platform::key::enter, corncob::platform::key_action::release, 0);
  strike('q');
  check(!front.capturing_binding(), "the next control takes no key once the first's is let go");
  // Nor does one still held once another has been pressed.
  front.command(game::interface_command::accept);
  int const held{corncob::platform::key::letter('W')};
  game::handle_key(keys, held, corncob::platform::key_action::press, 0);
  strike('x');
  game::handle_key(keys, held, corncob::platform::key_action::press, 0);
  game::handle_letter(keys, 'w', held);
  // A computer gives each letter without its key, just after that was pressed or came again, and so it is taken for that one's.
  auto unnamed{[&](char const letter, corncob::platform::key_action const change){
    game::handle_key(keys, corncob::platform::key::letter(static_cast<char>(letter - 'a' + 'A')), change, 0);
    game::handle_letter(keys, static_cast<uint32_t>(letter), keys.pressed_key);
  }};
  unnamed('w', corncob::platform::key_action::repeat);
  check(!front.capturing_binding() && says("Roll left"), "a key held since it was bound chooses a tab after another was pressed");
  // Any other types meanwhile.
  unnamed('f', corncob::platform::key_action::press);
  check(says("THROTTLE") && !says("Roll left"), "no other key's letter does anything while a key just bound is held");
  unnamed('w', corncob::platform::key_action::repeat);
  check(says("THROTTLE"), "a key held since it was bound acts again after another's letter");
  // So does the keyboard on the screen, though the letter is the one held.
  game::handle_letter(keys, 'w', corncob::platform::key::unbound);
  check(says("FIRE"), "the screen's keyboard types nothing while a key just bound is held");
  game::handle_key(keys, corncob::platform::key::letter('F'), corncob::platform::key_action::release, 0);
  game::handle_key(keys, held, corncob::platform::key_action::release, 0);
  strike('w');
  check(says("FIRE"), "a letter chooses no tab after a key was bound");
  // A finger leaves a change: Back and its own row do only that, and what else it takes does as ever.
  auto touch{[&](std::string_view const name){
    front.render(frame);
    auto const spots{front.tappable()};
    auto const found{std::ranges::find(spots, name, [](auto const &spot){return name_of(spot);})};
    if(found == spots.end()) return false;
    return front.tap((found->left + found->right) / 2.0, (found->top + found->bottom) / 2.0) == name;
  }};
  front.character('k');
  for(auto const &[name, after] : {std::pair{"escape", "Roll left"}, {"0", "Roll left"}, {"f", "THROTTLE"}}) {
    front.character('k');
    check(touch("0") && front.capturing_binding(), "a tap on a control doesn't ask for its key");
    check(touch(name) && !front.capturing_binding() && says(after), std::format("a tap on {} while a key is asked for does nothing, or too much", name));
  }
  front.character('k');
  check(touch("0") && touch("1") && front.capturing_binding(), "a tap on another control while a key is asked for doesn't ask for that one's");
  check(touch("1") && !front.capturing_binding(), "a second tap on a control doesn't leave it as it was");
  front.character('w');
  // A controller goes from one to the next, and round.
  using enum game::interface_command;
  for(auto const &[way, shown] : {std::pair{next, "Roll left"}, {next, "THROTTLE"}, {previous, "Roll left"}, {previous, "FIRE"}, {previous, "THROTTLE"}, {next, "FIRE"}}) {
    front.command(way);
    check(says(shown), std::format("left and right don't lead to the controls with {}", shown));
  }
  front.command(next);
  front.command(accept);
  front.command(next);
  check(front.capturing_binding() && says("Roll left"), "right leaves a key's change for another tab");
  front.set_keyboard_found(false);
  check(says("FIRE"), "the keys stay once their keyboard has gone while one was changed, or lead to other controls than before");
  for(std::string_view const shown : {"THROTTLE", "FIRE"}) {
    front.command(next);
    check(says(shown), "right doesn't go round the controls with no keyboard");
  }
  front.set_keyboard_found(true);
  // A keyboard that goes while its keys don't show leaves the controls of whoever plays.
  front.character('k');
  front.command(game::interface_command::cancel);
  check(front.in_flight(), "the controls don't lead back to the flight");
  front.set_keyboard_found(false);
  front.set_walking(true);
  front.show_flight_help();
  check(says("FIRE") && !says("THROTTLE"), "the controls on foot don't show once a keyboard has gone in flight");
  front.command(game::interface_command::cancel);
  front.set_walking(false);
  front.show_flight_help();
  check(says("THROTTLE"), "the controls in flight don't show once a keyboard has gone");
  front.command(game::interface_command::cancel);
  // Every key that moves a text moves theirs: to its end and back, by a page and by a line.
  for(auto const &each : screens) {
    front.use_screen(ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height}));
    front.show_flight_help();
    auto told{[&](game::interface_command const by){
      front.command(by);
      front.render(frame);
      return std::string{front.page_words()};
    }};
    std::string const top{told(home)};
    std::string const bottom{told(end)};
    std::string const at{" on the " + std::string{each.name}};
    check(top != bottom && top.contains(ios::pad_words().flying.front().name) && bottom.contains(ios::pad_words().flying.back().name), "Home and End don't show the first control and the last" + at);
    check(told(home) == top && told(up) == top && told(page_up) == top, "Home doesn't lead back to the first control" + at);
    std::string const line{told(down)};
    std::string const leaf{told(page_down)};
    check(line != top && leaf != line && told(page_up) == line && told(up) == top, "a page or a line down and up again leads elsewhere" + at);
    int pages{0};
    while(told(page_down) != bottom && pages != 40) ++pages;
    check(pages < 30 && told(down) == bottom && told(page_down) == bottom, "Page Down doesn't come to the end and stay" + at);
    front.command(cancel);
  }
  // However they are opened, they are first those of who plays, on foot or in flight, and again once a keyboard goes as its
  // keys show, which were left open before.
  struct way_in {
    std::string_view name;
    std::function<void()> open;
  };
  std::vector<way_in> const ways{
    {"in flight", [&]{front.show_flight_help();}},
    {"from the paused menu", [&]{front.show_menu(); front.character('c');}},
    {"by F4 from the paused menu", [&]{front.show_menu(); front.command(help);}},
    {"by F4 from the score so far", [&]{front.show_current_score({}); front.command(help);}},
    {"from the options", [&]{front.show_menu(); front.character('o'); front.character('c'); front.command(accept);}},
  };
  auto leave{[&]{
    for(int n{0}; n != 5 && !front.in_flight(); ++n) front.command(cancel);
    check(front.in_flight(), "the controls don't lead back to the flight they were opened from");
  }};
  for(bool const walking : {true, false, true}) {
    for(auto const &way : ways) {
      std::string const how{std::format(" {}, {}", way.name, walking ? "on foot" : "in an aircraft")};
      front.set_walking(!walking);
      front.show_flight_help();
      leave();
      front.set_walking(walking);
      way.open();
      check(says("FIRE") == walking && says("THROTTLE") != walking, "the wrong controls open" + how);
      front.set_keyboard_found(true);
      front.character('k');
      leave();
      way.open();
      check(says("Roll left"), "the keys don't show again" + how);
      front.set_keyboard_found(false);
      check(says("FIRE") == walking && says("THROTTLE") != walking, "a keyboard that goes leaves the wrong controls" + how);
      leave();
    }
  }
  // With no flight, nobody walks.
  game::front_end grounded{assets, career, true};
  grounded.tell_touch(ios::pad_words());
  grounded.use_screen(ios::fill_screen(1210, 834, {0, 24, 1210, 790}));
  grounded.set_walking(true);
  grounded.command(help);
  grounded.render(frame);
  check(grounded.page_words().contains("THROTTLE"), "with no flight the controls open on foot");
  // Nor from More, whichever were looked at last.
  grounded.command(next);
  grounded.render(frame);
  check(grounded.page_words().contains("FIRE"), "the controls on foot can't be looked at");
  grounded.command(cancel);
  check(grounded.current_page() == game::interface_page::menu, "the controls don't lead back to the main menu");
  grounded.character('r');
  grounded.character('i');
  grounded.render(frame);
  check(grounded.current_page() == game::interface_page::bindings && grounded.page_words().contains("THROTTLE"), "with no flight the controls open on foot from More");
  // The original page stays where it was as one comes and goes.
  front.options().classic_menus = true;
  front.show_flight_help();
  for(int n{0}; n != 3; ++n) front.command(game::interface_command::down);
  render::framebuffer before;
  front.render(before);
  for(bool const found : {true, false}) {
    front.set_keyboard_found(found);
    render::framebuffer after;
    front.render(after);
    check(std::ranges::equal(before.pixels, after.pixels, {}, std::bit_cast<uint32_t, render::rgba_pixel>, std::bit_cast<uint32_t, render::rgba_pixel>), std::format("the original controls move as a keyboard {}", found ? "comes" : "goes"));
  }
}

void check_slalom(std::filesystem::path const &folder) {
  /// The slalom's course has markers to pass and no objectives, and no score is kept of it nor told as training's
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  resources::geometry_bank const geometry{resources::engine_data_asset(), true};
  game::front_end front{assets, career, true, true};
  auto flight{std::make_unique<game::session>(geometry, world::generate_slalom(geometry))};
  bool sound{true};
  game::key_state keys{.game{flight}, .front{front}, .sound_enabled{sound}};
  auto strike{[&](int const key){
    for(auto const change : {corncob::platform::key_action::press, corncob::platform::key_action::release}) game::handle_key(keys, key, change, 0);
  }};
  auto says{[&](std::string_view const words){
    render::framebuffer frame;
    front.render(frame);
    return front.page_words().contains(words);
  }};
  front.begin_flight();
  strike(corncob::platform::key::function(3));
  check(front.current_page() == game::interface_page::current_score && says("Slalom") && !says("Training"), "the slalom's score so far is told as another's");
  front.command(game::interface_command::accept);
  check(front.in_flight(), "the slalom's score doesn't lead back to the flight");
  front.show_menu(&flight->world(), flight->results());
  check(says("six markers") && !says("objectives"), "the slalom's pause tells of objectives");
  front.character('e');
  check(front.current_page() == game::interface_page::quit_confirmation && says("No score is kept.") && !says("It scores"), "ending the slalom promises a score");
}

void check_hidden_briefing(std::filesystem::path const &folder) {
  /// A device folded or unfolded while another page is over the briefing, the one that hides the game, a notice or the
  /// controls, has it in the new screen's shape, and on foot it tells of no box that isn't there
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  auto const world{world::load_theatre("morning")};
  std::array const shapes{ios::fill_screen(594, 432, {0, 0, 594, 432}), ios::fill_screen(951, 669, {0, 0, 951, 635})};
  for(size_t from{0}; from != shapes.size(); ++from) {
    std::array<std::string, 4> told;
    for(unsigned int hidden{0}; hidden != told.size(); ++hidden) {
      game::front_end front{assets, career, true};
      front.tell_touch(ios::pad_words());
      front.use_screen(shapes[hidden ? from : 1 - from]);
      front.begin_flight();
      front.show_intelligence(world);
      if(hidden) {
        if(hidden == 1) front.show_boss();
        if(hidden == 3) front.show_flight_help();
        if(hidden == 2) {
          // Settings that can't be kept.
          std::filesystem::remove(folder / "redux.cfg");
          std::filesystem::create_directory(folder / "redux.cfg");
          front.set_fullscreen(true);
          std::filesystem::remove(folder / "redux.cfg");
        }
        check(front.current_page() != game::interface_page::briefing, "nothing hides the briefing");
        front.use_screen(shapes[1 - from]);
        front.command(hidden == 2 ? game::interface_command::accept : game::interface_command::cancel);
      }
      check(front.current_page() == game::interface_page::briefing, "the briefing isn't back");
      render::framebuffer frame;
      front.render(frame);
      told[hidden] = front.page_words();
      for(auto const &spot : front.tappable()) told[hidden] += std::format("{} {} {} {}\n", spot.left, spot.top, spot.right, spot.bottom);
    }
    for(unsigned int hidden{1}; hidden != told.size(); ++hidden) check(told[0] == told[hidden], std::format("a briefing hidden in way {} as the screen changed keeps the old one's shape", hidden));
  }
  for(auto const &[aboard, desk] : {std::pair{true, false}, {false, false}, {false, true}}) {
    game::front_end front{assets, career, true};
    if(!desk) {
      front.tell_touch(ios::pad_words());
      front.use_screen(shapes[0]);
    }
    front.begin_flight();
    front.show_intelligence(world, game::tower_briefing::central_airfield, aboard);
    std::string words;
    render::framebuffer frame;
    do {
      front.render(frame);
      words += front.page_words();
    } while(front.drag(4) != 0);
    check(words.contains("with that box") == aboard && words.contains("once in an aircraft") != aboard && !words.contains("<CR>"), "the briefing tells wrongly how to start");
  }
}

void check_long_words(std::filesystem::path const &folder) {
  /// The largest numbers a report has and a mission of a long name are written over nothing beside them. Colours tell what is
  /// whose: nothing white is among a row's yellow number, nor anything of a cyan name among its box's yellow words
  resources::collection const assets{resources::front_end_asset()};
  static render::rgba_pixel constexpr white{255, 255, 255};
  static render::rgba_pixel constexpr yellow{255, 255, 85};
  static render::rgba_pixel constexpr cyan{85, 255, 255};
  auto same{[](render::rgba_pixel const &one, render::rgba_pixel const &other){return one.red == other.red && one.green == other.green && one.blue == other.blue;}};
  // Whether any of the first colour stands between the ends of what the second has in a line of the frame, up to there, in that
  // line or three units above or below it: a minus alone hides what it is over.
  auto among{[&](render::framebuffer const &frame, render::rgba_pixel const &first, render::rgba_pixel const &second, unsigned int const to){
    unsigned int constexpr near{6};                                            // The page is drawn twice as finely.
    for(unsigned int y{0}; y != frame.height; ++y) {
      auto const line{std::span{frame.pixels}.subspan(y * frame.width, frame.width)};
      unsigned int begin{0};
      unsigned int end{to};
      while(begin != end && !same(line[begin], second)) ++begin;
      while(begin != end && !same(line[end - 1], second)) --end;
      for(unsigned int beside{y - std::min(y, near)}; begin != end && beside != std::min(y + near + 1, frame.height); ++beside) {
        for(unsigned int x{begin}; x != end; ++x) if(same(frame.pixels[beside * frame.width + x], first)) return true;
      }
    }
    return false;
  }};
  std::string_view constexpr named{"Insult to Injury"};
  std::string const longer{"The Long and Winding Road to the Last of the Fuel Depots"};
  auto world{world::load_theatre("morning")};
  world.briefing.replace(world.briefing.find(named), named.size(), longer);
  auto longest{world::load_theatre("morning")};
  longest.briefing.replace(longest.briefing.find(named), named.size(), "The Long and Winding Road to the Very Last of the Enemy's Hidden Fuel Depots");
  for(auto const &each : screens) {
    auto const filled{ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height})};
    std::string const on{" on the " + std::string{each.name}};
    unsigned int const half{static_cast<unsigned int>(2 * filled.left + filled.width)}; // Decorations, yellow too, are right of it.
    for(unsigned int const kills : {4, 12345, 40000}) {
      std::filesystem::remove_all(folder);
      std::filesystem::create_directories(folder);
      game::campaign_store career{folder};
      career.create_pilot("Avery");
      game::front_end front{assets, career, true};
      front.use_screen(filled);
      front.begin_flight();
      game::sortie_statistics result;
      result.resource_kills = static_cast<uint16_t>(kills);
      game::pilot_record const before{*career.active_pilot()};
      career.finish_sortie("morning", world, result);
      front.finish_sortie(result, &before);
      std::set<game::interface_page> seen;
      for(int n{0}; n != 20 && front.current_page() != game::interface_page::menu; ++n) {
        render::framebuffer frame;
        front.render(frame);
        if(front.current_page() == game::interface_page::sortie_summary || front.current_page() == game::interface_page::post_mission_report) {
          seen.insert(front.current_page());
          check(front.page_words().contains(std::to_string(static_cast<int16_t>(kills))), std::format("the report doesn't tell of {}{}", kills, on));
          check(!among(frame, white, yellow, half), std::format("a report's {} is over its name{}", static_cast<int16_t>(kills), on));
        }
        front.command(game::interface_command::accept);
      }
      check(seen.size() == 2, "a report doesn't show" + on);
    }
    game::campaign_store career{folder};
    game::front_end front{assets, career, true};
    front.use_screen(filled);
    front.begin_flight();
    front.show_intelligence(world);
    render::framebuffer frame;
    front.render(frame);
    check(front.page_words().contains("Start there") && front.page_words().contains("The Long and"), "the long mission's box doesn't show" + on);
    check(!among(frame, cyan, yellow, frame.width), "a long mission's name is over its box's words" + on);
    // Words are told whole even where the page's edge cuts them, so each line is measured, by the smallest letters.
    front.command(game::interface_command::cancel);
    front.show_intelligence(longest);
    std::string words;
    do {
      front.render(frame);
      words += front.page_words();
    } while(front.drag(4) != 0);
    size_t most{0};
    for(auto const &line : std::views::split(words, '\n')) most = std::max(most, static_cast<size_t>(std::ranges::distance(line)));
    check(most * 8 <= static_cast<size_t>(filled.width - 38), std::format("a line of {} letters runs off the briefing{}", most, on));
    check(words.contains("Depots"), "the end of a long mission's name is told nowhere" + on);
  }
}

void check_low_missions(std::filesystem::path const &folder) {
  /// What a mission's panel tells is clear of its buttons on the lowest screen too: as much of the training mission's is
  /// drawn on each as on the largest, and nothing touches the buttons
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  auto same{[](render::rgba_pixel const &one, render::rgba_pixel const &other){return one.red == other.red && one.green == other.green && one.blue == other.blue;}};
  std::set<size_t> drawn;
  for(auto const &each : screens) {
    for(char const tab : {'t', 'e'}) {
      game::front_end front{assets, career, true};
      front.options().last_mission = game::flown_mission{.theatre{"morning"}, .airfield{}, .pilot{}};
      front.use_screen(ios::fill_screen(each.across, each.down, {each.left, each.top, each.width, each.height}));
      front.character('m');
      front.character(tab);
      render::framebuffer frame;
      front.render(frame);
      auto const spots{front.tappable()};
      auto const more{std::ranges::find(spots, decltype(game::menu_spot::act){'m'}, &game::menu_spot::act)};
      check(more != spots.end(), std::format("the missions have no More... on the {}", each.name));
      if(more == spots.end()) continue;
      size_t grey{0};
      size_t touching{0};
      size_t const foot{static_cast<size_t>(more->top) * 2};                   // The page is drawn twice as finely.
      for(size_t y{0}; y != foot; ++y) {
        for(size_t x{static_cast<size_t>(front.page_size().width)}; x != frame.width; ++x) {
          auto const &pixel{frame.pixels[y * frame.width + x]};
          if(!same(pixel, graphics::page_canvas::grey)) continue;
          ++grey;
          if(y + 2 >= foot) ++touching;
        }
      }
      check(grey != 0 && touching == 0, std::format("a mission's words run under its buttons on the {}", each.name));
      if(tab == 't') drawn.insert(grey);
    }
  }
  check(drawn.size() == 1, "the training mission's words aren't whole on every screen");
}

void check_pad_words() {
  /// Every button that the pad has in flight or on foot is told of, by the name it bears
  auto const words{ios::pad_words()};
  auto told{[&](std::string const &name){
    return std::ranges::any_of(std::array{&words.flying, &words.walking}, [&](auto const *const list){return std::ranges::find(*list, name, &game::touch_words::control::name) != list->end();});
  }};
  std::set<std::string> names;
  for(auto const &weapon : ios::pad_weapons) names.insert(weapon.label);
  for(auto const &action : ios::pad_actions) names.insert(action.label);
  for(auto const context : {ios::pad_context::flight, ios::pad_context::walking}) {
    ios::pad pad;
    pad.resize(1210, 834, {0, 24, 1210, 790}, 0);
    pad.show({.context{context}, .sensitivity{}, .available{ios::control_set{}.set()}, .lit{}, .pages{true}, .gauges{}}, 0);
    // With the pop-out's too.
    for(bool const open : {false, true}) {
      pad.show_more(open, 0);
      for(auto const &key : pad.keys()) {
        if(std::ranges::all_of(key.label, [](char const letter){return letter >= 'A' && letter <= 'Z';}) && !key.label.empty()) names.insert(key.label);
      }
    }
  }
  for(auto const &name : names) check(told(name), "nothing tells of the button " + name);
  check(names.size() >= 30, std::format("only {} buttons were found in the pad", names.size()));
}

void check_ending_score(std::filesystem::path const &folder) {
  /// What the flight would score once landed is told only of a pilot who can still land
  game::campaign_store career{folder};
  resources::collection const assets{resources::front_end_asset()};
  auto const world{world::load_theatre("morning")};
  using enum game::sortie_status;
  for(auto const &[end, offered] : {std::pair{ejected, true}, {captured, false}, {killed, false}, {rescued, false}}) {
    game::front_end front{assets, career, true};
    front.begin_flight();
    game::sortie_statistics result{.objectives_completed{2}};
    result.mark(end);
    front.show_menu(&world, result);
    front.character('e');
    render::framebuffer frame;
    front.render(frame);
    check(front.page_words().contains("It scores ") && front.page_words().contains("it would score") == offered, std::format("a flight whose pilot's end is {} tells the wrong score", std::to_underlying(end)));
  }
  // Training's aim is the saucer while that is there, and then what is left.
  auto field{world::load_theatre("morning")};
  field.training = true;
  std::erase_if(field.objects, [](auto const &object){return object.type == world::object_type::objective_saucer;});
  auto saucer{field.objects.front()};
  saucer.type = world::object_type::objective_saucer;
  saucer.flags = std::to_underlying(world::object_flag::present);
  field.objects.push_back(saucer);
  for(bool const there : {true, false}) {
    if(!there) field.objects.back().flags |= std::to_underlying(world::object_flag::objective_complete);
    game::front_end trained{assets, career, true};
    trained.begin_flight();
    trained.show_menu(&field);
    render::framebuffer paused;
    trained.render(paused);
    check(trained.page_words().contains("Destroy the flying saucer.") == there && trained.page_words().contains("left") != there, std::format("training's pause tells the wrong aim: {}", trained.page_words()));
  }
  // Building a world keeps none, and says so.
  game::front_end front{assets, career, true};
  for(char const letter : {'m', 'm', 'o', 'o'}) front.character(static_cast<unsigned char>(letter));
  front.character('b');
  auto const launch{front.take_launch()};
  check(launch && launch->editing, "no world opens to be built");
  front.begin_flight();
  front.show_menu(&world);
  front.character('e');
  render::framebuffer frame;
  front.render(frame);
  check(front.page_words().contains("as you have built it") && front.page_words().contains("No score is kept."), "ending the building of a world doesn't say what is kept");
  // A demonstration isn't taken for training, nor for a flight in the world that is active, which is in the other worlds as it is.
  std::string const other{world::theatres(world::theatre_group::other_worlds).front().name};
  career.select_campaign(world::campaign_id::other_worlds);
  if(career.pilots().empty()) career.create_pilot("Avery");
  // The pilot's best is from another of them.
  std::string const another{world::theatres(world::theatre_group::other_worlds)[1].name};
  game::sortie_statistics better{.objectives_completed{4}};
  better.mark(home);
  better.mark(landed);
  career.open_theatre(another, world::load_theatre(another));
  career.finish_sortie(another, world::load_theatre(another), better);
  career.open_theatre(other, world::load_theatre(other));
  game::front_end watched{assets, career, true};
  for(char const letter : {'r', 'd', '1'}) watched.character(static_cast<unsigned char>(letter));
  auto const recorded{watched.take_launch()};
  check(recorded && !recorded->recording.empty(), "no demonstration starts");
  watched.begin_flight();
  watched.show_current_score({});
  watched.render(frame);
  check(watched.page_words().contains("Demonstration") && !watched.page_words().contains("Training mission"), "a demonstration's score is told as training's");
  auto const worlds{career.theatres()};
  check(!worlds.empty() && career.active_theatre().has_value(), "no world is active during the demonstration");
  if(worlds.empty()) return;
  // One that the command line starts, which no menu launched, is for the world that is active, as its report is, and is told of
  // beside that world's record.
  game::sortie_statistics earlier{.objectives_completed{2}};
  earlier.mark(home);
  earlier.mark(landed);
  career.finish_sortie(other, world::load_theatre(other), earlier);
  auto const best{career.theatres()[*career.active_theatre()].pilot.best_sortie_score()};
  check(best > 0 && best != career.active_pilot()->best_sortie_score(), std::format("the world's best score, {}, is the pilot's too", best));
  game::front_end started{assets, career, true, true};
  started.begin_flight();
  started.show_current_score({});
  started.render(frame);
  check(started.page_words().contains(worlds[*career.active_theatre()].title), "a flight from the command line isn't told of as in the active world");
  check(started.page_words().contains(std::format("Best {}\n", best)), "a flight from the command line isn't told of beside the active world's record");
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
    place(3);
    game::menu_touch touch{front};
    touch.frame(10);
    touch.press({x, y}, 12);
    touch.frame(12.9);
    touch.release({x, y}, 13.1);
    check(front.current_page() == game::interface_page::menu, "a thumb that rested since before the last frame asks to end the sortie" + on);
    place(3);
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

void check_told_taps() {
  /// The line by which the simulator's runs find what to touch, as simulator-steps.sh reads it
  std::array const targets{ios::tap_target{"item 3", 437, 301.46}, ios::tap_target{"MENU", 844, 30}};
  check(ios::tell_taps("menu", 874, 402, targets) == "on menu of 874x402 points; item 3 437.0 301.5; MENU 844.0 30.0", "what there is to tap is told otherwise");
  check(ios::tell_taps("outcome", 874, 402, {}) == "on outcome of 874x402 points", "a page with nothing to tap is told otherwise");
}

} // anonymous namespace

int main(int const count, char const *const *const arguments) {
  /// All of it, or the part named, which ctest runs beside the others
  std::string_view const part{count == 3 ? arguments[2] : ""};
  if(count < 2 || count > 3 || !std::set<std::string_view>{"", "ground", "flight", "buttons"}.contains(part)) {
    std::cerr << "Usage: menu_settings_checks FOLDER [ground|flight|buttons]\n";
    return EXIT_FAILURE;
  }
  if(part.empty() || part == "ground") check_ground_pages(arguments[1]);
  if(part.empty() || part == "flight") check_flight_pages(arguments[1]);
  if(part.empty() || part == "buttons") {
    check_guard();
    check_steps();
    check_told_taps();
    check_places();
    check_pages(arguments[1]);
    check_ending(arguments[1]);
    check_pictures(arguments[1]);
    check_radio(arguments[1]);
    check_keyboard(arguments[1]);
    check_slalom(arguments[1]);
    check_hidden_briefing(arguments[1]);
    check_long_words(arguments[1]);
    check_low_missions(arguments[1]);
    check_pad_words();
    check_typing(arguments[1]);
    check_scores(arguments[1]);
    check_training_told(arguments[1]);
    check_training_kept(arguments[1]);
    check_ending_score(arguments[1]);
    check_no_screen();
    check_folding(arguments[1]);
  }
  if(failures == 0) std::cout << "the menus' settings buttons: all checks passed\n";
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
