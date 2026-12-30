#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <sstream>
#include <utility>
#include "front_end.h"
#include "game/report_format.h"
#include "maths/integer.h"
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
bool stands_close(int const facts, int const about, int const room) {
  /// On a low screen the lines beside a list stand closer together, clear of the buttons below them
  return 40 + facts * 18 + about * 16 > room;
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

unsigned int front_end::chosen_mission() const {
  /// The one that what stands beside the list tells of, also while one of the buttons there is the choice
  if(page != interface_page::mission) return selection;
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
std::vector<front_end::page_row> front_end::list_rows() const {
  /// What the page's list names, with one column of marks: a tick for what is finished, a dot for what is begun, the pilot on
  /// duty and the world flown in, and a cross for whoever or whatever can't fly
  using graphics::page_canvas;
  static std::string_view constexpr tick{"\xfb"};
  static std::string_view constexpr dot{"\x07"};
  static std::string_view constexpr cross{"x"};
  std::vector<page_row> rows;
  switch(page) {
  case interface_page::missions:
  case interface_page::mission:
    if(training_tab) return {{.name{"Training mission"}, .mark{}, .colour{}}};
    for(auto const &choice : mission_choices) {
      bool const finished{choice.state == mission_choice::progress::finished};
      rows.push_back({.name{choice.world->title}, .mark{finished ? tick : choice.state == mission_choice::progress::begun ? dot : ""}, .colour{finished ? page_canvas::green : page_canvas::cyan}});
    }
    break;
  case interface_page::new_theatre:
    for(auto const &world : world::theatres(group)) rows.push_back({.name{world.title}, .mark{std::ranges::contains(saved_theatres, world.name, &saved_theatre::definition) ? dot : ""}, .colour{page_canvas::cyan}});
    break;
  case interface_page::open_theatre:
  case interface_page::theatre_delete:
  case interface_page::theatre_records:
    for(unsigned int n{0}; n != saved_theatres.size(); ++n) {
      bool const finished{saved_theatres[n].objectives_remaining == 0};
      rows.push_back({.name{saved_theatres[n].title}, .mark{finished ? tick : campaign.active_theatre() == n ? dot : ""}, .colour{finished ? page_canvas::green : page_canvas::cyan}});
    }
    break;
  case interface_page::pilots:
    for(auto const &pilot : campaign.pilots()) {
      bool const fit{pilot.condition(report_time()) == pilot_condition::ready};
      rows.push_back({.name{std::string{rank_abbreviation(pilot.rank())} + " " + pilot.name()}, .mark{!fit ? cross : pilot.selected() ? dot : ""}, .colour{fit ? page_canvas::cyan : page_canvas::grey}});
    }
    break;
  case interface_page::starting_airfield:
    if(!prepared_world) break;
    if(!world::multiple_airfields(*prepared_world)) return {{.name{world::airfield_names[world::central_airfield]}, .mark{}, .colour{}}};
    for(unsigned int field{0}; field != world::airfield_count; ++field) {
      rows.push_back({.name{world::airfield_names[field]}, .mark{resources::survey_airfield(*prepared_world, field).planes == 0 ? cross : ""}, .colour{page_canvas::grey}});
    }
    break;
  default:
    for(unsigned int n{0}; auto &name : chapters()) rows.push_back({.name{std::format("{:>2}  {}", ++n, name)}, .mark{}, .colour{}});
    break;
  }
  return rows;
}
front_end::page_detail front_end::detail_of_list(size_t const columns, int const room) const {
  /// What stands beside the list on the one chosen, in lines of so many letters and as many of them as there is room for
  unsigned int const chosen{chosen_mission()};
  page_detail told;
  auto story{[&](std::string_view const world){
    int const facts{static_cast<int>(told.facts.size())};
    int const lines{stands_close(facts, 1, room) ? (room - 34) / 15 - facts : (room - 44 - facts * 18) / 16};
    told.about = briefing_lines(world, columns, static_cast<size_t>(std::max(lines, 1)));
  }};
  auto record{[&](pilot_record const &of){
    auto const career{of.career()};
    auto const peaks{of.individual_records()};
    told.facts.push_back(plural(maths::word(career.objectives_completed), "objective") + " destroyed");
    told.facts.push_back(std::format("Kills: {}, {} other", primary_kills(career), other_kills(career)));
    told.facts.push_back(std::format("In one flight: {}, {}", primary_kills(peaks), other_kills(peaks)));
    told.facts.push_back(std::format("Best score: {}", of.best_sortie_score()));
    told.facts.push_back(std::format("Total score: {}", of.career_score()));
  }};
  switch(page) {
  case interface_page::missions:
  case interface_page::mission:
    if(training_tab) {
      auto sites{[](world::training_defence const &defence, std::string_view const kind){
        return std::format("{}, {}", plural(defence.count, std::string{kind} + " site"), defence.quality < 0 ? "random" : "strength " + std::to_string(defence.quality + 1));
      }};
      told.title = "Training mission";
      told.facts = {sites(training.kla, "missile"), sites(training.aaa, "AAA"), sites(training.vehicles, "vehicle"), training.invincible ? "Invulnerable plane" : "Standard plane"};
      told.about = {"Destroy the flying saucer,", "and all the sites you can."};
      told.buttons = {{.words{"FLY"}, .act{'f'}}, {.words{"More..."}, .act{'m'}}};
    } else {
      auto const &choice{mission_choices[chosen]};
      told.title = choice.world->title;
      if(settings.last_mission && settings.last_mission->theatre == choice.world->name) told.facts.emplace_back("Last played");
      bool const untouched{choice.state == mission_choice::progress::untouched};
      unsigned int const left{choice.saved ? static_cast<unsigned int>(std::max<int>(0, saved_theatres[*choice.saved].objectives_remaining)) : first_objectives(choice.world->name)};
      told.facts.push_back((untouched ? "Not begun, " : "") + (choice.state == mission_choice::progress::finished ? "Finished"
        : left == 0 ? std::string{untouched ? "no objectives" : "No objectives"} : plural(left, "objective") + (untouched ? "" : " left")));
      told.facts.push_back(plural(choice.saved ? saved_theatres[*choice.saved].stored_aircraft : choice.world->reserve_aircraft, "plane") + " in storage");
      if(choice.copies > 1) told.facts.push_back(std::format("{} open: More... has all", choice.copies));
      story(choice.world->name);
      told.buttons = {{.words{"FLY"}, .act{'f'}}, {.words{"Airfield"}, .act{'a'}}, {.words{"More..."}, .act{'m'}}};
    }
    break;
  case interface_page::new_theatre: {
    auto const &world{world::theatres(group)[selection]};
    told.title = world.title;
    told.facts = {plural(first_objectives(world.name), "objective"), plural(world.reserve_aircraft, "plane") + " in storage"};
    if(auto const open{std::ranges::count(saved_theatres, world.name, &saved_theatre::definition)}; open != 0) told.facts.push_back(std::format("{} open already", open));
    story(world.name);
    told.buttons = {{.words{"OPEN"}, .act{interface_command::accept}}, {.words{"Build in a new copy"}, .act{'b'}}};
    break;
  }
  case interface_page::open_theatre:
  case interface_page::theatre_delete:
  case interface_page::theatre_records: {
    auto const &world{saved_theatres[selection]};
    told.title = world.title;
    told.facts = {plural(world.pilot.sorties(), "mission") + " flown", world.objectives_remaining == 0 ? "Finished" : plural(static_cast<unsigned int>(std::max<int>(0, world.objectives_remaining)), "objective") + " left", plural(world.stored_aircraft, "plane") + " in storage"};
    if(campaign.active_theatre() == selection) told.facts.insert(told.facts.begin(), "The one you fly in");
    record(world.pilot);
    told.buttons = {{.words{page == interface_page::open_theatre ? "ACTIVATE" : page == interface_page::theatre_delete ? "DELETE..." : "REPORT"}, .act{interface_command::accept}}};
    break;
  }
  case interface_page::pilots: {
    auto const pilot{campaign.pilots()[selection]};
    told.title = std::string{rank_name(pilot.rank())} + " " + pilot.name();
    auto const condition{pilot.condition(report_time())};
    told.facts = {condition == pilot_condition::captured ? "Captured" : condition == pilot_condition::killed ? "Killed in action" : condition == pilot_condition::stockade ? "In the stockade" : pilot.selected() ? "On duty" : "Ready for duty", plural(pilot.sorties(), "mission") + " flown"};
    record(pilot);
    told.buttons = {{.words{pilot_action == roster_action::activate ? "ACTIVATE" : pilot_action == roster_action::remove ? "DELETE..." : pilot_action == roster_action::rename ? "RENAME" : "RESURRECT"}, .act{interface_command::accept}}};
    break;
  }
  default:
    if(prepared_world) {
      bool const several{world::multiple_airfields(*prepared_world)};
      auto const status{resources::survey_airfield(*prepared_world, several ? selection : world::central_airfield)};
      told.title = world::airfield_names[several ? selection : world::central_airfield];
      told.facts = {status.planes == 0 ? "No planes" : plural(status.planes, "plane"), status.objectives == 0 ? "No objectives near it" : plural(status.objectives, "objective") + " near it"};
      if(!several) told.facts.emplace_back("The only airfield here");
    }
    told.buttons = {{.words{"FLY"}, .act{interface_command::accept}}, {.words{"Details"}, .act{'i'}}};
    break;
  }
  return told;
}
void front_end::draw_detail(graphics::page_canvas &canvas, graphics::page_canvas::box const &panel) const {
  /// The one chosen, with what to do with it
  using graphics::page_canvas;
  using enum page_canvas::size;
  using enum page_canvas::align;
  canvas.outline(panel, page_canvas::yellow);
  canvas.outline({panel.left + 3, panel.top + 3, panel.right - 3, panel.bottom - 3}, page_canvas::yellow);
  int const inner{panel.left + 12};
  int const edge{panel.right - 10};
  int const columns{(edge - inner) / canvas.letter(small)};
  auto fits{[&](std::string_view const words, page_canvas::size const letters){return static_cast<int>(words.size()) * canvas.letter(letters) <= edge - inner;}};
  int const first{panel.bottom - 8 - page_screen.tall(44, 26)};
  int const others_foot{first - 6};
  int const others{others_foot - page_screen.tall(40, 22)};
  int const room{others - panel.top};
  auto const told{detail_of_list(static_cast<size_t>(columns), room)};
  // Larger where there is no story to leave room for.
  bool const large{roomy() && told.about.empty()};
  bool const close{!told.about.empty() && stands_close(static_cast<int>(told.facts.size()), static_cast<int>(told.about.size()), room)};
  int y{panel.top + (large ? 50 : close ? 41 : 44)};
  canvas.text(inner, panel.top + 20, told.title.substr(0, static_cast<size_t>(columns)), large && fits(told.title, page_canvas::size::title) ? page_canvas::size::title : fits(told.title, label) ? label : small, page_canvas::white);
  for(auto const &fact : told.facts) {
    canvas.text(inner, y, fact, large && fits(fact, label) ? label : small, page_canvas::cyan);
    y += large ? 26 : close ? 15 : 18;
  }
  if(!close) y += 4;
  for(auto const &words : told.about) {
    canvas.text(inner, y, words, small, page_canvas::grey);
    y += close ? 15 : 16;
  }
  bool const on_buttons{page == interface_page::mission};
  auto button{[&](page_canvas::box const &area, unsigned int const index){
    auto const &each{told.buttons[index]};
    bool const here{on_buttons && selection == index};
    canvas.fill(area, index == 0 || here ? page_canvas::chosen_paper : page_canvas::paper);
    canvas.outline(area, here ? page_canvas::white : page_canvas::line);
    int const halfway{(area.top + area.bottom) / 2};
    canvas.text((area.left + area.right) / 2, halfway, each.words, index == 0 ? page_canvas::size::title : large && static_cast<int>(each.words.size()) * canvas.letter(label) < area.right - area.left ? label : small, page_canvas::yellow, middle);
    if(here) canvas.text(area.left + 4, halfway, "\x10", small, page_canvas::yellow);
    spot(area, each.act);
  }};
  button({inner, first, edge, panel.bottom - 8}, 0);
  if(told.buttons.size() == 2) {
    button({inner, others, edge, others_foot}, 1);
  } else if(told.buttons.size() == 3) {
    int const half{(edge - inner - 6) / 2};
    button({inner, others, inner + half, others_foot}, 1);
    button({edge - half, others, edge, others_foot}, 2);
  }
}
void front_end::render_list(render::framebuffer &target) const {
  /// Worlds, pilots or airfields at the left, and at the right the one chosen; or the manual's chapters, as wide as the page
  using graphics::page_canvas;
  using enum page_canvas::size;
  using enum page_canvas::align;
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto const places{lay_out_list()};
  bool const picking{page == interface_page::missions || page == interface_page::mission};
  bool const reading{page == interface_page::documentation};
  draw_heading(canvas, places.tabs / 2, page_heading(), pilot_in_short());
  if(picking) {
    draw_tabs(canvas, places, std::array<std::string_view, 4>{"Training", "Earth", "Other Worlds", "Practice"}, mission_tabs, shown_tab());
  } else if(page == interface_page::new_theatre) {
    draw_tabs(canvas, places, std::array<std::string_view, 3>{"Earth", "Other Worlds", "Practice"}, mission_tabs.substr(1), std::to_underlying(group));
  }
  // What a screen has over a window's width, the two share.
  int const width{page_area().width};
  int const panel{reading ? width - 6 : 380 + (width - 640) / 2};
  unsigned int const chosen{chosen_mission()};
  auto const rows{list_rows()};
  unsigned int const length{static_cast<unsigned int>(rows.size())};
  unsigned int const first{first_shown()};
  bool const on_buttons{page == interface_page::mission};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), length)};
  int const named{reading ? 34 : 44};
  auto const answer{reading ? menu_spot::tapped::acts : page == interface_page::theatre_delete ? menu_spot::tapped::shows : menu_spot::tapped::shows_first};
  for(unsigned int n{first}; n < end; ++n) {
    int const y{places.top + static_cast<int>(n - first) * places.pitch};
    page_canvas::box const area{8, y, panel - 12, y + places.pitch - 4};
    int const halfway{(area.top + area.bottom) / 2};
    auto const &[name, mark, colour]{rows[n]};
    canvas.fill(area, n == chosen ? page_canvas::chosen_paper : page_canvas::paper);
    canvas.outline(area, n == chosen && !on_buttons ? page_canvas::white : page_canvas::line);
    if(n == chosen) canvas.text(12, halfway, "\x10", label, page_canvas::yellow);
    if(!mark.empty()) canvas.text(34, halfway, mark, label, colour, middle);
    canvas.text(named, halfway, name, named + static_cast<int>(name.size()) * canvas.letter(label) > area.right ? small : label, n == chosen ? page_canvas::yellow : page_canvas::white);
    spot(area, n, answer);
  }
  draw_scrolling(canvas, panel - 8, places, first, end, length);
  if(!reading) draw_detail(canvas, {panel, places.top, width - 8, places.foot});
  draw_keys(canvas, picking ? "Arrows and Enter, or click   Left/Right: campaign" : reading ? "Up/Down and Enter, or click, or a chapter's number"
    : page == interface_page::new_theatre ? "Up/Down and Enter, or click   Left/Right: campaign   B: build" : page == interface_page::starting_airfield ? "Up/Down and Enter, or click   I: details" : "Up/Down and Enter, or click", "Esc: back");
}

} // namespace corncob::game
