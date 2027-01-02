#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>
#include "game/front_end.h"
#include "game/key_input.h"
#include "game/menu_touch.h"
#include "game/session.h"
#include "graphics/page_canvas.h"
#include "render/framebuffer.h"
#include "resources/airfield_survey.h"
#include "resources/assets.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace world = corncob::world;
using game::interface_page;
using enum game::interface_command;

unsigned int failures{0};

void check(bool const passed, std::string const &what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

std::filesystem::path fresh(std::filesystem::path const &folder) {
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);
  return folder;
}

// The menus over a career in a folder, with the presses they took counted.
struct menus {
  std::filesystem::path folder;
  corncob::resources::collection assets{corncob::resources::front_end_asset()};
  game::campaign_store career;
  game::front_end front;
  corncob::render::framebuffer frame;
  int presses{0};

  explicit menus(std::filesystem::path const &folder, bool const fingers = false) :
    folder{folder},
    career{folder},
    front{assets, career, true} {
    // As the iPhone's, whose rows are a thumb high and whose buttons stand beside the page.
    if(fingers) front.use_screen({.height{416}, .left{158}, .across{956}, .down{440}, .thumb{49}});
  }
  menus(menus const &) = delete;
  menus &operator=(menus const &) = delete;

  // Letters typed, with a newline for Enter and a tilde for Escape.
  void type(std::string_view const letters) {
    for(char const letter : letters) {
      ++presses;
      if(letter == '\n') front.command(accept);
      else if(letter == '~') front.command(cancel);
      else front.character(static_cast<unsigned char>(letter));
    }
  }
  // Taps an item where the page shows it, scrolling its list on to it, which counts as no press.
  void tap(decltype(game::menu_spot::act) const &act) {
    for(int n{0}; n != 40; ++n) {
      front.render(frame);
      for(auto const &spot : front.tappable()) {
        if(spot.act != act) continue;
        ++presses;
        front.tap((spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0);
        return;
      }
      front.drag(1);
    }
    throw std::runtime_error{"nothing of that name to tap"};
  }
  game::launch_request launch(std::string const &what) {
    auto const asked{front.take_launch()};
    check(asked.has_value(), what + " launched nothing");
    if(asked) front.begin_flight();
    return asked.value_or(game::launch_request{});
  }
  // Ends the flight as the game does, with the world as it was.
  void land(std::string const &theatre, std::initializer_list<game::sortie_status> const ended) {
    game::sortie_statistics result;
    for(auto const each : ended) result.mark(each);
    auto const before{career.active_pilot() ? std::optional{*career.active_pilot()} : std::nullopt};
    auto const scenery{world::load_theatre(theatre == "training" ? "morning" : theatre)};
    career.finish_sortie(theatre, scenery, result);
    front.finish_sortie(result, before ? &*before : nullptr);
    presses = 0;
  }
};

unsigned int constexpr missions{1}, again{0};                                  // Their rows on the main menu.

void check_reach(std::filesystem::path const &scratch) {
  /// Every mission in five presses or fewer by taps and by keys, the arrows' scrolling aside
  std::string_view constexpr tabs{"eop"};
  for(bool const tapping : {true, false}) {
    for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
      auto const worlds{world::theatres(group)};
      for(unsigned int n{0}; n != worlds.size(); ++n) {
        std::string const about{std::string{worlds[n].name} + (tapping ? " by taps" : " by keys")};
        menus shown{fresh(scratch / "reach"), tapping};
        char const tab{tabs[std::to_underlying(group)]};
        if(tapping) {
          shown.tap(missions);
          shown.tap(tab);
          shown.tap(n);
          shown.tap('f');
        } else {
          shown.type("m");
          for(unsigned int turn{0}; turn != std::to_underlying(group); ++turn) shown.front.command(next);
          for(unsigned int row{0}; row != n; ++row) shown.front.command(down);
          shown.type("\n\n");
        }
        if(shown.front.current_page() == interface_page::no_aircraft) shown.type("\n");
        check(shown.presses <= 5, std::format("{} took {} presses", about, shown.presses));
        auto const flown{shown.launch(about)};
        check(flown.theatre == worlds[n].name && !flown.editing && !flown.invincible && flown.comments, about + " launched otherwise");
        check(shown.career.theatres().size() == 1, about + " opened other than one world");
      }
    }
    menus shown{fresh(scratch / "reach"), tapping};
    if(tapping) {
      shown.tap(missions);
      shown.tap('t');
      shown.tap('f');
    } else {
      shown.type("m");
      shown.front.command(previous);
      shown.type("\n\n");
    }
    check(shown.launch("training").training.has_value(), "the training mission isn't one");
  }
}

void check_objectives(std::filesystem::path const &scratch) {
  /// What the picker says of a world not begun is what a career begins it with
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &each : world::theatres(group)) {
      game::campaign_store career{fresh(scratch / "objectives")};
      auto const begun{world::load_theatre(each.name)};
      career.open_theatre(each.name, begun);
      check(career.theatres().front().objectives_remaining == static_cast<int>(corncob::resources::survey_airfield(begun, world::airfield_count).objectives), std::string{each.name} + "'s objectives are counted otherwise");
    }
  }
}

// Whether words stand alone on the page last drawn, small and in a colour, and then how far down their middle is.
std::optional<int> height_of(menus const &shown, std::string const &words, corncob::render::rgba_pixel const &colour, graphics::page_canvas::size const letters = graphics::page_canvas::size::small) {
  int constexpr middle{100};
  corncob::render::framebuffer sample;
  auto const font{shown.assets.menu_font()};
  graphics::page_canvas canvas{sample, font, graphics::menu_screen{}};
  // A blank on either side, so that neither "12 planes" nor "2 planes in storage" shows "2 planes". The page's edge is one.
  canvas.text(0, middle, " " + words + " ", letters, colour);
  int const letter{canvas.letter(letters)};
  size_t const wide{(words.size() + 2) * static_cast<size_t>(letter)};
  int const tall{2 * letter};
  // Rows of what is in the colour and what isn't, as text, which is quick to search.
  auto inked{[&](corncob::render::framebuffer const &frame, int const y){
    std::string row(frame.width, ' ');
    for(size_t x{0}; x != row.size(); ++x) {
      auto const &at{frame.pixels[static_cast<size_t>(y) * frame.width + x]};
      if(at.red == colour.red && at.green == colour.green && at.blue == colour.blue) row[x] = '#';
    }
    return row;
  }};
  std::vector<std::string> wanted, page;
  for(int y{0}; y != tall; ++y) wanted.push_back(inked(sample, middle - letter + y).substr(0, wide));
  std::string const beside(static_cast<size_t>(letter), ' ');
  for(int y{0}; y != static_cast<int>(shown.frame.height); ++y) page.push_back(beside + inked(shown.frame, y) + beside);
  // By the row of theirs with the most in it.
  auto const fullest{static_cast<size_t>(std::ranges::max_element(wanted, {}, [](std::string const &row){return std::ranges::count(row, '#');}) - wanted.begin())};
  for(size_t top{0}; top + wanted.size() <= page.size(); ++top) {
    for(auto at{page[top + fullest].find(wanted[fullest])}; at != std::string::npos; at = page[top + fullest].find(wanted[fullest], at + 1)) {
      bool stands{true};
      for(size_t y{0}; stands && y != wanted.size(); ++y) stands = page[top + y].compare(at, wide, wanted[y]) == 0;
      if(stands) return static_cast<int>(top) + letter;
    }
  }
  return std::nullopt;
}

void check_progress(std::filesystem::path const &scratch) {
  /// The list marks the worlds begun and finished, and says how many objectives and planes each has left
  using canvas = graphics::page_canvas;
  auto const worlds{world::theatres(world::theatre_group::earth)};
  auto counted{[](unsigned int const count, std::string const &what){return std::format("{} {}{}", count, what, count == 1 ? "" : "s");}};
  auto look_at{[&](menus &shown, std::string_view const name){
    shown.type("me");
    for(auto const &each : worlds) {
      if(each.name == name) break;
      shown.front.command(down);
    }
    shown.front.render(shown.frame);
  }};
  // Whether a mark stands in the row of a world, and in no other.
  auto marked{[&](menus &shown, std::string const &mark, corncob::render::rgba_pixel const &colour, std::string_view const name){
    auto const at{height_of(shown, mark, colour, canvas::size::label)};
    auto const row{static_cast<unsigned int>(std::ranges::find(worlds, name, &world::theatre_definition::name) - worlds.begin())};
    return at && std::ranges::any_of(shown.front.tappable(), [&](game::menu_spot const &spot){return spot.act == decltype(spot.act){row} && spot.top < *at && *at < spot.bottom;});
  }};
  std::string const begun{"\x07"}, finished{"\xfb"};
  for(auto const &each : worlds) {
    menus shown{fresh(scratch / "progress")};
    look_at(shown, each.name);
    std::string const name{each.name};
    auto const objectives{corncob::resources::survey_airfield(world::load_theatre(each.name), world::airfield_count).objectives};
    check(height_of(shown, "Not begun, " + (objectives == 0 ? "no objectives" : counted(objectives, "objective")), canvas::cyan).has_value(), name + "'s objectives aren't told before it is begun");
    check(height_of(shown, counted(each.reserve_aircraft, "plane") + " in storage", canvas::cyan).has_value(), name + "'s planes aren't told before it is begun");
    check(!height_of(shown, begun, canvas::cyan, canvas::size::label) && !height_of(shown, finished, canvas::green, canvas::size::label) && !height_of(shown, "Last played", canvas::cyan), name + " is marked before it is begun");
  }
  // A world begun, with an objective reached and a plane lost, then finished, and then begun once more beside.
  game::sortie_statistics uncounted;
  uncounted.mark(game::sortie_status::invincible);
  menus shown{fresh(scratch / "progress")};
  shown.career.create_pilot("Avery");
  shown.type("me\n\n");
  shown.land(shown.launch("a first flight").theatre, {game::sortie_status::home, game::sortie_status::landed});
  std::string const flown{shown.front.options().last_mission->theatre};
  auto scenery{world::load_theatre(flown)};
  auto const whole{shown.career.theatres().front()};
  auto objectives{[&]{return corncob::resources::survey_airfield(scenery, world::airfield_count).objectives;}};
  auto const all{objectives()};
  for(auto &object : scenery.objects) {
    if(objectives() == all) object.flags |= std::to_underlying(world::object_flag::objective_complete);
  }
  auto const partly{scenery};
  shown.career.finish_sortie(flown, partly, uncounted);
  auto expect{[&](std::string const &what, std::string const &facts, bool const over){
    menus later{shown.folder};
    look_at(later, flown);
    check(height_of(later, facts, canvas::cyan).has_value(), "the list doesn't say '" + facts + "' of " + what);
    check(height_of(later, "Last played", canvas::cyan).has_value(), "the list doesn't say which world was played last");
    check(marked(later, begun, canvas::cyan, flown) != over && marked(later, finished, canvas::green, flown) == over, "the list marks " + what + " otherwise");
    auto const saved{later.career.theatres()};
    auto const copies{std::ranges::count_if(saved, [&](auto const &each){return each.definition == flown;})};
    check(height_of(later, std::format("{} open: More... has all", copies), canvas::cyan).has_value() == (copies > 1), "the list tells otherwise of how many are open");
  }};
  auto const left{shown.career.theatres().front()};
  check(left.objectives_remaining == whole.objectives_remaining - 1, "no objective was reached");
  expect("a world begun", counted(static_cast<unsigned int>(left.objectives_remaining), "objective") + " left", false);
  expect("a world begun", counted(left.stored_aircraft, "plane") + " in storage", false);
  for(auto &object : scenery.objects) object.flags |= std::to_underlying(world::object_flag::objective_complete);
  shown.career.finish_sortie(flown, scenery, uncounted);
  expect("a world finished", "Finished", true);
  shown.career.open_theatre(flown, world::load_theatre(flown));
  std::string const anew{counted(static_cast<unsigned int>(whole.objectives_remaining), "objective") + " left"};
  expect("a world begun again", anew, false);
  // The one now active counts, and with neither active the one unfinished.
  auto const copies{shown.career.theatres()};
  unsigned int const over{copies.front().objectives_remaining == 0 ? 0u : 1u};
  shown.career.activate_theatre(over);
  expect("a finished world active", "Finished", true);
  auto const other{std::ranges::find_if(worlds, [&](auto const &each){return each.name != flown;})};
  shown.career.open_theatre(other->name, world::load_theatre(other->name));
  expect("a world begun again, another active", anew, false);
  shown.career.activate_theatre(1 - over);
  shown.career.finish_sortie(flown, partly, uncounted);
  shown.career.open_theatre(flown, world::load_theatre(flown));
  expect("a world begun a third time", anew, false);
}

void check_by_hand(std::filesystem::path const &scratch) {
  /// The picker and Fly again launch and save what the original menus do
  auto same{[](game::launch_request const &one, game::launch_request const &other){
    return one.theatre == other.theatre && one.invincible == other.invincible && one.comments == other.comments && one.reserve_aircraft == other.reserve_aircraft && one.airfield == other.airfield;
  }};
  menus picked{fresh(scratch / "picked")};
  menus by_hand{fresh(scratch / "by-hand")};
  for(auto *const each : {&picked, &by_hand}) each->career.create_pilot("Avery");
  by_hand.front.options().classic_menus = true;
  picked.type("mo");
  picked.front.command(down);
  picked.type("a");
  by_hand.type("so");
  by_hand.front.command(down);
  by_hand.type("\nf");
  check(picked.front.current_page() == interface_page::starting_airfield && by_hand.front.current_page() == interface_page::starting_airfield, "Airfield doesn't ask which");
  for(auto *const each : {&picked, &by_hand}) {
    each->front.command(home);
    each->front.command(down);
    each->type("\n");
  }
  auto const first{picked.launch("the picker")};
  check(same(first, by_hand.launch("the menus")) && first.airfield == 1, "the picker launches other than the menus");
  auto files{[](std::filesystem::path const &folder){
    std::vector<std::pair<std::string, std::string>> found;
    for(auto const &entry : std::filesystem::recursive_directory_iterator{folder}) {
      if(!entry.is_regular_file()) continue;
      std::ifstream input{entry.path(), std::ios::binary};
      std::string bytes{std::istreambuf_iterator<char>{input}, {}};
      // Which menus these are is the one difference.
      if(auto const line{bytes.find("\nclassic_menus ")}; line != std::string::npos) bytes.erase(line, bytes.find('\n', line + 1) - line);
      found.emplace_back(entry.path().lexically_relative(folder).string(), bytes);
    }
    std::ranges::sort(found);
    return found;
  }};
  check(files(picked.folder) == files(by_hand.folder), "the picker saves other than the menus");
  for(auto *const each : {&picked, &by_hand}) each->land(first.theatre, {game::sortie_status::home, game::sortie_status::landed});
  picked.type("\nf");
  check(picked.presses == 2, "flying again from the report took other than two presses");
  check(same(picked.launch("Fly again"), first), "Fly again flies otherwise");
  // Another world meanwhile, and Fly again goes back to that one; then after a restart, too.
  picked.land(first.theatre, {game::sortie_status::home, game::sortie_status::landed});
  picked.type("\n\n");
  while(picked.front.current_page() != interface_page::menu) picked.type("\n");
  picked.type("rcp\n~~");
  menus restarted{picked.folder};
  restarted.tap(again);
  check(restarted.presses == 1 && same(restarted.launch("Fly again after a restart"), first), "Fly again after a restart flies otherwise");
  check(restarted.career.active_pilot() && restarted.career.active_pilot()->name() == "Avery", "Fly again flies another pilot");
  menus entered{picked.folder};
  entered.type("\n");
  check(same(entered.launch("Enter as the game opens"), first), "the main menu opens on other than Fly again");
  menus reopened{picked.folder};
  reopened.type("mp~");
  check(reopened.front.options().world_group == world::theatre_group::practice, "the practice worlds aren't chosen");
  reopened.type("m");
  reopened.front.render(reopened.frame);
  reopened.type("\n\n");
  check(reopened.launch("the picker after a restart").theatre == first.theatre, "the picker doesn't open on the last world flown");
}

