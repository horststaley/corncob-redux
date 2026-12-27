#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <sstream>
#include <utility>
#include "front_end.h"
#include "game/menu_pointer.h"
#include "game/report_format.h"
#include "graphics/page_canvas.h"
#include "resources/airfield_survey.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"

namespace corncob::game {

namespace {

std::string plural(unsigned int const count, std::string_view const what) {
  return std::format("{} {}{}", count, what, count == 1 ? "" : "s");
}
unsigned int first_objectives(std::string_view const name) {
  /// How many a world starts with, counted once as it never changes; some have none
  static std::map<std::string_view, unsigned int> counted;
  auto found{counted.find(name)};
  if(found == counted.end()) found = counted.emplace(name, resources::survey_airfield(world::load_theatre(name), world::airfield_count).objectives).first;
  return found->second;
}
std::vector<std::string> briefing_lines(std::string_view const name, size_t const width, size_t const count) {
  /// The briefing's opening, without its title and marks of emphasis, wrapped to the page
  auto const bytes{world::theatre_briefing(name)};
  std::istringstream text{std::string{reinterpret_cast<char const *>(bytes.data()), bytes.size()}};
  std::string line;
  std::getline(text, line);
  if(line.starts_with("X ")) std::getline(text, line);
  std::string plain;
  while(std::getline(text, line) && !line.contains('\f')) {
    for(size_t n{0}; n < line.size(); ++n) {
      if(line[n] == '\\' && n + 1 < line.size() && (line[++n] == '(' || line[n] == ')')) continue;
      plain += line[n];
    }
    plain += ' ';
  }
  std::vector<std::string> lines(1);
  std::istringstream words{plain};
  for(std::string word; words >> word;) {
    if(!lines.back().empty() && lines.back().size() + 1 + word.size() > width) {
      if(lines.size() == count) break;
      lines.emplace_back();
    }
    lines.back() += (lines.back().empty() ? "" : " ") + word.substr(0, width);
  }
  return lines;
}

} // anonymous namespace

void front_end::use_screen(graphics::menu_screen const &filled) {
  /// A phone that unfolds shows more rows, so a list is placed anew, and nothing drawn before can be tapped. A finger held
  /// meanwhile is over another place, on the original pages too, and is dropped
  if(filled == page_screen) return;
  page_screen = filled;
  ++acted;
  if(fills_screen()) list_top.reset();
}
bool front_end::fills_screen() const noexcept {
  return page == interface_page::missions || page == interface_page::mission;
}
render::video_size front_end::page_size() const noexcept {
  return fills_screen() ? render::video_size{static_cast<unsigned int>(page_screen.across), static_cast<unsigned int>(page_screen.down)} : menu_size;
}
front_end::mission_list front_end::lay_out_missions() const noexcept {
  /// As many rows as fit, and some of what is left over the heading; a mouse's page keeps a line at its foot for the keys
  int constexpr gap{4};
  int constexpr heading{36};
  int const tab{page_screen.tall(46, 20)};
  int const row{page_screen.tall(43, 22) + gap};
  int const foot{page_screen.height - (page_screen.thumb > 0 ? gap : 26)};
  int const room{foot + gap - (heading + tab + gap)};
  int const rows{std::max(1, room / row)};
  int const over{std::clamp((room - rows * row) / 2, 0, 12)};
  int const pitch{(room - over) / rows};
  int const top{heading + over + tab + gap};
  return {.tabs{heading + over}, .tabs_foot{top - gap}, .top{top}, .pitch{pitch}, .rows{rows}, .foot{top + rows * pitch - gap}};
}
double front_end::drag_row() const noexcept {
  return fills_screen() ? lay_out_missions().pitch : menu_pointer::row_height;
}
unsigned int front_end::chosen_mission() const {
  /// The world whose buttons show, also while one of them is the choice
  if(page == interface_page::missions) return selection;
  auto const found{remembered_selection.find(interface_page::missions)};
  return found == remembered_selection.end() ? 0 : found->second;
}
void front_end::focus(interface_page const part) {
  /// From the worlds to the buttons beside them and back, on the one page they share
  auto const top{list_top};
  navigate(part);
  if(part == interface_page::mission) selection = 0;
  list_top = top;
}
void front_end::list_missions() {
  /// Each world of the group, with how far the pilot has come in it: in the active one of its open theatres, or else the
  /// first that isn't finished
  saved_theatres = campaign.theatres();
  mission_choices.clear();
  auto const active{campaign.active_theatre()};
  for(auto const &world : world::theatres(group)) {
    mission_choice choice{.world{&world}};
    for(unsigned int n{0}; n != saved_theatres.size(); ++n) {
      auto const &saved{saved_theatres[n]};
      if(saved.definition != world.name) continue;
      ++choice.copies;
      if(!choice.saved || active == n || (choice.saved != active && saved_theatres[*choice.saved].objectives_remaining == 0 && saved.objectives_remaining != 0)) choice.saved = n;
    }
    if(choice.saved) {
      bool const over{saved_theatres[*choice.saved].objectives_remaining == 0 && first_objectives(world.name) != 0};
      choice.state = over ? mission_choice::progress::finished : mission_choice::progress::begun;
    }
    mission_choices.push_back(choice);
  }
}
void front_end::open_missions() {
  /// The picker opens on the mission flown last, or if its campaign's worlds can't be read, on the campaign the menus are in
  auto const last{mission_to_repeat()};
  training_tab = last && last->training();
  std::string unread;
  try {
    if(last && last->group() != group) choose_group(last->group());
  } catch(std::exception const &error) {
    unread = error.what();
  }
  navigate(interface_page::missions);
  selection = 0;
  if(last && !training_tab) {
    auto const found{std::ranges::find(mission_choices, last->theatre, [](mission_choice const &each){return each.world->name;})};
    if(found != mission_choices.end()) selection = static_cast<unsigned int>(found - mission_choices.begin());
  }
  if(!unread.empty()) notice(unread);
}
unsigned int front_end::shown_tab() const noexcept {
  return training_tab ? 0 : 1 + std::to_underlying(group);
}
void front_end::choose_tab(unsigned int const tab) {
  if(page == interface_page::mission) focus(interface_page::missions);
  if(tab != 0 && group != static_cast<world::theatre_group>(tab - 1)) choose_group(static_cast<world::theatre_group>(tab - 1));
  training_tab = tab == 0;
  list_missions();
  list_top.reset();
  selection = 0;
}
void front_end::press_mission_button(char const button) {
  /// Fly at once, choose the airfield first, or go to the original menu, with all the rest there is to do
  if(page == interface_page::mission) focus(interface_page::missions);
  launch_before = interface_page::missions;
  if(button == 'm') {
    menu_before = interface_page::missions;
    navigate(training_tab ? interface_page::training : interface_page::theatres);
  } else if(training_tab) {
    fly_mission("training", true);
  } else {
    fly_mission(mission_choices.at(selection).world->name, button != 'a');
    // Its having no objectives stands beside the button, so that isn't asked about again.
    if(button != 'a' && page == interface_page::no_objectives) accept();
  }
}
std::optional<flown_mission> front_end::mission_to_repeat() const {
  if(settings.last_mission) return settings.last_mission;
  auto const active{campaign.active_theatre()};
  if(!active || *active >= saved_theatres.size() || !world::known_theatre(saved_theatres[*active].definition)) return std::nullopt;
  return flown_mission{.theatre{saved_theatres[*active].definition}};
}
void front_end::fly_again() {
  /// The same world and airfield, for the pilot now active, by the menus' own steps and with their questions. With nobody
  /// active, whoever flew it does, or is asked about if they can't, so that the trainee doesn't fly unasked in their place
  if(reporting()) {
    if(pending_campaign_victory) {
      finish_reports();                                                        // The victory is shown first.
      return;
    }
    if(auto const pilots{campaign.pilots()}; !campaign.can_fly()) {
      ask_about(static_cast<unsigned int>(std::ranges::find_if(pilots, &pilot_record::selected) - pilots.begin()));
      return;
    }
    finish_reports();
  }
  auto const last{mission_to_repeat()};
  if(!last) {
    open_missions();
    return;
  }
  if(page != interface_page::menu) navigate(interface_page::menu);
  launch_before = interface_page::menu;
  if(last->group() != group) choose_group(last->group());
  auto const pilots{campaign.pilots()};
  if(auto const flew{std::ranges::find(pilots, last->pilot, &pilot_record::name)}; !campaign.active_pilot() && flew != pilots.end()) {
    unsigned int const index{static_cast<unsigned int>(flew - pilots.begin())};
    if(flew->condition(report_time()) != pilot_condition::ready) {
      ask_about(index);
      return;
    }
    campaign.activate(index);
    sync_pilot();
  }
  fly_mission(last->theatre, true, last->airfield);
}
void front_end::ask_about(unsigned int const pilot) {
  pilot_index = pilot;
  pilot_action = roster_action::activate;
  again_once_alive = true;
  navigate(interface_page::unavailable_pilot);
}
void front_end::leave_pilot() {
  /// Whoever isn't resurrected leaves the next flights to the trainee, and isn't asked about again
  stand_down();
  finish_reports();
}
void front_end::stand_down() {
  /// Whoever flew last doesn't fly again until chosen
  if(settings.last_mission && !settings.last_mission->pilot.empty()) remember([](preferences &kept){if(kept.last_mission) kept.last_mission->pilot.clear();});
}
void front_end::leave_inactive() {
  /// A pilot resurrected but not wanted for duty
  if(settings.last_mission && settings.last_mission->pilot == campaign.pilots()[pilot_index].name()) stand_down();
  navigate(interface_page::roster);
}
void front_end::fly_mission(std::string_view const theatre, bool const at_once, std::optional<unsigned int> const airfield) {
  if(theatre == "training") {
    if(!ready_to_fly()) return;
    prepared_launch = training_launch();
    launch();
    return;
  }
  remember_group(group);                                                       // The world's: the list shows it, or Fly again chose it.
  // Each campaign has a pilot of the name for itself, who may be dead in one and well in the other.
  if(!ready_to_fly()) return;
  list_missions();
  auto const &choice{*std::ranges::find(mission_choices, theatre, [](mission_choice const &each){return each.world->name;})};
  if(!choice.saved) {
    campaign.open_theatre(theatre, world::load_theatre(theatre));
  } else if(campaign.active_theatre() != choice.saved) {
    campaign.activate_theatre(*choice.saved);
  }
  saved_theatres = campaign.theatres();
  straight = at_once;
  launch_combat();
  if(airfield && prepared_world && world::multiple_airfields(*prepared_world)) starting_airfield = *airfield;
  if(straight && page == interface_page::starting_airfield) fly_straight();
}
void front_end::fly_straight() {
  /// The airfield's page, answered at once: it still asks where there are no planes
  straight = false;
  if(page != interface_page::starting_airfield) navigate(interface_page::starting_airfield);
  selection = starting_airfield;
  accept();
}
void front_end::render_missions(render::framebuffer &target) const {
  /// The worlds of one campaign at the left, and at the right the one chosen, with what to do with it
  using graphics::page_canvas;
  using enum page_canvas::size;
  using enum page_canvas::align;
  page_canvas canvas{target, menu_font, page_screen};
  shown_name = "Missions";
  auto spot{[&](page_canvas::box const &area, decltype(menu_spot::act) const act, menu_spot::tapped const answer = menu_spot::tapped::acts){
    spots.push_back({.left{page_screen.left + area.left}, .top{page_screen.top + area.top}, .right{page_screen.left + area.right}, .bottom{page_screen.top + area.bottom}, .act{act}, .answer{answer}});
  }};
  auto const [tabs_top, tabs_foot, top, pitch, rows, foot]{lay_out_missions()};
  canvas.text(10, tabs_top / 2, shown_name, title, page_canvas::white);
  auto const *const pilot{campaign.active_pilot()};
  canvas.text(630, tabs_top / 2, pilot ? std::string{rank_abbreviation(pilot->rank())} + " " + pilot->name() : "2nd Lt. trainee", small, page_canvas::cyan, right);
  std::array<std::string_view, 4> constexpr tabs{"Training", "Earth", "Other Worlds", "Practice"};
  unsigned int const tab{shown_tab()};
  for(unsigned int n{0}; n != tabs.size(); ++n) {
    int const at{8 + static_cast<int>(n) * 157};
    page_canvas::box const area{at, tabs_top, at + 153, tabs_foot};
    canvas.fill(area, n == tab ? page_canvas::grey : page_canvas::paper);
    canvas.outline(area, page_canvas::yellow);
    canvas.text((area.left + area.right) / 2, (area.top + area.bottom) / 2, tabs[n], label, n == tab ? page_canvas::paper : page_canvas::yellow, middle);
    spot(area, mission_tabs[n]);
  }
  unsigned int const chosen{chosen_mission()};
  unsigned int const length{list_length()};
  unsigned int const first{first_shown()};
  bool const on_buttons{page == interface_page::mission};
  unsigned int const end{std::min(first + static_cast<unsigned int>(rows), length)};
  for(unsigned int n{first}; n < end; ++n) {
    int const y{top + static_cast<int>(n - first) * pitch};
    page_canvas::box const area{8, y, 368, y + pitch - 4};
    int const halfway{(area.top + area.bottom) / 2};
    canvas.fill(area, n == chosen ? page_canvas::chosen_paper : page_canvas::paper);
    canvas.outline(area, n == chosen && !on_buttons ? page_canvas::white : page_canvas::line);
    if(n == chosen) canvas.text(12, halfway, "\x10", label, page_canvas::yellow);
    // One column of marks, the same on every row; the words are beside the list.
    auto const state{training_tab ? mission_choice::progress::untouched : mission_choices[n].state};
    if(state == mission_choice::progress::finished) canvas.text(34, halfway, "\xfb", label, page_canvas::green, middle);
    if(state == mission_choice::progress::begun) canvas.text(34, halfway, "\x07", label, page_canvas::cyan, middle);
    canvas.text(44, halfway, training_tab ? "Training mission" : mission_choices[n].world->title, label, n == chosen ? page_canvas::yellow : page_canvas::white);
    spot(area, n, menu_spot::tapped::shows_first);
  }
  if(end - first < length) {
    int const height{foot - top};
    canvas.fill({372, top, 376, foot}, page_canvas::line);
    canvas.fill({372, top + height * static_cast<int>(first) / static_cast<int>(length), 376, top + height * static_cast<int>(end) / static_cast<int>(length)}, page_canvas::yellow);
  }
  canvas.outline({380, top, 632, foot}, page_canvas::yellow);
  canvas.outline({383, top + 3, 629, foot - 3}, page_canvas::yellow);
  int constexpr inner{392};
  int constexpr edge{622};
  int const columns{(edge - inner) / canvas.letter(small)};
  std::string_view const name{training_tab ? "Training mission" : mission_choices[chosen].world->title};
  canvas.text(inner, top + 20, name, static_cast<int>(name.size()) * canvas.letter(label) > edge - inner ? small : label, page_canvas::white);
  std::vector<std::string> facts;
  std::vector<std::string> about;
  int const fly{foot - 8 - page_screen.tall(44, 26)};
  int const others_foot{fly - 6};
  int const others{others_foot - page_screen.tall(40, 22)};
  if(training_tab) {
    auto sites{[](world::training_defence const &defence, std::string_view const kind){
      return std::format("{}, {}", plural(defence.count, std::string{kind} + " site"), defence.quality < 0 ? "random" : "strength " + std::to_string(defence.quality + 1));
    }};
    facts = {sites(training.kla, "missile"), sites(training.aaa, "AAA"), sites(training.vehicles, "vehicle"), training.invincible ? "Invulnerable plane" : "Standard plane"};
    about = {"Destroy the flying saucer,", "and all the sites you can."};
  } else {
    auto const &choice{mission_choices[chosen]};
    if(settings.last_mission && settings.last_mission->theatre == choice.world->name) facts.emplace_back("Last played");
    bool const untouched{choice.state == mission_choice::progress::untouched};
    unsigned int const left{choice.saved ? static_cast<unsigned int>(std::max<int>(0, saved_theatres[*choice.saved].objectives_remaining)) : first_objectives(choice.world->name)};
    facts.push_back((untouched ? "Not begun, " : "") + (choice.state == mission_choice::progress::finished ? "Finished"
      : left == 0 ? std::string{untouched ? "no objectives" : "No objectives"} : plural(left, "objective") + (untouched ? "" : " left")));
    facts.push_back(plural(choice.saved ? saved_theatres[*choice.saved].stored_aircraft : choice.world->reserve_aircraft, "plane") + " in storage");
    if(choice.copies > 1) facts.push_back(std::format("{} open: More... has all", choice.copies));
    int const room{(others - (top + 44 + static_cast<int>(facts.size()) * 18)) / 16};
    about = briefing_lines(choice.world->name, static_cast<size_t>(columns), static_cast<size_t>(std::max(room, 1)));
  }
  int y{top + 44};
  for(auto const &fact : facts) {
    canvas.text(inner, y, fact, small, page_canvas::cyan);
    y += 18;
  }
  y += 4;
  for(auto const &words : about) {
    canvas.text(inner, y, words, small, page_canvas::grey);
    y += 16;
  }
  auto button{[&](page_canvas::box const &area, unsigned int const index, std::string_view const words, page_canvas::size const letters, char const act){
    bool const here{on_buttons && selection == index};
    canvas.fill(area, act == 'f' || here ? page_canvas::chosen_paper : page_canvas::paper);
    canvas.outline(area, here ? page_canvas::white : page_canvas::line);
    int const halfway{(area.top + area.bottom) / 2};
    canvas.text((area.left + area.right) / 2, halfway, words, letters, page_canvas::yellow, middle);
    if(here) canvas.text(area.left + 4, halfway, "\x10", small, page_canvas::yellow);
    spot(area, act);
  }};
  button({inner, fly, edge, foot - 8}, 0, "FLY", title, 'f');
  if(training_tab) {
    button({inner, others, edge, others_foot}, 1, "More...", small, 'm');
  } else {
    button({inner, others, 504, others_foot}, 1, "Airfield", small, 'a');
    button({510, others, edge, others_foot}, 2, "More...", small, 'm');
  }
  if(page_screen.thumb == 0) canvas.text(320, page_screen.height - 13, "Arrows and Enter, or click   Left/Right: campaign   Esc: back", small, page_canvas::grey, middle);
}

} // namespace corncob::game
