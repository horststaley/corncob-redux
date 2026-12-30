#include <algorithm>
#include <array>
#include <format>
#include <sstream>
#include <utility>
#include "front_end.h"
#include "game/report_format.h"
#include "maths/integer.h"
#include "graphics/page_canvas.h"
#include "resources/airfield_survey.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"

// The pages between flights, in the main menu's large boxes: the pilots, the worlds, training, the scores and the manual, and
// what is asked on the way. Lists of worlds, pilots and airfields are with the missions', and texts with the briefing's.

namespace corncob::game {

namespace {

using graphics::page_canvas;
using enum page_canvas::size;
using enum page_canvas::align;

int constexpr gap{4};                                                          // Between one box and the next.
std::array<std::string_view, 3> constexpr score_lists{"High scores", "Top careers", "Fastest careers"};

} // anonymous namespace

bool front_end::shows_list() const noexcept {
  /// Of which one is chosen, unless a world's report covers it
  if(!fills_screen(page)) return false;
  switch(page) {
  case interface_page::missions:
  case interface_page::mission:
  case interface_page::new_theatre:
  case interface_page::open_theatre:
  case interface_page::theatre_delete:
  case interface_page::pilots:
  case interface_page::starting_airfield:
    return true;
  case interface_page::theatre_records:
    return !detailed_records;
  case interface_page::documentation:
    return document_chapter == 0;
  default:
    return false;
  }
}
std::string front_end::page_heading() const {
  switch(page) {
  case interface_page::missions:
  case interface_page::mission:
    return "Missions";
  case interface_page::campaigns:
    return "Campaigns";
  case interface_page::demonstrations:
    return "Demonstrations";
  case interface_page::theatres:
    return "Worlds";
  case interface_page::new_theatre:
    return "Open a world";
  case interface_page::open_theatre:
    return "Activate a world";
  case interface_page::theatre_delete:
    return "Delete a world";
  case interface_page::theatre_records:
    return "Your worlds";
  case interface_page::starting_airfield:
    return "Your airfield";
  case interface_page::training:
    return "Training";
  case interface_page::training_counts:
    return "Number of enemies";
  case interface_page::training_wickedness:
    return "Wickedness of enemies";
  case interface_page::roster:
    return "Pilots";
  case interface_page::pilots:
    return pilot_action == roster_action::activate ? "Who flies?" : pilot_action == roster_action::remove ? "Delete a pilot"
      : pilot_action == roster_action::rename ? "Rename a pilot" : "Resurrect a pilot";
  case interface_page::high_score_menu:
    return "Scores";
  case interface_page::score_delete:
    return "Delete a list";
  default:
    return "Manual";
  }
}

// Choices.

std::string front_end::defences(bool const strengths) const {
  /// Training's enemies in one line, no longer than page_choices has room for
  auto each{[&](world::training_defence const &defence){return !strengths ? std::to_string(defence.count) : defence.quality < 0 ? "any" : std::to_string(defence.quality + 1);}};
  return std::format("Missiles {}, vehicles {}, AAA {}", each(training.kla), each(training.vehicles), each(training.aaa));
}
std::vector<front_end::page_choice> front_end::page_choices() const {
  /// The original's, without those that only lead back or tell about its menu, which its letters still give. What each does is
  /// told in 35 letters, as many as half the narrowest page has room for
  if(!fills_screen(page)) return {};
  auto worlds{[](world::theatre_group const of){return std::format("{} worlds", world::theatres(of).size());}};
  auto either{[](bool const on, std::string_view const yes, std::string_view const no){return std::string{on ? yes : no};}};
  switch(page) {
  case interface_page::campaigns:
    return {{0, "\\Earth", worlds(world::theatre_group::earth)}, {1, "\\Other Worlds", worlds(world::theatre_group::other_worlds)}, {2, "\\Practice worlds", worlds(world::theatre_group::practice)},
      {3, "\\Demonstrations", "Recorded flights to watch"}, {4, "World \\Builder", "Build a world of your own"}, {5, "Builder's \\instructions", "How to build one"},
      {6, "\\Hints", "How to play Other Worlds"}, {7, "\\Title animation", "Other Worlds' own"}};
  case interface_page::demonstrations:
    return {{0, "\\1 Basic Mission", {}}, {1, "\\2 Junky Corridor", {}}, {2, "\\3 Vertical Mission", {}}};
  case interface_page::theatres: {
    auto const active{campaign.active_theatre()};
    return {{0, "\\Fly", active && *active < saved_theatres.size() ? saved_theatres[*active].title : "No world is chosen yet"},
      {1, "\\Open a new world", "From the start, beside the others"}, {2, "\\Activate a world", std::format("{} open: choose which you fly in", saved_theatres.size())},
      {3, "\\Delete a world", "Asks first"}, {4, "\\View a world's report", "Kills, scores and what is left"},
      {5, "Invulnerable \\plane", either(combat_invulnerable, "On", "Off")}, {6, "Flight \\model", either(controls.beginner_flight, "Beginner", "Advanced")},
      {7, "Radio \\comments in flight", either(comments_enabled, "On", "Off")}};
  }
  case interface_page::training:
    return {{0, "\\Fly", "Destroy the flying saucer"}, {1, "\\Wickedness of enemies", defences(true)}, {2, "\\Number of enemies", defences(false)},
      {3, "\\Default values", "Undoes every change here"}, {4, "Invulnerable \\plane", either(training.invincible, "On", "Off")}};
  case interface_page::roster:
    return {{0, "\\Create a pilot", "A new career"}, {1, "\\Activate a pilot", "Choose who flies"}, {2, "\\Deactivate the pilot", "The trainee flies, with no career"},
      {3, "De\\lete a pilot", "Asks first"}, {4, "R\\esurrect a pilot", "Brings back the dead and captured"}, {5, "Re\\name a pilot", "The career stays"},
      {6, "\\View records", "Careers and medals"}};
  case interface_page::high_score_menu:
    return {{0, "High \\scores", "The best single missions"}, {1, "Top \\careers", "The highest total scores"}, {2, "\\Fastest careers", "The most points for each mission"}, {3, "\\Delete a list", "Asks first"}};
  case interface_page::score_delete:
    return {{0, "High \\scores", "The best single missions"}, {1, "Top \\careers", "The highest total scores"}, {2, "\\Fastest careers", "The most points for each mission"}};
  default:
    return {};
  }
}
void front_end::step_choices(int const by, bool const round) {
  /// To another of those that show, and at an end on to the other or no further
  auto const choices{page_choices()};
  int const count{static_cast<int>(choices.size())};
  int const at{static_cast<int>(std::ranges::find(choices, selection, &page_choice::index) - choices.begin())};
  selection = choices[static_cast<size_t>(round ? (at + by + count) % count : std::clamp(at + by, 0, count - 1))].index;
}
void front_end::draw_choices(page_canvas &canvas, std::span<page_choice const> const choices) const {
  /// Down one column, or down two if there are more than four
  int const width{page_area().width};
  int const top{heading_height() + 2 * gap};
  int const rows{static_cast<int>(choices.size() > 4 ? (choices.size() + 1) / 2 : choices.size())};
  int const pitch{std::min((page_foot() + gap - top) / rows, 110)};
  int const wide{choices.size() > 4 ? (width - 20) / 2 : width - 16};
  draw_heading(canvas, (heading_height() + gap) / 2, page_heading(), pilot_in_short());
  for(int n{0}; auto const &[index, name, about] : choices) {
    int const left{n < rows ? 8 : width - 8 - wide};
    int const y{top + n % rows * pitch};
    draw_choice(canvas, {left, y, left + wide, y + pitch - gap}, index, name, about);
    ++n;
  }
  draw_keys(canvas, "Click, or arrows and Enter   Letters work too", "Esc: back");
}

// Questions.

std::optional<front_end::page_question> front_end::page_asks() const {
  /// What each asks, and its answers with the keys that give them
  if(!fills_screen(page)) return std::nullopt;
  using enum interface_command;
  auto called{[](pilot_record const &pilot){return std::string{rank_name(pilot.rank())} + " " + pilot.name();}};
  auto const active{campaign.active_theatre()};
  switch(page) {
  case interface_page::pilot_delete: {
    auto const pilot{campaign.pilots()[pilot_index]};
    return page_question{
      .heading{"Delete this pilot?"},
      .lines{called(pilot), std::format("{} mission{} flown, total score {}", pilot.sorties(), pilot.sorties() == 1 ? "" : "s", pilot.career_score()), "The career and the worlds open in it go for good."},
      .buttons{{.words{"Delete"}, .act{accept}, .key{"Enter"}, .ends{true}}, {.words{"Keep the pilot"}, .act{cancel}, .key{"Esc"}}},
    };
  }
  case interface_page::pilot_resurrect:
    return page_question{
      .heading{"Resurrect this pilot?"},
      .lines{called(campaign.pilots()[pilot_index]), "The record will count the resurrection."},
      .buttons{{.words{"Resurrect"}, .act{accept}, .key{"Enter"}, .entered{true}}, {.words{"Not now"}, .act{cancel}, .key{"Esc"}}},
    };
  case interface_page::unavailable_pilot: {
    auto const pilot{campaign.pilots()[pilot_index]};
    auto const condition{pilot.condition(report_time())};
    if(pilot.unavailable()) {
      return page_question{
        .heading{"Can't fly"},
        .lines{called(pilot) + (condition == pilot_condition::captured ? " has been captured by the enemy." : " has been killed in action."), "Do you want to resurrect the pilot?"},
        .buttons{{.words{again_once_alive ? "Resurrect and fly again" : "Resurrect and put on duty"}, .act{'y'}, .key{"Y"}}, {.words{"Not now"}, .act{'n'}, .key{"N"}, .entered{true}}},
      };
    }
    bool const well{condition == pilot_condition::ready};
    return page_question{
      .heading{well ? "No need" : "In the stockade"},
      .lines{well ? called(pilot) + " is not dead or captured." : called(pilot) + " has been confined to the stockade.", well ? "Only the dead and captured can be resurrected." : "Release is scheduled for " + release_date(pilot.suspended_until()) + "."},
      .buttons{{.words{"Go on"}, .act{accept}, .key{"Enter"}, .entered{true}}},
    };
  }
  case interface_page::resurrect_activate:
    return page_question{
      .heading{"Alive again"},
      .lines{"Put " + called(campaign.pilots()[pilot_index]) + " on duty?"},
      .buttons{{.words{"Put on duty"}, .act{'y'}, .key{"Y"}}, {.words{"Not now"}, .act{'n'}, .key{"N"}, .entered{true}}},
    };
  case interface_page::pilot_activate:
    return page_question{
      .heading{"A new pilot"},
      .lines{"Put " + entered_name + " on duty at once?"},
      .buttons{{.words{"Put on duty"}, .act{0u}, .key{"Y"}, .entered{selection == 0}}, {.words{"Only add to the pilots"}, .act{1u}, .key{"N"}, .entered{selection == 1}}},
    };
  case interface_page::completed_theatre: {
    auto const &world{saved_theatres[asked_world]};
    std::vector<std::string> lines{world.title};
    if(world.objectives_remaining == 0) {
      lines.emplace_back("It is finished, and once deleted no longer counts towards Combat Master.");
    } else {
      lines.push_back(std::format("{} objective{} left. What you did there goes for good.", world.objectives_remaining, world.objectives_remaining == 1 ? " is" : "s are"));
    }
    return page_question{
      .heading{"Delete this world?"},
      .lines{std::move(lines)},
      .buttons{{.words{"Delete"}, .act{'y'}, .key{"Y"}, .ends{true}}, {.words{"Keep the world"}, .act{cancel}, .key{"Esc"}, .entered{true}}},
    };
  }
  case interface_page::score_delete_confirmation:
    return page_question{
      .heading{"Delete this list?"},
      .lines{std::string{score_lists[score_list]}, "All its scores go for good."},
      .buttons{{.words{"Delete"}, .act{accept}, .key{"Enter"}, .ends{true}}, {.words{"Keep the list"}, .act{cancel}, .key{"Esc"}}},
    };
  case interface_page::no_objectives:
    return page_question{
      .heading{"Nothing left to destroy"},
      .lines{"No mission objectives are left in " + (prepared_launch ? mission_name(prepared_launch->theatre, prepared_world && world::multiple_airfields(*prepared_world) ? std::optional{starting_airfield} : std::nullopt) : "this world") + "."},
      .buttons{{.words{"Fly anyway"}, .act{accept}, .key{"Enter"}, .entered{true}}, {.words{"Don't fly"}, .act{cancel}, .key{"Esc"}}},
    };
  case interface_page::no_aircraft: {
    unsigned int const reserves{active && *active < saved_theatres.size() ? saved_theatres[*active].stored_aircraft : 0};
    page_question asked{.heading{"No planes here"}, .lines{std::format("No planes are left at {}.", world::airfield_names[prepared_world && world::multiple_airfields(*prepared_world) ? starting_airfield : world::central_airfield])}, .buttons{}};
    if(reserves != 0) {
      asked.lines.push_back(std::format("{} plane{} in storage.", reserves, reserves == 1 ? " is" : "s are"));
      asked.buttons.push_back({.words{"Take a plane from storage"}, .act{'p'}, .key{"P"}});
    }
    asked.buttons.push_back({.words{"Go on without a plane"}, .act{accept}, .key{"Enter"}, .entered{true}});
    if(prepared_world && world::multiple_airfields(*prepared_world)) asked.buttons.push_back({.words{"Another airfield"}, .act{' '}, .key{"Space"}});
    asked.buttons.push_back({.words{"Don't fly"}, .act{cancel}, .key{"Esc"}});
    return asked;
  }
  case interface_page::mission_briefing: {
    auto sites{[](world::training_defence const &defence, std::string_view const kind){
      return std::format("{} {} site{}, {}", defence.count, kind, defence.count == 1 ? "" : "s", defence.quality < 0 ? "of any strength" : "of strength " + std::to_string(defence.quality + 1));
    }};
    return page_question{
      .heading{"Training mission"},
      .lines{"Destroy the flying saucer, and as many fuel dumps and ground sites as you can.", "Expect " + sites(training.kla, "missile") + ",", sites(training.aaa, "AAA") + ",", "and " + sites(training.vehicles, "vehicle") + ".", "Training is much harder than the combat missions."},
      .buttons{{.words{"Fly"}, .act{accept}, .key{"Enter"}, .entered{true}}, {.words{"Don't fly"}, .act{cancel}, .key{"Esc"}}},
    };
  }
  default:
    return std::nullopt;
  }
}
void front_end::draw_button(page_canvas &canvas, page_canvas::box const &area, page_button const &button) const {
  /// A box with words alone, and at its end the key that does the same, for whoever has it. It is dimmed while no tap on it counts
  int const halfway{(area.top + area.bottom) / 2};
  bool const waits{!end_ready && ends_for_good(button.act)};
  canvas.card(area, button.entered && !waits);
  canvas.text((area.left + area.right) / 2, halfway, button.words, label, waits ? page_canvas::line : button.entered ? page_canvas::yellow : page_canvas::white, middle);
  if(!on_phone()) canvas.text(area.right - 12, halfway, button.key, small, waits ? page_canvas::line : page_canvas::grey, right);
  spot(area, button.act, button.ends ? menu_spot::tapped::acts_if_brief : menu_spot::tapped::acts);
}
void front_end::draw_question(page_canvas &canvas, page_question const &asked) const {
  /// The answers one over another. What can't be undone is small and in the middle, away from both thumbs
  int const width{page_area().width};
  auto const letters{roomy() ? label : small};
  int const line_height{roomy() ? 26 : 18};
  draw_heading(canvas, (heading_height() + gap) / 2, asked.heading, {});
  int y{heading_height() + 14 + line_height / 2};
  for(auto const &line : asked.lines) {
    for(auto const &part : wrapped(line, static_cast<size_t>((width - 32) / canvas.letter(letters)))) {
      canvas.text(16, y, part, letters, &line == &asked.lines.front() ? page_canvas::yellow : page_canvas::white);
      y += line_height;
    }
  }
  int const top{y + 4};
  int const foot{page_foot()};
  if(asked.buttons.front().ends) {
    int const height{std::max(page_screen.tall(46, 28), (foot - top - 2 * gap) * 30 / 100)};
    draw_button(canvas, {width * 3 / 10, top, width * 7 / 10, top + height}, asked.buttons.front());
    draw_button(canvas, {8, top + height + 2 * gap, width - 8, foot}, asked.buttons.back());
  } else {
    int const count{static_cast<int>(asked.buttons.size())};
    int const pitch{std::min((foot + gap - top) / count, 110)};
    int const first{foot + gap - count * pitch};
    for(int n{0}; auto const &button : asked.buttons) {
      draw_button(canvas, {8, first + n * pitch, width - 8, first + (n + 1) * pitch - gap}, button);
      ++n;
    }
  }
  draw_keys(canvas, "Click, or press the key beside an answer", "");
}

// Training's enemies.

bool front_end::shows_steps() const noexcept {
  return fills_screen(page) && (page == interface_page::training_counts || page == interface_page::training_wickedness);
}
world::training_defence &front_end::chosen_defence() noexcept {
  return selection == 0 ? training.kla : selection == 1 ? training.vehicles : training.aaa;
}
void front_end::step_training(int const by) {
  /// The counts go by ones, then by twos and fives, up to the most the original takes
  auto &defence{chosen_defence()};
  if(page == interface_page::training_wickedness) {
    defence.quality = std::clamp(defence.quality + by, -1, 7);
  } else {
    std::array<unsigned int, 14> constexpr counts{0, 1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 18, 21, world::training_defence::maximum_menu_count};
    if(by > 0) {
      if(auto const more{std::ranges::upper_bound(counts, defence.count)}; more != counts.end()) defence.count = *more;
    } else if(auto const found{std::ranges::lower_bound(counts, defence.count)}; found != counts.begin()) {
      defence.count = *std::prev(found);
    }
  }
  campaign.training_settings(training);
}
void front_end::draw_steps(page_canvas &canvas, page_canvas::box const &area, unsigned int const index, std::string_view const name, std::string_view const about, std::string_view const value, std::string_view const note) const {
  /// A row with a value between what steps it down and up
  int const halfway{(area.top + area.bottom) / 2};
  bool const chosen{index == selection};
  auto const colour{chosen ? page_canvas::yellow : page_canvas::white};
  // Two lines in a row, closer in a mouse's.
  int const upper{halfway - (page_screen.thumb > 0 ? 11 : 7)};
  int const lower{halfway + (page_screen.thumb > 0 ? 13 : 8)};
  canvas.card(area, chosen);
  canvas.text(20, upper, name, label, colour);
  canvas.text(20, lower, about, small, page_canvas::cyan);
  // Each step answers for the row's whole height, and all of its end of the row.
  int const wide{std::max(48, page_screen.thumb - 8)};
  int const more{area.right - 6 - wide};
  int const less{more - 104 - wide};
  for(auto const &[x, sign] : {std::pair{less, "\x11"}, {more, "\x10"}}) {
    canvas.outline({x, area.top + 6, x + wide, area.bottom - 6}, page_canvas::line);
    canvas.text(x + wide / 2, halfway, sign, label, page_canvas::yellow, middle);
  }
  int const centre{(less + wide + more) / 2};
  canvas.text(centre, note.empty() ? halfway : upper, value, static_cast<int>(value.size()) * canvas.letter(label) > more - less - wide ? small : label, colour, middle);
  if(!note.empty()) canvas.text(centre, lower, note, small, page_canvas::grey, middle);
  spot({area.left, area.top, less - 4, area.bottom}, index);
  spot({less - 4, area.top, less + wide + 4, area.bottom}, menu_step{.choice{index}, .by{-1}});
  spot({more - 4, area.top, area.right, area.bottom}, menu_step{.choice{index}, .by{1}});
}
void front_end::draw_training(page_canvas &canvas) const {
  bool const strengths{page == interface_page::training_wickedness};
  draw_heading(canvas, (heading_height() + gap) / 2, page_heading(), campaign.active_pilot() ? "Saved as you change them" : "Not kept without a pilot");
  int const top{heading_height() + 2 * gap};
  int const pitch{std::min((page_foot() + gap - top) / 3, 96)};
  std::array<std::string_view, 3> constexpr kinds{"Missile sites", "Ground vehicle sites", "AAA sites"};
  for(unsigned int n{0}; n != kinds.size(); ++n) {
    auto const &defence{n == 0 ? training.kla : n == 1 ? training.vehicles : training.aaa};
    int const y{top + static_cast<int>(n) * pitch};
    auto const value{!strengths ? std::to_string(defence.count) : defence.quality < 0 ? "Random" : std::to_string(defence.quality + 1)};
    draw_steps(canvas, {8, y, page_area().width - 8, y + pitch - gap}, n, kinds[n], strengths ? "From 1, the weakest, to 8, or random" : "Up to 25", value, {});
  }
  draw_keys(canvas, "Up/Down: which   Left/Right: change it", "Esc: back");
}

// Pages with a shape of their own.

std::vector<std::string> front_end::chapters() const {
  /// By the manual's own table of contents, whose lines begin with a number and a parenthesis
  auto const text{document_text("corncob.doc")};
  std::istringstream input{std::string{text.substr(0, text.find('\f'))}};
  std::vector<std::string> names;
  for(std::string line; std::getline(input, line);) {
    auto const digit{line.find_first_not_of(' ')};
    auto const close{line.find(')')};
    if(digit == std::string::npos || digit > 2 || line[digit] < '0' || line[digit] > '9' || close == std::string::npos || close > 4) continue;
    auto name{line.substr(line.find_first_not_of(' ', close + 1))};
    name.erase(name.find_last_not_of(" \r") + 1);
    names.push_back(std::move(name));
  }
  return names;
}
bool front_end::take_typing() noexcept {
  return std::exchange(wants_typing, false);
}
void front_end::draw_naming(page_canvas &canvas) const {
  /// The name over what a keyboard on the screen leaves free
  int const width{page_area().width};
  draw_heading(canvas, (heading_height() + gap) / 2, renaming ? "A new name" : "A new pilot", renaming ? "for " + campaign.pilots()[pilot_index].name() : std::string{});
  int const top{heading_height() + 2 * gap};
  int const foot{top + page_screen.tall(46, 36)};
  int const done{width - 8 - 90};
  page_canvas::box const field{8, top, done - gap, foot};
  canvas.fill(field, page_canvas::chosen_paper);
  canvas.outline(field, page_canvas::white);
  canvas.text(20, (top + foot) / 2, entered_name + "_", page_canvas::size::title, page_canvas::yellow);
  spot(field, interface_command::any_key);
  draw_button(canvas, {done, top, width - 8, foot}, {.words{"OK"}, .act{interface_command::accept}, .key{}, .entered{true}});
  canvas.text(16, foot + 20, "Up to 20 letters.", small, page_canvas::cyan);
  draw_keys(canvas, "Type the name   Enter: go on", "Esc: back");
}
void front_end::draw_records(page_canvas &canvas) const {
  /// A pilot's career, or a world's report: with the medals, or beside the pilot's records
  bool const of_world{page == interface_page::theatre_records};
  auto const &record{of_world ? saved_theatres[selection].pilot : campaign.pilots()[pilot_index]};
  draw_heading(canvas, (heading_height() + gap) / 2, of_world ? saved_theatres[selection].title : std::string{rank_abbreviation(record.rank())} + " " + record.name(), {});
  int const width{page_area().width};
  int const top{page_foot() - page_screen.tall(46, 28)};
  std::vector<page_button> buttons;
  bool const several{of_world ? saved_theatres.size() > 1 : campaign.pilots().size() > 1};
  if(several) buttons.push_back({.words{"Previous"}, .act{interface_command::up}, .key{"Up"}});
  if(!of_world) buttons.push_back({.words{detailed_records ? "Medals" : "Records"}, .act{interface_command::details}, .key{"Ins"}});
  if(several) buttons.push_back({.words{"Next"}, .act{interface_command::down}, .key{"Down"}});
  int const count{static_cast<int>(buttons.size())};
  for(int n{0}; auto const &button : buttons) {
    int const wide{(width - 16 + gap) / count};
    draw_button(canvas, {8 + n * wide, top, n + 1 == count ? width - 8 : 8 + (n + 1) * wide - gap, page_foot()}, button);
    ++n;
  }
  int const foot{count == 0 ? page_foot() : top - gap};
  if(detailed_records) {
    int const left{of_world ? saved_theatres[selection].objectives_remaining : 0};
    auto const status{!of_world ? status_of(&record) : left == 0 ? "Finished" : std::format("{} objective{} left", left, left == 1 ? "" : "s")};
    draw_counts(canvas, record.last_sortie(), record, nullptr, "Last flight", draw_standing(canvas, status, record), foot);
  }
  else draw_career(canvas, &record, "Last flight", foot);
  draw_keys(canvas, "", "Esc: back");
}
void front_end::draw_scores(page_canvas &canvas) const {
  int const width{page_area().width};
  draw_heading(canvas, 20, score_lists[score_list], {});
  int const foot{draw_going_on(canvas, "Back to the scores") - gap};
  auto const &tables{campaign.high_scores()};
  bool const missions{score_list == 0};
  int const heads{48};
  auto head{[&](int const x, std::string_view const words, page_canvas::align const side = right){canvas.text(x, heads, words, small, page_canvas::cyan, side);}};
  int const points{width * 43 / 100};
  int const flown{width * 57 / 100};
  int const raised{width * 69 / 100};
  // As far apart as five digits, in the page's letters.
  int const apart{roomy() ? 72 : 52};
  int const other{width - 16};
  int const primary{other - apart};
  int const goals{primary - std::max(apart, 64)};
  head(16, "Pilot", left);
  head(points, missions ? "Score" : "Total score");
  if(missions) {
    head(points + 16, "World", left);
  } else {
    head(flown, "Missions");
    head(raised, "Revived");
  }
  if(score_list == 2) {
    head(width - 16, "Per mission");
  } else {
    head(goals, "Goals");
    head(primary, "Primary");
    head(other, "Other");
  }
  int const pitch{std::min((foot - heads - 12 - 18) / 10, 40)};
  bool gone{false};
  int count{0};
  auto const letters{roomy() ? label : small};
  // A name too long beside its numbers is in small ones, and so is a number too long for its column.
  auto fitting{[&](std::string_view const words, int const room){return static_cast<int>(words.size()) * canvas.letter(letters) <= room ? letters : small;}};
  auto line{[&](score_name const &whose, bool const retired, int const score, sortie_statistics const &result){
    int const y{heads + 12 + count * pitch};
    int const halfway{y + pitch / 2};
    if(count % 2 == 0) canvas.fill({8, y, width - 8, y + pitch}, page_canvas::chosen_paper);
    ++count;
    gone = gone || retired;
    auto const name{score_text(whose) + (retired ? "*" : "")};
    auto const scored{std::to_string(score)};
    canvas.text(16, halfway, name, fitting(name, points - 32 - static_cast<int>(scored.size()) * canvas.letter(letters)), page_canvas::white);
    canvas.text(points, halfway, scored, letters, page_canvas::yellow, right);
    if(score_list != 2) {
      for(auto const &[x, kills] : {std::pair{goals, static_cast<int>(maths::word(result.objectives_completed))}, {primary, primary_kills(result)}, {other, other_kills(result)}}) {
        auto const number{std::to_string(kills)};
        canvas.text(x, halfway, number, fitting(number, apart - 6), page_canvas::white, right);
      }
    }
    return halfway;
  }};
  if(missions) {
    for(auto const &entry : tables.best_missions()) {
      if(score_text(entry.name).empty()) break;
      int const halfway{line(entry.name, entry.retired != 0, entry.points, entry.statistics)};
      auto const world{score_text(entry.theatre)};
      int const number{static_cast<int>(std::to_string(maths::word(entry.statistics.objectives_completed)).size()) * canvas.letter(letters)};
      int const room{goals - number - 8 - points - 16};
      canvas.text(points + 16, halfway, world.substr(0, static_cast<size_t>(room / canvas.letter(small))), fitting(world, room), page_canvas::white);
    }
  } else {
    for(auto const &entry : score_list == 1 ? tables.best_careers() : tables.fastest_careers()) {
      if(score_text(entry.name).empty()) break;
      int const halfway{line(entry.name, entry.retired != 0, entry.points, entry.statistics)};
      canvas.text(flown, halfway, std::to_string(maths::word(entry.sorties)), letters, page_canvas::white, right);
      canvas.text(raised, halfway, std::to_string(maths::word(entry.resurrections)), letters, page_canvas::white, right);
      if(score_list == 2) canvas.text(width - 16, halfway, std::to_string(maths::word(entry.sorties) == 0 ? 0 : entry.points / maths::word(entry.sorties)), letters, page_canvas::white, right);
    }
  }
  if(count == 0) canvas.text(16, heads + 28, "Nobody yet", small, page_canvas::grey);
  if(gone) canvas.text(16, foot - 8, "* This pilot has been deleted since.", small, page_canvas::grey);
}
void front_end::render_between(render::framebuffer &target) const {
  if(scrolls_text()) {
    render_text(target);
    return;
  }
  if(shows_list()) {
    render_list(target);
    return;
  }
  page_canvas canvas{target, menu_font, page_area(), &said};
  if(auto const choices{page_choices()}; !choices.empty()) draw_choices(canvas, choices);
  else if(auto const asked{page_asks()}) draw_question(canvas, *asked);
  else if(shows_steps()) draw_training(canvas);
  else if(page == interface_page::pilot_name) draw_naming(canvas);
  else if(page == interface_page::high_scores) draw_scores(canvas);
  else draw_records(canvas);
}

} // namespace corncob::game