void check_after_death(std::filesystem::path const &scratch) {
  /// A pilot who died is asked about, and Fly again resurrects nobody by itself
  for(auto const &[answer, alive, ended] : {std::tuple{'y', true, game::sortie_status::killed}, {'n', false, game::sortie_status::killed}, {'y', true, game::sortie_status::captured}}) {
    menus shown{fresh(scratch / "death")};
    shown.career.create_pilot("Avery");
    shown.type("m\n\n");
    auto const first{shown.launch("a first flight")};
    shown.land(first.theatre, {ended});
    shown.type("\nf");
    check(shown.front.current_page() == interface_page::unavailable_pilot && !shown.career.can_fly(), "a dead pilot isn't asked about");
    shown.front.render(shown.frame);
    shown.tap(answer);
    if(alive) {
      check(shown.presses <= 3, std::format("flying again after a fatal crash took {} presses", shown.presses));
      check(shown.launch("Fly again once resurrected").theatre == first.theatre && shown.career.active_pilot() && shown.career.active_pilot()->resurrections() == 1, "a resurrected pilot flies otherwise");
    } else {
      check(shown.front.current_page() == interface_page::menu && !shown.front.take_launch() && !shown.career.active_pilot(), "a pilot left dead goes on otherwise than after the reports");
      check(shown.career.pilots().front().unavailable(), "a pilot left dead was resurrected");
    }
  }
  // Fly again asks from the main menu too, once the reports are over and after a restart, until told to leave the pilot dead.
  for(bool const restarts : {false, true}) {
    for(auto const answer : {'y', 'n'}) {
      menus crashed{fresh(scratch / "death")};
      crashed.career.create_pilot(" Avery  Two ");
      crashed.type("m\n\n");
      auto const first{crashed.launch("a first flight")};
      crashed.land(first.theatre, {game::sortie_status::killed});
      if(!restarts) for(int n{0}; n != 9 && crashed.front.current_page() != interface_page::menu; ++n) crashed.type("\n");
      std::unique_ptr<menus> const reopened{restarts ? std::make_unique<menus>(crashed.folder) : nullptr};
      auto &now{reopened ? *reopened : crashed};
      std::string const when{restarts ? " after a restart" : " after the reports"};
      now.type("f");
      check(now.front.current_page() == interface_page::unavailable_pilot && !now.front.take_launch(), "a dead pilot isn't asked about" + when);
      now.type(std::string{answer});
      auto const *const pilot{now.career.active_pilot()};
      if(answer == 'y') {
        check(now.launch("Fly again once resurrected" + when).theatre == first.theatre && pilot && pilot->name() == " Avery  Two ", "a resurrected pilot doesn't fly again" + when);
        check(now.career.theatres().size() == 1, "a resurrected pilot flies another copy of the world" + when);
      } else {
        check(now.front.current_page() == interface_page::menu && !now.front.take_launch() && !pilot, "a pilot left dead goes on otherwise" + when);
        now.type("f");
        check(now.launch("the trainee" + when).theatre == first.theatre && !now.career.active_pilot(), "the trainee doesn't fly again" + when);
      }
    }
  }
  // With nobody active the trainee flies only once whoever flew last has been stood down.
  for(auto const &[way, died] : {std::pair{"pd", false}, {"pe\n\nn", true}, {"pe\n\n\n", true}, {"pe\n\n~", true}}) {
    menus stood{fresh(scratch / "death")};
    stood.career.create_pilot("Avery");
    stood.type("m\n\n");
    auto const flown{stood.launch("a first flight").theatre};
    if(died) {
      stood.land(flown, {game::sortie_status::killed});
    } else {
      stood.land(flown, {game::sortie_status::home, game::sortie_status::landed});
    }
    for(int n{0}; n != 9 && stood.front.current_page() != interface_page::menu; ++n) stood.type("\n");
    stood.type(way);
    check(stood.front.current_page() == interface_page::roster && !stood.career.active_pilot() && !stood.career.pilots().front().unavailable(), "the roster doesn't stand a pilot down");
    stood.type("rf");
    check(stood.launch("the trainee").theatre == flown && !stood.career.active_pilot(), "a pilot stood down flies again unasked");
  }
  // One in the stockade is told of once, and then the trainee flies.
  menus jailed{fresh(scratch / "death")};
  jailed.career.create_pilot("Avery");
  jailed.type("m\n\n");
  auto const taken{jailed.launch("a first flight").theatre};
  game::sortie_statistics careless;
  careless.mark(game::sortie_status::home);
  careless.mark(game::sortie_status::landed);
  careless.friendly_destroyed = 2;
  jailed.career.finish_sortie(taken, world::load_theatre(taken), careless);
  jailed.front.finish_sortie(careless);
  for(int n{0}; n != 9 && jailed.front.current_page() != interface_page::menu; ++n) jailed.type("\n");
  jailed.type("f");
  check(jailed.front.current_page() == interface_page::unavailable_pilot && !jailed.front.take_launch() && !jailed.career.pilots().front().unavailable(), "a suspended pilot isn't told of");
  jailed.type(" ");
  check(jailed.front.current_page() == interface_page::menu && !jailed.front.take_launch(), "a suspended pilot's page leads elsewhere than to the main menu");
  jailed.type("f");
  check(jailed.launch("the trainee").theatre == taken && !jailed.career.active_pilot(), "the trainee doesn't fly in a suspended pilot's place");
  // Another pilot, once active, flies it instead.
  menus relieved{fresh(scratch / "death")};
  relieved.career.create_pilot("Avery");
  relieved.type("m\n\n");
  auto const shared{relieved.launch("a first flight").theatre};
  relieved.land(shared, {game::sortie_status::home, game::sortie_status::landed});
  for(int n{0}; n != 9 && relieved.front.current_page() != interface_page::menu; ++n) relieved.type("\n");
  relieved.career.create_pilot("Blake");
  relieved.type("f");
  check(relieved.launch("Fly again for another pilot").theatre == shared && relieved.career.active_pilot()->name() == "Blake" && relieved.front.options().last_mission->pilot == "Blake", "the pilot now active doesn't fly again");
  // Under another name they are still asked about.
  menus renamed{fresh(scratch / "death")};
  renamed.career.create_pilot("Avery");
  renamed.type("m\n\n");
  renamed.land(renamed.launch("a first flight").theatre, {game::sortie_status::home, game::sortie_status::landed});
  for(int n{0}; n != 9 && renamed.front.current_page() != interface_page::menu; ++n) renamed.type("\n");
  renamed.type("pn\nBlake\n");
  auto const &kept{renamed.front.options().last_mission};
  check(renamed.career.active_pilot()->name() != "Avery" && kept && kept->pilot == renamed.career.active_pilot()->name(), "a renamed pilot isn't who flew last");
  // Letting go of the question leaves nothing of it for the roster's.
  menus shown{fresh(scratch / "death")};
  shown.career.create_pilot("Avery");
  shown.type("m\n\n");
  shown.land(shown.launch("a first flight").theatre, {game::sortie_status::killed});
  shown.type("\nf~pa\ny");
  check(shown.front.current_page() == interface_page::roster && !shown.front.take_launch(), "resurrecting from the roster launched something");
}

void check_two_careers(std::filesystem::path const &scratch) {
  /// A pilot dead in the campaign of the last mission doesn't fly it, and one dead only in the other does
  std::string const quari{"other_worlds/quari"};
  for(bool const dead_there : {true, false}) {
    menus shown{fresh(scratch / "two")};
    auto &career{shown.career};
    career.create_pilot("Avery");
    career.select_campaign(world::campaign_id::other_worlds);
    if(!career.active_pilot()) career.create_pilot("Avery");
    career.select_campaign(dead_there ? world::campaign_id::other_worlds : world::campaign_id::earth);
    game::sortie_statistics fatal;
    fatal.mark(game::sortie_status::killed);
    std::string const flown{dead_there ? quari : "morning"};
    career.open_theatre(flown, world::load_theatre(flown));
    career.finish_sortie(flown, world::load_theatre(flown), fatal);
    career.select_campaign(world::campaign_id::earth);
    check(career.active_pilot() && career.can_fly() == dead_there, "the pilot isn't as the test means");
    menus later{shown.folder};
    later.career.select_campaign(world::campaign_id::earth);
    later.front.options().last_mission = game::flown_mission{.theatre{quari}, .airfield{2}, .pilot{"Avery"}};
    later.type("f");
    if(dead_there) {
      check(later.front.current_page() == interface_page::notice && !later.front.take_launch(), "a pilot dead in the last mission's campaign flew it again");
    } else {
      check(later.launch("Fly again in the campaign the pilot lives in").theatre == quari, "a pilot dead in another campaign flies otherwise");
      auto const *const pilot{later.career.active_pilot()};
      check(pilot && pilot->name() == "Avery" && later.front.options().last_mission->pilot == "Avery", "the trainee flies in place of a pilot dead only in another campaign");
    }
  }
}

void check_training(std::filesystem::path const &scratch) {
  /// Training is flown again in the campaign it was flown in, by its pilot there, whatever the menus show since
  using enum world::theatre_group;
  for(auto const flown : {earth, other_worlds, practice}) {
    for(auto const [restarts, active] : {std::pair{false, false}, {false, true}, {true, false}, {true, true}}) {
      auto const there{flown == earth ? world::campaign_id::earth : world::campaign_id::other_worlds};
      auto const elsewhere{flown == earth ? world::campaign_id::other_worlds : world::campaign_id::earth};
      std::string const when{std::format(" in group {}{}{}", std::to_underlying(flown), restarts ? " after a restart" : "", active ? ", its pilot active" : "")};
      menus shown{fresh(scratch / "training")};
      // The namesake in the other campaign is dead.
      shown.career.create_pilot("Avery");
      shown.career.select_campaign(world::campaign_id::other_worlds);
      if(!shown.career.active_pilot()) shown.career.create_pilot("Avery");
      shown.career.select_campaign(elsewhere);
      game::sortie_statistics fatal;
      fatal.mark(game::sortie_status::killed);
      std::string const deadly{flown == earth ? "other_worlds/quari" : "morning"};
      shown.career.open_theatre(deadly, world::load_theatre(deadly));
      shown.career.finish_sortie(deadly, world::load_theatre(deadly), fatal);
      menus trained{shown.folder};
      std::string_view constexpr tabs{"eop"};
      trained.type("m");
      trained.type(tabs.substr(std::to_underlying(flown), 1));
      if(!trained.career.active_pilot()) trained.career.activate(0);
      trained.type("t\n\n");
      check(trained.launch("training" + when).theatre == "training" && trained.career.current_campaign() == there && trained.career.active_pilot(), "training isn't flown as the test means" + when);
      trained.land("training", {game::sortie_status::home, game::sortie_status::landed});
      for(int n{0}; n != 9 && trained.front.current_page() != interface_page::menu; ++n) trained.type("\n");
      if(!active) trained.career.deactivate();
      trained.type(flown == earth ? "mo" : "me");
      trained.type("~");
      check(trained.front.current_page() == interface_page::menu && trained.career.current_campaign() == elsewhere && trained.career.can_fly() != active, "the other campaign isn't shown" + when);
      std::unique_ptr<menus> const reopened{restarts ? std::make_unique<menus>(trained.folder) : nullptr};
      auto &now{reopened ? *reopened : trained};
      now.type("f");
      check(now.launch("training again" + when).theatre == "training", "training again flies something else" + when);
      check(now.career.current_campaign() == there && now.career.active_pilot() && now.career.active_pilot()->name() == "Avery", "training again is flown in another campaign" + when);
      check(now.front.options().last_mission && now.front.options().last_mission->group() == flown, "training again is remembered in another group" + when);
      // The list, too, opens in that campaign.
      menus listed{trained.folder};
      listed.type(flown == earth ? "mo~" : "me~");
      check(listed.career.current_campaign() == elsewhere, "the list's tabs don't choose the other campaign" + when);
      listed.type("m");
      check(listed.career.current_campaign() == there, "the list opens in another campaign than the last training's" + when);
      listed.type("\n\n");
      check(listed.launch("training from the list" + when).theatre == "training", "the list doesn't open on the last training" + when);
    }
  }
}

void check_namesake(std::filesystem::path const &scratch) {
  /// A new pilot given a deleted one's name is somebody else, who doesn't fly unasked
  menus shown{fresh(scratch / "namesake")};
  shown.career.create_pilot("Avery");
  shown.type("m\n\n");
  auto const flown{shown.launch("a first flight").theatre};
  shown.land(flown, {game::sortie_status::home, game::sortie_status::landed});
  for(int n{0}; n != 9 && shown.front.current_page() != interface_page::menu; ++n) shown.type("\n");
  shown.type("pl\n\n");
  check(shown.front.current_page() == interface_page::roster && shown.career.pilots().empty(), "the roster doesn't delete a pilot");
  shown.type("cAvery\nn");
  check(shown.career.pilots().size() == 1 && !shown.career.active_pilot(), "the roster doesn't create a pilot and leave them inactive");
  shown.type("rf");
  check(shown.launch("the trainee").theatre == flown && !shown.career.active_pilot(), "a new pilot flies in the place of a deleted one of the same name");
  // Deleting the active pilot stands whoever flew last down too, as deactivating them does.
  menus other{fresh(scratch / "namesake")};
  other.career.create_pilot("Avery");
  other.type("m\n\n");
  other.land(other.launch("another first flight").theatre, {game::sortie_status::home, game::sortie_status::landed});
  for(int n{0}; n != 9 && other.front.current_page() != interface_page::menu; ++n) other.type("\n");
  other.type("pcBlake\nyl");
  other.front.command(down);
  other.type("\n\n");
  check(other.career.pilots().size() == 1 && other.career.pilots()[0].name() == "Avery" && !other.career.active_pilot(), "the active pilot isn't the one deleted");
  other.type("rf");
  other.launch("the trainee");
  check(!other.career.active_pilot(), "a pilot flies unasked once the active one is deleted");
}

void check_stood_down(std::filesystem::path const &scratch) {
  /// Of the roster's pilots only the one who flew last counts for Fly again, also when another is active or another campaign shows
  auto flown_by_avery{[&](std::string_view const world){
    auto shown{std::make_unique<menus>(fresh(scratch / "stood-down"))};
    auto &career{shown->career};
    career.create_pilot("Avery");
    if(world.starts_with("other")) {
      career.select_campaign(world::campaign_id::other_worlds);
      if(!career.active_pilot()) career.create_pilot("Avery");
      career.select_campaign(world::campaign_id::earth);
    }
    shown->front.options().last_mission = game::flown_mission{.theatre{std::string{world}}, .airfield{2}, .pilot{"Avery"}};
    return shown;
  }};
  auto remembered{[](menus &shown){return shown.front.options().last_mission->pilot;}};
  auto kill{[](menus &shown){
    game::sortie_statistics fatal;
    fatal.mark(game::sortie_status::killed);
    shown.career.open_theatre("morning", world::load_theatre("morning"));
    shown.career.finish_sortie("morning", world::load_theatre("morning"), fatal);
  }};
  // Another, resurrected and not wanted for duty, leaves whoever flew last to fly again.
  auto const another{flown_by_avery("morning")};
  another->career.create_pilot("Blake");
  kill(*another);
  another->career.deactivate();
  another->type("pe");
  another->front.command(another->career.pilots()[0].name() == "Blake" ? home : end);
  another->type("\n\nn");
  check(std::ranges::none_of(another->career.pilots(), &game::pilot_record::unavailable) && !another->career.active_pilot(), "another pilot isn't resurrected and left inactive");
  check(remembered(*another) == "Avery", "a pilot resurrected and left inactive stands down another");
  // The one who flew last is stood down by that, though it was in the campaign that doesn't show.
  auto const elsewhere{flown_by_avery("other_worlds/quari")};
  kill(*elsewhere);
  elsewhere->career.deactivate();
  elsewhere->type("pe\n\nn");
  check(elsewhere->career.current_campaign() == world::campaign_id::earth && !elsewhere->career.pilots().front().unavailable(), "the roster shows another campaign than the test means");
  check(remembered(*elsewhere).empty(), "a pilot resurrected and left inactive isn't stood down in the other campaign");
  // Deleting them does it too, with another active.
  auto const deleted{flown_by_avery("morning")};
  deleted->career.create_pilot("Blake");
  deleted->type("pl");
  deleted->front.command(deleted->career.pilots()[0].name() == "Avery" ? home : end);
  deleted->type("\n\n");
  check(deleted->career.pilots().size() == 1 && deleted->career.active_pilot() && deleted->career.active_pilot()->name() == "Blake", "whoever flew last isn't the one deleted");
  check(remembered(*deleted).empty(), "whoever flew last is remembered once deleted");
}

