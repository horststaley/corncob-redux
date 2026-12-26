#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <sstream>
#include <utility>
#include "front_end.h"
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
std::vector<std::string> briefing_lines(std::string_view const name, std::size_t const width, std::size_t const count) {
  /// The briefing's opening, without its title and marks of emphasis, wrapped to the page
  auto const bytes{world::theatre_briefing(name)};
  std::istringstream text{std::string{reinterpret_cast<char const *>(bytes.data()), bytes.size()}};
  std::string line;
  std::getline(text, line);
  if(line.starts_with("X ")) std::getline(text, line);
  std::string plain;
  while(std::getline(text, line) && !line.contains('\f')) {
    for(std::size_t n{0}; n < line.size(); ++n) {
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

void front_end::use_fingers(bool const fingers) noexcept {
  finger_menus = fingers;
}
double front_end::drag_row() const noexcept {
  return page == interface_page::missions || page == interface_page::mission ? (finger_menus ? 50.0 : 47.0) : 16.0;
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
  mission_choices.clear();
  saved_theatres = campaign.theatres();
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
  /// The picker opens on the mission flown last
  auto const last{mission_to_repeat()};
  training_tab = last && last->theatre == "training";
  if(last && !training_tab) {
    if(auto const wanted{world::group_for(last->theatre)}; wanted != group) choose_group(wanted);
  }
  navigate(interface_page::missions);
  selection = 0;
  if(last && !training_tab) {
    auto const found{std::ranges::find(mission_choices, last->theatre, [](mission_choice const &each){return each.world->name;})};
    if(found != mission_choices.end()) selection = static_cast<unsigned int>(found - mission_choices.begin());
  }
}
void front_end::choose_tab(unsigned int const tab) {
  if(page == interface_page::mission) focus(interface_page::missions);
  training_tab = tab == 0;
  if(!training_tab && group != static_cast<world::theatre_group>(tab - 1)) choose_group(static_cast<world::theatre_group>(tab - 1));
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
  /// The same world and airfield, for the pilot now active, by the menus' own steps and with their questions
  if(reporting()) {
    if(pending_campaign_victory) {
      finish_reports();                                                        // The victory is shown first.
      return;
    }
    if(auto const pilots{campaign.pilots()}; !campaign.can_fly()) {
      pilot_index = static_cast<unsigned int>(std::ranges::find_if(pilots, &pilot_record::selected) - pilots.begin());
      pilot_action = roster_action::activate;
      again_once_alive = true;
      navigate(interface_page::unavailable_pilot);
      selection = pilot_index;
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
  fly_mission(last->theatre, true, last->airfield);
}
void front_end::fly_mission(std::string_view const theatre, bool const at_once, std::optional<unsigned int> const airfield) {
  if(!ready_to_fly()) return;
  if(theatre == "training") {
    prepared_launch = training_launch();
    launch();
    return;
  }
  if(auto const wanted{world::group_for(theatre)}; wanted != group) {
    choose_group(wanted);
  } else {
    remember_group(group);
  }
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
  page_canvas canvas{target, menu_font, finger_menus};
  shown_name = "Missions";
  auto spot{[&](page_canvas::box const &area, decltype(menu_spot::act) const act, menu_spot::tapped const answer = menu_spot::tapped::acts){
    spots.push_back({.left{area.left}, .top{area.top}, .right{area.right}, .bottom{area.bottom}, .act{act}, .answer{answer}});
  }};
  canvas.text(10, 20, shown_name, title, page_canvas::white);
  auto const *const pilot{campaign.active_pilot()};
  canvas.text(630, 20, pilot ? std::string{rank_abbreviation(pilot->rank())} + " " + pilot->name() : "2nd Lt. trainee", small, page_canvas::cyan, right);
  std::array<std::string_view, 4> constexpr tabs{"Training", "Earth", "Other Worlds", "Practice"};
  unsigned int const tab{training_tab ? 0u : 1u + std::to_underlying(group)};
  for(unsigned int n{0}; n != tabs.size(); ++n) {
    int const at{8 + static_cast<int>(n) * 157};
    page_canvas::box const area{at, 40, at + 153, 86};
    canvas.fill(area, n == tab ? page_canvas::grey : page_canvas::paper);
    canvas.outline(area, page_canvas::yellow);
    canvas.text((area.left + area.right) / 2, 63, tabs[n], label, n == tab ? page_canvas::paper : page_canvas::yellow, middle);
    spot(area, mission_tabs[n]);
  }
  int constexpr top{92};
  int const pitch{static_cast<int>(drag_row())};
  int const foot{top + 6 * pitch - 4};
  unsigned int const chosen{chosen_mission()};
  unsigned int const length{list_length()};
  unsigned int const first{first_shown()};
  bool const on_buttons{page == interface_page::mission};
  for(unsigned int n{first}; n < std::min(first + visible_choices(), length); ++n) {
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
  if(length > visible_choices()) {
    int const height{foot - top};
    canvas.fill({372, top, 376, foot}, page_canvas::line);
    canvas.fill({372, top + height * static_cast<int>(first) / static_cast<int>(length), 376, top + height * static_cast<int>(first + visible_choices()) / static_cast<int>(length)}, page_canvas::yellow);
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
  int const fly{foot - 8 - 44};
  int const others{fly - 6 - 40};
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
    about = briefing_lines(choice.world->name, static_cast<std::size_t>(columns), static_cast<std::size_t>(std::max(room, 1)));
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
  button({inner, fly, edge, fly + 44}, 0, "FLY", title, 'f');
  if(training_tab) {
    button({inner, others, edge, others + 40}, 1, "More...", small, 'm');
  } else {
    button({inner, others, 504, others + 40}, 1, "Airfield", small, 'a');
    button({510, others, edge, others + 40}, 2, "More...", small, 'm');
  }
  if(!finger_menus) canvas.text(320, 387, "Arrows and Enter, or click   Left/Right: campaign   Esc: back", small, page_canvas::grey, middle);
}

} // namespace corncob::game
