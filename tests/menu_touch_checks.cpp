#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include "game/front_end.h"
#include "game/menu_pointer.h"
#include "game/menu_touch.h"
#include "platform/storage.h"
#include "render/framebuffer.h"
#include "resources/assets.h"
#include "world/airfields.h"

namespace {

namespace game = corncob::game;
namespace render = corncob::render;
namespace world = corncob::world;
using game::interface_page;
using enum game::interface_command;

unsigned int failures{0};

void check(bool const passed, std::string const &what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

void check_pointer() {
  /// Made-up presses on a page that shows at 10 seconds
  game::menu_pointer pointer;
  pointer.opened(10.0);
  pointer.press(100, 100, 10.2);
  check(!pointer.release(100, 100), "a press as the page opens is no tap");
  pointer.press(100, 100, 10.25);
  check(pointer.release(100, 100), "one once it has settled is");
  check(!pointer.release(100, 100), "a press lifts once");
  pointer.opened(20.0, game::menu_pointer::settling_after_flight);
  pointer.press(100, 100, 20.9);
  check(!pointer.release(100, 100), "a page after flight settles for longer");
  pointer.press(100, 100, 30.0);
  pointer.opened(30.1);
  check(pointer.move(100, 0) == 0 && !pointer.release(100, 100), "a press doesn't outlive its page");

  pointer.press(100, 100, 40.0);
  check(pointer.move(108, 92) == 0 && pointer.release(108, 92), "a tap may stray 8 pixels");
  pointer.press(100, 100, 40.0);
  check(pointer.move(100, 91) == 0 && pointer.move(100, 100) == 0 && !pointer.release(100, 100), "a drag that comes back is no tap");
  pointer.press(100, 100, 40.0);
  check(!pointer.release(100, 60), "nor is one seen only as it lifts");
  pointer.press(100, 100, 40.0);
  check(pointer.move(120, 100) == 0 && !pointer.release(120, 100), "a drag to the side is no tap, and scrolls nothing");

  pointer.press(100, 100, 40.0);
  int rows{0};
  for(double y{100}; y > 20; y -= 3) rows += pointer.move(100, y);
  check(rows == 4, std::format("dragging up 78 pixels a little at a time scrolls 4 rows on, not {}", rows));
  rows += pointer.move(100, 133);
  check(rows == -2, std::format("and then down to 33 below its start, 2 rows back from it, not {}", rows));
  pointer.press(300, 300, 41.0);
  check(pointer.move(100, 100) == 2, "a second press doesn't move the first");
  pointer.cancel();
  check(pointer.move(100, 0) == 0 && !pointer.release(100, 100), "a press cancelled is gone");
}

void check_places() {
  /// The corners and the middle of a menu, placed as each window places it
  render::video_size constexpr menu{640, 400};
  for(auto const aspect : {render::display_aspect::square_pixels, render::display_aspect::crt}) {
    for(auto const &[width, height] : {std::pair{640, 400}, {1280, 800}, {1920, 1080}, {1000, 1900}, {500, 300}}) {
      auto const placed{render::fit_viewport(width, height, 640, 400, aspect)};
      for(auto const &[x, y] : {std::pair{0.0, 0.0}, {320.0, 200.0}, {640.0, 400.0}, {112.0, 316.5}}) {
        auto const back{render::point_in_frame(placed.x + x * placed.width / 640.0, placed.y + y * placed.height / 400.0, placed.x, placed.y, placed.width, placed.height, menu)};
        check(std::abs(back.x - x) < 1e-9 && std::abs(back.y - y) < 1e-9, std::format("{},{} of the menu isn't found again in a window of {}x{}", x, y, width, height));
        auto const there{render::point_on_screen({x, y}, placed.x, placed.y, placed.width, placed.height, menu)};
        check(std::abs(there.x - (placed.x + x * placed.width / 640.0)) < 1e-9 && std::abs(there.y - (placed.y + y * placed.height / 400.0)) < 1e-9,
              std::format("{},{} of the menu is told elsewhere in a window of {}x{}", x, y, width, height));
      }
    }
  }
  for(auto const &[width, height] : {std::pair{0, 0}, {0, 10}, {10, 0}}) {
    auto const nowhere{render::point_in_frame(5, 5, 0, 0, width, height, menu)};
    check(nowhere.x < 0 && nowhere.y < 0, "a point is in a frame that isn't shown");
  }
}

// The pictures of menus that are gone, for the next to draw on: a new one for each takes longer than drawing on it.
std::vector<render::framebuffer> spare_frames;

render::framebuffer spare_frame() {
  if(spare_frames.empty()) return {};
  auto frame{std::move(spare_frames.back())};
  spare_frames.pop_back();
  return frame;
}

// The menus over a career of their own, in a folder of theirs.
struct menus {
  std::filesystem::path folder;
  corncob::resources::collection assets{corncob::resources::front_end_asset()};
  game::campaign_store career;
  game::front_end front;
  render::framebuffer frame{spare_frame()};

  explicit menus(std::filesystem::path const &folder) :
    folder{folder},
    career{folder},
    front{assets, career, true} {
  }
  ~menus() {
    spare_frames.push_back(std::move(frame));
  }
  menus(menus const &) = delete;
  menus &operator=(menus const &) = delete;

  // Letters typed, with a newline for Enter and a tilde for Escape.
  void type(std::string_view const letters) {
    for(char const letter : letters) {
      if(letter == '\n') front.command(accept);
      else if(letter == '~') front.command(cancel);
      else front.character(static_cast<unsigned char>(letter));
    }
  }
  void draw() {
    front.render(frame);
  }
  // Taps the middle of what is there.
  std::optional<std::string> tap(game::menu_spot const &spot) {
    return front.tap((spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0);
  }
};

std::string name_of(decltype(game::menu_spot::act) const &act) {
  if(auto const *const choice{std::get_if<unsigned int>(&act)}) return std::to_string(*choice);
  if(auto const *const letter{std::get_if<char>(&act)}) return *letter == ' ' ? "space" : std::string{*letter};
  if(auto const *const step{std::get_if<game::menu_step>(&act)}) return std::to_string(step->choice) + (step->by < 0 ? "-" : "+");
  switch(std::get<game::interface_command>(act)) {
  case accept:
    return "enter";
  case cancel:
    return "escape";
  case details:
    return "insert";
  case up:
    return "up";
  case down:
    return "down";
  case previous:
    return "left";
  case next:
    return "right";
  case game::interface_command::any_key:
    return "any";
  default:
    return "?";
  }
}

// The same by the keys: a choice by the arrows, and Enter where the tap takes it.
void press_keys(menus &shown, game::menu_spot const &spot) {
  auto &front{shown.front};
  if(auto const *const choice{std::get_if<unsigned int>(&spot.act)}) {
    if(front.current_page() == interface_page::mission) front.command(cancel);
    front.command(home);
    if(front.current_page() == interface_page::briefing) {
      // Enter takes the first start that shows.
      auto shows{[&]{
        shown.draw();
        for(auto const &each : front.tappable()) if(auto const *const start{std::get_if<unsigned int>(&each.act)}) return *start == *choice;
        return false;
      }};
      for(int n{0}; n != 200 && !shows(); ++n) front.command(down);
      front.command(accept);
      return;
    }
    if(front.current_page() == interface_page::menu && front.fills_screen()) {
      // Two rows of two under the first.
      for(unsigned int n{0}; n != (*choice + 1) / 2; ++n) front.command(down);
      if(*choice != 0 && *choice % 2 == 0) front.command(next);
    } else {
      for(unsigned int n{0}; n != *choice; ++n) front.command(down);
    }
    if(spot.answer != game::menu_spot::tapped::shows) front.command(accept);
  } else if(auto const *const letter{std::get_if<char>(&spot.act)}) {
    front.character(static_cast<unsigned char>(*letter));
  } else if(auto const *const step{std::get_if<game::menu_step>(&spot.act)}) {
    front.command(home);
    for(unsigned int n{0}; n != step->choice; ++n) front.command(down);
    front.command(step->by < 0 ? previous : next);
  } else {
    front.command(std::get<game::interface_command>(spot.act));
  }
}

std::map<std::string, std::string> files_in(std::filesystem::path const &folder) {
  std::map<std::string, std::string> found;
  for(auto const &entry : std::filesystem::recursive_directory_iterator{folder}) {
    if(!entry.is_regular_file()) continue;
    auto const bytes{corncob::platform::read_binary(entry.path())};
    found.emplace(entry.path().lexically_relative(folder).string(), std::string{bytes.begin(), bytes.end()});
  }
  return found;
}

// What differs between two menus, or nothing.
std::string difference(menus &one, menus &other, bool const pictured = true) {
  if(one.front.current_page() != other.front.current_page()) {
    return std::format("page {} rather than {}", std::to_underlying(one.front.current_page()), std::to_underlying(other.front.current_page()));
  }
  if(one.front.quitting() != other.front.quitting()) return "quitting";
  if(one.front.capturing_binding() != other.front.capturing_binding()) return "waiting for a binding";
  auto const launch{one.front.take_launch()};
  auto const expected{other.front.take_launch()};
  if(launch.has_value() != expected.has_value()) return "a launch";
  if(launch && (launch->theatre != expected->theatre || launch->invincible != expected->invincible || launch->comments != expected->comments
                || launch->reserve_aircraft != expected->reserve_aircraft || launch->airfield != expected->airfield || launch->editing != expected->editing
                || launch->recording != expected->recording || launch->two_players != expected->two_players || launch->training.has_value() != expected->training.has_value())) return "the launch";
  if(one.front.take_finish() != other.front.take_finish()) return "the sortie's end";
  if(one.front.take_map() != other.front.take_map()) return "the map";
  if(files_in(one.folder) != files_in(other.folder)) return "the career's files";
  // A page of the folder's name differs with it.
  if(one.front.current_page() == interface_page::notice) return {};
  if(one.front.in_flight() || !pictured) return {};
  one.draw();
  other.draw();
  auto same{[](render::rgba_pixel const &a, render::rgba_pixel const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;}};
  return std::ranges::equal(one.frame.pixels, other.frame.pixels, same) ? "" : "the picture";
}

// A page, how to come to it, and what it has to tap, by name.
struct scenario {
  std::string name;
  std::string career;
  std::function<void(menus &)> open;
  interface_page page;
  std::string items;
  bool scrolled{false};                                                        // By a drag, which the arrows scroll otherwise than.
  bool original{false};                                                        // One of the pages of 1992.
};

// Whether a page is only read, so that a place beside what there is to tap goes on too.
bool only_read(scenario const &chosen) {
  using enum interface_page;
  return std::set{high_scores, sortie_summary, post_mission_report, career_announcement, campaign_victory, current_score}.contains(chosen.page) || chosen.name == "the new tower's briefing, empty" || chosen.name == "a pilot alive already, told anew";
}

std::function<void(menus &)> typed(std::string letters) {
  return [letters = std::move(letters)](menus &shown){shown.type(letters);};
}

std::string numbers(unsigned int const count, unsigned int const first = 0) {
  std::string all;
  for(unsigned int n{first}; n != first + count; ++n) all += (n == first ? "" : " ") + std::to_string(n);
  return all;
}

// The careers the pages need, each in a folder to copy.
void make_careers(std::filesystem::path const &folder) {
  auto const pristine{world::load_theatre("morning")};
  game::sortie_statistics uncounted;
  uncounted.mark(game::sortie_status::invincible);
  auto complete{pristine};
  for(auto &object : complete.objects) object.flags |= std::to_underlying(world::object_flag::objective_complete);
  auto bare{pristine};
  for(auto &object : bare.objects) {
    if(object.type == world::object_type::aircraft) object.flags |= 0x100;
  }
  auto make{[&](std::string const &name, std::function<void(game::campaign_store &)> const &fill){
    game::campaign_store career{folder / name};
    career.keyboard_control(true);
    fill(career);
  }};
  make("new", [](auto &){});
  make("pilots", [&](auto &career){
    for(int n{0}; n != 20; ++n) career.create_pilot("Pilot " + std::to_string(n), n == 0);
    career.activate(0);
    for(int n{0}; n != 8; ++n) career.open_theatre("dusk", world::load_theatre("dusk"));
    career.open_theatre("morning", pristine);
  });
  make("complete", [&](auto &career){
    career.create_pilot("Finished");
    career.open_theatre("dusk", world::load_theatre("dusk"));
    career.open_theatre("morning", pristine);
    career.finish_sortie("morning", complete, uncounted);
  });
  make("bare", [&](auto &career){
    career.create_pilot("Stranded");
    career.open_theatre("morning", pristine);
    career.finish_sortie("morning", bare, uncounted);
  });
  make("dead", [&](auto &career){
    career.create_pilot("Dead");
    career.open_theatre("morning", pristine);
    game::sortie_statistics fatal;
    fatal.mark(game::sortie_status::killed);
    career.finish_sortie("training", pristine, fatal);
    career.deactivate();
  });
  make("general", [&](auto &career){
    career.create_pilot("General");
    career.select_campaign(world::campaign_id::other_worlds);
    for(auto const &definition : world::other_worlds_catalog) {
      if(!definition.required) continue;
      auto freed{world::load_theatre(definition.name)};
      for(auto &object : freed.objects) object.flags |= std::to_underlying(world::object_flag::objective_complete);
      career.open_theatre(definition.name, freed);
      career.finish_sortie(definition.name, freed, {.objectives_completed{20}});
    }
  });
}

std::vector<scenario> scenarios() {
  using enum interface_page;
  auto flying{[](std::function<void(game::front_end &)> then){
    return [then = std::move(then)](menus &shown){
      shown.front.begin_flight();
      then(shown.front);
    };
  }};
  auto dragged{[](std::string letters, int const rows){
    return [letters = std::move(letters), rows](menus &shown){
      shown.type(letters);
      shown.front.drag(rows);
    };
  }};
  auto report{[](menus &shown){
    game::sortie_statistics result;
    result.mark(game::sortie_status::landed);
    shown.front.finish_sortie(result);
    while(shown.front.current_page() != sortie_summary) shown.front.command(accept);
  }};
  // The pages after a flight that made a recruit a general, up to one.
  auto promoted{[](interface_page const last){
    return [last](menus &shown){
      game::sortie_statistics result;
      result.mark(game::sortie_status::landed);
      shown.career.select_campaign(world::campaign_id::other_worlds);
      game::pilot_record const recruit;
      shown.front.finish_sortie(result, &recruit);
      for(int n{0}; n != 40 && shown.front.current_page() != last; ++n) shown.front.command(accept);
    };
  }};
  auto offered{[](bool const controller){
    return [controller](menus &shown){shown.front.offer_two_players(controller);};
  }};
  // The same after a flight the menus launched, which they offer again.
  auto flown{[report](std::string letters){
    return [report, letters = std::move(letters)](menus &shown){
      shown.type("mtf");
      shown.front.take_launch();
      shown.front.begin_flight();
      report(shown);
      shown.type(letters);
    };
  }};
  std::vector<scenario> all{
    {"the original main menu", "pilots", typed(""), menu, numbers(11)},
    {"the original main menu with two players", "pilots", offered(true), menu, numbers(12)},
    {"the original main menu with two players and no controller", "pilots", offered(false), menu, numbers(12)},
    {"paused menu", "pilots", flying([](auto &front){front.show_menu();}), menu, numbers(4)},
    {"end of the sortie", "pilots", flying([](auto &front){front.ask_to_end_sortie();}), quit_confirmation, numbers(2)},
    {"campaigns", "pilots", typed("s"), campaigns, numbers(9)},
    {"demonstrations", "pilots", typed("sd"), demonstrations, numbers(4)},
    {"Earth's worlds", "pilots", typed("se"), new_theatre, "0 1 2 3 enter escape left right b"},
    {"other worlds", "pilots", typed("so"), new_theatre, "0 1 2 3 4 5 enter escape left right b"},
    {"practice worlds", "pilots", typed("sp"), new_theatre, "0 1 2 enter escape left right b"},
    {"roster", "pilots", typed("d"), roster, numbers(9)},
    {"pilots to activate", "pilots", typed("da"), interface_page::pilots, numbers(14) + " enter"},
    {"pilots to delete", "pilots", typed("dl"), interface_page::pilots, numbers(14) + " enter"},
    {"pilots to rename", "pilots", typed("dn"), interface_page::pilots, numbers(14) + " enter"},
    {"deleting a pilot", "pilots", typed("dl\n"), pilot_delete, "enter escape"},
    {"activating a new pilot", "pilots", typed("dcSomebody\n"), pilot_activate, "y n"},
    {"activating a pilot named with backslashes", "pilots", typed("dcA\\B\\C\n"), pilot_activate, "y n"},
    {"a dead pilot", "dead", typed("da\n"), unavailable_pilot, "y n"},
    {"resurrecting a pilot", "dead", typed("de\n"), pilot_resurrect, "enter escape"},
    {"activating a resurrected pilot", "dead", typed("de\n\n"), resurrect_activate, "y n"},
    {"a pilot alive already", "pilots", typed("de\n"), unavailable_pilot, ""},
    {"pilot's medals", "pilots", typed("dv"), records, "up down insert enter"},
    {"pilot's statistics", "pilots", [](menus &shown){shown.type("dv"); shown.front.command(details);}, records, "up down insert enter"},
    {"combat", "pilots", typed("c"), theatres, numbers(10)},
    {"open worlds", "pilots", typed("ca"), open_theatre, numbers(6) + " enter"},
    {"worlds to delete", "pilots", typed("cd"), theatre_delete, numbers(6) + " enter"},
    {"worlds' records", "pilots", typed("cv"), theatre_records, numbers(6) + " enter"},
    {"a world's report", "pilots", typed("cv\n"), theatre_records, "up down enter"},
    {"deleting a finished world", "complete", [](menus &shown){shown.type("cd"); shown.front.command(down); shown.type("\n");}, completed_theatre, "y escape"},
    {"a finished world", "complete", typed("cf"), no_objectives, "escape enter"},
    {"no aircraft", "bare", typed("cf\n"), no_aircraft, "p enter escape space"},
    {"airfield", "pilots", typed("cf"), starting_airfield, "enter i escape"},
    {"airfields", "pilots", typed("so\nf"), starting_airfield, "enter i " + numbers(9) + " escape"},
    {"airfield's details", "pilots", typed("cfi"), airfield_information, "enter"},
    {"training", "pilots", typed("t"), training, numbers(7)},
    {"training's enemies", "pilots", typed("tn"), training_counts, numbers(4)},
    {"training's skill", "pilots", typed("tw"), training_wickedness, numbers(4)},
    {"training's number", "pilots", typed("tw\n"), training_value, ""},
    {"training's briefing", "pilots", typed("tf"), mission_briefing, "enter escape"},
    {"options", "pilots", typed("o"), control_setup, numbers(19)},
    {"controls", "pilots", typed("o\n"), bindings, numbers(12) + " +2"},
    {"scores", "pilots", typed("h"), high_score_menu, numbers(6)},
    {"high scores", "pilots", typed("hs"), high_scores, ""},
    {"scores to delete", "pilots", typed("hd"), score_delete, numbers(5)},
    {"deleting scores", "pilots", typed("hds"), score_delete_confirmation, "enter escape"},
    {"manual's chapters", "pilots", typed("v"), documentation, "enter escape"},
    {"a chapter", "pilots", typed("v3\n"), documentation, "enter escape"},
    {"a menu's information", "pilots", typed("i"), menu_information, "enter escape"},
    {"hints", "pilots", typed("sh"), registration, "enter escape"},
    {"registration", "pilots", typed("r"), registration, "enter escape"},
    {"a notice", "new", typed("da"), notice, ""},
    {"sortie's summary", "pilots", report, sortie_summary, ""},
    {"mission's report", "pilots", [report](menus &shown){report(shown); shown.type("\n");}, post_mission_report, ""},
    {"a flight's outcome", "general", promoted(outcome), outcome, ""},
    {"a promotion", "general", promoted(career_announcement), career_announcement, ""},
    {"the campaign's victory", "general", promoted(campaign_victory), campaign_victory, ""},
    {"title animation", "pilots", typed("st"), title, ""},
    {"the ending", "pilots", [](menus &shown){shown.front.begin_ending({}, std::array<render::rgba_pixel, 16>{});}, ending, ""},
    {"a radio message", "pilots", [](menus &shown){
      // Over the flight's last frame, in place of which the main menu's does.
      shown.draw();
      shown.front.begin_flight();
      shown.front.show_radio(corncob::resources::radio_notice::training, shown.frame);
    }, radio, ""},
    {"score so far", "pilots", flying([](auto &front){front.show_current_score({});}), current_score, ""},
    {"tower's briefing", "pilots", flying([](auto &front){front.show_intelligence(world::load_theatre("morning"));}), briefing, "enter escape"},
    {"empty tower's briefing", "pilots", flying([](auto &front){
      auto world{world::load_theatre("morning")};
      world.briefing.clear();
      front.show_intelligence(world);
    }), briefing, ""},
    {"short tower's briefing", "pilots", flying([](auto &front){
      auto scenery{world::load_theatre("morning")};
      scenery.briefing = "The theatre.\n";
      for(unsigned int n{0}; n != world::airfield_count; ++n) scenery.briefing += "\f\nOne line of an airfield's.\n";
      front.show_intelligence(scenery);
    }), briefing, "enter"},
    {"pilots to activate, dragged", "pilots", dragged("da", 3), interface_page::pilots, numbers(14, 3) + " enter", true},
    {"pilots to delete, dragged", "pilots", dragged("dl", 100), interface_page::pilots, numbers(14, 6) + " enter", true},
    {"other worlds, dragged", "pilots", dragged("so", 3), new_theatre, numbers(6, 3) + " enter escape left right b", true},
    {"other worlds' end", "pilots", dragged("so", 100), new_theatre, numbers(6, 9) + " enter escape left right b", true},
    {"open worlds, dragged", "pilots", dragged("ca", 2), open_theatre, numbers(6, 2) + " enter", true},
    {"open worlds' end", "pilots", dragged("ca", 100), open_theatre, numbers(6, 3) + " enter", true},
    {"worlds to delete, dragged", "pilots", dragged("cd", 3), theatre_delete, numbers(6, 3) + " enter", true},
    {"worlds' records, dragged", "pilots", dragged("cv", 1), theatre_records, numbers(6, 1) + " enter", true},
    {"worlds' records' end", "pilots", dragged("cv", 100), theatre_records, numbers(6, 3) + " enter", true},
    {"options, dragged", "pilots", dragged("o", 3), control_setup, numbers(19, 3), true},
    {"options' end", "pilots", dragged("o", 100), control_setup, numbers(19, 15), true},
    {"controls, dragged", "pilots", dragged("o\n", 12), bindings, numbers(12, 12) + " +2", true},
    {"controls, dragged again", "pilots", dragged("o\n", 24), bindings, numbers(12, 24) + " +2", true},
    {"controls' end", "pilots", dragged("o\n", 100), bindings, numbers(12, 32) + " +2", true},
    {"DOS", "pilots", flying([](auto &front){front.show_boss();}), boss, ""},
  };
  for(auto &each : all) {
    each.original = true;
    each.open = [open = std::move(each.open)](menus &shown){
      shown.front.options().classic_menus = true;
      open(shown);
    };
  }
  // An option's row, and the steps of its value.
  auto options{[](unsigned int const count, unsigned int const first = 0, bool const keys = false){
    std::string items{"c g s a"};
    for(unsigned int n{first}; n != first + count; ++n) items += n == 0 && keys ? " 0" : std::format(" {0} {0}- {0}+", n);
    return items + " escape";
  }};
  all.append_range(std::vector<scenario>{
    {"main menu", "pilots", typed(""), menu, numbers(5) + " escape"},
    {"more", "pilots", typed("r"), more, numbers(12) + " escape"},
    {"more with two players", "pilots", [offered](menus &shown){shown.type("r"); offered(true)(shown);}, more, numbers(13) + " escape"},
    {"more with two players and no controller", "pilots", [offered](menus &shown){shown.type("r"); offered(false)(shown);}, more, numbers(13) + " escape"},
    {"leaving", "pilots", typed("~"), leaving, numbers(2) + " escape"},
    {"graphics", "pilots", typed("o"), control_setup, options(9)},
    {"controls' options", "pilots", typed("oc"), control_setup, options(4, 0, true)},
    {"sound", "pilots", typed("os"), control_setup, options(3)},
    {"game", "pilots", typed("oa"), control_setup, options(5)},
    {"graphics, dragged", "pilots", dragged("o", 7), control_setup, options(9, 7), true},
    {"graphics' end", "pilots", dragged("o", 100), control_setup, options(9, 13), true},
    {"options, paused", "pilots", flying([](auto &front){front.show_menu(); front.command(down); front.command(accept);}), control_setup, options(9)},
    {"demonstrations from more", "pilots", typed("rd"), demonstrations, numbers(3) + " escape"},
    {"hints from more", "pilots", typed("rh"), registration, "escape"},
    {"builder's manual from more", "pilots", typed("ru"), registration, "escape"},
    {"registration from more", "pilots", typed("rr"), registration, "escape"},
    {"manual from more", "pilots", typed("rm"), documentation, numbers(13) + " escape"},
    {"manual from more, dragged", "pilots", dragged("rm", 100), documentation, numbers(13, 4) + " escape", true},
    {"a chapter from more", "pilots", typed("rm3\n"), documentation, "enter escape"},
    {"the last chapter from more", "pilots", typed("rm17\n"), documentation, "enter escape"},
    {"information from more", "pilots", typed("ri"), menu_information, "escape"},
    {"the new roster", "pilots", typed("p"), roster, numbers(7) + " escape"},
    {"the new pilots to activate", "pilots", typed("pa"), interface_page::pilots, numbers(13) + " enter escape"},
    {"the new pilots to activate, dragged", "pilots", dragged("pa", 4), interface_page::pilots, numbers(13, 4) + " enter escape", true},
    {"the new pilots to delete", "pilots", typed("pl"), interface_page::pilots, numbers(13) + " enter escape"},
    {"the new pilots to rename", "pilots", typed("pn"), interface_page::pilots, numbers(13) + " enter escape"},
    {"a new pilot's name", "pilots", typed("pcSomebody"), pilot_name, "any enter escape"},
    {"another name", "pilots", typed("pn\n Two"), pilot_name, "any enter escape"},
    {"a new pilot asked about", "pilots", typed("pcSomebody\n"), pilot_activate, "0 1"},
    {"deleting a pilot, asked anew", "pilots", typed("pl\n"), pilot_delete, "enter escape"},
    {"a dead pilot, asked anew", "dead", typed("pa\n"), unavailable_pilot, "y n"},
    {"resurrecting a pilot, asked anew", "dead", typed("pe\n"), pilot_resurrect, "enter escape"},
    {"a resurrected pilot, asked anew", "dead", typed("pe\n\n"), resurrect_activate, "y n"},
    {"a pilot alive already, told anew", "pilots", typed("pe\n"), unavailable_pilot, "enter"},
    {"the new medals", "pilots", typed("pv"), records, "up insert down escape"},
    {"the new records", "pilots", [](menus &shown){shown.type("pv"); shown.front.command(details);}, records, "up insert down escape"},
    {"the only pilot's medals", "complete", typed("pv"), records, "insert escape"},
    {"the new worlds", "pilots", typed("mm"), theatres, numbers(8) + " escape"},
    {"a world to open", "pilots", typed("mmoo"), new_theatre, "e o p " + numbers(12) + " enter b escape"},
    {"a world to open on Earth", "pilots", typed("rce"), new_theatre, "e o p " + numbers(4) + " enter b escape"},
    {"a world to open, dragged", "pilots", dragged("mmoo", 100), new_theatre, "e o p " + numbers(12, 3) + " enter b escape", true},
    {"the new open worlds", "pilots", typed("mma"), open_theatre, numbers(9) + " enter escape"},
    {"the new worlds to delete", "pilots", typed("mmd"), theatre_delete, numbers(9) + " enter escape"},
    {"the new worlds' records", "pilots", typed("mmv"), theatre_records, numbers(9) + " enter escape"},
    {"a world's new report", "pilots", typed("mmv\n"), theatre_records, "up down escape"},
    {"the only world's new report", "bare", typed("mmv\n"), theatre_records, "escape"},
    {"deleting a finished world, asked anew", "complete", [](menus &shown){shown.type("mmd"); shown.front.command(down); shown.type("\n");}, completed_theatre, "y escape"},
    {"deleting a world begun", "pilots", typed("mmd\n"), completed_theatre, "y escape"},
    {"a finished world, asked anew", "complete", typed("mmf"), no_objectives, "enter escape"},
    {"no aircraft, asked anew", "bare", typed("mmf\n"), no_aircraft, "p enter escape"},
    {"the only airfield", "pilots", typed("mmf"), starting_airfield, "0 enter i escape"},
    {"the new airfields", "pilots", typed("rco\nf"), starting_airfield, numbers(9) + " enter i escape"},
    {"the new airfield's details", "pilots", typed("mmfi"), airfield_information, "escape"},
    {"the new training", "pilots", typed("mtm"), training, numbers(5) + " escape"},
    {"the new training's enemies", "pilots", typed("mtmn"), training_counts, "0 0- 0+ 1 1- 1+ 2 2- 2+ escape"},
    {"the new training's wickedness", "pilots", typed("mtmw"), training_wickedness, "0 0- 0+ 1 1- 1+ 2 2- 2+ escape"},
    {"the new training's briefing", "pilots", typed("mtmf"), mission_briefing, "enter escape"},
    {"the new scores", "pilots", typed("rs"), high_score_menu, numbers(4) + " escape"},
    {"the new high scores", "general", typed("rss"), high_scores, "enter"},
    {"the new top careers", "general", typed("rsc"), high_scores, "enter"},
    {"the new fastest careers", "general", typed("rsf"), high_scores, "enter"},
    {"the new scores to delete", "pilots", typed("rsd"), score_delete, numbers(3) + " escape"},
    {"deleting scores, asked anew", "pilots", typed("rsds"), score_delete_confirmation, "enter escape"},
    {"the new campaigns", "pilots", typed("rc"), campaigns, numbers(8) + " escape"},
    {"a notice on a new page", "new", typed("pa"), notice, ""},
    {"sortie's summary, to fly again", "pilots", flown(""), sortie_summary, "enter f"},
    {"mission's report, to fly again", "pilots", flown("\n"), post_mission_report, "enter f"},
    {"the new controls", "pilots", typed("oc\n"), bindings, numbers(12) + " +2 escape"},
    {"the new controls' end", "pilots", dragged("oc\n", 100), bindings, numbers(12, 32) + " +2 escape", true},
    {"the new score so far", "pilots", flying([](auto &front){front.show_current_score({});}), current_score, "enter"},
    {"the new tower's briefing", "pilots", flying([](auto &front){front.show_intelligence(world::load_theatre("morning"));}), briefing, "0 escape"},
    {"the new tower's briefing, on foot", "pilots", flying([](auto &front){front.show_intelligence(world::load_theatre("morning"), world::central_airfield, false);}), briefing, "escape"},
    {"the new tower's briefing, dragged", "pilots", flying([](auto &front){front.show_intelligence(world::load_theatre("morning")); front.drag(24);}), briefing, "1 escape", true},
    {"the new tower's briefing, empty", "pilots", flying([](auto &front){
      auto scenery{world::load_theatre("morning")};
      scenery.briefing.clear();
      front.show_intelligence(scenery);
    }), briefing, "escape"},
    {"the new sortie's summary", "pilots", report, sortie_summary, "enter"},
    {"the new promotion", "general", promoted(career_announcement), career_announcement, "enter"},
    {"the new career report", "general", promoted(post_mission_report), post_mission_report, "enter"},
    {"the campaign's new victory", "general", promoted(campaign_victory), campaign_victory, "enter"},
    {"missions on Earth", "pilots", typed("m"), missions, "t e o p " + numbers(4) + " f a m escape"},
    {"missions in other worlds", "pilots", typed("mo"), missions, "t e o p " + numbers(12) + " f a m escape"},
    {"practice missions", "pilots", typed("mp"), missions, "t e o p " + numbers(3) + " f a m escape"},
    {"training mission", "pilots", typed("mt"), missions, "t e o p 0 f m escape"},
    {"a mission's buttons", "pilots", typed("m\n"), mission, "t e o p " + numbers(4) + " f a m escape"},
    {"the training mission's buttons", "pilots", typed("mt\n"), mission, "t e o p 0 f m escape"},
    {"missions, one finished", "complete", typed("m"), missions, "t e o p " + numbers(4) + " f a m escape"},
    {"missions without planes", "bare", typed("m"), missions, "t e o p " + numbers(4) + " f a m escape"},
    {"missions in other worlds, dragged", "pilots", dragged("mo", 5), missions, "t e o p " + numbers(12, 3) + " f a m escape", true},
    {"a far mission's buttons, dragged", "pilots", [](menus &shown){shown.type("mo"); shown.front.command(end); shown.type("\n"); shown.front.drag(-1);}, missions, "t e o p " + numbers(12, 2) + " f a m escape", true},
  });
  return all;
}

// The careers' folder, and one to work in, copied from it afresh for each.
struct workshop {
  std::filesystem::path careers;
  std::filesystem::path bench;

  // What is only to be compared, or gets keys alone, needn't be drawn yet.
  std::unique_ptr<menus> open(scenario const &chosen, std::string_view const place, bool const drawn = true) const {
    auto const folder{bench / place};
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder.parent_path());
    std::filesystem::copy(careers / chosen.career, folder, std::filesystem::copy_options::recursive);
    auto made{std::make_unique<menus>(folder)};
    chosen.open(*made);
    if(drawn) made->draw();
    return made;
  }
};

void check_page(workshop const &shop, scenario const &chosen, std::set<interface_page> &seen) {
  /// Each item is where the page shows it, and does what the keys do, files, launch and picture alike
  auto const about{" of " + chosen.name};
  auto const first{shop.open(chosen, "one")};
  if(first->front.current_page() != chosen.page) {
    check(false, std::format("page {} opened, not {},{}", std::to_underlying(first->front.current_page()), std::to_underlying(chosen.page), about));
    return;
  }
  seen.insert(chosen.page);
  std::vector<game::menu_spot> const spots(first->front.tappable().begin(), first->front.tappable().end());
  std::string names;
  for(auto const &spot : spots) names += (names.empty() ? "" : " ") + name_of(spot.act);
  std::string expected{chosen.items};
  if(auto const more{expected.find(" +2")}; more != std::string::npos) {
    unsigned int const count{static_cast<unsigned int>(first->front.options().bindings.size())};
    expected.replace(more, 3, std::format(" {} {}", count, count + 1));
  }
  check(names == expected, std::format("the items{} are '{}', not '{}'", about, names, expected));
  for(size_t n{0}; n != spots.size(); ++n) {
    auto const &spot{spots[n]};
    check(spot.left >= 0 && spot.top >= 0 && spot.right <= static_cast<int>(first->frame.width) && spot.bottom <= static_cast<int>(first->frame.height)
            && spot.right > spot.left && spot.bottom >= spot.top + 16, "item " + name_of(spot.act) + about + " is off the page, or too small");
    for(size_t other{n + 1}; other != spots.size(); ++other) {
      auto const &next{spots[other]};
      check(spot.right <= next.left || next.right <= spot.left || spot.bottom <= next.top || next.bottom <= spot.top,
            std::format("items {} and {}{} overlap", name_of(spot.act), name_of(next.act), about));
    }
    auto const tapped{shop.open(chosen, "one")};
    auto const keyed{shop.open(chosen, "two", false)};
    check(tapped->tap(spot) == name_of(spot.act), "a tap on item " + name_of(spot.act) + about + " is named otherwise");
    bool const same_menus{tapped->front.options().classic_menus == first->front.options().classic_menus};
    if(std::holds_alternative<unsigned int>(spot.act) && tapped->front.current_page() == chosen.page && !tapped->front.quitting() && same_menus) {
      // What was tapped is still under the finger, for the next tap.
      tapped->draw();
      auto const now{tapped->front.tappable()};
      bool const covered{std::ranges::none_of(now, [](game::menu_spot const &each){return std::holds_alternative<unsigned int>(each.act);})}; // By a world's report.
      check(covered || std::ranges::any_of(now, [&](game::menu_spot const &each){return each.act == spot.act && each.left == spot.left && each.top == spot.top;}),
            "a tap on item " + name_of(spot.act) + about + " moved it");
    }
    // Where the first tap shows a choice beside the list, the second takes it.
    bool const from_buttons{chosen.page == interface_page::mission && tapped->front.current_page() == interface_page::missions}; // To the worlds on the same page.
    if(spot.answer == game::menu_spot::tapped::shows_first && (from_buttons || tapped->front.current_page() == chosen.page) && !tapped->front.capturing_binding()) {
      tapped->draw();
      // The airfield shown already is taken by one tap, which the settings remember.
      auto career_of{[](menus const &shown){
        auto files{files_in(shown.folder)};
        files.erase("redux.cfg");
        return files;
      }};
      check(career_of(*tapped) == career_of(*keyed), "showing item " + name_of(spot.act) + about + " changed the career");
      tapped->tap(spot);
    }
    press_keys(*keyed, spot);
    // A list the arrows scrolled stands otherwise, though its page does the same: they go through the controls' to come
    // to what stands under it.
    auto const *const choice{std::get_if<unsigned int>(&spot.act)};
    bool const under{chosen.page == interface_page::bindings && choice && *choice >= tapped->front.options().bindings.size()};
    // The missions' list stays beside a mission's buttons.
    auto const now_shown{tapped->front.current_page()};
    bool const same_list{now_shown == chosen.page || now_shown == interface_page::mission};
    auto const differs{difference(*tapped, *keyed, !(chosen.scrolled || under) || !same_list)};
    check(differs.empty(), std::format("a tap on item {}{} does other than its keys: {}", name_of(spot.act), about, differs));
  }
  if(spots.empty()) {
    // Any key goes on, but where something is typed.
    auto const tapped{shop.open(chosen, "one")};
    auto const keyed{shop.open(chosen, "two", false)};
    bool const typing{chosen.page == interface_page::training_value};
    check(tapped->front.tap(320, 200) == (typing ? std::nullopt : std::optional<std::string>{"any"}), "a tap anywhere" + about + " is named otherwise");
    if(!typing) keyed->front.command(accept);
    auto const differs{difference(*tapped, *keyed)};
    check(differs.empty(), "a tap anywhere" + about + " does other than Enter: " + differs);
  } else {
    auto const beside{shop.open(chosen, "one")};
    auto const still{shop.open(chosen, "two", false)};
    // Beside what leads on from a page that is only read, any place does.
    bool const goes_on{only_read(chosen)};
    check(beside->front.tap(2, 2) == (goes_on ? std::optional<std::string>{"any"} : std::nullopt), "a tap beside everything" + about + " is named otherwise");
    if(goes_on) still->front.command(accept);
    auto const differs{difference(*beside, *still)};
    check(differs.empty(), "a tap beside everything" + about + " did something: " + differs);
  }
}

unsigned int first_row(menus &shown) {
  shown.draw();
  unsigned int lowest{~0u};
  for(auto const &spot : shown.front.tappable()) {
    if(auto const *const choice{std::get_if<unsigned int>(&spot.act)}) lowest = std::min(lowest, *choice);
  }
  return lowest;
}

void check_scrolling(workshop const &shop) {
  auto const all{scenarios()};
  auto named{[&](std::string_view const name)->scenario const& {return *std::ranges::find(all, name, &scenario::name);}};
  for(auto const &[name, last] : {std::pair{"options", 15u}, {"controls", ~0u}, {"other worlds", ~0u}, {"pilots to activate", 6u}, {"open worlds", 3u}, {"missions in other worlds", 9u}}) {
    auto const shown{shop.open(named(name), "one")};
    shown->front.use_screen({.thumb{44}});                                     // A phone's rows leave more of the missions to scroll to.
    std::string const about{std::string{" of "} + name};
    auto const top{first_row(*shown)};
    shown->front.drag(-3);
    check(first_row(*shown) == top, "dragging back from the top moved the list" + about);
    shown->front.drag(3);
    check(first_row(*shown) == top + 3, "dragging 3 rows moved the list by another number" + about);
    shown->front.drag(-2);
    check(first_row(*shown) == top + 1, "dragging back 2 moved the list by another number" + about);
    shown->front.drag(1000);
    auto const foot{first_row(*shown)};
    check(last == ~0u ? foot > top + 3 : foot == last, std::format("dragging to the end left {} at the top{}", foot, about));
    shown->front.drag(-1000);
    check(first_row(*shown) == top, "dragging back to the top didn't come to it" + about);
  }
  // The arrows go on from where a drag left the list, a row at a time.
  auto const options{shop.open(named("options, dragged"), "one")};
  options->front.command(up);
  check(first_row(*options) == 2, "the arrow up from a dragged list's top moved it by other than a row");
  for(int n{0}; n != 19; ++n) options->front.command(down);
  check(first_row(*options) == 3, "the arrow down past a dragged list's foot moved it by other than a row");
  // Once Home has come back from there, the arrows go down the page as if it had never been dragged.
  for(auto const &[name, rows] : {std::pair{"options", 5}, {"controls", 12}, {"graphics", 7}}) {
    auto const back{shop.open(named(name), "one")};
    back->front.drag(rows);
    back->front.command(home);
    for(int n{0}; n != 4; ++n) back->front.command(down);
    check(first_row(*back) == 0, std::string{"the arrow down scrolls a list dragged before, of "} + name);
  }
  // The keys turn the controls by the page, whose last may be short; a drag goes on from there, and what stands under the
  // list leaves it be.
  auto const controls{shop.open(named("controls"), "one")};
  auto &front{controls->front};
  unsigned int const count{static_cast<unsigned int>(front.options().bindings.size())};
  unsigned int const last{(count - 1) / 12 * 12};
  front.command(end);
  check(first_row(*controls) == last, "End doesn't show the controls' last page");
  check(front.drag(5) == 0 && first_row(*controls) == last, "the controls' last page was dragged past its end");
  check(front.drag(-1) == 1 && first_row(*controls) == last - 1, "a drag from the controls' last page doesn't go on from there");
  front.drag(-1000);
  front.drag(1000);
  check(first_row(*controls) == count - 12, "the controls' list isn't dragged to a full page at its end");
  front.drag(-1000);
  controls->draw();
  auto const restore{front.tappable()[12]};
  check(restore.act == decltype(restore.act){count} && controls->tap(restore).has_value(), "the controls' defaults can't be tapped");
  check(first_row(*controls) == 0, "a tap under the controls' list moved it");
  // Whatever else comes to what stands under it shows its end.
  for(auto const &go : {std::function{[&]{front.command(end);}}, {[&]{front.command(up);}}, {[&]{front.wheel(1000);}}}) {
    front.drag(5);
    front.drag(-1000);
    front.command(home);
    go();
    check(first_row(*controls) == last, "the controls' end doesn't show with what stands under it chosen");
  }
  for(auto const name : {"main menu", "roster", "deleting a finished world", "a world's report"}) {
    auto const dragged{shop.open(named(name), "one")};
    auto const still{shop.open(named(name), "two")};
    check(dragged->front.drag(3) == 0, std::string{"a drag counts rows on a page with nothing to scroll, "} + name);
    auto const differs{difference(*dragged, *still)};
    check(differs.empty(), std::string{"a drag changed a page with nothing to scroll, "} + name + ": " + differs);
  }
  for(auto const name : {"a chapter", "hints", "a menu's information", "airfield's details", "tower's briefing", "a chapter from more", "hints from more", "information from more", "the new airfield's details"}) {
    auto const dragged{shop.open(named(name), "one")};
    auto const keyed{shop.open(named(name), "two")};
    dragged->front.drag(5);
    for(int n{0}; n != 5; ++n) keyed->front.command(down);
    auto const differs{difference(*dragged, *keyed)};
    check(differs.empty(), std::string{"a drag scrolled other than the arrows do in "} + name + ": " + differs);
  }
  // The wheel answers no question either whose answers aren't seen to be chosen.
  auto const activated{shop.open(named("activating a new pilot"), "one")};
  activated->front.wheel(1);
  activated->front.command(accept);
  check(activated->career.active_pilot() && activated->career.active_pilot()->name() == "Somebody", "the wheel over the question left a new pilot inactive");
  // The question is about the second world, wherever the wheel turns meanwhile.
  auto const asked{shop.open(named("deleting a finished world"), "one")};
  asked->front.wheel(-1);
  asked->type("y");
  auto const left{asked->career.theatres()};
  check(left.size() == 1 && left.front().definition == "dusk", "the wheel over the question had another world deleted");
}

void check_lists(workshop const &shop) {
  /// Where a list stands: as the keys leave it, under a tap, and once it is left
  auto const all{scenarios()};
  auto named{[&](std::string_view const name)->scenario const& {return *std::ranges::find(all, name, &scenario::name);}};
  auto row_of{[](menus &shown, unsigned int const choice){
    shown.draw();
    auto const spots{shown.front.tappable()};
    auto const found{std::ranges::find(spots, decltype(game::menu_spot::act){choice}, &game::menu_spot::act)};
    return found == spots.end() ? std::optional<game::menu_spot>{} : *found;
  }};
  for(auto const &[name, rows] : {std::pair{"options", 19u}, {"pilots to activate", 14u}, {"open worlds", 6u}, {"other worlds", 6u}, {"the new pilots to activate", 13u}, {"a world to open", 12u}}) {
    auto const shown{shop.open(named(name), "one")};
    std::string const about{std::string{" of "} + name};
    for(unsigned int n{0}; n != rows; ++n) shown->front.command(down);
    check(first_row(*shown) == 1 && row_of(*shown, rows), "the arrow down to the first row that doesn't show moves the list by other than a row" + about);
    // The first tap on a choice only shows it, and the second takes it, but for the options, which one works.
    if(name != std::string_view{"options"}) {
      auto const chosen{shop.open(named(name), "two")};
      auto const other{row_of(*chosen, 2).value_or(game::menu_spot{})};
      auto const files{files_in(chosen->folder)};
      chosen->front.tap(other.left + 4, other.top + 4);
      check(chosen->front.current_page() == named(name).page && files_in(chosen->folder) == files && !chosen->front.take_launch(), "the first tap on a choice does more than show it" + about);
      chosen->draw();
      chosen->front.tap(other.left + 4, other.top + 4);
      check(chosen->front.current_page() != named(name).page || files_in(chosen->folder) != files, "the second tap on a choice doesn't take it" + about);
    }
    // What a tap takes in a list the arrows moved stays under the finger.
    auto const before{row_of(*shown, 1).value_or(game::menu_spot{})};
    shown->front.tap(before.right - 4, before.top + 4);
    if(shown->front.current_page() != named(name).page) continue;
    auto const after{row_of(*shown, 1)};
    check(after && after->top == before.top, "a tap in a list the arrows moved puts what it took elsewhere" + about);
  }
  // A list left is placed anew, and so is one whose worlds change.
  auto const left{shop.open(named("pilots to activate, dragged"), "one")};
  left->front.command(home);
  left->front.drag(3);
  left->type("~rca");
  check(left->front.current_page() == interface_page::open_theatre && first_row(*left) == 0, "a list stands as another was dragged");
  auto const turned{shop.open(named("other worlds, dragged"), "one")};
  turned->front.command(next);
  turned->front.command(previous);
  check(first_row(*turned) == 0, "the worlds changed stand as those before were dragged");
  // Also with another than the first chosen, which alone would bring the list back.
  turned->front.drag(2);
  turned->front.command(next);
  turned->front.command(previous);
  turned->front.command(down);
  check(first_row(*turned) == 0, "the worlds changed stand as those before were dragged, once another is chosen");
  auto const back{shop.open(named("controls"), "one")};
  back->front.drag(6);
  back->type("~");
  back->front.command(down);
  check(back->front.current_page() == interface_page::control_setup && first_row(*back) == 0, "the options stand as the controls were dragged");
  // Between two, the nearer is taken.
  auto const between{shop.open(named("combat"), "one")};
  auto const near{row_of(*between, 5).value_or(game::menu_spot{})};
  check(between->front.tap(near.left - 4, near.bottom - 2) == "5", "a tap beside two choices takes the farther");
  // What stands under the controls' list stays chosen as that is dragged.
  auto const dragged{shop.open(named("controls"), "one")};
  auto const still{shop.open(named("controls"), "two")};
  for(auto *const each : {dragged.get(), still.get()}) {
    each->front.options().bindings[0].key = 'P';
    each->front.command(end);
    each->front.command(up);
  }
  dragged->front.drag(-3);
  for(auto *const each : {dragged.get(), still.get()}) each->front.command(accept);
  check(!dragged->front.capturing_binding() && files_in(dragged->folder) == files_in(still->folder), "a drag of the controls moves the choice under them");
  // What a drag moves can't be tapped where it stood, until it is drawn again.
  auto const moved{shop.open(named("options"), "one")};
  moved->front.drag(1);
  check(moved->front.tappable().empty(), "a list just dragged can be tapped where it stood");
}

void check_twice(workshop const &shop) {
  /// A second tap before the game takes the launch the first asked for does nothing
  auto const all{scenarios()};
  for(auto const &[name, item] : {std::pair{"airfield", "enter"}, {"airfields", "enter"}, {"training's briefing", "enter"}, {"no aircraft", "p"}, {"no aircraft", "enter"},
                                  {"Earth's worlds", "b"}, {"demonstrations", "1"}, {"missions in other worlds", "f"}, {"training mission", "f"}, {"main menu", "0"}, {"sortie's summary, to fly again", "f"}}) {
    auto const &chosen{*std::ranges::find(all, std::string{name}, &scenario::name)};
    auto const twice{shop.open(chosen, "one")};
    auto const once{shop.open(chosen, "two")};
    std::vector<game::menu_spot> const spots(twice->front.tappable().begin(), twice->front.tappable().end());
    auto const &spot{*std::ranges::find_if(spots, [&](game::menu_spot const &each){return name_of(each.act) == item;})};
    twice->tap(spot);
    twice->tap(spot);
    twice->type("i\n");
    once->tap(spot);
    check(twice->front.current_page() == once->front.current_page(), std::format("a letter after two taps on {} of {} leaves the page", item, name));
    check(files_in(twice->folder) == files_in(once->folder), std::format("two taps on {} of {} changed the career twice", item, name));
    auto const launch{twice->front.take_launch()};
    auto const expected{once->front.take_launch()};
    check(expected && launch && launch->theatre == expected->theatre && launch->reserve_aircraft == expected->reserve_aircraft && launch->airfield == expected->airfield,
          std::format("two taps on {} of {} launch other than one", item, name));
  }
}

void check_bars(workshop const &shop) {
  /// The black beside the picture goes on where any key does, and is nothing to tap elsewhere
  for(auto const &each : scenarios()) {
    for(auto const &[x, y] : {std::pair{-300, 200}, {940, 200}, {320, -300}, {320, 700}}) {
      auto const shown{shop.open(each, "one")};
      bool const any{only_read(each) || (shown->front.tappable().empty() && each.page != interface_page::training_value)};
      auto const took{shown->front.tap(x, y)};
      check(took == (any ? std::optional<std::string>{"any"} : std::nullopt), std::format("a tap beside the picture at {}, {} on the page of {} takes {}", x, y, each.name, took.value_or("nothing")));
    }
  }
}

void check_story(workshop const &shop) {
  /// The story the game opens with goes on by a tap anywhere, as by Enter
  corncob::resources::collection const assets{corncob::resources::front_end_asset()};
  auto told{[&](std::function<void(game::front_end &)> const &act){
    std::filesystem::remove_all(shop.bench / "one");
    game::campaign_store career{shop.bench / "one"};
    game::front_end front{assets, career, false};
    render::framebuffer frame;
    front.render(frame);
    check(front.current_page() == interface_page::story, "the game doesn't open with its story");
    act(front);
    front.advance(0.1);
    front.render(frame);
    std::vector<unsigned int> seen;
    for(auto const &pixel : frame.pixels) seen.push_back(static_cast<unsigned int>(pixel.red) << 16 | static_cast<unsigned int>(pixel.green) << 8 | pixel.blue);
    return seen;
  }};
  auto const next{told([](auto &front){front.command(accept);})};
  check(next != told([](auto &){}), "Enter doesn't go on with the story");
  for(int const x : {-300, 320, 940}) {
    check(next == told([&](auto &front){check(front.tap(x, 200) == "any", std::format("a tap on the story at {}, 200 is named otherwise", x));}), std::format("a tap on the story at {}, 200 does other than Enter", x));
  }
  // Each of its pictures settles on its own.
  std::filesystem::remove_all(shop.bench / "one");
  game::campaign_store career{shop.bench / "one"};
  game::front_end front{assets, career, false};
  render::framebuffer frame;
  game::menu_touch touch{front};
  auto tap{[&](double const now){
    touch.press({320, 200}, now);
    return touch.release({320, 200}).has_value();
  }};
  front.render(frame);
  touch.frame(0);
  check(tap(1), "a tap doesn't go on with the story");
  auto const first{front.current_part()};
  for(unsigned int n{0}; n != 100 && front.current_part() == first; ++n) front.advance(0.1);
  check(front.current_page() == interface_page::story && front.current_part() != first, "the story's first picture is its last");
  front.render(frame);
  touch.frame(20);
  check(!tap(20.2) && tap(20.3), "a second quick tap skips the story's next picture");
}

void check_radio(workshop const &shop) {
  /// The flight can raise a message as soon as the last is read, before it shows itself, and that settles on its own too
  std::filesystem::remove_all(shop.bench / "one");
  corncob::resources::collection const assets{corncob::resources::front_end_asset()};
  game::campaign_store career{shop.bench / "one"};
  game::front_end front{assets, career, true, true};
  render::framebuffer frame;
  game::menu_touch touch{front};
  auto tap{[&](double const now){
    touch.press({320, 200}, now);
    return touch.release({320, 200}).has_value();
  }};
  touch.frame(0);
  double now{1};
  for(auto const message : {corncob::resources::radio_notice::training, corncob::resources::radio_notice::objective_complete, corncob::resources::radio_notice::objective_complete}) {
    front.show_radio(message, frame);
    front.render(frame);
    touch.frame(now);
    check(!tap(now + 0.2) && front.current_page() == interface_page::radio, "a quick tap skips a radio message");
    check(tap(now + 1.1) && front.in_flight(), "a tap doesn't go on from a radio message");
    now += 1.2;
  }
}

void check_stale(workshop const &shop) {
  /// What was drawn before a key, a letter or another tap changed the page takes nothing, until it is drawn again
  auto const all{scenarios()};
  auto named{[&](std::string_view const name)->scenario const& {return *std::ranges::find(all, name, &scenario::name);}};
  auto last_row{[](menus &shown){
    std::optional<game::menu_spot> row;
    for(auto const &spot : shown.front.tappable()) if(std::holds_alternative<unsigned int>(spot.act)) row = spot;
    return row.value();
  }};
  for(auto const change : {next, previous}) {
    auto const shown{shop.open(named("other worlds"), "one")};
    auto const still{shop.open(named("other worlds"), "two")};
    auto const row{last_row(*shown)};
    game::menu_touch touch{shown->front};
    render::frame_point const at{(row.left + row.right) / 2.0, (row.top + row.bottom) / 2.0};
    touch.frame(0);
    touch.press(at, 1);
    for(auto *const each : {shown.get(), still.get()}) each->front.command(change);
    auto const gesture{touch.release(at)};
    check(!gesture, "a tap held while the worlds changed took one of the others");
    auto const differs{difference(*shown, *still)};
    check(differs.empty(), "a tap held while the worlds changed did something: " + differs);
  }
  // Nor does it where any key goes on, whether or not the page has been drawn since: Enter speeds the ending up, and a tap
  // after it would slow it down again.
  for(bool const drawn : {false, true}) {
    auto const shown{shop.open(all.front(), "one")};
    auto &front{shown->front};
    front.begin_ending({}, std::array<render::rgba_pixel, 16>{});
    shown->draw();
    game::menu_touch touch{front};
    touch.frame(0);
    touch.press({320, 200}, 1);
    front.command(accept);
    if(drawn) shown->draw();
    check(!touch.release({320, 200}), "a tap held while a key sped the ending up did something");
    front.advance(24.0);
    check(front.current_page() != interface_page::ending, "a tap held while a key sped the ending up slowed it down");
    shown->draw();
  }
  // Nor once Alt+Enter has changed the window, which the options show.
  {
    auto const shown{shop.open(named("options"), "one")};
    auto const spot{shown->front.tappable()[1]};
    render::frame_point const at{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
    game::menu_touch touch{shown->front};
    touch.frame(0);
    touch.press(at, 1);
    shown->front.set_fullscreen(true);
    shown->draw();
    check(!touch.release(at), "a tap held while the window changed took an option");
  }
  // Nor once the wheel has turned or a letter was typed, though its page stays.
  for(auto const &[name, item, act] : {std::tuple{"options", 1u, std::function<void(game::front_end &)>{[](auto &front){front.wheel(1);}}},
                                       {"combat", 9u, [](auto &front){front.character('p');}}}) {
    auto const shown{shop.open(named(name), "one")};
    auto const spot{shown->front.tappable()[item]};
    render::frame_point const at{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
    game::menu_touch touch{shown->front};
    touch.frame(0);
    touch.press(at, 1);
    act(shown->front);
    shown->draw();
    check(!touch.release(at) && shown->front.current_page() == named(name).page && !shown->front.quitting(), std::string{"a tap held while the wheel turned or a letter was typed took a choice of the page of "} + name);
  }
  // Nor where something other than a key has changed the page.
  {
    auto const shown{shop.open(all.front(), "one")};
    auto const row{shown->front.tappable()[1]};
    shown->front.show_intelligence(world::load_theatre("morning"));
    check(shown->front.tappable().empty() && !shown->tap(row) && shown->front.current_page() == interface_page::briefing, "a tap took what the page before the briefing showed");
    shown->draw();
    check(!shown->front.tappable().empty(), "the briefing has nothing to tap once drawn");
  }
  // Nor on the controls' page, once the key it waits for has come.
  auto const waiting{shop.open(named("controls"), "one")};
  auto const bound{shop.open(named("controls"), "two")};
  for(auto *const each : {waiting.get(), bound.get()}) {
    each->front.command(accept);
    each->draw();
  }
  game::menu_touch finger{waiting->front};
  render::frame_point const defaults{320, 328};
  finger.frame(0);
  finger.press(defaults, 1);
  for(auto *const each : {waiting.get(), bound.get()}) {
    each->front.bind_input('P', -1);
    each->draw();
  }
  check(!finger.release(defaults), "a tap held while a control was bound did something");
  auto const changed{difference(*waiting, *bound)};
  check(changed.empty(), "a tap held while a control was bound changed something: " + changed);
  auto const report{shop.open(named("worlds' records"), "one")};
  auto const row{last_row(*report)};
  report->tap(row);
  report->draw();
  report->tap(row);
  check(!report->tap(row) && report->front.current_page() == interface_page::theatre_records, "a tap on the list under a report left it");
}

void check_rows(workshop const &shop) {
  /// What a finger is told to have scrolled, and which presses count
  auto const all{scenarios()};
  auto const &options{*std::ranges::find(all, std::string_view{"options"}, &scenario::name)};
  render::frame_point constexpr low{200, 200};
  render::frame_point constexpr high{200, 150};
  // Rows scrolled are told once, and not of a drag that was dropped or whose page a key has left.
  auto const shown{shop.open(options, "one")};
  game::menu_touch touch{shown->front};
  auto dragged{[&](double const now){
    shown->draw();
    touch.frame(now);
    touch.press(low, now + 1);
    touch.move(high);
  }};
  dragged(0);
  auto const told{touch.release(high)};
  check(told && told->rows == 3 && !told->item, "a drag over the options isn't told as 3 rows");
  shown->front.command(home);
  dragged(2);
  touch.cancel();
  check(!touch.release(high), "a drag dropped is told as it lifts");
  shown->front.command(home);
  dragged(4);
  shown->front.command(cancel);
  shown->draw();
  check(shown->front.current_page() != options.page && !touch.release(high), "a drag is told of the page a key has since shown");
  // A page settles from the frame that shows it, not from the first press on it.
  auto const settled{shop.open(options, "one")};
  game::menu_touch finger{settled->front};
  auto const spot{settled->front.tappable()[1]};
  render::frame_point const at{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
  finger.frame(0);
  finger.press(at, 1);
  check(finger.release(at).has_value(), "the first press on a page that has settled is no tap");
  // One that follows a key before the next frame is a tap of its own.
  settled->front.command(down);
  settled->draw();
  finger.press(at, 2);
  check(finger.release(at).has_value(), "a press right after a key is no tap");
  // In flight there is nothing to tap.
  settled->front.begin_flight();
  finger.frame(3);
  finger.press(at, 5);
  check(!finger.release(at), "a press in flight is told as one on the menus");
}

void check_next(workshop const &shop) {
  /// Of pages that follow one another under one name, each settles on its own, and none before it is on the screen
  auto const all{scenarios()};
  for(auto const &[name, item] : {std::pair{"a promotion", "any"}, {"a chapter", "enter"}, {"worlds' records", "enter"}}) {
    auto const shown{shop.open(*std::ranges::find(all, std::string_view{name}, &scenario::name), "one")};
    auto &front{shown->front};
    game::menu_touch touch{front};
    auto const page{front.current_page()};
    auto tap{[&](double const now){
      auto const spots{front.tappable()};
      auto const found{std::ranges::find_if(spots, [&](game::menu_spot const &each){return name_of(each.act) == item;})};
      render::frame_point const at{found == spots.end() ? render::frame_point{320, 200} : render::frame_point{(found->left + found->right) / 2.0, (found->top + found->bottom) / 2.0}};
      touch.press(at, now);
      auto const took{touch.release(at)};
      return took && took->item == item;
    }};
    touch.frame(0);
    auto const first{front.current_part()};
    check(tap(1), std::string{"a tap doesn't go on from "} + name);
    auto const second{front.current_part()};
    check(front.current_page() == page && second != first, std::string{"nothing of its kind follows "} + name);
    shown->draw();
    check(!tap(3), std::string{"what follows is tapped before it is on the screen: "} + name);
    touch.frame(3);
    check(!tap(3.2) && front.current_page() == page && front.current_part() == second, std::string{"a second quick tap skips what follows "} + name);
    check(tap(3.3), std::string{"what follows takes no tap once it has settled: "} + name);
  }
}

// As the iPhone's.
corncob::graphics::menu_screen constexpr phone_screen{.height{416}, .left{158}, .across{956}, .down{440}, .thumb{49}};

void check_second_taps(workshop const &shop) {
  /// A second tap where the first led to a question about what can't be undone doesn't answer it: on the lists where the
  /// answer comes up under the finger. The other questions' answers are tapped too early in check_waiting
  auto const all{scenarios()};
  for(std::string_view const name : {"the new scores to delete", "the new pilots to delete", "scores to delete"}) {
    auto const &chosen{*std::ranges::find(all, name, &scenario::name)};
    int answers{0};                                                            // Second taps that were on the answer.
    for(bool const fingers : {false, true}) {
      if(fingers && chosen.original) continue;
      auto open{[&]{
        auto shown{shop.open(chosen, "one", false)};
        if(fingers) shown->front.use_screen(phone_screen);
        shown->draw();
        return shown;
      }};
      auto const first{open()};
      std::vector<game::menu_spot> const spots(first->front.tappable().begin(), first->front.tappable().end());
      for(auto const &spot : spots) {
        for(auto const &[across, down] : {std::pair{0.5, 0.5}, {0.5, 0.1}, {0.5, 0.9}, {0.9, 0.5}, {0.9, 0.9}}) {
          auto const shown{open()};
          auto &front{shown->front};
          game::menu_touch touch{front};
          render::frame_point const at{spot.left + across * (spot.right - spot.left), spot.top + down * (spot.bottom - spot.top)};
          auto tap{[&](double const now){
            touch.press(at, now);
            touch.release(at, now + 0.05);
          }};
          touch.frame(0);
          tap(2);
          auto const question{front.current_page()};
          if(question != interface_page::score_delete_confirmation && question != interface_page::pilot_delete) continue;
          auto const before{files_in(shown->folder)};
          shown->draw();
          if(std::ranges::any_of(front.tappable(), [&](game::menu_spot const &there){
            return name_of(there.act) == "enter" && at.x >= there.left && at.x < there.right && at.y >= there.top && at.y < there.bottom;
          })) ++answers;
          touch.frame(2.1);
          tap(2.4);
          tap(2.65);
          check(files_in(shown->folder) == before, std::format("a second tap on item {} of {} answers what it led to{}", name_of(spot.act), name, fingers ? " on a phone" : ""));
        }
      }
    }
    check(answers != 0, std::format("no second tap on {} is on the answer", name));
  }
}

void check_waiting(workshop const &shop) {
  /// An answer that can't be undone counts once its page has shown for a while, and is dimmed until then, but on an original
  /// page; the way out counts as soon as any tap does, and the keys at once. The original's list of worlds to delete, which
  /// asks only about a finished one, has the wait itself, and no way out to tap
  auto all{scenarios()};
  auto const paused{[](menus &shown){shown.front.begin_flight(); shown.front.show_menu(); shown.type("e");}};
  all.push_back({"ending the sortie, asked anew", "pilots", paused, interface_page::quit_confirmation, {}});
  struct question {
    std::string_view name;
    std::string_view ends;
    std::string_view back;
  };
  for(auto const &each : {question{"deleting a pilot, asked anew", "enter", "escape"}, {"resurrecting a pilot, asked anew", "enter", "escape"}, {"a dead pilot, asked anew", "y", "n"}, {"deleting a world begun", "y", "escape"},
                          {"deleting a finished world, asked anew", "y", "escape"}, {"deleting scores, asked anew", "enter", "escape"}, {"ending the sortie, asked anew", "0", "1"}, {"deleting a pilot", "enter", "escape"},
                          {"resurrecting a pilot", "enter", "escape"}, {"a dead pilot", "y", "n"}, {"deleting a finished world", "y", "escape"}, {"deleting scores", "enter", "escape"}, {"end of the sortie", "0", "1"}, {"worlds to delete", "enter", ""}}) {
    auto const &chosen{*std::ranges::find(all, each.name, &scenario::name)};
    for(bool const fingers : {false, true}) {
      if(fingers && chosen.original) continue;
      std::string const about{std::format(" of {}{}", each.name, fingers ? " on a phone" : "")};
      // The menus of a page that is on the screen from 10 seconds on, and what else is needed of them.
      struct opened {
        std::unique_ptr<menus> shown;
        std::unique_ptr<game::menu_touch> touch;
      };
      auto open{[&](std::string_view const place){
        auto shown{shop.open(chosen, place, false)};
        if(fingers) shown->front.use_screen(phone_screen);
        auto touch{std::make_unique<game::menu_touch>(shown->front)};
        shown->draw();
        touch->frame(10);
        return opened{std::move(shown), std::move(touch)};
      }};
      auto spot_of{[&](menus const &shown, std::string_view const name){
        auto const spots{shown.front.tappable()};
        auto const found{std::ranges::find_if(spots, [&](game::menu_spot const &spot){return name_of(spot.act) == name;})};
        if(found == spots.end()) throw std::runtime_error{std::format("nothing named {}{}", name, about)};
        return *found;
      }};
      auto tap{[&](opened const &on, std::string_view const name, double const from, double const until){
        auto const spot{spot_of(*on.shown, name)};
        render::frame_point const at{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
        on.touch->press(at, from);
        auto const took{on.touch->release(at, until)};
        return took && took->item == name;
      }};
      auto const early{open("one")};
      check(!tap(early, each.ends, 10.3, 10.35) && !tap(early, each.ends, 10.55, 10.8) && early.shown->front.current_page() == chosen.page, "a tap too early counts on the answer" + about);
      check(tap(early, each.ends, 10.65, 10.7) && (early.shown->front.current_page() != chosen.page || early.shown->front.take_finish()), "the answer takes no tap once it has waited" + about);
      auto const resting{open("one")};
      auto const before{files_in(resting.shown->folder)};
      check(!tap(resting, each.ends, 10.7, 12.5) && resting.shown->front.current_page() == chosen.page && files_in(resting.shown->folder) == before, "a thumb that rested on the answer gives it" + about);
      if(!each.back.empty()) {
        auto const out{open("one")};
        check(tap(out, each.back, 10.3, 10.35) && out.shown->front.current_page() != chosen.page, "the way out has to wait" + about);
      }
      auto const kept{open("one")};
      kept.shown->front.command(cancel);
      check(kept.shown->front.current_page() != chosen.page, "Escape has to wait" + about);
      // Nothing changes but the box, and nothing at all once it is ready.
      auto const pictured{open("one")};
      auto const plain{shop.open(chosen, "two", false)};
      if(fingers) plain->front.use_screen(phone_screen);
      plain->draw();
      auto const box{spot_of(*plain, each.ends)};
      int const scale{fingers ? 2 : 1};
      for(auto const &[now, ready] : {std::pair{10.0, false}, {10.55, false}, {10.65, true}}) {
        pictured.touch->frame(now);
        pictured.shown->draw();
        auto const &frame{pictured.shown->frame};
        int inside{0};
        int outside{0};
        for(unsigned int n{0}; n != frame.pixels.size(); ++n) {
          auto const &a{frame.pixels[n]};
          auto const &b{plain->frame.pixels[n]};
          if(a.red == b.red && a.green == b.green && a.blue == b.blue) continue;
          int const x{static_cast<int>(n % frame.width) / scale};
          int const y{static_cast<int>(n / frame.width) / scale};
          ++(x >= box.left && x < box.right && y >= box.top && y < box.bottom ? inside : outside);
        }
        check(outside == 0 && (inside != 0) == (!ready && !chosen.original), std::format("{} pixels of the box and {} others are drawn otherwise after {:.2f} seconds{}", inside, outside, now - 10, about));
      }
    }
  }
}

void check_ways_back(workshop const &shop) {
  /// The way back from the worlds' pages leads back at once, whatever a pilot's records showed before
  auto const all{scenarios()};
  auto const &records{*std::ranges::find(all, std::string_view{"the new records"}, &scenario::name)};
  for(auto const &[letters, page] : {std::pair{"mmoo", interface_page::new_theatre}, {"mma", interface_page::open_theatre}, {"mmd", interface_page::theatre_delete}, {"mmv", interface_page::theatre_records}, {"mmd\n", interface_page::completed_theatre}}) {
    auto const shown{shop.open(records, "one", false)};
    for(int n{0}; n != 5 && shown->front.current_page() != interface_page::menu; ++n) shown->front.command(cancel);
    shown->type(letters);
    check(shown->front.current_page() == page, std::format("'{}' doesn't open its page after a pilot's records", letters));
    shown->front.command(cancel);
    check(shown->front.current_page() == interface_page::theatres, std::format("the way back from '{}' leads nowhere after a pilot's records", letters));
  }
}

void check_edges(workshop const &shop) {
  /// The line where two things to tap meet is the second's, as the mouse can point at it to the pixel
  for(auto const &each : scenarios()) {
    auto const first{shop.open(each, "one")};
    std::vector<game::menu_spot> const spots{first->front.tappable().begin(), first->front.tappable().end()};
    for(auto const &spot : spots) {
      auto const above{std::ranges::find_if(spots, [&](auto const &other){return other.bottom == spot.top && other.left < spot.right && other.right > spot.left;})};
      if(above == spots.end()) continue;
      auto const shown{shop.open(each, "one")};
      auto const got{shown->front.tap((std::max(spot.left, above->left) + std::min(spot.right, above->right)) / 2, spot.top)};
      check(got == name_of(spot.act), std::format("the top edge of {} answers as {} on the page of {}", name_of(spot.act), got.value_or("none"), each.name));
      break;
    }
  }
}

void check_gaps(workshop const &shop) {
  /// Beside the buttons of the menus' newer pages, on a heading or in a gap, a tap does nothing
  unsigned int tried{0};
  for(auto const &each : scenarios()) {
    std::set const pages{interface_page::missions, interface_page::mission, interface_page::menu, interface_page::more, interface_page::leaving, interface_page::control_setup, interface_page::bindings, interface_page::briefing};
    if(!pages.contains(each.page) || std::string_view{each.name} == "paused menu" || each.name == "the new tower's briefing, empty") continue;
    for(double const thumb : {0.0, 44.0}) {
      auto const shown{shop.open(each, "one")};
      if(shown->front.options().classic_menus) continue;
      shown->front.use_screen({.thumb{thumb}});
      shown->draw();
      std::vector<game::menu_spot> const spots{shown->front.tappable().begin(), shown->front.tappable().end()};
      for(double y{1.5}; y < 400; y += 2) {
        for(double x{1.5}; x < 640; x += 2) {
          if(std::ranges::any_of(spots, [&](auto const &spot){return x >= spot.left - 1 && x < spot.right + 1 && y >= spot.top - 1 && y < spot.bottom + 1;})) continue;
          ++tried;
          if(auto const took{shown->front.tap(x, y)}) {
            check(false, std::format("a tap at {}, {} beside the buttons of {} takes {}", x, y, each.name, *took));
            y = 400;
            break;
          }
        }
      }
    }
  }
  check(tried > 1000, "nothing stands beside the buttons");
}
void check_words(workshop const &shop) {
  /// Words beside what can be tapped do nothing, as those of a question whose answers stand under it
  unsigned int tried{0};
  for(auto const &each : scenarios()) {
    auto const shown{shop.open(each, "one")};
    std::vector<game::menu_spot> const spots{shown->front.tappable().begin(), shown->front.tappable().end()};
    // The original's pages, whose words stand in cells: a paused flight's stand apart from its choices.
    if(spots.empty() || shown->frame.width != 640 || shown->frame.height != 400 || spots.front().top % 16 != 0) continue;
    if(each.page == interface_page::sortie_summary || each.page == interface_page::post_mission_report) continue; // Which any other place leaves.
    auto at{[&](int const x, int const y){return shown->frame.pixels[static_cast<unsigned int>(y) * 640 + static_cast<unsigned int>(x)];}};
    for(int y{0}; y != 400; ++y) {
      for(int x{0}; x != 640; ++x) {
        // Only the letters' own ink, not a panel's shadow or an empty cell's edge.
        auto const [ink, paper]{std::pair{at(x, y), at(x / 8 * 8, y / 16 * 16)}};
        if(ink.red == paper.red && ink.green == paper.green && ink.blue == paper.blue) continue;
        auto beside{[&](game::menu_spot const &spot, int const by){return x >= spot.left - by && x < spot.right + by && y >= spot.top - by && y < spot.bottom + by;}};
        if(std::ranges::any_of(spots, [&](auto const &spot){return beside(spot, 0);}) || std::ranges::none_of(spots, [&](auto const &spot){return beside(spot, 8);})) continue;
        ++tried;
        if(auto const took{shown->front.tap(x, y)}) {
          check(false, std::format("a tap on the words at {}, {} beside something to tap on the page of {} takes {}", x, y, each.name, *took));
          y = 399;
          break;
        }
      }
    }
  }
  check(tried > 1000, "no words stand beside anything to tap");
  // A blank place beside a choice still takes it.
  auto const all{scenarios()};
  auto const shown{shop.open(*std::ranges::find(all, std::string{"activating a new pilot"}, &scenario::name), "one")};
  auto const yes{shown->front.tappable().front()};
  check(!shown->front.tap((yes.left + yes.right) / 2, yes.bottom + 8), "a tap half a line under a word takes it");
  check(shown->front.tap((yes.left + yes.right) / 2, yes.bottom + 7) == "y", "a tap just under a word misses it");
  // So does one between it and the page's border.
  for(std::string const name : {"deleting a pilot", "deleting scores", "deleting a finished world", "other worlds"}) {
    auto const page{shop.open(*std::ranges::find(all, name, &scenario::name), "one")};
    auto const spots{page->front.tappable()};
    auto const first{*std::ranges::find_if(spots, [](auto const &spot){return !std::holds_alternative<unsigned int>(spot.act);})};
    check(page->front.tap(first.left - 1, (first.top + first.bottom) / 2) == name_of(first.act), "a tap between a word and the border misses it on the page of " + name);
  }
  // A line with a single answer is all its own.
  for(double const x : {188, 220, 440}) check(shop.open(*std::ranges::find(all, std::string{"short tower's briefing"}, &scenario::name), "one")->front.tap(x, 376) == "enter", std::format("a tap at {} on the way out of a short briefing misses it", x));
  // The wider gaps in a line of words are its own, and so is the one between its end and the border it stands in.
  for(auto const &[name, x, y] : {std::tuple{"options", 560, 386}, std::tuple{"options", 84, 386}, std::tuple{"other worlds", 60, 140}, std::tuple{"other worlds", 476, 210}, std::tuple{"other worlds", 480, 210}, std::tuple{"a dead pilot", 347, 245}}) {
    auto const took{shop.open(*std::ranges::find(all, std::string{name}, &scenario::name), "one")->front.tap(x, y)};
    check(!took, std::format("a tap in a gap between words at {}, {} on the page of {} takes {}", x, y, name, took.value_or("none")));
  }
  // A paused flight's menus stand between the rows: only the words they show count, not those of the main menu.
  for(auto const &[name, last] : {std::pair{"paused menu", 3u}, std::pair{"end of the sortie", 1u}}) {
    auto const &chosen{*std::ranges::find(all, std::string{name}, &scenario::name)};
    auto tapped{[&](int const x, int const y){return shop.open(chosen, "one")->front.tap(x, y);}};
    int const end{108 + static_cast<int>(last + 1) * 24};
    check(!tapped(200, 104), std::string{"a tap on the words above the choices takes one on the page of "} + name);
    for(int x{116}; x < 600; x += 8) {
      if(x > 440) check(tapped(x, 104) == "0", std::format("a tap above the first choice, at {}, misses it on the page of {}", x, name));
      check(tapped(x, end + 4) == std::to_string(last), std::format("a tap under the last choice, at {}, misses it on the page of {}", x, name));
    }
  }
}

void check_backslashes(workshop const &shop) {
  /// Backslashes in a name are drawn, so that the question's words are where they are after any name as long
  auto const all{scenarios()};
  auto const &chosen{*std::ranges::find(all, std::string{"activating a pilot named with backslashes"}, &scenario::name)};
  auto plain{chosen};
  plain.open = [](menus &shown){
    shown.front.options().classic_menus = true;
    shown.type("dcA/B/C\n");
  };
  auto const one{shop.open(chosen, "one")};
  auto const other{shop.open(plain, "two")};
  auto const spots{one->front.tappable()};
  check(spots.size() == 2, "activating a pilot doesn't ask Yes or No");
  for(auto const &spot : spots) {
    bool same{true};
    bool ink{false};
    for(int y{spot.top}; y != spot.bottom; ++y) {
      for(int x{spot.left}; x != spot.right; ++x) {
        auto at{[&](menus const &shown){return shown.frame.pixels[static_cast<unsigned int>(y) * shown.frame.width + static_cast<unsigned int>(x)];}};
        auto const [a, b, corner]{std::tuple{at(*one), at(*other), one->frame.pixels[static_cast<unsigned int>(spot.top) * one->frame.width + static_cast<unsigned int>(spot.left)]}};
        same = same && a.red == b.red && a.green == b.green && a.blue == b.blue;
        ink = ink || a.red != corner.red || a.green != corner.green || a.blue != corner.blue;
      }
    }
    check(same && ink, "the words of " + name_of(spot.act) + " aren't where they are tapped, after a name with backslashes");
  }
}

void check_names(workshop const &shop) {
  /// A pilot named with the answers' own words leaves them where they are after any name as long
  auto const all{scenarios()};
  std::vector<game::menu_spot> answers;
  for(std::string const name : {"Abc Defg Hi", "No] [Yes No]"}) {
    auto const shown{shop.open(all.front(), "one")};
    shown->career.create_pilot(name);
    game::sortie_statistics fatal;
    fatal.mark(game::sortie_status::killed);
    shown->career.finish_sortie("training", world::load_theatre("morning"), fatal);
    shown->career.deactivate();
    shown->type("de");
    shown->front.command(end);
    shown->type("\n\n");
    shown->draw();
    check(shown->front.current_page() == interface_page::resurrect_activate, "a dead pilot named " + name + " isn't asked about");
    std::vector<game::menu_spot> const now(shown->front.tappable().begin(), shown->front.tappable().end());
    if(answers.empty()) answers = now;
    int const further{static_cast<int>(name.size() - std::string_view{"Abc Defg Hi"}.size()) * 8};
    check(now.size() == 2 && std::ranges::equal(now, answers, [&](auto const &one, auto const &other){return one.act == other.act && one.left == other.left + further;}),
          "the answers about a pilot named " + name + " are tapped elsewhere");
  }
}

void check_deleting(workshop const &shop) {
  /// Tapping a world in the original's list of those to delete, however often, deletes none; Enter deletes the one chosen, unasked
  auto const all{scenarios()};
  auto const shown{shop.open(*std::ranges::find(all, std::string{"worlds to delete"}, &scenario::name), "one")};
  auto const before{shown->career.theatres().size()};
  for(int n{0}; n != 3; ++n) {
    shown->draw();
    std::vector<game::menu_spot> const spots(shown->front.tappable().begin(), shown->front.tappable().end());
    for(auto const &spot : spots) {
      if(std::holds_alternative<unsigned int>(spot.act)) shown->tap(spot);
    }
  }
  check(shown->career.theatres().size() == before && shown->front.current_page() == interface_page::theatre_delete, "a tap on a world deleted it");
  shown->front.command(accept);
  check(shown->career.theatres().size() == before - 1 && shown->front.current_page() == interface_page::theatres, "Enter on a world with objectives left doesn't delete it at once");
}

void check_mission_drag(workshop const &shop) {
  /// A drag that begins on a mission's buttons scrolls the list beside them as far as one on the list does, and leaves the
  /// buttons only for that
  auto const all{scenarios()};
  auto const shown{shop.open(*std::ranges::find(all, std::string{"missions in other worlds, dragged"}, &scenario::name), "pilots")};
  auto &front{shown->front};
  game::menu_touch touch{front};
  double now{1};
  auto dragged{[&](double const by){
    // From FLY, the first of the buttons.
    auto const spots{front.tappable()};
    auto const fly{std::ranges::find(spots, decltype(game::menu_spot::act){'f'}, &game::menu_spot::act)};
    if(fly == spots.end()) throw std::runtime_error{"no way to fly the mission"};
    render::frame_point at{(fly->left + fly->right) / 2.0, (fly->top + fly->bottom) / 2.0};
    touch.frame(now += 1);
    touch.press(at, now);
    for(double gone{0}; gone < std::abs(by); gone += 3) {
      at.y += std::copysign(3.0, by);
      touch.move(at);
      shown->draw();
      touch.frame(now += 0.01);
    }
    return touch.release(at);
  }};
  front.command(end);
  shown->type("\n");
  shown->draw();
  unsigned int const last{first_row(*shown)};
  auto const back{dragged(300)};
  check(last == 3 && back && back->rows == 3 && first_row(*shown) == 0 && front.current_page() == interface_page::missions, "a drag from a mission's buttons doesn't scroll the list to its start");
  shown->type("\n");
  shown->draw();
  check(front.current_page() == interface_page::mission && !dragged(300) && front.current_page() == interface_page::mission, "a drag that scrolls nothing leaves a mission's buttons");
  shown->type("~e\n");
  shown->draw();
  check(front.current_page() == interface_page::mission && !dragged(-300) && front.current_page() == interface_page::mission, "a drag beside a short list leaves a mission's buttons");
}

void check_touch(workshop const &shop) {
  /// The whole way, from a press on the main menu to the page it opens
  auto const all{scenarios()};
  auto const shown{shop.open(all.front(), "one")};
  auto &front{shown->front};
  game::menu_touch touch{front};
  auto place{[&](unsigned int const choice){
    shown->draw();
    for(auto const &spot : front.tappable()) {
      if(auto const *const each{std::get_if<unsigned int>(&spot.act)}; each && *each == choice) return render::frame_point{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
    }
    throw std::runtime_error{"no such choice to tap"};
  }};
  double now{100};
  // As long after the page was on the screen, or after what was last done on it.
  auto tap{[&](render::frame_point const at, double const wait){
    touch.frame(now);
    now += wait;
    touch.press(at, now);
    return touch.release(at);
  }};
  auto const early{place(5)};
  touch.press(early, now);
  check(!touch.release(early) && !tap(early, 0.1) && front.current_page() == interface_page::menu, "a tap as the first page showed chose from it");
  auto const opened{tap(early, 1)};
  check(opened && opened->page == interface_page::menu && opened->item == "5" && front.current_page() == interface_page::control_setup, "a tap on Options didn't open them");
  check(!tap(place(0), 0.15) && front.current_page() == interface_page::control_setup, "the second tap of two quick ones chose from the page the first opened");
  auto const eager{place(10)};
  touch.press(eager, now + 0.05);
  auto const hasty{touch.release({eager.x, eager.y - 40})};
  check(hasty && !hasty->item && hasty->rows == 2 && first_row(*shown) == 2, "a drag as soon as the options opened didn't scroll them");
  touch.press({eager.x, eager.y - 40}, now + 0.1);
  touch.release(eager);
  check(first_row(*shown) == 0, "a drag back didn't scroll the options back");
  // Frames that never showed, and the one after them that did.
  touch.press(eager, now + 1);
  touch.unseen();
  check(!touch.release(eager), "a finger held as a frame didn't show chose from it");
  touch.frame(now += 3);
  touch.unseen();
  check(!tap(eager, 0.1) && !tap(eager, 0.5) && front.current_page() == interface_page::control_setup, "a tap chose from a page that hadn't shown for long");
  // The iPhone tells of its screen before each frame, and only another shape of it drops a finger.
  touch.frame(now += 2);
  touch.press({2, 2}, now += 1);
  front.use_screen({});
  check(touch.release({2, 2}).has_value(), "a finger is dropped though the screen has stayed as it was");
  // The phone unfolds under a finger, which is then over another place of the page.
  touch.press(eager, now += 1);
  front.use_screen({.height{500}, .down{500}, .thumb{44}});
  shown->draw();
  touch.frame(now);
  check(!touch.release({eager.x, eager.y - 100}) && first_row(*shown) == 0, "a finger held still as the phone unfolds scrolled the page");
  front.use_screen({});
  auto const missed{tap({2, 2}, 1)};
  check(missed && missed->item == "none", "a tap beside everything isn't told of");
  now += 1;
  auto const row{place(10)};
  touch.press(row, now);
  for(int n{1}; n <= 40; ++n) touch.move({row.x, row.y - n});
  auto const dragged{touch.release({row.x, row.y - 40})};
  check(dragged && !dragged->item && dragged->rows == 2 && first_row(*shown) == 2 && front.current_page() == interface_page::control_setup, "a drag didn't scroll the options by 2");
  // Only what it scrolled counts: from here to the options' end, and nothing on a page with nothing to scroll.
  shown->draw();
  now += 1;
  touch.press({320, 390}, now);
  auto const far{touch.release({320, 0})};
  check(far && !far->item && far->rows == static_cast<int>(first_row(*shown)) - 2 && far->rows < 24, "a drag past the options' end counts other than what it scrolled");
  front.command(cancel);
  shown->draw();
  touch.frame(now + 1);
  now += 2;
  touch.press({320, 390}, now);
  check(!touch.release({320, 300}) && front.current_page() == interface_page::menu, "a drag on the main menu, which doesn't scroll, is told of");
  front.begin_flight();
  now += 10;
  touch.frame(now);
  touch.press({320, 200}, now);
  check(!touch.release({320, 200}) && front.in_flight(), "a tap in flight did something");
  front.show_menu();
  check(!tap(place(3), 0.5) && front.current_page() == interface_page::menu, "a tap still meant for flight chose from the paused menu");
  check(tap(place(0), 2).has_value() && front.in_flight(), "a tap didn't go on with the flight");
  front.show_menu();
  now += 5;
  touch.frame(now);
  auto const resume{place(0)};
  touch.press(resume, now + 5);
  touch.cancel();
  check(!touch.release(resume) && front.current_page() == interface_page::menu, "a press cancelled chose something");
  // A flight gone on with and left again before any frame never showed, so that a tap is meant for the menu.
  now += 6;
  touch.frame(now);
  front.command(accept);
  check(front.in_flight(), "Enter didn't go on with the flight");
  front.show_menu();
  check(tap(place(0), 0).has_value() && front.in_flight(), "a tap after a flight of no frame at all is refused");
}

void check_after_flight(workshop const &shop) {
  /// Thumbs on the controls as a flight ends choose nothing on its outcome or its report, held or still tapping, whose first
  /// choice for a key or a controller is to go on
  auto const all{scenarios()};
  auto const shown{shop.open(*std::ranges::find(all, std::string_view{"main menu"}, &scenario::name), "after a flight")};
  auto &front{shown->front};
  shown->type("mef");
  check(front.take_launch().has_value(), "no mission was flown");
  front.begin_flight();
  game::menu_touch touch{front};
  double now{100};
  touch.frame(now);
  game::sortie_statistics result;
  result.mark(game::sortie_status::landed);
  render::frame_point const corner{600, 380};
  touch.press(corner, now);
  front.finish_sortie(result);
  shown->draw();
  touch.frame(now += 0.1);
  check(!touch.release(corner) && front.current_page() == interface_page::outcome, "a thumb held from the flight passed over its outcome");
  touch.press(corner, now += 0.5);
  check(!touch.release(corner) && front.current_page() == interface_page::outcome, "a tap still meant for the flight passed over its outcome");
  touch.press(corner, now += 1);
  front.command(accept);
  check(front.current_page() == interface_page::sortie_summary, "Enter doesn't go on from the outcome");
  shown->draw();
  touch.frame(now);
  auto place{[&](std::string_view const what){
    for(auto const &spot : front.tappable()) {
      auto const *const letter{std::get_if<char>(&spot.act)};
      auto const *const given{std::get_if<game::interface_command>(&spot.act)};
      if((letter && what == "again") || (given && *given == accept && what == "on")) return render::frame_point{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
    }
    throw std::runtime_error{"the report has no way on"};
  }};
  for(auto const what : {"again", "on"}) {
    auto const at{place(what)};
    // Held where the report has a choice since the outcome, which would take it.
    front.show_outcome(0);
    shown->draw();
    touch.frame(now += 5);
    touch.press(at, now += 2);
    front.command(accept);
    shown->draw();
    touch.frame(now);
    check(!touch.release(at) && front.current_page() == interface_page::sortie_summary && !front.take_launch(), "a thumb held from the outcome chose from the report");
    touch.press(at, now + 0.6);
    check(!touch.release(at) && front.current_page() == interface_page::sortie_summary && !front.take_launch(), "a quick tap after the outcome chose from the report");
  }
  front.command(accept);
  check(front.current_page() != interface_page::sortie_summary && !front.take_launch(), "Enter on the report doesn't go on");
  // Nor on an outcome that comes after a page: the question that ends a flight, or the campaign's ending.
  for(bool const asked : {true, false}) {
    std::string const after{asked ? " after the question before it" : " after the campaign's ending"};
    if(asked) front.ask_to_end_sortie();
    else front.begin_ending({}, {});
    shown->draw();
    touch.frame(now += 5);
    front.show_outcome(0);
    shown->draw();
    touch.frame(now += 2);
    touch.press(corner, now + 0.6);
    check(!touch.release(corner) && front.current_page() == interface_page::outcome, "a quick tap passed over the outcome" + after);
    touch.press(corner, now + 1.1);
    check(touch.release(corner) && front.current_page() != interface_page::outcome, "a tap doesn't go on from the outcome" + after);
  }
}

void check_two_players(workshop const &shop, std::string_view const from) {
  /// A press and its lift on the choice that starts a game for two, with a controller and without
  auto const all{scenarios()};
  auto const &chosen{*std::ranges::find(all, from, &scenario::name)};
  auto const about{" of " + chosen.name};
  auto const shown{shop.open(chosen, "one")};
  auto &front{shown->front};
  unsigned int const count{static_cast<unsigned int>(std::ranges::count_if(front.tappable(), [](game::menu_spot const &each){return std::holds_alternative<unsigned int>(each.act);}))};
  game::menu_touch touch{front};
  double now{100};
  auto show{[&]{
    shown->draw();
    touch.frame(now);
    now += 1;
  }};
  auto place{[&]{
    for(auto const &spot : front.tappable()) {
      if(spot.act == decltype(spot.act){count}) return render::frame_point{(spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0};
    }
    throw std::runtime_error{"no choice of two players to tap"};
  }};
  front.offer_two_players(false);
  show();
  auto const row{place()};
  touch.press(row, now);
  check(!touch.release({row.x, row.y - 40}) && front.current_page() == chosen.page, "a drag from the choice of two players" + about + " chose something");
  show();
  touch.press(row, now);
  auto const refused{touch.release(row)};
  check(refused && refused->item == std::to_string(count) && front.current_page() == interface_page::notice && !front.take_launch(), "a click on the choice of two players" + about + " doesn't ask for a controller");
  show();
  touch.press(row, now);
  auto const read{touch.release(row)};
  check(read && read->item == "any" && front.current_page() == chosen.page && !front.take_launch(), "a click on the notice doesn't go back to where it" + about + " was raised");

  // Connected since the menu was drawn, as a controller may be at any time.
  show();
  touch.press(row, now);
  front.offer_two_players(true);
  auto const started{touch.release(row)};
  auto const launch{front.take_launch()};
  check(started && started->item == std::to_string(count) && launch && launch->two_players, "a click on the choice of two players" + about + " doesn't start their game");

  auto const lettered{shop.open(chosen, "two")};
  lettered->type("w");
  check(!lettered->front.take_launch() && lettered->front.current_page() == chosen.page, "the letter of two players' choice" + about + " does something where it isn't offered");
  lettered->front.offer_two_players(true);
  lettered->type("w");
  auto const typed{lettered->front.take_launch()};
  check(typed && typed->two_players, "the letter of two players' choice" + about + " doesn't start their game");
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  /// Taps, clicks, drags and the wheel on every page of the menus, against the keys: all of it, or the part named, which
  /// ctest runs beside the others
  if(argc < 2) throw std::invalid_argument{"menu_touch_checks requires a scratch directory"};
  std::filesystem::path const scratch{argv[1]};
  if(scratch.filename() != "menu-touch-checks") throw std::invalid_argument{"menu touch check directory must be named menu-touch-checks"};
  std::string_view const part{argc > 2 ? argv[2] : ""};
  if(!std::set<std::string_view>{"", "pages", "originals", "moves"}.contains(part)) throw std::invalid_argument{"menu_touch_checks has no such part"};
  std::filesystem::remove_all(scratch);
  workshop const shop{.careers{scratch / "careers"}, .bench{scratch / "bench"}};
  make_careers(shop.careers);
  std::set<interface_page> seen;
  for(auto const &each : scenarios()) {
    if(part.empty() || part == (each.original ? "originals" : "pages")) check_page(shop, each, seen);
  }
  if(part.empty() || part == "moves") {
    check_pointer();
    check_places();
    check_scrolling(shop);
    check_lists(shop);
    check_twice(shop);
    check_stale(shop);
    check_rows(shop);
    check_next(shop);
    check_second_taps(shop);
    check_waiting(shop);
    check_ways_back(shop);
    check_edges(shop);
    check_gaps(shop);
    check_words(shop);
    check_backslashes(shop);
    check_names(shop);
    check_deleting(shop);
    check_bars(shop);
    check_story(shop);
    check_radio(shop);
    check_mission_drag(shop);
    check_touch(shop);
    check_after_flight(shop);
    check_two_players(shop, "the original main menu");
    check_two_players(shop, "more");
  }
  std::filesystem::remove_all(scratch);
  if(failures != 0) return EXIT_FAILURE;
  std::cout << std::format("taps, clicks, drags and the wheel{}{}: all checks passed, on {} pages\n", part.empty() ? "" : ", ", part, seen.size());
  return EXIT_SUCCESS;
}