void check_trainee_settings(std::filesystem::path const &scratch) {
  /// The trainee's settings last a flight: the next has the defaults, by Fly again as by hand
  corncob::world::training_setup const usual;
  for(std::string const way : {"f", "mmf\n", "mtmf\n"}) {
    bool const combat{way == "mmf\n"};
    menus shown{fresh(scratch / "trainee")};
    shown.type(way == "mtmf\n" ? "mtm" : "mm");
    if(way == "mtmf\n") {
      for(int n{0}; n != 4; ++n) shown.front.command(down);
      shown.type("\nf\n");
      auto const first{shown.launch("a first training")};
      check(first.training && first.training->invincible != usual.invincible && first.invincible != usual.invincible, "the trainee's training isn't set");
    } else {
      for(int n{0}; n != 5; ++n) shown.front.command(down);
      shown.type("\n");
      for(int n{0}; n != 2; ++n) shown.front.command(down);
      shown.type("\n~\n\n");
      auto const first{shown.launch("a first flight")};
      check(first.invincible && !first.comments, "the trainee's flight isn't set");
    }
    shown.land(way == "mtmf\n" ? "training" : "morning", {game::sortie_status::home, game::sortie_status::landed});
    if(combat) for(int n{0}; n != 9 && shown.front.current_page() != interface_page::menu; ++n) shown.type("\n");
    shown.type(combat ? way : "\nf");
    auto const next{shown.launch("the next flight")};
    if(way == "mtmf\n") {
      check(next.training && next.training->invincible == usual.invincible && next.invincible == usual.invincible && next.comments, "the trainee's training lasts for more than one");
    } else {
      check(!next.invincible && next.comments, "the trainee's settings last for more than a flight, by '" + way + "'");
    }
  }
}

// A career whose one open world has all its objectives reached.
void finish(menus &shown, std::string const &theatre) {
  game::sortie_statistics uncounted;
  uncounted.mark(game::sortie_status::invincible);
  auto done{world::load_theatre(theatre)};
  for(auto &object : done.objects) object.flags |= std::to_underlying(world::object_flag::objective_complete);
  shown.career.open_theatre(theatre, world::load_theatre(theatre));
  shown.career.finish_sortie(theatre, done, uncounted);
}

void check_steps(std::filesystem::path const &scratch) {
  /// What the picker and Fly again leave behind for the next step
  using enum interface_page;
  // With nothing flown and no world open, Fly again opens the list.
  menus untried{fresh(scratch / "steps")};
  untried.type("f");
  check(untried.front.current_page() == missions && !untried.front.take_launch(), "Fly again with nothing flown doesn't open the missions");
  // Each tab is one along from the last, both ways round, and begins at its first world, whatever was chosen on the one before.
  auto const first_of{[](world::theatre_group const group){return std::string{world::theatres(group)[0].name};}};
  std::vector<std::string> const firsts{"training", first_of(world::theatre_group::earth), first_of(world::theatre_group::other_worlds), first_of(world::theatre_group::practice)};
  for(auto const &[way, by] : {std::pair{previous, 3u}, {next, 1u}}) {
    for(unsigned int from{0}; from != 4; ++from) {
      menus turned{fresh(scratch / "steps")};
      turned.type("m");
      turned.front.character(static_cast<unsigned char>("teop"[from]));
      if(from != 0) for(int n{0}; n != 3; ++n) turned.front.command(down);
      turned.front.command(way);
      turned.type("\n\n");
      check(turned.launch("a tab").theatre == firsts[(from + by) % 4], std::format("the tab {} on from the {}th begins elsewhere than at its first world", by, from));
    }
  }
  // The buttons begin at FLY each time, and the list beside them stays where it was.
  menus again{fresh(scratch / "steps")};
  again.type("m\n");
  again.front.command(down);
  again.type("~\n\n");
  check(again.launch("FLY").theatre == firsts[1], "a mission's buttons begin elsewhere than at FLY");
  menus listed{fresh(scratch / "steps"), true};
  auto top{[&]{
    listed.front.render(listed.frame);
    for(auto const &spot : listed.front.tappable()) if(auto const *const row{std::get_if<unsigned int>(&spot.act)}) return *row;
    return ~0u;
  }};
  listed.type("mo");
  top();
  listed.front.drag(2);
  check(top() == 2, "the missions aren't dragged on by two");
  listed.type("\n");
  check(listed.front.current_page() == mission && top() == 2, "a mission's buttons move the list beside them");
  listed.type("~");
  check(listed.front.current_page() == missions && top() == 2, "leaving a mission's buttons moves the list");
  listed.type("o");
  check(top() == 0, "a tab chosen doesn't begin at its first world");
  // On a report Right flies again, as F does, and other letters don't.
  for(auto const &[letter, flies] : {std::pair{'f', true}, {'F', true}, {'x', false}, {'\0', true}}) {
    menus reported{fresh(scratch / "steps")};
    reported.type("m\n\n");
    reported.land(reported.launch("a first flight").theatre, {game::sortie_status::home, game::sortie_status::landed});
    reported.type("\n");
    if(letter == '\0') reported.front.command(next);
    else reported.front.character(static_cast<unsigned char>(letter));
    check(reported.front.take_launch().has_value() == flies, std::format("{} on a report flies otherwise", letter == '\0' ? "Right" : std::string{letter}));
  }
  // A campaign's victory comes before the next flight.
  menus victor{fresh(scratch / "steps")};
  victor.career.create_pilot("General");
  victor.career.select_campaign(world::campaign_id::other_worlds);
  if(!victor.career.active_pilot()) victor.career.create_pilot("General");
  for(auto const &definition : world::other_worlds_catalog) {
    if(!definition.required) continue;
    auto freed{world::load_theatre(definition.name)};
    for(auto &object : freed.objects) object.flags |= std::to_underlying(world::object_flag::objective_complete);
    victor.career.open_theatre(definition.name, freed);
    victor.career.finish_sortie(definition.name, freed, {.objectives_completed{20}});
  }
  victor.type("mt\n\n");
  victor.launch("a flight to victory");
  victor.career.select_campaign(world::campaign_id::other_worlds);
  game::sortie_statistics landed;
  landed.mark(game::sortie_status::landed);
  game::pilot_record const recruit;
  victor.front.finish_sortie(landed, &recruit);
  victor.type("\nf");
  check(victor.front.current_page() == campaign_victory && !victor.front.take_launch(), "Fly again passes over the campaign's victory");
  // On the roster, Enter leaves what is said of a pilot.
  menus alive{fresh(scratch / "steps")};
  alive.career.create_pilot("Avery");
  alive.type("pe\n");
  check(alive.front.current_page() == unavailable_pilot, "a pilot alive is resurrected");
  alive.type("\n");
  check(alive.front.current_page() == roster, "what is said of a pilot leads elsewhere than to the roster");
  // Each switch of the options works its own setting, where the original menus list them.
  using graphics::scene_settings;
  for(auto const &[row, look] : {std::pair{24, &scene_settings::living_people}, {25, &scene_settings::glow}, {26, &scene_settings::smooth_edges}, {27, &scene_settings::haze}, {28, &scene_settings::sun_lighting},
                                 {29, &scene_settings::runway_detail}, {30, &scene_settings::aircraft_shadows}}) {
    menus chosen{fresh(scratch / "steps")};
    auto &options{chosen.front.options()};
    options.classic_menus = true;
    chosen.type("o");
    for(int n{0}; n != row; ++n) chosen.front.command(down);
    auto const before{options.scene};
    chosen.front.command(next);
    auto after{options.scene};
    check(after.*look != before.*look, std::format("option {} doesn't turn its setting", row));
    after.*look = before.*look;
    check(after.living_people == before.living_people && after.glow == before.glow && after.smooth_edges == before.smooth_edges && after.haze == before.haze && after.sun_lighting == before.sun_lighting
          && after.runway_detail == before.runway_detail && after.aircraft_shadows == before.aircraft_shadows && after.renderer == before.renderer, std::format("option {} turns another setting", row));
  }
  menus drawn{fresh(scratch / "steps")};
  drawn.front.options().classic_menus = true;
  drawn.type("o");
  for(int n{0}; n != 31; ++n) drawn.front.command(down);
  auto const renderer{drawn.front.options().scene.renderer};
  drawn.front.command(next);
  check(drawn.front.options().scene.renderer != renderer, "option 31 doesn't change the renderer");
  // Given up at the question of a finished world, Fly again leads back to the main menu, and flying by hand asks for the airfield.
  menus finished{fresh(scratch / "steps")};
  finished.career.create_pilot("Avery");
  finish(finished, "morning");
  finished.type("~mf");
  finished.front.take_launch();
  menus over{finished.folder};
  over.type("m\nf");
  over.launch("a finished world");
  over.front.finish_editing();
  over.type("~~f");
  check(over.front.current_page() == no_objectives, "Fly again doesn't ask about a finished world");
  over.type("~");
  check(over.front.current_page() == menu, "Fly again given up doesn't lead back to the main menu");
  over.type("mmf");
  check(over.front.current_page() == no_objectives, "flying by hand doesn't ask about a finished world");
  over.type("\n");
  check(over.front.current_page() == starting_airfield && !over.front.take_launch(), "Fly again given up has the next flight by hand skip the airfield");
  // Whoever flew last flies with their own settings, and it is them who is asked about.
  menus own{fresh(scratch / "steps")};
  own.career.create_pilot("Avery");
  own.career.create_pilot("Blake");
  own.career.activate(own.career.pilots()[0].name() == "Blake" ? 0 : 1);
  own.career.open_theatre("morning", world::load_theatre("morning"));
  own.career.combat_invincible(true);
  own.career.deactivate();
  own.front.options().last_mission = game::flown_mission{.theatre{"morning"}, .airfield{2}, .pilot{"Blake"}};
  own.type("f");
  check(own.launch("Fly again for whoever flew last").invincible && own.career.active_pilot() && own.career.active_pilot()->name() == "Blake", "whoever flew last flies with other settings than theirs");
  game::sortie_statistics fatal;
  fatal.mark(game::sortie_status::killed);
  own.career.finish_sortie("morning", world::load_theatre("morning"), fatal);
  own.front.finish_editing();
  own.career.deactivate();
  own.type("~f");
  check(own.front.current_page() == unavailable_pilot, "whoever flew last isn't asked about once dead");
  own.type("y");
  own.launch("Fly again once resurrected");
  check(own.career.active_pilot() && own.career.active_pilot()->name() == "Blake" && own.career.can_fly(), "another than whoever flew last is asked about");
  // That question answered, the roster's own lead nowhere but to the roster.
  own.career.finish_sortie("morning", world::load_theatre("morning"), fatal);
  own.front.finish_editing();
  own.career.deactivate();
  own.type("~pa");
  own.front.command(own.career.pilots()[0].name() == "Blake" ? home : end);
  own.type("\ny");
  check(own.front.current_page() == roster && !own.front.take_launch() && own.career.can_fly(), "a pilot resurrected on the roster flies at once");
  // A pilot dead in one campaign alone is still the active one there, and is kept from flying wherever that is chosen.
  for(std::string const way : {"mo~cf", "mo~tf", "motf", "mo\nf", "f"}) {
    menus made{fresh(scratch / "steps")};
    made.career.create_pilot("Avery");
    made.career.select_campaign(world::campaign_id::other_worlds);
    if(!made.career.active_pilot()) made.career.create_pilot("Avery");
    made.career.open_theatre("other_worlds/quari", world::load_theatre("other_worlds/quari"));
    made.career.finish_sortie("other_worlds/quari", world::load_theatre("other_worlds/quari"), fatal);
    made.career.select_campaign(world::campaign_id::earth);
    menus later{made.folder};
    later.career.select_campaign(world::campaign_id::earth);
    if(way == "f") later.front.options().last_mission = game::flown_mission{.theatre{"training"}, .pilot{"Avery"}, .trained_in{world::theatre_group::other_worlds}};
    later.type(way);
    check(later.career.active_pilot() && later.front.current_page() == notice && !later.front.take_launch(), "a dead pilot isn't kept from flying by '" + way + "'");
  }
  // The group is kept for the next run.
  menus kept{fresh(scratch / "steps")};
  kept.type("mp");
  menus const next_run{kept.folder};
  check(next_run.career.pilots().empty() && game::preferences::load(kept.folder / "redux.cfg").world_group == world::theatre_group::practice, "the group chosen isn't kept");
}

// The page as it shows now, by a hash of its pixels that goes on from another.
uint64_t picture_of(menus &shown, uint64_t hash = 0xcbf29ce484222325ull) {
  shown.front.render(shown.frame);
  for(auto const &pixel : shown.frame.pixels) {
    for(auto const part : {pixel.red, pixel.green, pixel.blue}) hash = (hash ^ part) * 0x100000001b3ull;
  }
  return hash;
}

void check_pictures(std::filesystem::path const &scratch) {
  /// The pages these menus add, drawn as they were last looked at, by a hash of their pixels; one changed on purpose takes
  /// the new hash, which its failure gives
  struct picture {
    std::string_view name;
    std::string_view letters;
    int downs;
    std::string_view after;
    uint64_t desktop;
    uint64_t phone;
    void (*prepare)(menus &shown){nullptr};
  };
  auto constexpr pause{[](menus &shown){
    shown.career.create_pilot("Avery");
    shown.type("mef");
    auto const scenery{world::load_theatre(shown.launch("a flight to pause").theatre)};
    shown.front.show_menu(&scenery, {.objectives_completed{2}});
  }};
  // A flight that makes a recruit a lieutenant.
  auto constexpr promote{[](menus &shown){
    shown.career.create_pilot("Avery");
    shown.type("mef");
    game::sortie_statistics result{.objectives_completed{4}, .maximum_damage{30}, .elapsed_seconds{1234}};
    result.resource_kills = 40;
    result.mark(game::sortie_status::home);
    result.mark(game::sortie_status::landed);
    game::pilot_record const before{*shown.career.active_pilot()};
    auto const flown{shown.launch("a flight to be promoted for").theatre};
    shown.career.finish_sortie(flown, world::load_theatre(flown), result);
    shown.front.finish_sortie(result, &before);
    shown.type("\n\n");
  }};
  auto constexpr several{[](menus &shown){
    for(std::string_view const name : {"Avery", "Blake", "Casey"}) shown.career.create_pilot(name);
    finish(shown, "morning");
    shown.career.open_theatre("dusk", world::load_theatre("dusk"));
  }};
  std::array<picture, 57> constexpr pictures{{
    {"every mission", "m", 0, "", 0xaad50746fd8f69bd, 0xe893558309bdbcec},
    {"a question about whoever flew last", "", 0, "", 0x123793067ad6a3ea, 0xf755bc93d84fa4c8},
    {"the main menu", "", 0, "", 0x556cd6863e79a1ac, 0xd58567109860c07},
    {"the main menu after a flight", "", 2, "", 0x6d8a8eb534085e82, 0xa400c2bb558b88e5},
    {"More", "r", 1, "", 0x28bf7065fbd9197e, 0xe1edc976f2b31a7e},
    {"the question before leaving", "rx", 0, "", 0x74568be365448274, 0xcd4fe1190085b92a},
    {"the controls", "oc", 1, "", 0x1bc76ef6e213a10d, 0xd514911802f9852},
    {"the graphics", "og", 20, "", 0xcfd5fdbbb26e957e, 0xb8724c8d1109c380},
    {"the sound", "os", 0, "", 0x3e52b51f4426af6e, 0x8aa07f8d9827e3f2},
    {"the game's options", "oa", 1, "", 0xc6b5baacdda3e670, 0x69db63c3a53083fb},
    {"Earth's missions", "me", 1, "", 0x8ee4aec8fe927934, 0xef963e4386ff134c},
    {"the end of the other worlds", "mo", 20, "", 0x3c022d24cf2d6d33, 0x9dabf7b22747cda5},
    {"a mission's buttons", "me", 0, "\n", 0x131aecc1507b2551, 0xbc55ed6f14fc0fdc},
    {"the training mission's buttons", "mt", 0, "\n", 0x23d7f4e20b470732, 0xcb8c9d44fdae8c0d},
    {"a finished mission", "me", 0, "", 0x75f692b58ad52410, 0xbb6d2ffc2578c710},
    {"a flight's report", "m", 0, "\nf", 0xbd6bef797923f82a, 0x1d7486cf6bdc1797},
    {"the main menu after training", "", 0, "", 0xbc7e7eded829a7aa, 0x8665f7504ec38f97, [](menus &shown){shown.front.options().last_mission = game::flown_mission{.theatre{"training"}};}},
    {"what keeps Fly again from flying", "f", 0, "", 0xdd8e0a3073e633b0, 0xfcc9a6e7252acd81, [](menus &shown){
      shown.career.create_pilot("Avery");
      for(unsigned int n{0}; n != 20; ++n) shown.career.open_theatre("white_sands", world::load_theatre("white_sands"));
      shown.front.options().last_mission = game::flown_mission{.theatre{"dusk"}, .airfield{4}};
    }},
    {"the graphics as the CPU draws them", "og", 0, "", 0x9e25906b9fbf8726, 0xd514911802f9852},
    {"the rest of what the CPU draws", "og", 12, "", 0xdd5c78d5df9c3b1d, 0x2bcddc16203864a5},
    {"the graphics as the GPU draws them", "og", 0, "", 0xb26ee7c5fab9b277, 0x7e8c52db62d49003, [](menus &shown){
      auto &options{shown.front.options()};
      options.scene.renderer = graphics::renderer_kind::gpu;
      options.gpu_drawing = true;
      options.choose(game::look_id::haze, true);
      options.choose(game::look_id::clouds, false);
      options.resolve_looks();
    }},
    {"the graphics without the GPU they ask for", "og", 0, "", 0x29fcb8bd38c82a96, 0x24cba8786eba267c, [](menus &shown){
      shown.front.options().scene.renderer = graphics::renderer_kind::gpu;
      shown.front.set_renderer_problem("none");
    }},
    {"the graphics as chosen by hand", "og", 9, "", 0x5e94b3e21325d42c, 0x480377eddb2e4d7, [](menus &shown){
      auto &options{shown.front.options()};
      options.window_resolution = false;
      options.scene.resolution = {.width{1280}, .height{720}};
      options.scene.draw_distance = 35;
    }},
    {"the controls without a joystick", "oc", 0, "", 0x4b6dee1de9d32d8c, 0x2214e28baf10642b, [](menus &shown){shown.front.set_joystick_found(false);}},
    {"the controls for the keyboard alone", "oc", 1, "", 0xa5476546b39c6c53, 0x12dbb3dcb19ec8bc, [](menus &shown){
      shown.front.set_joystick_found(false);
      shown.type("oc");
      shown.front.command(down);
      shown.front.command(next);
      shown.type("~");
    }},
    {"a paused flight", "", 0, "", 0xdf437700c787a2d7, 0xb2c872fc5e9bb52b, pause},
    {"the question before ending a flight", "e", 0, "", 0xa8fb126f2baba393, 0xc1ef20c43b0e564d, pause},
    {"a promotion", "", 0, "", 0xd885540a003bbb52, 0x2b20d73c2e22ecb, promote},
    {"the career after it", "\n\n", 0, "", 0xac38aef010480150, 0x86c44a65c70bceda, promote},
    {"the score so far", "", 0, "", 0x3639d2fa1dca86d6, 0x294cc7528f359886, [](menus &shown){
      shown.career.create_pilot("Avery");
      shown.type("mef");
      shown.launch("a flight to score");
      shown.front.show_current_score({.objectives_completed{2}, .maximum_damage{5}});
    }},
    {"the tower's briefing", "", 0, "", 0xd493906782a0ae1f, 0xb360afe18de8d1bd, [](menus &shown){
      shown.front.show_intelligence(world::load_theatre("morning"));
    }},
    {"the keys", "oc\n", 0, "", 0xbe294954ae08d424, 0xd9d69f20af0859f1, [](menus &shown){
      shown.front.set_keyboard_found(true);
      shown.front.show_flight_help();
      shown.type("k~");
    }},
    {"the original main menu", "", 0, "", 0x8284486af1cb5756, 0x8284486af1cb5756, [](menus &shown){shown.front.options().classic_menus = true;}},
    {"the roster", "p", 0, "", 0xb5b46e90b0d71447, 0x885791733f568031},
    {"the campaigns", "rc", 0, "", 0xf166f8f2f6574bb, 0x3e77f9aaf7a4b092},
    {"the demonstrations", "rd", 0, "", 0x98a73c80d198ec3e, 0xbf05e02dfa950ea3},
    {"the campaigns' demonstrations", "rcd", 0, "", 0x98a73c80d198ec3e, 0xbf05e02dfa950ea3},
    {"the manual", "rm", 0, "", 0xed802a4ebc8bfdfe, 0xd89a747ffc169170},
    {"what the original menus tell", "ri", 0, "", 0xcce40ede53d3686d, 0x3ca5ea1ef6bd57a6},
    {"the registration", "rr", 0, "", 0xd370717626a7d37, 0x8409dd7da38a4aa7},
    {"the pilots", "pa", 0, "", 0x458240242c40ecd3, 0x1ef4f727a2f065c3, several},
    {"a pilot's name", "pcBla", 0, "", 0x2abe8652f6bf6f64, 0xc697a477d123568f},
    {"the question before striking a pilot off", "pl\n", 0, "", 0x7625f8b6307249ab, 0xb01ecfe87bdc9e57},
    {"nobody to bring back", "pe\n", 0, "", 0xb074934327038502, 0x14ba22d14efff329},
    {"a pilot's medals", "pv", 0, "", 0x36758fc9147f46fd, 0x2c54958b8b045f54, several},
    {"the worlds", "mm", 0, "", 0x7b2ca547ee448f73, 0x3e74619434631e65, several},
    {"the worlds saved", "mma", 0, "", 0xb0b23747be15a896, 0xdd212aa25af2cd2f, several},
    {"the question before deleting a world", "mmd\n", 0, "", 0xacb9ad825c1e46dd, 0xad9feb7d9f9439b7, several},
    {"the airfields", "moa", 0, "", 0x37deb96b30fe71a3, 0x5039dffcf5ae2a7d},
    {"the training", "mtm", 0, "", 0x4a912014696d596b, 0xa5e64bb91a4b3592},
    {"the training's numbers", "mtmn", 0, "", 0xbd67adb548005533, 0xe7063a06a367ad0c},
    {"the training's strengths", "mtmw", 0, "", 0x358519c7c53363db, 0xcf7b43497ba24eee},
    {"the scores", "rss", 0, "", 0xf6b9dec9202040ea, 0x54cad71398b3f445, several},
    {"the best careers", "rsc", 0, "", 0x3f7a8817dc442cc1, 0x6fa39fe45469f519, several},
    {"a chapter of the manual", "rm3\n", 0, "", 0xa13828f644b85cdf, 0xc033a2eef1dcfdd3},
    {"the builder's manual", "ru", 0, "", 0x791a8a99622cf05a, 0xbe083bb316710dcb},
    {"the hints", "rh", 0, "", 0xa6a2a93cfd9751c3, 0x62f1947ee9ec6e4f},
  }};
  for(auto const &each : pictures) {
    for(bool const phone : {false, true}) {
      menus shown{fresh(scratch / "pictures"), phone};
      if(each.prepare) each.prepare(shown);
      if(each.name == "a finished mission") finish(shown, "morning");
      if(each.name == "the main menu after a flight") shown.front.options().last_mission = game::flown_mission{.theatre{"dusk"}, .airfield{2}};
      if(each.name == "a question about whoever flew last") {
        for(std::string_view const name : {"Avery", "Blake", "Casey"}) shown.career.create_pilot(name);
        game::sortie_statistics fatal;
        fatal.mark(game::sortie_status::killed);
        shown.career.activate(1);
        std::string const killed{shown.career.active_pilot()->name()};
        shown.career.open_theatre("morning", world::load_theatre("morning"));
        shown.career.finish_sortie("morning", world::load_theatre("morning"), fatal);
        shown.career.deactivate();
        shown.front.options().last_mission = game::flown_mission{.theatre{"morning"}, .airfield{2}, .pilot{killed}};
        shown.type("pn~rf");                                                   // The roster asked last for a pilot to rename.
      }
      shown.type(each.letters);
      for(int n{0}; n != each.downs; ++n) shown.front.command(down);
      shown.type(each.after);
      if(each.name == "a flight's report") {
        shown.land(shown.launch("a flight to report").theatre, {game::sortie_status::home, game::sortie_status::landed});
        shown.type("\n");
      }
      auto hash{picture_of(shown)};
      if(each.name == "every mission") {
        // Each with what its briefing begins with.
        for(char const tab : {'e', 'o', 'p'}) {
          shown.front.character(static_cast<unsigned char>(tab));
          for(unsigned int n{0}; n != world::theatres(static_cast<world::theatre_group>(tab == 'e' ? 0 : tab == 'o' ? 1 : 2)).size(); ++n) {
            hash = picture_of(shown, hash);
            shown.front.command(down);
          }
        }
      }
      check(hash == (phone ? each.phone : each.desktop), std::format("the picture of {}{} is another: {:#x}", each.name, phone ? " on a phone" : "", hash));
    }
  }
}

void check_originals(std::filesystem::path const &scratch) {
  /// Every page that the original menus have between flights, and those of a flight, is drawn as it was before there were others,
  /// which none changes on purpose
  uint64_t hash{0xcbf29ce484222325ull};
  auto begin{[&](std::string_view const name){
    auto shown{std::make_unique<menus>(fresh(scratch / name))};
    shown->front.options().classic_menus = true;
    for(std::string_view const pilot : {"Avery", "Blake", "Casey"}) shown->career.create_pilot(pilot);
    shown->career.open_theatre("dusk", world::load_theatre("dusk"));
    finish(*shown, "morning");
    shown->type("c~");
    return shown;
  }};
  for(std::string_view const way : {"", "d", "da", "dl", "dn", "de", "dl\n", "dcDrew", "dcDrew\n", "de\n", "dv", "di", "c", "co", "ca", "cd", "cv", "cv\n", "cf", "cfi", "cf\n", "ci", "t", "tn", "tw", "tw\n", "tw\n5", "tf", "ti", "h", "hs", "hc", "hf", "hd",
                                   "hds", "hi", "hdi", "s", "sd", "se", "so", "sp", "si", "sh", "o", "o\n", "v", "v3", "v3\n", "v5\n", "i", "r", "dl\n\n"}) {
    auto const shown{begin("originals")};
    shown->type(way);
    hash = picture_of(*shown, hash);
    shown->front.command(down);
    if(!shown->front.quitting()) hash = picture_of(*shown, hash);
    check(!shown->front.fills_screen(), std::format("after '{}' the original menus show a new page", way));
  }
  // The saved worlds, which are listed anew as a campaign is selected, and the question about a finished one.
  for(std::string_view const way : {"s\n~d", "s\n~a", "s\n~v", "s\n~v\n"}) {
    auto const shown{begin("originals")};
    shown->type(way);
    hash = picture_of(*shown, hash);
    shown->front.command(down);
    hash = picture_of(*shown, hash);
    if(!way.ends_with('d')) continue;
    shown->type("\n");
    check(shown->front.current_page() == interface_page::completed_theatre, "the original menus don't ask about a finished world");
    hash = picture_of(*shown, hash);
  }
  // With whoever died, and the airfields of a world that has them all.
  for(std::string_view const way : {"da\n", "de\n", "de\n\n", "so\nf", "so\nf\n"}) {
    auto const shown{begin("originals")};
    if(way.starts_with("d")) {
      game::sortie_statistics fatal;
      fatal.mark(game::sortie_status::killed);
      shown->career.activate(0);
      shown->career.finish_sortie("training", world::load_theatre("morning"), fatal);
    }
    shown->type(way);
    hash = picture_of(*shown, hash);
  }
  // A flight's.
  for(int const page : {0, 1, 2, 3, 4}) {
    auto const shown{begin("originals")};
    auto &front{shown->front};
    front.begin_flight();
    game::sortie_statistics result{.objectives_completed{2}, .maximum_damage{5}, .elapsed_seconds{1234}};
    result.mark(game::sortie_status::home);
    result.mark(game::sortie_status::landed);
    if(page == 0) front.show_menu();
    if(page == 1) front.ask_to_end_sortie();
    if(page == 2) front.show_current_score(result);
    if(page == 3) front.show_intelligence(world::load_theatre("morning"));
    if(page == 4) {
      game::pilot_record const recruit;
      front.finish_sortie(result, &recruit);
      for(int n{0}; n != 6; ++n) {
        hash = picture_of(*shown, hash);
        front.command(accept);
      }
    }
    hash = picture_of(*shown, hash);
  }
  check(hash == 0xc90188d9217489f2ull, std::format("an original page is drawn otherwise: {:#x}", hash));
}

void check_older_careers(std::filesystem::path const &scratch) {
  /// With no mission remembered, the open world is flown from where its flights start, as by hand
  std::vector<unsigned int> airfields;
  for(std::string_view const letters : {"~f", "~mmf\n"}) {
    menus shown{fresh(scratch / "older")};
    shown.career.create_pilot("Avery");
    shown.type("rco");
    shown.front.command(down);
    shown.type("\n~");
    shown.type(letters);
    airfields.push_back(shown.launch("an open world").airfield);
  }
  check(airfields[0] == airfields[1], std::format("an open world is flown from airfield {}, not {} as by hand", airfields[0], airfields[1]));
}

void check_corner(std::filesystem::path const &scratch) {
  /// On a report a tap flies again only on its box: any other place goes on. For a finger both boxes are a thumb high
  for(bool const phone : {false, true}) {
    menus shown{fresh(scratch / "corner"), phone};
    shown.type("m\n\n");
    shown.land(shown.launch("a flight").theatre, {game::sortie_status::home, game::sortie_status::landed});
    shown.type("\n");
    shown.front.render(shown.frame);
    std::vector<game::menu_spot> const spots{shown.front.tappable().begin(), shown.front.tappable().end()};
    auto const again{std::ranges::find(spots, decltype(game::menu_spot::act){'f'}, &game::menu_spot::act)};
    if(spots.size() != 2 || again == spots.end()) {
      check(false, "a report has other than Go on and Fly again to tap");
      return;
    }
    if(phone) check(std::ranges::all_of(spots, [](auto const &spot){return (spot.bottom - spot.top) * 0.914 >= 44;}), "what leads on from a report is too small for a thumb");
    check(shown.front.tap(again->left + 24, again->top - 3) == "any" && !shown.front.take_launch(), "a tap beside Fly again flew");
  }
}

void check_ways_back(std::filesystem::path const &scratch) {
  /// What the picker shares with the original menus goes back to whichever it came from
  menus shown{fresh(scratch / "back")};
  using enum interface_page;
  for(auto const &[letters, page] : std::initializer_list<std::pair<std::string_view, interface_page>>{
        {"mm", theatres}, {"~", interface_page::missions}, {"tm", interface_page::training}, {"r", interface_page::missions}, {"ea", starting_airfield}, {"~", interface_page::missions}, {"\n", mission}, {"~", interface_page::missions},
        {"~", menu}, {"rc", campaigns}, {"~", more}, {"c", campaigns}, {"d", demonstrations}, {"~", campaigns}, {"r", more}, {"d", demonstrations}, {"r", more}, {"s", high_score_menu}, {"~", more}, {"~", menu}, {"p", roster}, {"r", menu}, {"o", control_setup}, {"~", menu}}) {
    shown.type(letters);
    check(shown.front.current_page() == page, std::format("'{}' leads to page {}, not {}", letters, std::to_underlying(shown.front.current_page()), std::to_underlying(page)));
  }
  // The world chosen stays over another page, and the list opens on the group the original menus chose meanwhile.
  for(auto const &[way, flown] : {std::pair{"m~f", "dusk"}, {"~rcp~~~mf", "other_worlds/default"}}) {
    menus kept{fresh(scratch / "back")};
    kept.type("m");
    kept.front.command(down);
    kept.type(way);
    auto const asked{kept.front.take_launch()};
    check(asked && asked->theatre == flown, std::format("'{}' flies {}, not {}", way, asked ? asked->theatre : "nothing", flown));
  }
  // Once back at the main menu, the campaigns' way to the combat menu goes back to where the campaigns do.
  menus round{fresh(scratch / "back")};
  round.type("mm~~rc\n\n");
  check(round.front.current_page() == theatres, "the campaigns don't lead to the combat menu");
  round.type("r");
  check(round.front.current_page() == interface_page::more, std::format("the combat menu goes back to page {} from the campaigns", std::to_underlying(round.front.current_page())));
}

void check_failures(std::filesystem::path const &scratch) {
  /// A launch that can't be made says why, by a letter, a tap and Fly again as by Enter
  for(std::string_view const way : {"m\n\n", "mf", "m", "f", "\nf"}) {
    menus shown{fresh(scratch / "full"), way == "m"};
    shown.career.create_pilot("Avery");
    for(unsigned int n{0}; n != 20; ++n) shown.career.open_theatre("white_sands", world::load_theatre("white_sands"));
    if(way == "\nf") {
      shown.type("mtf");
      shown.land(shown.launch("training").theatre, {});
    }
    shown.front.options().last_mission = game::flown_mission{.theatre{"dusk"}, .airfield{4}};
    try {
      shown.type(way);
      if(way == "m") shown.tap('f');
    } catch(std::exception const &error) {
      check(false, std::string{"a launch that can't be made ended the game: "} + error.what());
    }
    check(shown.front.current_page() == interface_page::notice && !shown.front.take_launch(), "a pilot with twenty theaters open isn't told so by '" + std::string{way} + "'");
  }
}

void check_unkept_options(std::filesystem::path const &scratch) {
  /// A change that can't be kept is told of, whichever way it was made, and Enter goes back to the option
  for(bool const classic : {false, true}) {
    for(auto const &[letters, file] : {std::pair{"os", "PILOT.SCR.tmp"}, {"og", "redux.cfg.tmp"}}) {
      if(classic && std::string_view{letters} == "os") continue;               // Their music is on the main menu.
      for(auto const by : {previous, next, accept}) {
        menus shown{fresh(scratch / "unkept")};
        shown.front.options().classic_menus = classic;
        shown.type(classic ? "o" : letters);
        if(classic) shown.front.command(down);
        // A folder in the way of the file.
        std::filesystem::create_directory(shown.career.save_directory() / file);
        std::filesystem::create_directory(shown.folder / file);
        std::string const about{std::format(" by command {} after '{}'{}", std::to_underlying(by), letters, classic ? " in the original menus" : "")};
        try {
          shown.front.command(by);
        } catch(std::exception const &) {
          check(false, "an option that can't be kept ends the game" + about);
          continue;
        }
        check(shown.front.current_page() == interface_page::notice, "nothing is told of an option that can't be kept" + about);
        shown.type("\n");
        check(shown.front.current_page() == interface_page::control_setup, "the way back from an option that can't be kept leads elsewhere" + about);
      }
    }
  }
}

void check_asked_world(std::filesystem::path const &scratch) {
  /// The question whether to delete a world stays the same world's under a notice and whatever the wheel does, in the original
  /// menus too, which ask about a finished one alone
  for(int const with : {0, 1, 2}) {
    bool const classic{with == 2};
    for(int const meanwhile : {0, -1, 1}) {
      menus shown{fresh(scratch / "asked-world"), with == 1};
      shown.front.options().classic_menus = classic;
      shown.career.create_pilot("Avery");
      shown.career.open_theatre("morning", world::load_theatre("morning"));
      finish(shown, "dusk");
      shown.career.open_theatre("white_sands", world::load_theatre("white_sands"));
      std::string const at{std::format(" with menus {} after {}", with, meanwhile == 0 ? "a notice" : "the wheel")};
      auto const before{shown.career.theatres()};
      shown.type(classic ? "s\n~d" : "mmd");
      shown.front.command(down);
      shown.type("\n");
      check(shown.front.current_page() == interface_page::completed_theatre, "deleting a world isn't asked about" + at);
      auto const asked{picture_of(shown)};
      if(meanwhile != 0) {
        shown.front.wheel(meanwhile);
      } else {
        std::filesystem::create_directory(shown.folder / "redux.cfg.tmp");     // A folder in the way of the settings' file.
        shown.front.set_fullscreen(true);
        check(shown.front.current_page() == interface_page::notice, "nothing tells of settings that can't be kept" + at);
        shown.type("\n");
      }
      check(shown.front.current_page() == interface_page::completed_theatre && picture_of(shown) == asked, "another world is asked about" + at);
      shown.type("y");
      auto const after{shown.career.theatres()};
      check(after.size() == 2 && after[0].title == before[0].title && after[1].title == before[2].title, "another world is deleted" + at);
    }
  }
}

void check_one_airfield(std::filesystem::path const &scratch) {
  /// The one airfield of a world is chosen as its page opens, after a question too, so that one tap on it flies
  for(bool const asked : {false, true}) {
    menus shown{fresh(scratch / "one-airfield"), true};
    shown.career.create_pilot("Avery");
    if(asked) finish(shown, "morning");
    shown.type(asked ? "mmf\n" : "mea");
    check(shown.front.current_page() == interface_page::starting_airfield, "the airfield isn't shown");
    shown.front.render(shown.frame);
    check(shown.front.page_words().contains("\x10"), "the one airfield isn't the one chosen");
    shown.tap(0u);
    check(shown.front.take_launch().has_value(), "a tap on the one airfield doesn't fly");
  }
}

void check_original_ends(std::filesystem::path const &scratch) {
  /// End goes to the end of the original's texts, as paging down to it does
  for(std::string_view const way : {"v5\n", "r", "ci", "so\nfi"}) {
    std::array<uint64_t, 3> pictures{};
    for(size_t n{0}; n != pictures.size(); ++n) {
      menus shown{fresh(scratch / "original-ends")};
      shown.front.options().classic_menus = true;
      shown.career.create_pilot("Avery");
      shown.career.open_theatre("morning", world::load_theatre("morning"));
      shown.type("c~");
      shown.type(way);
      if(n == 1) shown.front.command(end);
      for(int pages{0}; n == 2 && pages != 100; ++pages) shown.front.command(page_down);
      pictures[n] = picture_of(shown);
    }
    check(pictures[1] == pictures[2], std::format("End doesn't go to the end of the original's text after '{}'", way));
    std::cout << std::format("The original's text after '{}' {}\n", way, pictures[0] == pictures[2] ? "fits its page" : "is longer than its page");
  }
}

void check_notices(std::filesystem::path const &scratch) {
  /// What goes wrong on a new page is told in its own look and size, and a tap anywhere goes back to it
  using size = graphics::page_canvas::size;
  for(auto const &[way, from] : {std::pair{"f", interface_page::menu}, {"mf", interface_page::missions}, {"m\n\n", interface_page::missions}, {"og", interface_page::control_setup}}) {
    for(bool const fingers : {false, true}) {
      menus shown{fresh(scratch / "notices"), fingers};
      shown.career.create_pilot("Avery");
      for(unsigned int n{0}; n != 20; ++n) shown.career.open_theatre("white_sands", world::load_theatre("white_sands"));
      shown.front.options().last_mission = game::flown_mission{.theatre{"dusk"}, .airfield{4}};
      // The settings can't be written with a folder in their way.
      std::filesystem::create_directory(shown.folder / "redux.cfg.tmp");
      std::string const about{std::format(" from page {}{}", std::to_underlying(from), fingers ? " on a phone" : "")};
      auto const whole{shown.front.page_size()};
      for(auto const &[across, down] : {std::pair{0.01, 0.01}, {0.99, 0.01}, {0.5, 0.5}, {0.01, 0.99}, {0.99, 0.99}}) {
        if(shown.front.current_page() == interface_page::control_setup) {
          shown.type("\n");
        } else if(shown.front.current_page() == interface_page::missions) {
          shown.type("f");
        } else {
          shown.type(way);
          if(from == interface_page::control_setup) shown.type("\n");
        }
        shown.front.render(shown.frame);
        check(shown.front.current_page() == interface_page::notice, "nothing is told of" + about);
        check(shown.front.fills_screen() && shown.front.page_size().width == whole.width && shown.front.page_size().height == whole.height, "a notice has another size than its page" + about);
        if(!fingers) check(height_of(shown, "Information", graphics::page_canvas::white, size::title) && height_of(shown, "Press almost any key to continue", graphics::page_canvas::yellow), "a notice has another look than its page" + about);
        shown.front.tap(across * whole.width - (fingers ? 158 : 0), down * whole.height);
        check(shown.front.current_page() == from, "a tap on a notice doesn't go back" + about);
      }
    }
  }
}

void check_original_notice(std::filesystem::path const &scratch) {
  /// The original options keep their own
  menus shown{fresh(scratch / "notices")};
  shown.front.options().classic_menus = true;
  std::filesystem::create_directory(shown.folder / "redux.cfg.tmp");
  shown.type("o");
  for(int n{0}; n != 3; ++n) shown.front.command(down);
  shown.type("\n");
  check(shown.front.current_page() == interface_page::notice && !shown.front.fills_screen(), "a notice from the original options isn't an original one");
}

void check_arrows(std::filesystem::path const &scratch) {
  /// The arrows go through the main menu's boxes as they stand, or one after the other on a phone, which has only up and down
  // The first box launches the last mission.
  auto lead{[&](bool const fingers, std::vector<game::interface_command> const &ways, interface_page const to){
    menus shown{fresh(scratch / "arrows"), fingers};
    shown.front.options().last_mission = game::flown_mission{.theatre{"dusk"}, .airfield{4}};
    std::string about{fingers ? "on a phone the arrows" : "the arrows"};
    for(auto const way : ways) {
      shown.front.command(way);
      about += " " + std::to_string(std::to_underlying(way));
    }
    shown.front.command(accept);
    bool const launched{shown.front.take_launch().has_value()};
    check(to == interface_page::flight ? launched : !launched && shown.front.current_page() == to, about + std::format(" don't lead to page {}", std::to_underlying(to)));
  }};
  using enum interface_page;
  lead(false, {}, flight);
  lead(false, {next}, flight);
  lead(false, {previous}, flight);
  lead(false, {down}, missions);
  lead(false, {down, next}, roster);
  lead(false, {down, previous}, roster);
  lead(false, {down, next, next}, missions);
  lead(false, {down, down}, control_setup);
  lead(false, {down, down, next}, more);
  lead(false, {down, next, down}, more);
  lead(false, {down, down, down}, flight);
  lead(false, {down, next, down, down}, flight);
  lead(false, {up}, control_setup);
  lead(false, {up, up}, missions);
  lead(false, {up, next, up}, roster);
  lead(false, {down, up}, flight);
  lead(false, {down, next, up}, flight);
  std::array<interface_page, 5> constexpr boxes{flight, missions, roster, control_setup, more};
  for(size_t n{0}; n != 6; ++n) {
    lead(true, std::vector(n, down), boxes[n % 5]);
    lead(true, std::vector(n, up), boxes[(10 - n) % 5]);
  }
}

void check_wheel(std::filesystem::path const &scratch) {
  /// The wheel goes through the worlds and stops at their ends, from the buttons beside them too
  menus shown{fresh(scratch / "wheel")};
  shown.type("mo");
  shown.front.wheel(3);
  shown.type("\n");
  shown.front.wheel(-1);
  check(shown.front.current_page() == interface_page::missions, "the wheel over a mission's buttons doesn't go back to the worlds");
  shown.type("f");
  check(shown.launch("a mission by the wheel").theatre == world::theatres(world::theatre_group::other_worlds)[2].name, "the wheel comes to another world");
  menus far{fresh(scratch / "wheel")};
  far.type("mo");
  far.front.wheel(100);
  far.type("f");
  check(far.launch("the last mission by the wheel").theatre == world::theatres(world::theatre_group::other_worlds).back().name, "the wheel goes past the last world");
}

// Cuts a folder's saved worlds short.
void damage(std::filesystem::path const &folder) {
  bool damaged{false};
  for(auto const &file : std::filesystem::recursive_directory_iterator{folder}) {
    if(file.path().extension() != ".THT") continue;
    std::filesystem::resize_file(file.path(), 100);
    damaged = true;
  }
  check(damaged, "there is no saved world to damage");
}

void check_notice(std::filesystem::path const &scratch) {
  /// A tap anywhere leaves a notice, over whatever there is to tap on the page beneath it
  menus shown{fresh(scratch / "notice")};
  shown.career.create_pilot("Avery");
  for(int n{0}; n != 20; ++n) shown.career.open_theatre("morning", world::load_theatre("morning"));
  shown.type("rce");
  shown.front.render(shown.frame);
  auto const beneath{shown.front.tappable()};
  for(auto const &spot : std::vector<game::menu_spot>{beneath.begin(), beneath.end()}) {
    shown.type("\n");
    shown.front.render(shown.frame);
    check(shown.front.current_page() == interface_page::notice && shown.front.tappable().empty(), "a world too many isn't told of, alone");
    shown.front.tap((spot.left + spot.right) / 2.0, (spot.top + spot.bottom) / 2.0);
    check(shown.front.current_page() == interface_page::new_theatre, std::format("a tap at {}, {} doesn't leave a notice", (spot.left + spot.right) / 2, (spot.top + spot.bottom) / 2));
  }
}

void check_beneath_notice(std::filesystem::path const &scratch) {
  /// The page beneath a notice shows what it has selected, as it does once the notice is left
  for(auto const &[way, downs] : {std::pair{"da", 9}, {"de", 9}, {"s", 5}, {"co", 7}, {"ca", 1}, {"cd", 1}, {"cf", 3}, {"tn", 2}, {"tw", 2}, {"o", 25}, {"o\n", 15}}) {
    menus before{fresh(scratch / "beneath")};
    for(char name{'A'}; name != 'M'; ++name) before.career.create_pilot(std::string{"Pilot "} + name);
    for(auto const *const world : {"dusk", "morning"}) before.career.open_theatre(world, world::load_theatre(world));
    before.front.options().classic_menus = true;                               // Whose pages these are.
    before.front.options().save(before.folder / "redux.cfg");
    std::filesystem::create_directory(before.folder / "redux.cfg.tmp");
    menus shown{before.folder};
    shown.type(way);
    for(int n{0}; n != downs; ++n) shown.front.command(down);
    std::string const about{std::format(" after '{}'", way)};
    auto const page{shown.front.current_page()};
    shown.front.set_fullscreen(!shown.front.options().fullscreen);
    check(shown.front.current_page() == interface_page::notice, "a screen that can't be kept isn't told of" + about);
    shown.front.render(shown.frame);
    auto const beneath{shown.frame.pixels};
    shown.type("\n");
    check(shown.front.current_page() == page && page != interface_page::menu, "a notice leads elsewhere than back" + about);
    shown.front.render(shown.frame);
    // The rows of text above and below the notice's own.
    for(auto const &[from, to] : {std::pair{6, 9}, {18, 25}}) {
      auto const part{[&](auto const &pixels){return std::span{pixels}.subspan(from * 16 * 640, (to - from) * 16 * 640);}};
      check(std::ranges::equal(part(beneath), part(shown.frame.pixels), [](auto const &a, auto const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;}), std::format("the page beneath a notice shows something else from row {}{}", from, about));
    }
    if(way != std::string_view{"de"}) continue;
    // Over a question about the pilot chosen, it stands on the roster too.
    shown.type("\n");
    check(shown.front.current_page() == interface_page::unavailable_pilot, "a pilot alive is resurrected");
    shown.front.set_fullscreen(!shown.front.options().fullscreen);
    shown.front.render(shown.frame);
    check(std::ranges::equal(beneath, shown.frame.pixels, [](auto const &a, auto const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;}), "a notice over a question isn't drawn over the roster");
  }
}

void check_beneath_question(std::filesystem::path const &scratch) {
  /// The airfields beneath the question about a finished world mark the one it is to be flown from, with a notice over it too
  using enum interface_page;
  auto same{[](auto const &one, auto const &other){
    return std::ranges::equal(one.pixels, other.pixels, [](auto const &a, auto const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;});
  }};
  // The question alone, and with a notice over it.
  auto asked{[&](std::optional<unsigned int> const airfield){
    menus shown{fresh(scratch / "question")};
    shown.career.create_pilot("Avery");
    finish(shown, "other_worlds/quari");
    if(airfield) {
      shown.front.options().last_mission = game::flown_mission{.theatre{"other_worlds/quari"}, .airfield{*airfield}, .pilot{"Avery"}};
      shown.type("f");
    } else {
      shown.type("mom");                                                       // To the original menu of its campaign.
      shown.type("f\n");
      check(shown.front.current_page() == starting_airfield, "the airfields don't show");
      check(shown.front.take_launch() == std::nullopt, "the question is answered with a flight");
      shown.front.command(home);                                               // Another, given up, isn't what the next question is about.
      shown.type("~f");
    }
    check(shown.front.current_page() == no_objectives, "a finished world isn't asked about");
    std::array<corncob::render::framebuffer, 2> drawn;
    shown.front.render(drawn[0]);
    std::filesystem::create_directory(shown.folder / "redux.cfg.tmp");
    shown.front.set_fullscreen(!shown.front.options().fullscreen);
    check(shown.front.current_page() == notice, "a screen that can't be kept isn't told of over the question");
    shown.front.render(drawn[1]);
    return drawn;
  }};
  // By hand, or by the list, it is flown from where its flights start, as an unfinished world is.
  auto const start{[]{
    auto const world{world::load_theatre("other_worlds/quari")};
    return world::nearest_airfield(world, world.start);
  }()};
  for(auto const &[way, downs, then] : {std::tuple{"mom", 0, "f\n~f\n\n"}, {"mo", 2, "f\n"}, {"mo", 2, "a\n\n"}, {"f", 0, "\n"}}) {
    menus shown{fresh(scratch / "question")};
    shown.career.create_pilot("Avery");
    finish(shown, "other_worlds/quari");
    menus later{shown.folder};
    later.type("mo~");                                                         // The campaign chosen last.
    later.type(way);
    for(int n{0}; n != downs; ++n) later.front.command(down);
    later.type(then);
    std::string const about{std::format("a finished world by '{}' and '{}'", way, then)};
    auto const asked_for{later.launch(about)};
    check(asked_for.theatre == "other_worlds/quari" && asked_for.airfield == start, about + " is flown from another airfield than its own");
  }
  auto const again{asked(start)};
  auto const hand{asked(std::nullopt)};
  auto const another{asked(0)};
  for(size_t n{0}; n != again.size(); ++n) {
    std::string const about{n == 0 ? "" : " beneath a notice"};
    check(same(again[n], hand[n]), "Fly again's question stands over another airfield than by hand" + about);
    // A notice of these pages covers all of the question.
    check(same(again[n], another[n]) == (n == 1), "the question doesn't show the airfield flown from, or shows" + about);
  }
}

void check_two_notices(std::filesystem::path const &scratch) {
  /// Alt+Enter over a notice, when the settings can't be written, tells of that too, and the way back is still there
  menus shown{fresh(scratch / "notice")};
  shown.type("pa");
  check(shown.front.current_page() == interface_page::notice, "nothing is told of nobody to activate");
  std::filesystem::create_directory(shown.folder / "redux.cfg.tmp");
  game::menu_touch touch{shown.front};
  auto tap{[&](double const now){
    touch.press({320, 200}, now);
    return touch.release({320, 200}).has_value();
  }};
  shown.front.render(shown.frame);
  touch.frame(0);
  touch.press({320, 200}, 1);
  shown.front.set_fullscreen(!shown.front.options().fullscreen);
  check(shown.front.current_page() == interface_page::notice, "a screen that can't be kept isn't told of");
  shown.front.render(shown.frame);
  touch.frame(2);
  check(!touch.release({320, 200}) && !tap(2.2) && shown.front.current_page() == interface_page::notice, "a notice over another takes a tap meant for that");
  touch.press({320, 200}, 2.3);
  check(touch.release({320, 200}).has_value(), "a notice over another takes no tap once it has settled");
  check(shown.front.current_page() == interface_page::roster, "a tap on a notice over another leads elsewhere than back");
  shown.type("a");
  shown.front.set_fullscreen(!shown.front.options().fullscreen);
  shown.type("\n");
  check(shown.front.current_page() == interface_page::roster, "a notice over another can't be left");
  // Pages with a way back of their own keep it over a notice.
  for(auto const &[way, there, before] : {std::tuple{"~ri", interface_page::menu_information, interface_page::more}, {"h", interface_page::registration, interface_page::more}, {"ch", interface_page::registration, interface_page::campaigns}}) {
    shown.type(way);
    std::string const from{std::format(" from page {}", std::to_underlying(there))};
    check(shown.front.current_page() == there, "the notice isn't raised" + from);
    shown.front.set_fullscreen(!shown.front.options().fullscreen);
    check(shown.front.current_page() == interface_page::notice, "a screen that can't be kept isn't told of" + from);
    check(shown.front.fills_screen(), "a notice has another look than its page" + from);
    shown.type("\n");
    check(shown.front.current_page() == there, "a notice doesn't lead back" + from);
    shown.type("\n");
    check(shown.front.current_page() == before, "the way back is lost to a notice" + from);
  }
  // F4 opens the controls over any page, also over a notice, be it their own.
  menus helped{fresh(scratch / "notice-help")};
  helped.type("pa");
  helped.front.command(help);
  check(helped.front.current_page() == interface_page::bindings, "F4 over a notice doesn't open the controls");
  helped.type("~");
  check(helped.front.current_page() == interface_page::notice, "F4 over a notice doesn't lead back to it");
  auto const from{shown.front.current_page()};
  shown.front.command(help);
  shown.type("\n");
  shown.front.bind_input(290, -1);
  check(shown.front.current_page() == interface_page::notice, "a key that can't be bound isn't told of");
  shown.front.command(help);
  check(shown.front.current_page() == interface_page::bindings, "F4 on the controls' notice doesn't lead to them");
  shown.type("~");
  check(shown.front.current_page() == from, "the way back is lost to F4 on the controls' notice");
  shown.front.set_fullscreen(!shown.front.options().fullscreen);
  shown.front.command(help);
  shown.front.set_fullscreen(!shown.front.options().fullscreen);
  shown.type("\n~");
  check(shown.front.current_page() == from, "the way back is lost to a notice over the controls opened from another");
}

void check_damage(std::filesystem::path const &scratch) {
  /// A saved world that can't be read is told of, and every page can still be left
  for(bool const other : {false, true}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    if(other) shown.career.select_campaign(world::campaign_id::other_worlds);
    std::string const theatre{other ? "other_worlds/quari" : "morning"};
    shown.career.open_theatre(theatre, world::load_theatre(theatre));
    if(other) shown.career.select_campaign(world::campaign_id::earth);
    damage(shown.folder);
    shown.type(other ? "mo" : "m");
    check(shown.front.current_page() == interface_page::notice, "a damaged world isn't told of");
    for(int n{0}; n != 3 && shown.front.current_page() != interface_page::menu; ++n) {
      shown.front.render(shown.frame);
      shown.type(shown.front.current_page() == interface_page::notice ? "\n" : "~");
    }
    check(shown.front.current_page() == interface_page::menu, "a damaged world keeps its notice from being left");
  }
  // One damaged meanwhile is met on the way back to the list, which leads to the main menu instead.
  for(auto const &[way, there] : {std::pair{"mm", interface_page::theatres}, {"mtm", interface_page::training}, {"ma", interface_page::starting_airfield}, {"m", interface_page::bindings}}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    shown.career.open_theatre("dusk", world::load_theatre("dusk"));
    shown.type(way);
    if(there == interface_page::bindings) shown.front.command(help);
    std::string const from{std::format(" from page {}", std::to_underlying(there))};
    check(shown.front.current_page() == there, "the damage isn't met" + from);
    damage(shown.folder);
    shown.type("~");
    check(shown.front.current_page() == interface_page::notice, "a damaged world isn't told of on the way back" + from);
    shown.type("\n");
    check(shown.front.current_page() == interface_page::menu, "a damaged world keeps its notice from being left" + from);
  }
}
void check_damage_meanwhile(std::filesystem::path const &scratch) {
  /// A saved world damaged while the list or a flight's reports show is told of once, and any key then leads to the main menu,
  /// or back to the list while it shows another campaign
  for(std::string const way : {"me", "mo", "mf", "m\ne", "m\nf", "m\n\n", "mt\n\n", "mtf", "f"}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    shown.career.open_theatre("morning", world::load_theatre("morning"));
    if(way == "f") shown.front.options().last_mission = game::flown_mission{.theatre{"training"}, .pilot{"Avery"}};
    shown.type(way.substr(0, way.size() - 1));
    damage(shown.folder);
    shown.type(way.substr(way.size() - 1));
    check(!shown.front.take_launch(), "a flight whose end can't be kept is launched after " + way);
    if(way == "mo") shown.type("e");
    check(shown.front.current_page() == interface_page::notice, "a world damaged as the list shows isn't told of after " + way);
    shown.type("\n");
    check(shown.front.current_page() == (way == "mo" ? interface_page::missions : interface_page::menu), "a world damaged as the list shows keeps its notice from being left after " + way);
  }
  // Neither opening another nor building in it opens anything then.
  for(char const key : {'b', '\n'}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    shown.career.open_theatre("morning", world::load_theatre("morning"));
    shown.type("mmo");
    check(shown.front.current_page() == interface_page::new_theatre, "the worlds to open don't show");
    damage(shown.folder);
    shown.type(std::string{key});
    std::string const about{key == 'b' ? " to build in" : ""};
    check(shown.front.current_page() == interface_page::notice && !shown.front.take_launch(), "a damaged world isn't told of as another is opened" + about);
    check(shown.career.active_theatre() == 0u && !std::filesystem::exists(shown.folder / "THT" / "2.THT"), "a world is opened beside a damaged one" + about);
  }
  for(char const key : {'\n', '~', 'f'}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    shown.type("m\n\n");
    shown.land(shown.launch("a flight").theatre, {game::sortie_status::home, game::sortie_status::landed});
    shown.type("\n");
    damage(shown.folder);
    int notices{0};
    for(int n{0}; n != 9 && shown.front.current_page() != interface_page::menu; ++n) {
      shown.type(std::string{shown.front.current_page() == interface_page::notice ? '\n' : key});
      if(shown.front.current_page() == interface_page::notice) ++notices;
    }
    check(shown.front.current_page() == interface_page::menu && notices == 1, std::format("a world damaged after a flight keeps its reports from being left by {}, or is told of {} times", static_cast<int>(key), notices));
  }
}

void check_damage_alive(std::filesystem::path const &scratch) {
  /// A saved world damaged while its dead pilot is asked about is told of too once they are alive, by Fly again and on the
  /// roster. Left dead, they leave the trainee, whose worlds are others
  for(bool const reports : {true, false}) {
    for(char const answer : {'y', 'n'}) {
      menus shown{fresh(scratch / "damage")};
      shown.career.create_pilot("Avery");
      shown.type("m\n\n");
      shown.land(shown.launch("a flight").theatre, {game::sortie_status::killed});
      shown.type("\n");
      if(reports) {
        shown.type("f");
      } else {
        for(int n{0}; n != 9 && shown.front.current_page() != interface_page::menu; ++n) shown.type("\n");
        shown.type("pa\n");
      }
      std::string const about{std::format(" {} answering {}", reports ? "to fly again," : "on the roster,", answer)};
      check(shown.front.current_page() == interface_page::unavailable_pilot, "nothing is asked of a dead pilot" + about);
      damage(shown.folder);
      shown.type(std::string{answer});
      if(answer == 'y') {
        check(shown.front.current_page() == interface_page::notice, "a damaged world isn't told of" + about);
        shown.type("\n");
      }
      check(shown.front.current_page() == (reports ? interface_page::menu : interface_page::roster), "the question leads elsewhere" + about);
    }
  }
}

void check_damage_on_roster(std::filesystem::path const &scratch) {
  /// A damaged world of the active pilot's is told of over the roster, and not over a question about whoever is next in it
  for(auto const &[way, left] : {std::pair{"l\n\n", 1u}, {"cCasey\nn", 3u}}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    shown.career.create_pilot("Blake");
    shown.career.open_theatre("morning", world::load_theatre("morning"));
    shown.type("p");
    damage(shown.folder);
    shown.type(way);
    std::string const about{std::format(" after '{}'", way)};
    check(shown.front.current_page() == interface_page::notice, "a damaged world isn't told of" + about);
    shown.type("\n");
    check(shown.front.current_page() == interface_page::roster, "a damaged world leads elsewhere than to the roster" + about);
    check(shown.career.pilots().size() == left, "a damaged world changes another pilot" + about);
  }
}

void check_damage_elsewhere(std::filesystem::path const &scratch) {
  /// A damaged world of the other campaign's is told of, and leaves the menus in the campaign they were in: its worlds fly on
  for(std::string const way : {"f", "m", "mo", "rco", "mto", "mmo>", "mmo<"}) {
    menus shown{fresh(scratch / "damage")};
    shown.career.create_pilot("Avery");
    shown.career.open_theatre("morning", world::load_theatre("morning"));
    shown.career.select_campaign(world::campaign_id::other_worlds);
    shown.career.open_theatre("other_worlds/quari", world::load_theatre("other_worlds/quari"));
    shown.career.select_campaign(world::campaign_id::earth);
    damage(shown.folder / "other_worlds");
    if(way == "f" || way == "m") shown.front.options().last_mission = game::flown_mission{.theatre{"other_worlds/quari"}, .airfield{2}, .pilot{"Avery"}};
    shown.type(way.substr(0, way.find_first_of("<>")));
    if(way.starts_with("mm")) shown.front.command(way.ends_with('>') ? next : previous); // Along the groups of worlds to open.
    std::string const about{std::format(" after '{}'", way)};
    check(shown.front.current_page() == interface_page::notice, "a damaged world of the other campaign's isn't told of" + about);
    check(shown.career.current_campaign() == world::campaign_id::earth, "a damaged world of the other campaign's is chosen all the same" + about);
    check(shown.career.active_pilot() && shown.career.active_pilot()->name() == "Avery", "a damaged world of the other campaign's stands the pilot down" + about);
    if(way == "m") {
      shown.type("\n");
      check(shown.front.current_page() == interface_page::missions, "a damaged campaign flown last keeps the list of the other from showing");
      shown.type("\n\n");
      check(shown.launch("a world of the other campaign").theatre == "morning", "the list beside a damaged campaign flies another world");
      continue;
    }
    if(way == "mto") {
      shown.type("\n\n\n");
      check(shown.launch("the tab left").theatre == "training", "a damaged world leaves another tab showing than the one left");
      continue;
    }
    for(int n{0}; n != 5 && shown.front.current_page() != interface_page::menu; ++n) shown.type(shown.front.current_page() == interface_page::notice ? "\n" : "~");
    shown.front.options().last_mission.reset();
    shown.type("m");
    check(shown.front.current_page() == interface_page::missions, "a damaged world of the other campaign's keeps the list from showing" + about);
    shown.type("\n\n");
    check(shown.launch("a mission of the campaign that is well" + about).theatre == "morning", "another mission flies" + about);
  }
}

void check_damage_at_start(std::filesystem::path const &scratch) {
  /// A world damaged since the last run, in the campaign chosen last, is told of as the game starts, and the menus open on the
  /// other campaign. One damaged in the other isn't met
  for(bool const other : {false, true}) {
    menus before{fresh(scratch / "damage")};
    before.career.create_pilot("Avery");
    before.career.open_theatre("morning", world::load_theatre("morning"));
    before.career.select_campaign(world::campaign_id::other_worlds);
    before.career.open_theatre("other_worlds/quari", world::load_theatre("other_worlds/quari"));
    before.front.options().world_group = world::theatre_group::other_worlds;
    before.front.options().save(before.folder / "redux.cfg");
    damage(before.folder / (other ? "other_worlds" : "THT"));
    std::string const about{other ? " in the campaign chosen last" : " in the campaign not chosen last"};
    menus shown{before.folder};
    check(shown.front.current_page() == (other ? interface_page::notice : interface_page::menu), "the start tells wrongly of a damaged world" + about);
    if(other) shown.type("\n");
    check(shown.front.current_page() == interface_page::menu, "a damaged world keeps the menus from opening" + about);
    shown.type("m\n\n");
    check(shown.launch("the world that is well" + about).theatre == (other ? "morning" : "other_worlds/quari"), "another world flies" + about);
  }
}

void check_asked_about(std::filesystem::path const &scratch) {
  /// The roster beneath a question shows the pilot it's about, whoever another question was about before
  menus shown{fresh(scratch / "asked")};
  menus plain{fresh(scratch / "asked plain")};
  for(auto *const each : {&shown, &plain}) {
    for(std::string_view const name : {"Avery", "Blake", "Casey"}) each->career.create_pilot(name);
    each->career.activate(2);
    each->career.open_theatre("morning", world::load_theatre("morning"));
    game::sortie_statistics fatal;
    fatal.mark(game::sortie_status::killed);
    if(each == &shown) each->career.finish_sortie("morning", world::load_theatre("morning"), fatal);
    each->career.deactivate();
  }
  shown.front.options().last_mission = game::flown_mission{.theatre{"morning"}, .airfield{2}, .pilot{shown.career.pilots()[2].name()}};
  shown.type("f");
  check(shown.front.current_page() == interface_page::unavailable_pilot, "nothing is asked of a dead pilot");
  shown.type("n");
  for(auto *const each : {&shown, &plain}) {
    each->type("pl");
    for(int n{0}; n != 2; ++n) each->front.command(down);
    each->type("\n\n");
    check(each->career.pilots().size() == 2, "the pilot asked about isn't deleted");
    each->type("e");
    each->front.command(down);
    each->type("\n");
    check(each->front.current_page() == interface_page::unavailable_pilot, "a pilot alive is resurrected");
    each->front.render(each->frame);
  }
  check(std::ranges::equal(shown.frame.pixels, plain.frame.pixels, [](auto const &a, auto const &b){return a.red == b.red && a.green == b.green && a.blue == b.blue;}), "a question before changes who the next one shows");
}

void check_settings(std::filesystem::path const &scratch) {
  /// The last mission is kept with the settings, and one that can't be flown is none
  auto const path{fresh(scratch / "settings") / "redux.cfg"};
  auto read{[&](std::string_view const line){
    std::ofstream{path} << line << "\nmusic_volume 35\n";
    auto const kept{game::preferences::load(path)};
    check(kept.music_volume == 35, std::string{"a setting after '"} + std::string{line} + "' is lost");
    return kept.last_mission;
  }};
  check(!read("invert_mouse 1"), "an older file has a last mission");
  for(auto const line : {"last_mission", "last_mission dusk", "last_mission nowhere 4", "last_mission dusk 9", "last_mission dusk -1", "last_mission dusk 2x", "last_mission dusk 2.5 Avery"}) check(!read(line), std::string{"'"} + line + "' is a last mission");
  auto const unnamed{read("last_mission dusk 2")};
  check(unnamed && unnamed->pilot.empty(), "a last mission of the trainee's names somebody");
  auto const last{read("last_mission other_worlds/quari 7 Avery Two")};
  check(last && last->theatre == "other_worlds/quari" && last->airfield == 7 && last->pilot == "Avery Two", "a last mission is read otherwise");
  auto kept{game::preferences::load(path)};
  kept.save(path);
  auto const again{game::preferences::load(path)};
  check(again.last_mission == last, "a last mission is written otherwise");
  // Training names its group in the airfield's place.
  for(auto const line : {"last_mission training", "last_mission training 4", "last_mission training mars Avery"}) check(!read(line), std::string{"'"} + line + "' is a last mission");
  auto const trained{read("last_mission training practice Avery Two")};
  check(trained && trained->training() && trained->group() == world::theatre_group::practice && !trained->airfield && trained->pilot == "Avery Two", "a last training is read otherwise");
  kept = game::preferences::load(path);
  kept.save(path);
  check(game::preferences::load(path).last_mission == trained, "a last training is written otherwise");
  check(read("last_mission training earth").has_value(), "the trainee's last training is none");
  auto const returned{read("last_mission dusk 2 Avery\r")};
  check(returned && returned->pilot == "Avery", "a line ended as on Windows names another pilot");
  check(read("last_mission dusk 2\r").has_value(), "a line ended as on Windows is no last mission");
  // Classic menus are off in older files, and kept once chosen.
  for(auto const &[line, classic] : {std::pair{"invert_mouse 1", false}, {"classic_menus 1", true}, {"classic_menus 0", false}, {"classic_menus", false}, {"classic_menus on", false}}) {
    read(line);
    auto chosen{game::preferences::load(path)};
    check(chosen.classic_menus == classic, std::string{"'"} + line + "' chooses other menus");
    chosen.save(path);
    check(game::preferences::load(path).classic_menus == classic, "the choice of menus is written otherwise");
  }
}

void check_same_pages(std::filesystem::path const &scratch) {
  /// A page is the same whichever way led to it
  using way = std::vector<std::variant<char const *, game::interface_command>>;
  auto open{[&](std::string const &folder, way const &steps, bool const fingers = false, bool const classic = false){
    auto shown{std::make_unique<menus>(fresh(scratch / folder), fingers)};
    shown->front.options().classic_menus = classic;
    for(auto const &step : steps) {
      if(auto const *const typed{std::get_if<char const *>(&step)}) shown->type(*typed);
      else shown->front.command(std::get<game::interface_command>(step));
    }
    return shown;
  }};
  struct pair {
    std::string_view what;
    way plain;
    way around;
  };
  for(auto const &[what, plain, around] : std::initializer_list<pair>{
        {"the campaigns' builder's manual", {"ru"}, {"rci"}},
        {"the campaigns' hints", {"rh"}, {"rch"}},
        {"the manual left at another chapter", {"rm"}, {"rm2\n~~m"}},
        {"the manual left with a number typed", {"rm"}, {"rm1~m"}},
        {"the group after the controls", {"og"}, {"oc", end, down}},
        {"the group before the graphics", {"oc", end}, {"og", up}},
        {"the group before the controls", {"oa", end}, {"oc", up}},
        {"a list left at its end by a letter", {"oc", "g"}, {"og", end, "c", "g"}}}) {
    for(bool const fingers : {false, true}) {
      auto const one{open("same", plain, fingers)};
      auto const other{open("same-around", around, fingers)};
      check(picture_of(*one) == picture_of(*other), std::format("{} shows otherwise{}", what, fingers ? " on a phone" : ""));
    }
  }
}

void check_long_notice(std::filesystem::path const &scratch) {
  /// A notice's lines, a long path wrapped among them, stand one under the other as far as there is room for what to do next
  using graphics::page_canvas;
  size_t constexpr columns{74};
  // Wherever the scratch directory is, no two of its lines are alike.
  std::string name;
  for(char letter{'a'}; name.size() != 150; letter = letter == 'z' ? 'a' : static_cast<char>(letter + 1)) name += letter;
  menus shown{fresh(scratch / name)};
  std::string const path{std::filesystem::absolute(shown.career.save_directory() / "documentation").lexically_normal().string()};
  std::vector<std::string> lines{"PDF manuals saved to:"};
  for(size_t start{0}; start < path.size(); start += columns) lines.push_back(path.substr(start, columns));
  lines.emplace_back();
  lines.push_back("earth.pdf, other_worlds.pdf, hints.pdf, mission_builder.pdf");
  shown.type("rp");
  shown.front.render(shown.frame);
  for(size_t n{0}; n != lines.size(); ++n) {
    if(!lines[n].empty()) check(height_of(shown, lines[n], page_canvas::white) == 65 + 18 * static_cast<int>(n), std::format("a notice's line {} stands elsewhere", n));
  }
  // Three lines have room on a low screen.
  shown.front.use_screen({.height{192}, .down{192}});
  shown.front.render(shown.frame);
  for(size_t n{0}; n != 4; ++n) check(height_of(shown, lines[n], page_canvas::white).has_value() == (n < 3), std::format("a low screen's notice shows otherwise at line {}", n));
  check(height_of(shown, "Press almost any key to continue", page_canvas::yellow) == 137, "a low screen's notice doesn't say how to go on");
}

void check_moves(std::filesystem::path const &scratch) {
  /// What the arrows, a tap, or a screen that changes choose on the new pages
  using enum interface_page;
  for(auto const &[way, moves, page] : std::initializer_list<std::tuple<std::string_view, std::vector<game::interface_command>, interface_page>>{
        {"r", {}, high_score_menu}, {"r", {next}, documentation}, {"r", {previous}, documentation}, {"r", {next, next}, high_score_menu}, {"r", {down, next}, notice}, {"r", {down, next, previous}, campaigns},
        {"rs", {down, down, down, down}, high_scores}, {"rs", {up}, score_delete}, {"rs", {end, next}, score_delete}, {"rc", {down, next}, registration}, {"rc", {down, next, previous}, new_theatre},
        {"p", {end}, notice}, {"p", {down, down, down, next}, notice}, {"mm", {down, next, next}, new_theatre}, {"mtm", {next, down}, interface_page::training}}) {
    menus shown{fresh(scratch / "moves")};
    shown.type(way);
    for(auto const move : moves) shown.front.command(move);
    shown.type("\n");
    check(shown.front.current_page() == page, std::format("after '{}' and {} arrows, Enter leads to page {}", way, moves.size(), std::to_underlying(shown.front.current_page())));
  }
  for(auto const move : {previous, next}) {
    menus leaving{fresh(scratch / "moves")};
    leaving.type("~");
    leaving.front.command(move);
    leaving.type("\n");
    check(leaving.front.quitting(), "Left and Right don't change the answer to leaving");
  }
  menus watched{fresh(scratch / "moves")};
  watched.type("rt");
  check(watched.front.music() == corncob::audio::music_cue::other_title, "the title animation is the original campaign's");
  // The builder begins with its own first world, whichever were looked at before.
  auto built{[&](std::string_view const before){
    menus shown{fresh(scratch / "moves")};
    shown.type(before);
    if(!before.empty()) shown.front.command(down);
    shown.type(before.empty() ? "rb" : "~~b");
    auto const flown{shown.launch("the builder")};
    check(flown.editing, "the builder isn't opened to build");
    return flown.theatre;
  }};
  auto const plain{built("")};
  check(plain == world::theatres(world::theatre_group::practice)[0].name, "the builder begins with a world of another group");
  menus from_campaigns{fresh(scratch / "moves")};
  from_campaigns.type("rcb");
  check(from_campaigns.launch("the campaigns' builder").theatre == plain, "the campaigns' page opens the builder on another world");
  for(std::string_view const before : {"rce", "rco", "rcp"}) check(built(before) == plain, std::format("the builder begins with another world after '{}'", before));
  // A step tapped in a list, dragged or not, leaves the list where it was.
  auto rows{[](menus &shown){
    shown.front.render(shown.frame);
    std::vector<unsigned int> found;
    for(auto const &spot : shown.front.tappable()) if(auto const *const row{std::get_if<unsigned int>(&spot.act)}) found.push_back(*row);
    return found;
  }};
  auto drag{[&](menus &shown){
    for(int n{0}; n != 3; ++n) {
      rows(shown);
      shown.front.drag(1);
    }
  }};
  for(bool const dragged : {true, false}) {
    menus stepped{fresh(scratch / "moves"), true};
    stepped.type("og");
    if(dragged) drag(stepped);
    else stepped.front.command(end);
    auto const before{rows(stepped)};
    check(dragged ? before.front() == 3 : before.front() > 3, "a list begins elsewhere than it was left");
    stepped.tap(game::menu_step{.choice{before.front()}, .by{1}});
    check(rows(stepped) == before, "a step moves the list it is in");
  }
  // Once the arrows have moved a dragged list on, it stays there while it shows their choice.
  menus arrows{fresh(scratch / "moves"), true};
  arrows.type("og");
  drag(arrows);
  auto const dragged{rows(arrows)};
  for(size_t n{0}; n != dragged.size(); ++n) arrows.front.command(down);
  auto const moved{rows(arrows)};
  check(moved.front() == dragged.front() + 1, "the arrows move a dragged list by other than what shows their choice");
  arrows.front.command(up);
  check(rows(arrows) == moved, "an arrow moves a list that shows its choice");
  // Another group's list begins at its start, wherever the last was dragged.
  menus turned{fresh(scratch / "moves"), true};
  turned.type("og");
  auto const start{rows(turned)};
  drag(turned);
  turned.type("cg");
  check(rows(turned) == start, "a group's list begins where another was dragged");
  // One on the original pages stays where it was dragged as the screen changes.
  menus original{fresh(scratch / "moves")};
  original.front.options().classic_menus = true;
  original.type("o");
  drag(original);
  auto const left{rows(original)};
  original.front.use_screen({.height{416}, .left{158}, .across{956}, .down{440}, .thumb{49}});
  check(left.front() == 3 && rows(original) == left, "an original list goes back as the screen changes");
  // A finger drags a page's rows by their own height.
  for(std::string_view const way : {"m", "og"}) {
    for(bool const fingers : {false, true}) {
      menus dragged{fresh(scratch / "moves"), fingers};
      dragged.type(way);
      dragged.front.render(dragged.frame);
      std::vector<int> tops;
      for(auto const &spot : dragged.front.tappable()) if(std::holds_alternative<unsigned int>(spot.act)) tops.push_back(spot.top);
      check(tops.size() > 1 && dragged.front.drag_row() == tops[1] - tops[0], std::format("a drag on '{}' goes by other than a row", way));
      if(way != "m") continue;
      dragged.type("\n");
      check(dragged.front.drag_row() == tops[1] - tops[0], "a drag from a mission's buttons goes by other than the list's row");
    }
  }
  // A choice that a phone's shorter list lacks becomes its last.
  graphics::menu_screen constexpr phone{.height{416}, .left{158}, .across{956}, .down{440}, .thumb{49}};
  auto folded{[&](bool const at_once){
    auto shown{std::make_unique<menus>(fresh(scratch / "moves"))};
    if(at_once) shown->front.use_screen(phone);
    shown->type("oc");
    shown->front.command(end);
    shown->type("~");
    shown->front.use_screen(phone);
    shown->type("o");
    return picture_of(*shown);
  }};
  check(folded(true) == folded(false), "the controls of a screen that became a phone's choose none of their options");
}

void check_titles(std::filesystem::path const &scratch) {
  /// Each new page has its own name in the session's log
  for(auto const &[way, title] : std::initializer_list<std::pair<std::string_view, std::string_view>>{{"", "Corncob 3D"}, {"r", "More"}, {"rx", "Leave the game?"}, {"o", "Options"}, {"m", "Missions"}, {"p", "Pilots"}, {"rm", "Manual"}, {"rs", "Scores"}, {"mtm", "Training"}, {"mm", "Worlds"}, {"pa", "Information"}, {"p~", "Corncob 3D"}}) {
    menus shown{fresh(scratch / "titles")};
    shown.type(way);
    shown.front.render(shown.frame);
    check(shown.front.screen_title() == title, std::format("after '{}' the page's name is '{}'", way, shown.front.screen_title()));
  }
}

void check_switch(std::filesystem::path const &scratch) {
  /// Each kind of menus begins as if the other had never shown, once the switch between them is used
  auto kept{[&](bool const classic){
    fresh(scratch / "switch");
    game::preferences saved;
    saved.classic_menus = classic;
    saved.save(scratch / "switch" / "redux.cfg");
    return std::make_unique<menus>(scratch / "switch");
  }};
  auto const original{kept(true)};
  original->type("\n");
  check(original->front.current_page() == interface_page::training, "the original menus begin elsewhere than at their training missions");
  // From the original list's switch, which is far down it, to the new one, which is the last of its group.
  auto const renewed{kept(true)};
  auto const picture_before{picture_of(*renewed)};
  renewed->type("o");
  for(int n{0}; n != 23; ++n) renewed->front.command(down);
  renewed->front.render(renewed->frame);
  renewed->front.drag(1);
  renewed->front.command(next);
  auto const fresh_one{kept(false)};
  auto const home{picture_of(*fresh_one)};
  fresh_one->type("oa");
  fresh_one->front.command(end);
  check(picture_of(*renewed) == picture_of(*fresh_one), "the new options show otherwise after the original ones");
  renewed->type("~");
  check(picture_of(*renewed) == home, "the new main menu shows otherwise after the original one");
  renewed->type("oa");
  renewed->front.command(end);
  renewed->front.command(next);
  renewed->type("~");
  check(picture_of(*renewed) == picture_before, "the original main menu shows otherwise after the new one");
}

void check_options(std::filesystem::path const &scratch) {
  /// Each option the original list has is in one group, steps the same both ways, and is saved as the original saves it
  auto kept{[](menus &shown){
    std::ifstream input{shown.folder / "redux.cfg"};
    std::string lines;
    for(std::string line; std::getline(input, line);) if(!line.starts_with("classic_menus")) lines += line + '\n';
    auto const &controls{shown.front.flight_controls()};
    return std::format("{}joystick {} beginner {}", lines, controls.joystick_device, controls.beginner_flight);
  }};
  // Settings away from every end of their ranges, so that each step shows.
  auto open{[&](bool const classic){
    auto shown{std::make_unique<menus>(fresh(scratch / (classic ? "original" : "grouped")))};
    shown->career.create_pilot("Avery");
    auto &options{shown->front.options()};
    options.classic_menus = classic;
    options.music_volume = options.effects_volume = 50;
    options.scene.horizontal_fov = 80;
    options.scene.draw_distance = 100;
    options.scene.ground_points = 2 * corncob::graphics::scene_settings::original_ground_points;
    options.scene.ground_range = 2;
    options.scene.gunsight_size = 1.5;
    return shown;
  }};
  for(auto const step : {previous, next}) {
    std::multiset<std::string> original;
    std::multiset<std::string> grouped;
    unsigned int constexpr controls_page{0}, classic_menus{23}, leave{33};
    for(unsigned int row{0}; row != 34; ++row) {
      if(row == controls_page || row == classic_menus || row == leave) continue;
      auto const shown{open(true)};
      shown->type("o");
      for(unsigned int n{0}; n != row; ++n) shown->front.command(down);
      shown->front.command(step);
      original.insert(kept(*shown));
    }
    for(auto const &[tab, rows] : {std::pair{'c', 4u}, {'g', 22u}, {'s', 3u}, {'a', 5u}}) {
      for(unsigned int row{0}; row != rows; ++row) {
        if((tab == 'c' && row == 0) || (tab == 's' && row == 0) || (tab == 'a' && row == 4)) continue; // What to press, music, and classic menus.
        auto const shown{open(false)};
        shown->type("o");
        shown->type(std::string{tab});
        for(unsigned int n{0}; n != row; ++n) shown->front.command(down);
        shown->front.command(step);
        grouped.insert(kept(*shown));
      }
    }
    check(original.size() == 31 && std::set(original.begin(), original.end()).size() == 31, "two of the original options change the same setting");
    check(grouped == original, "the options in groups change other settings than the original list's");
  }
  // The arrows alone go through every group, both ways round.
  menus shown{fresh(scratch / "options")};
  shown.type("oc");
  for(auto const way : {down, up}) {
    for(int n{0}; n != 34; ++n) shown.front.command(way);
    shown.front.command(accept);
    check(shown.front.current_page() == interface_page::bindings, "the arrows don't come round to the first option");
    shown.type("~");
  }
  // Music goes off and on where the original's main menu has it.
  auto music{[&]{
    menus again{shown.folder};
    return again.career.music_enabled();
  }};
  shown.type("s");
  bool const before{music()};
  auto const saved{kept(shown)};
  shown.front.options().music_volume = 90;                                     // As if given for this run alone.
  shown.front.command(next);
  check(music() != before, "the music's switch isn't kept");
  check(kept(shown) == saved, "the music's switch saves the settings of this run");
}

void check_classic(std::filesystem::path const &scratch) {
  /// The switch goes to the original menus and back, on itself each time, and the next run starts with what it left
  menus shown{fresh(scratch / "classic")};
  shown.type("oa");
  for(int n{0}; n != 4; ++n) shown.front.command(down);
  for(bool const classic : {true, false, true}) {
    shown.front.command(next);
    check(shown.front.options().classic_menus == classic && shown.front.current_page() == interface_page::control_setup, "the switch isn't chosen once the menus changed");
    check(game::preferences::load(shown.folder / "redux.cfg").classic_menus == classic, "the switch isn't kept");
    check(shown.front.fills_screen() != classic, "the switch leaves the options as they were");
  }
  shown.type("~");
  menus later{shown.folder};
  check(!later.front.fills_screen(), "the next run doesn't start with the original menus");
  later.type("~");
  check(later.front.quitting(), "the original main menu doesn't end at Escape");
}

void check_every_action(std::filesystem::path const &scratch) {
  /// Everything the original main and campaign menus lead to is on the new ones, by letters, and most of it a page nearer
  using enum interface_page;
  for(auto const &[letters, page] : std::initializer_list<std::pair<std::string_view, interface_page>>{
        {"p", roster}, {"mm", theatres}, {"mtm", interface_page::training}, {"rs", high_score_menu}, {"rc", campaigns}, {"o", control_setup}, {"oc\n", bindings}, {"rm", documentation}, {"rp", notice},
        {"ri", menu_information}, {"rr", registration}, {"rd", demonstrations}, {"ru", registration}, {"rh", registration}, {"rt", title}, {"rx", leaving}, {"~", leaving}}) {
    menus shown{fresh(scratch / "actions")};
    shown.type(letters);
    check(shown.front.current_page() == page, std::format("'{}' leads to page {}, not {}", letters, std::to_underlying(shown.front.current_page()), std::to_underlying(page)));
    // From More, Escape leads back to it, and on to the main menu.
    if(letters.starts_with('r') && letters != "rt") {
      shown.type("~");
      check(shown.front.current_page() == more, std::format("Escape after '{}' leads to page {}", letters, std::to_underlying(shown.front.current_page())));
    }
    for(int n{0}; n != 4 && shown.front.current_page() != menu; ++n) shown.type("~");
    check(shown.front.current_page() == menu && !shown.front.quitting(), std::format("Escape doesn't lead back to the main menu from '{}'", letters));
  }
  menus building{fresh(scratch / "actions")};
  building.type("rb");
  check(building.launch("the world builder").editing, "the world builder doesn't open");
  building.front.show_menu();
  building.type("~");
  check(building.front.in_flight(), "Escape on the paused menu does other than go on");
}

void check_returns(std::filesystem::path const &scratch) {
  /// Ways back that a mission, a paused flight or the campaigns' page lie between
  menus flown{fresh(scratch / "returns")};
  flown.type("m\nf");
  check(flown.front.take_launch().has_value(), "the first world doesn't fly");
  flown.front.begin_flight();
  game::sortie_statistics landed;
  landed.mark(game::sortie_status::home);
  landed.mark(game::sortie_status::landed);
  flown.front.finish_sortie(landed);
  check(flown.front.current_page() == interface_page::outcome, "a flight has no outcome");
  flown.type("~");
  check(flown.front.current_page() == interface_page::menu, "Escape on a flight's outcome goes elsewhere than to the main menu");
  flown.type("\n");
  check(flown.front.take_launch().has_value(), "Enter after Escape on a flight's outcome doesn't fly again");
  menus paused{fresh(scratch / "returns-paused")};
  paused.front.begin_flight();
  paused.front.show_menu();
  paused.front.command(down);
  paused.type("\na");
  for(int n{0}; n != 8 && !paused.front.options().classic_menus; ++n) {
    paused.front.command(next);
    if(!paused.front.options().classic_menus) {
      paused.front.command(previous);
      paused.front.command(down);
    }
  }
  check(paused.front.options().classic_menus, "a paused flight's options don't bring the original menus back");
  paused.type("~\n");
  check(paused.front.current_page() == interface_page::control_setup, "changing the menus moves a paused flight's choice");
  // A demonstration, or a session of the builder, ends at the worlds, which lead back to where it was chosen.
  for(std::string const way : {"rd1", "rcd1", "rb"}) {
    for(bool const paused : {false, true}) {
      menus played{fresh(scratch / "returns-played")};
      played.type(way);
      if(way == "rb") played.type("\n");
      check(played.front.take_launch().has_value(), std::format("'{}' doesn't fly", way));
      played.front.begin_flight();
      if(paused) {
        played.front.show_menu();
        played.type("\n");
        check(played.front.in_flight(), std::format("what '{}' flew doesn't go on after a pause", way));
      }
      played.front.finish_editing();
      played.type("~");
      check(played.front.current_page() == interface_page::more, std::format("what '{}' flew doesn't lead back to More{}", way, paused ? " after a pause" : ""));
    }
  }
  // With the original menus chosen while it was paused, there is no More to come back to, unless they were given up again.
  for(std::string const way : {"rd1", "rcd1", "rb"}) for(bool const kept : {true, false}) {
    menus changed{fresh(scratch / "returns-changed")};
    changed.type(way);
    if(way == "rb") changed.type("\n");
    check(changed.front.take_launch().has_value(), std::format("'{}' doesn't fly", way));
    changed.front.begin_flight();
    changed.front.show_menu();
    changed.front.command(down);
    changed.type("\na");
    for(int n{0}; n != 8 && !changed.front.options().classic_menus; ++n) {
      changed.front.command(next);
      if(changed.front.options().classic_menus) break;
      changed.front.command(previous);
      changed.front.command(down);
    }
    if(!kept) changed.front.command(next);
    changed.type("~");
    changed.front.command(up);
    changed.type("\n");
    check(changed.front.options().classic_menus == kept && changed.front.in_flight(), std::format("what '{}' flew doesn't go on once the menus changed", way));
    changed.front.finish_editing();
    changed.type("~");
    check(changed.front.current_page() == (kept ? interface_page::menu : interface_page::more), std::format("what '{}' flew leads elsewhere than back with the {} menus", way, kept ? "original" : "new"));
  }
  menus watched{fresh(scratch / "returns-title")};
  watched.type("rt~\n");
  check(watched.front.current_page() == interface_page::title, "the title animation doesn't come back to where it was chosen");
  watched.type("~ct~\n");
  check(watched.front.current_page() == interface_page::title, "the title animation doesn't come back to where the campaigns' page had it chosen");
  menus folded{fresh(scratch / "returns-folded")};
  folded.type("oc");
  folded.front.command(end);
  folded.front.use_screen({.height{180}, .down{180}, .thumb{44}});
  corncob::render::framebuffer frame;
  folded.front.render(frame);
  auto const rows{std::ranges::count_if(folded.front.tappable(), [](auto const &spot){return std::holds_alternative<unsigned int>(spot.act);})};
  check(rows != 0, "the controls' options are empty once the screen is a phone's");
  for(auto const &[way, page] : std::initializer_list<std::pair<std::string_view, interface_page>>{{"rcr", interface_page::more}, {"rc~", interface_page::more}, {"rch~", interface_page::campaigns}, {"rch\n", interface_page::campaigns}, {"rci~", interface_page::campaigns}, {"rct~", interface_page::campaigns}, {"rct\n", interface_page::campaigns}, {"rt~", interface_page::more}, {"rh~", interface_page::more}, {"rr~", interface_page::more}}) {
    menus shown{fresh(scratch / "returns-pages")};
    shown.type(way);
    check(shown.front.current_page() == page, std::format("'{}' comes back to another page, {}", way, static_cast<int>(shown.front.current_page())));
  }
}

void check_leaving(std::filesystem::path const &scratch) {
  /// Leaving takes a deliberate answer, however the question comes up
  for(std::string_view const way : {"~", "rx"}) {
    for(auto const &[answer, leaves] : std::initializer_list<std::pair<std::string_view, bool>>{{"x", true}, {"y", true}, {"\n", false}, {"s", false}, {"n", false}, {"~", false}}) {
      menus shown{fresh(scratch / "leaving")};
      shown.type(way);
      check(!shown.front.quitting(), "the game ends unasked");
      shown.type(answer);
      check(shown.front.quitting() == leaves, std::format("'{}' to leaving does otherwise", answer));
      check(leaves || shown.front.current_page() == (way == "~" ? interface_page::menu : interface_page::more), "staying goes elsewhere than where the player was");
    }
  }
}

void check_back(std::filesystem::path const &scratch) {
  /// BACK is Escape's key: on a phone's main menu it leaves the app running, after a flight's reports too, and Exit asks first
  using corncob::platform::key_action;
  corncob::graphics::menu_screen constexpr phone{.height{360}, .left{60}, .top{8}, .across{760}, .down{376}, .thumb{44}};
  for(bool const classic : {false, true}) {
    for(bool const on_phone : {true, false}) {
      std::string const about{std::format(" with the {} menus on {}", classic ? "original" : "new", on_phone ? "a phone" : "the desktop")};
      auto open{[&](menus &shown){
        shown.front.options().classic_menus = classic;
        if(on_phone) shown.front.use_screen(phone);
      }};
      menus shown{fresh(scratch / "back")};
      open(shown);
      std::unique_ptr<game::session> none;
      bool sound{false};
      game::key_state keys{.game{none}, .front{shown.front}, .sound_enabled{sound}};
      auto back{[&]{
        for(auto const change : {key_action::press, key_action::release}) game::handle_key(keys, corncob::platform::key::escape, change, 0);
      }};
      shown.front.begin_flight();
      check(shown.front.goes_back(), "a flight has no way back" + about);
      game::sortie_statistics landed;
      landed.mark(game::sortie_status::home);
      landed.mark(game::sortie_status::landed);
      shown.front.finish_sortie(landed);
      for(int n{0}; n != 12 && shown.front.current_page() != interface_page::menu; ++n) back();
      check(shown.front.current_page() == interface_page::menu && !shown.front.quitting(), "Escape doesn't come from the reports to the main menu" + about);
      check(shown.front.goes_back() != on_phone, "BACK shows on the main menu otherwise than where it does something" + about);
      back();
      check(shown.front.quitting() == (classic && !on_phone), "Escape on the main menu ends the game otherwise" + about);
      if(on_phone) check(shown.front.current_page() == interface_page::menu, "Escape on a phone's main menu goes elsewhere" + about);
      menus other{fresh(scratch / "exit")};
      open(other);
      other.type(classic ? "x" : "rx");
      check(other.front.quitting() == (classic && !on_phone), "Exit ends the game otherwise" + about);
      if(!other.front.quitting()) {
        check(other.front.current_page() == interface_page::leaving && other.front.goes_back(), "Exit doesn't ask" + about);
        other.type("~");
        check(!other.front.quitting() && other.front.current_page() == (classic ? interface_page::menu : interface_page::more), "staying goes elsewhere" + about);
        other.type("xx");
        check(other.front.quitting(), "Exit, answered, doesn't end the game" + about);
      }
    }
  }
}

} // anonymous namespace

int main(int const argc, char const *const argv[]) {
  /// The menus' own pages, the mission picker and Fly again among them, against the original menus
  if(argc < 2) throw std::invalid_argument{"mission_checks requires a scratch directory"};
  std::filesystem::path const scratch{argv[1]};
  if(scratch.filename() != "mission-checks") throw std::invalid_argument{"mission check directory must be named mission-checks"};
  check_reach(scratch);
  check_objectives(scratch);
  check_progress(scratch);
  check_by_hand(scratch);
  check_after_death(scratch);
  check_two_careers(scratch);
  check_training(scratch);
  check_namesake(scratch);
  check_stood_down(scratch);
  check_trainee_settings(scratch);
  check_steps(scratch);
  check_pictures(scratch);
  check_same_pages(scratch);
  check_long_notice(scratch);
  check_moves(scratch);
  check_titles(scratch);
  check_switch(scratch);
  check_older_careers(scratch);
  check_originals(scratch);
  check_corner(scratch);
  check_ways_back(scratch);
  check_failures(scratch);
  check_notices(scratch);
  check_unkept_options(scratch);
  check_asked_world(scratch);
  check_one_airfield(scratch);
  check_original_ends(scratch);
  check_original_notice(scratch);
  check_arrows(scratch);
  check_wheel(scratch);
  check_notice(scratch);
  check_beneath_notice(scratch);
  check_beneath_question(scratch);
  check_two_notices(scratch);
  check_damage(scratch);
  check_damage_meanwhile(scratch);
  check_damage_alive(scratch);
  check_damage_on_roster(scratch);
  check_damage_elsewhere(scratch);
  check_damage_at_start(scratch);
  check_asked_about(scratch);
  check_options(scratch);
  check_classic(scratch);
  check_every_action(scratch);
  check_leaving(scratch);
  check_back(scratch);
  check_returns(scratch);
  check_settings(scratch);
  std::filesystem::remove_all(scratch);
  if(failures != 0) return EXIT_FAILURE;
  std::cout << "the main menu, options, missions and Fly again: all checks passed\n";
  return EXIT_SUCCESS;
}
