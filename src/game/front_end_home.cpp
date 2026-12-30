#include <algorithm>
#include <array>
#include <format>
#include <sstream>
#include <utility>
#include "front_end.h"
#include "game/menu_pointer.h"
#include "game/report_format.h"
#include "world/airfields.h"
#include "world/theatre_catalog.h"

namespace corncob::game {

namespace {

using graphics::page_canvas;
using enum page_canvas::size;
using enum page_canvas::align;

int constexpr gap{4};                                                          // Between one box and the next.

// The rest of the game, as it stands down one column and then the other.
std::array<std::string_view, 12> constexpr more_names{
  "High \\Scores", "\\Campaigns", "\\Demonstrations", "World \\Builder", "\\Title animation", "\\Registration",
  "\\Manual", "Manuals as \\PDF", "B\\uilder's manual", "\\Hints", "Original menus' \\Info", "E\\xit game",
};

// An option by its row in the original menus' list, or after that list's end.
struct option_row {
  unsigned int id;
  option_group group;
  std::string_view name;
  std::string_view about;
};
unsigned int constexpr music_switch{34};
unsigned int constexpr classic_switch{23};
std::array<option_row, 34> constexpr option_rows{{
  {0, option_group::controls, "Keys and buttons", "What each key and mouse button does."},
  {1, option_group::controls, "Flight input", "A joystick or controller, or the keyboard alone."},
  {7, option_group::controls, "Mouse sensitivity", "How far the mouse turns the view."},
  {8, option_group::controls, "Invert mouse look", "Pushing the mouse forward looks down."},
  {31, option_group::graphics, "Renderer", "GPU for the modern looks, CPU for 1992."},
  {26, option_group::graphics, "Smooth edges", "Softens jagged edges."},
  {27, option_group::graphics, "Haze and sky", "Fades far things into the air."},
  {28, option_group::graphics, "Sun lighting", "Lights each face by the sun."},
  {17, option_group::graphics, "Clouds", "Drifting clouds overhead."},
  {30, option_group::graphics, "Aircraft shadows", "Your shadow shows your height."},
  {25, option_group::graphics, "Glow around lights", "Explosions, flames and lights glow."},
  {6, option_group::graphics, "Resolution", "How finely the view is drawn."},
  {13, option_group::graphics, "Fullscreen", "Alt+Enter changes it too."},
  {3, option_group::graphics, "Field of view", "How much shows to each side."},
  {4, option_group::graphics, "Draw distance", "How far away things still show."},
  {15, option_group::graphics, "Building shadows", "Towers and radars cast shadows too."},
  {29, option_group::graphics, "Runway detail", "Joints, stripes and edge lines on runways."},
  {24, option_group::graphics, "Living people", "The ground crew walk, turn and wave."},
  {16, option_group::graphics, "Sharp instruments", "Gauges drawn as finely as the view."},
  {18, option_group::graphics, "Time-of-day skies", "Sunrise, sunset, and stars by night."},
  {19, option_group::graphics, "Propellers and vapour", "A blurred propeller, and vapour in hard turns."},
  {20, option_group::graphics, "Dust and smoke", "Dust from wheels, smoke from damage."},
  {21, option_group::graphics, "Ground texture", "Sand, grass and earth instead of flat colour."},
  {32, option_group::graphics, "Replacement models", "More detailed aircraft and buildings."},
  {5, option_group::graphics, "Ground detail", "How many dots and lines show your speed."},
  {9, option_group::graphics, "Ground detail range", "How far those dots and lines reach."},
  {music_switch, option_group::sound, "Music", "The menus' music."},
  {11, option_group::sound, "Music volume", "How loud the music is."},
  {12, option_group::sound, "Effects volume", "How loud engines, guns and explosions are."},
  {2, option_group::game, "Flight model", "Beginner is easier to fly."},
  {14, option_group::game, "Sustained gunfire", "Guns keep their full rate while held."},
  {10, option_group::game, "Gunsight size", "How large the gunsight is."},
  {22, option_group::game, "Third-person HUD", "Speed, height and a mirror in outside views."},
  {classic_switch, option_group::game, "Classic menus", "The original menus, as they were."},
}};

std::optional<look_id> look_of(unsigned int const option) {
  /// The modern look an option turns on and off, if it is one
  switch(option) {
  case 15:
    return look_id::building_shadows;
  case 16:
    return look_id::sharp_instruments;
  case 17:
    return look_id::clouds;
  case 18:
    return look_id::time_of_day_skies;
  case 19:
    return look_id::prop_vapour;
  case 20:
    return look_id::dust_smoke;
  case 21:
    return look_id::ground_texture;
  case 24:
    return look_id::living_people;
  case 25:
    return look_id::glow;
  case 26:
    return look_id::smooth_edges;
  case 27:
    return look_id::haze;
  case 28:
    return look_id::sun_lighting;
  case 29:
    return look_id::runway_detail;
  case 30:
    return look_id::aircraft_shadows;
  case 32:
    return look_id::replacement_models;
  default:
    return std::nullopt;
  }
}
bool needs_gpu(unsigned int const option) {
  return (option >= 17 && option <= 21) || option == 32;
}

} // anonymous namespace

void front_end::use_screen(graphics::menu_screen const &filled) {
  /// A phone that unfolds shows more rows, so a list is placed anew, and nothing drawn before can be tapped. A finger held
  /// meanwhile is over another place, on the original pages too, and is dropped
  if(filled == page_screen) return;
  page_screen = filled;
  ++acted;
  if(!fills_screen()) return;
  if(grouped_options()) selection = std::min(selection, choice_count() - 1);   // A phone has fewer options.
  list_top.reset();
  fit_text();
}
bool front_end::on_phone() const noexcept {
  return page_screen.thumb > 0;
}
bool front_end::at_home() const noexcept {
  return page == interface_page::menu && !session_running && fills_screen(page);
}
bool front_end::paused() const noexcept {
  return page == interface_page::menu && session_running && fills_screen(page);
}
bool front_end::grouped_options() const noexcept {
  return page == interface_page::control_setup && fills_screen(page);
}
bool front_end::fills_screen(interface_page const which) const noexcept {
  /// The pages that aren't the original's
  switch(which) {
  case interface_page::missions:
  case interface_page::mission:
  case interface_page::more:
  case interface_page::leaving:
    return true;
  // Pictures, a message over the flight's last one, a prompt that only the original menus have, and a notice, which looks like
  // the page it is raised from.
  case interface_page::title:
  case interface_page::story:
  case interface_page::ending:
  case interface_page::outcome:
  case interface_page::radio:
  case interface_page::boss:
  case interface_page::help:
  case interface_page::flight:
  case interface_page::training_value:
  case interface_page::notice:
    return false;
  default:
    return !settings.classic_menus;
  }
}
bool front_end::fills_screen() const noexcept {
  /// A notice looks like the page it is raised from
  return fills_screen(page == interface_page::notice ? notice_before : page);
}
render::video_size front_end::page_size() const noexcept {
  return fills_screen() ? render::video_size{static_cast<unsigned int>(page_screen.across), static_cast<unsigned int>(page_screen.down)} : menu_size;
}
graphics::menu_screen front_end::page_area() const noexcept {
  /// The main menu's page, a paused flight's too, leaves the buttons that change a setting their place
  auto area{page_screen};
  if(page == interface_page::menu) {
    area.left += area.aside;
    area.width -= area.aside;
    area.height -= area.below;
  }
  return area;
}
bool front_end::shows_back() const noexcept {
  /// A finger's way back stands in the heading; keys and a mouse have one at the foot. Questions have it among their answers,
  /// and reports under them
  if(!on_phone() || !fills_screen(page)) return false;
  switch(page) {
  case interface_page::more:
  case interface_page::control_setup:
  case interface_page::bindings:
  case interface_page::briefing:
  case interface_page::campaigns:
  case interface_page::demonstrations:
  case interface_page::theatres:
  case interface_page::theatre_records:
  case interface_page::training:
  case interface_page::training_counts:
  case interface_page::training_wickedness:
  case interface_page::roster:
  case interface_page::pilot_name:
  case interface_page::records:
  case interface_page::medals:
  case interface_page::high_score_menu:
  case interface_page::score_delete:
    return true;
  default:
    return shows_list() || reads_document();
  }
}
int front_end::heading_height() const noexcept {
  return shows_back() ? std::max(36, page_screen.thumb + 2 * gap) : 36;
}
int front_end::page_foot() const noexcept {
  /// A mouse's page keeps a line at its foot for the keys
  return page_area().height - (page_screen.thumb > 0 ? gap : 26);
}
front_end::page_list front_end::lay_out_list() const noexcept {
  /// As many rows as fit, and some of what is left over the heading. Only some have tabs
  bool const tabbed{grouped_options() || page == interface_page::missions || page == interface_page::mission || page == interface_page::new_theatre};
  int const tab{tabbed ? page_screen.tall(46, 20) : 0};
  int const row{(grouped_options() ? page_screen.tall(54, 31) : page_screen.tall(43, 22)) + gap};
  int const heading{heading_height()};
  int const room{page_foot() + gap - (heading + tab + gap)};
  int const rows{std::max(1, room / row)};
  int const over{std::clamp((room - rows * row) / 2, 0, 12)};
  int const pitch{(room - over) / rows};
  int const top{heading + over + tab + gap};
  return {.tabs{heading + over}, .tabs_foot{top - gap}, .top{top}, .pitch{pitch}, .rows{rows}, .foot{top + rows * pitch - gap}};
}
double front_end::drag_row() const {
  if(scrolls_text()) return lay_out_text().pitch;
  if(page == interface_page::bindings && fills_screen(page)) return lay_out_keys().pitch;
  return shows_list() || grouped_options() ? lay_out_list().pitch : menu_pointer::row_height;
}

void front_end::spot(page_canvas::box const &area, decltype(menu_spot::act) const act, menu_spot::tapped const answer) const {
  auto const place{page_area()};
  spots.push_back({.left{place.left + area.left}, .top{place.top + area.top}, .right{place.left + area.right}, .bottom{place.top + area.bottom}, .act{act}, .answer{answer}});
}
void front_end::draw_heading(page_canvas &canvas, int const middle, std::string_view const heading, std::string_view const aside) const {
  shown_name = heading;
  // Within the frame, where the page has one.
  int const inset{page == interface_page::menu || page == interface_page::quit_confirmation ? 18 : 10};
  int left{inset};
  if(shows_back()) {
    page_canvas::box const back{8, gap, 104, heading_height() - gap};
    canvas.card(back, false);
    canvas.text((back.left + back.right) / 2, (back.top + back.bottom) / 2, "\x11 Back", label, page_canvas::yellow, page_canvas::align::middle);
    spot(back, interface_command::cancel);
    left = back.right + 12;
  }
  canvas.text(left, middle, heading, page_canvas::size::title, page_canvas::white);
  // What stands beside it can be missed where there is no room.
  int const ends{left + static_cast<int>(heading.size()) * canvas.letter(page_canvas::size::title)};
  int const edge{page_area().width - inset};
  if(ends + 8 + static_cast<int>(aside.size()) * canvas.letter(small) <= edge) canvas.text(edge, middle, aside, small, page_canvas::cyan, right);
}
void front_end::draw_choice(page_canvas &canvas, page_canvas::box const &area, unsigned int const index, std::string_view const name, std::string_view const about, bool const first, menu_spot::tapped const answer) const {
  /// A box to choose, with a line on what it does; the first of its page is marked by an arrow, in larger letters. It is dimmed
  /// while no tap on it counts
  bool const waits{!end_ready && ends_for_good(index)};
  canvas.card(area, selection == index && !waits);
  int const inset{first ? 60 : 14};
  int const halfway{(area.top + area.bottom) / 2};
  canvas.lettered(area.left + inset, about.empty() ? halfway : halfway - (first ? 14 : 11), name, first ? page_canvas::size::title : label, waits ? page_canvas::line : selection == index ? page_canvas::yellow : page_canvas::white);
  canvas.text(area.left + inset, halfway + (first ? 16 : 13), about.substr(0, static_cast<size_t>((area.right - area.left - inset - 6) / canvas.letter(small))), small, page_canvas::cyan);
  if(first) canvas.arrow(area.left + 12, halfway, page_canvas::yellow);
  spot(area, index, answer);
}
std::array<page_canvas::box, 5> front_end::lay_out_boxes(int const top, int const foot, int const apart) const noexcept {
  /// One box over two rows of two
  int const width{page_area().width};
  int const again{(foot - top - 2 * apart) * 36 / 100};
  int const others{(foot - top - 2 * apart - again) / 2};
  int const half{(width - 32) / 2};
  int const second{top + again + apart};
  int const third{second + others + apart};
  return {{{12, top, width - 12, top + again}, {12, second, 12 + half, second + others}, {width - 12 - half, second, width - 12, second + others},
    {12, third, 12 + half, third + others}, {width - 12 - half, third, width - 12, third + others}}};
}
void front_end::draw_frame(page_canvas &canvas, int const foot) const {
  int const width{page_area().width};
  canvas.outline({2, 2, width - 2, foot + 8}, page_canvas::yellow);
  canvas.outline({5, 5, width - 5, foot + 5}, page_canvas::yellow);
}
void front_end::draw_tabs(page_canvas &canvas, page_list const &places, std::span<std::string_view const> const names, std::string_view const letters, unsigned int const chosen) const {
  int const wide{(page_area().width - 12) / static_cast<int>(names.size())};
  for(unsigned int n{0}; n != names.size(); ++n) {
    int const at{8 + static_cast<int>(n) * wide};
    page_canvas::box const area{at, places.tabs, at + wide - gap, places.tabs_foot};
    canvas.fill(area, n == chosen ? page_canvas::grey : page_canvas::paper);
    canvas.outline(area, page_canvas::yellow);
    canvas.text((area.left + area.right) / 2, (area.top + area.bottom) / 2, names[n], label, n == chosen ? page_canvas::paper : page_canvas::yellow, middle);
    spot(area, letters[n]);
  }
}
void front_end::draw_scrolling(page_canvas &canvas, int const x, page_list const &places, unsigned int const first, unsigned int const end, unsigned int const length) const {
  /// How much of a list shows, and where in it, unless all does
  if(end - first >= length) return;
  int const height{places.foot - places.top};
  auto down{[&](unsigned int const row){return places.top + height * static_cast<int>(row) / static_cast<int>(length);}};
  canvas.fill({x, places.top, x + 4, places.foot}, page_canvas::line);
  canvas.fill({x, down(first), x + 4, down(end)}, page_canvas::yellow);
}
void front_end::draw_keys(page_canvas &canvas, std::string_view const keys, std::string_view const escape) const {
  /// What the keys do, for whoever has them, and the way back for a mouse too
  if(page_screen.thumb > 0) return;
  int const top{page_foot()};
  int const halfway{(top + page_screen.height) / 2};
  canvas.text(12, halfway, keys, small, page_canvas::grey);
  canvas.text(628, halfway, escape, small, page_canvas::grey, right);          // A window's page is always 640 wide.
  if(!escape.empty()) spot({628 - static_cast<int>(escape.size()) * canvas.letter(small), top, 632, page_screen.height}, interface_command::cancel);
}
std::string front_end::pilot_in_short() const {
  auto const *const pilot{campaign.active_pilot()};
  return pilot ? std::string{rank_abbreviation(pilot->rank())} + " " + pilot->name() : "2nd Lt. trainee";
}

std::string front_end::mission_name(std::string_view const theatre, std::optional<unsigned int> const airfield) const {
  /// A world by its title, and the airfield flown from if it is known
  auto const worlds{world::theatres(world::group_for(theatre))};
  std::string name{std::ranges::find(worlds, theatre, &world::theatre_definition::name)->title};
  if(airfield) name += ", " + std::string{world::airfield_names.at(*airfield)};
  return name;
}

void front_end::render_home(render::framebuffer &target) const {
  /// The main menu: the last mission again in one press, and everything else a page away
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const foot{page_foot() - 8};
  draw_frame(canvas, foot);
  draw_heading(canvas, 25, "Corncob 3D", pilot_in_short());
  auto const last{mission_to_repeat()};
  std::string mission{"Choose a mission first."};
  if(last && last->training()) {
    mission = "Training mission";
  } else if(last) {
    mission = mission_name(last->theatre, last->airfield);
  }
  auto const boxes{lay_out_boxes(44, foot, 8)};
  draw_choice(canvas, boxes[0], 0, last ? "\\Fly again" : "\\Fly", mission, true);
  auto const worlds{world::theatres(world::theatre_group::earth).size() + world::theatres(world::theatre_group::other_worlds).size() + world::theatres(world::theatre_group::practice).size()};
  std::array<std::pair<std::string_view, std::string>, 4> const pages{{
    {"\\Missions", std::format("3 campaigns, {} worlds", worlds)},
    {"\\Pilots", "Careers and records"},
    {"\\Options", "Controls, graphics, sound"},
    {"Mo\\re", "Scores, manual, builder"},
  }};
  for(unsigned int n{0}; n != pages.size(); ++n) draw_choice(canvas, boxes[n + 1], n + 1, pages[n].first, pages[n].second);
  draw_keys(canvas, "Click, or arrows and Enter   Letters work too", "Esc: exit");
}
std::string front_end::flight_name() const {
  if(!flown) return {};
  if(flown->two_players) return "Two players";
  if(!flown->recording.empty()) return "Demonstration";
  if(flown->editing) return "World Builder";
  return flown->training ? "Training mission" : world::known_theatre(flown->theatre) ? mission_name(flown->theatre, std::nullopt) : std::string{};
}
bool front_end::unscored() const noexcept {
  /// A world being built, a game for two and a demonstration keep no score
  return flown && (flown->editing || flown->two_players || !flown->recording.empty());
}
void front_end::render_paused(render::framebuffer &target) const {
  /// Back to the flight first and largest. Ending it stands between the thumbs, where neither rests, and asks before it does
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const foot{page_foot() - 8};
  int const width{page_area().width};
  draw_frame(canvas, foot);
  draw_heading(canvas, 25, "Paused", flight_name());
  auto const boxes{lay_out_boxes(44, foot, 8)};
  draw_choice(canvas, boxes[0], 0, "\\Resume", flight_aim, true);
  draw_choice(canvas, boxes[1], 1, "\\Options", "Controls, graphics, sound");
  draw_choice(canvas, boxes[2], 2, "\\Controls and help", on_phone() ? "What each button does" : "What each key does");
  draw_choice(canvas, {width * 3 / 10, boxes[3].top, width * 7 / 10, boxes[3].bottom}, 3, "\\End sortie", "Asks first", false, menu_spot::tapped::acts_if_brief);
  draw_keys(canvas, "Click, or arrows and Enter   Letters work too", "Esc: resume");
}
void front_end::render_ending_sortie(render::framebuffer &target) const {
  /// The way back covers where ending it stood on the paused menu, so that no second tap there ends it
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  int const foot{page_foot() - 8};
  draw_frame(canvas, foot);
  draw_heading(canvas, 25, "End this sortie?", flight_name());
  std::string_view const kept{flown && flown->editing ? "The world is saved as you have built it." : !flown || unscored() || flown->training ? "" : "What you destroyed stays destroyed."};
  canvas.text(18, 54, std::format("The flight ends here at once. {}", kept), small, page_canvas::white);
  canvas.text(18, 72, unscored() ? "No score is kept." : ending_score, small, page_canvas::white);
  int const top{86};
  int const height{std::max(page_screen.thumb, (foot - top - 8) * 30 / 100)};
  draw_choice(canvas, {width * 3 / 10, top, width * 7 / 10, top + height}, 0, "\\End sortie", {}, false, menu_spot::tapped::acts_if_brief);
  draw_choice(canvas, {12, top + height + 8, width - 12, foot}, 1, "\\Keep flying", flight_aim, true);
  draw_keys(canvas, "Arrows and Enter, or a letter", "Esc: keep flying");
}
unsigned int front_end::more_rows() const noexcept {
  /// Two columns, or three where two would leave a finger too little, as on an iPhone with Display Zoom
  int const room{page_foot() - heading_height()};
  return room / static_cast<int>(more_choices / 2) < page_screen.thumb + gap ? more_choices / 3 : more_choices / 2;
}
void front_end::render_more(render::framebuffer &target) const {
  /// All else the original main menu and its campaign menu lead to
  static_assert(more_names.size() == more_choices);
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  draw_heading(canvas, (heading_height() + gap) / 2, "More", pilot_in_short());
  int const top{heading_height() + gap};
  unsigned int const rows{more_rows()};
  int const columns{static_cast<int>(more_choices / rows)};
  int const wide{(width - 16 - 4 * (columns - 1)) / columns};
  int const pitch{(page_foot() + gap - top) / static_cast<int>(rows + (two_player_pad ? 1 : 0))};
  for(unsigned int n{0}; n != choice_count(); ++n) {
    bool const both{n == more_choices};                                        // Two players, under both columns.
    int const column{both ? 0 : static_cast<int>(n / rows)};
    int const left{column == columns - 1 ? width - 8 - wide : 8 + column * (wide + 4)};
    int const y{top + static_cast<int>(both ? rows : n % rows) * pitch};
    page_canvas::box const area{left, y, both ? width - 8 : left + wide, y + pitch - gap};
    canvas.card(area, n == selection);
    int const halfway{(area.top + area.bottom) / 2};
    if(n == selection) canvas.text(left + 5, halfway, "\x10", label, page_canvas::yellow);
    canvas.lettered(left + 24, halfway, both ? "T\\wo players on one screen" : n == 10 && on_phone() ? "\\Info on controls" : more_names[n], columns == 2 ? label : small, n == selection ? page_canvas::yellow : page_canvas::white);
    spot(area, n);
  }
  draw_keys(canvas, "Click, or arrows and Enter   Letters work too", "Esc: back");
}
void front_end::render_leaving(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  draw_heading(canvas, 20, "Leave the game?", "Careers and settings are saved");
  int const height{std::min(100, (page_foot() - 40 - gap) / 2)};
  std::array<std::string_view, 2> constexpr answers{"E\\xit game", "\\Stay"};
  for(unsigned int n{0}; n != answers.size(); ++n) {
    int const y{40 + static_cast<int>(n) * (height + gap)};
    page_canvas::box const area{8, y, page_area().width - 8, y + height};
    canvas.card(area, n == selection);
    if(n == selection) canvas.text(24, y + height / 2, "\x10", label, page_canvas::yellow);
    canvas.lettered(48, y + height / 2, answers[n], label, n == selection ? page_canvas::yellow : page_canvas::white);
    spot(area, n);
  }
  draw_keys(canvas, "Arrows and Enter, or X to exit", "Esc: stay");
}

void front_end::render_notice(render::framebuffer &target) const {
  /// What went wrong on one of these pages, which a key or a tap anywhere goes back to
  page_canvas canvas{target, menu_font, page_area(), &said};
  draw_heading(canvas, 20, "Information", {});
  page_canvas::box const area{8, 40, page_area().width - 8, page_foot() - gap};
  int constexpr margin{16};
  int constexpr pitch{18};
  canvas.card(area, false);
  auto const lines{notice_lines(static_cast<size_t>((area.right - area.left - 2 * margin) / canvas.letter(small)))};
  int y{area.top + margin + pitch / 2};
  int const last{area.bottom - margin - pitch / 2};
  for(auto const &line : lines) {
    if(y > last - 2 * pitch) break;                                            // Room for what to do next.
    canvas.text(area.left + margin, y, line, small, page_canvas::white);
    y += pitch;
  }
  canvas.text(area.left + margin, last, on_phone() ? "Tap anywhere to continue" : "Press almost any key to continue", small, page_canvas::yellow);
}
std::vector<std::string> front_end::notice_lines(size_t const columns) const {
  /// Long file paths are wrapped, rather than losing their end at the right edge
  std::vector<std::string> lines;
  std::istringstream text{feedback};
  std::string line;
  while(std::getline(text, line)) {
    if(line.empty()) lines.emplace_back();
    for(size_t start{0}; start < line.size(); start += columns) lines.push_back(line.substr(start, columns));
  }
  return lines;
}
void front_end::step_home(int const by) {
  /// Up and down the main menu's boxes as they stand, one over two rows of two, and round. A phone has no other arrows there,
  /// so they go through them all
  if(paused()) {
    // One over two over one.
    selection = by < 0 ? (selection == 0 ? 3 : selection == 3 ? 1 : 0) : selection == 0 ? 1 : selection == 3 ? 0 : 3;
  } else if(on_phone()) {
    selection = (selection + (by < 0 ? 4 : 1)) % 5;
  } else if(by < 0) {
    selection = selection == 0 ? 3 : selection < 3 ? 0 : selection - 2;
  } else {
    selection = selection == 0 ? 1 : selection < 3 ? selection + 2 : 0;
  }
}

void front_end::leave_game() {
  /// The original menus end the game at once, but an app that closes itself looks as if it had crashed
  if(settings.classic_menus && !on_phone()) {
    quit_requested = true;
  } else {
    navigate(interface_page::leaving);
    selection = 1;
  }
}
void front_end::choose_more() {
  switch(selection) {
  case 0:
    navigate(interface_page::high_score_menu);
    break;
  case 1:
    navigate(interface_page::campaigns);
    break;
  case 2:
    demonstrations_before = page;
    navigate(interface_page::demonstrations);
    break;
  case 3:
    build_world();
    break;
  case 4:
    play_title();
    break;
  case 5:
    read_registration();
    break;
  case 6:
    read_manual();
    break;
  case 7:
    save_manuals();
    break;
  case 8:
    read_text("mbuilder.doc");
    break;
  case 9:
    read_text("hints.txt");
    break;
  case 10:
    // The original's is about its own main menu's keys.
    if(on_phone()) {
      return_page = page;
      choose_touch_tab();
      navigate(interface_page::bindings);
    } else {
      information(1);
    }
    break;
  case 11:
    leave_game();
    break;
  case more_choices:
    launch_two_players();
    break;
  }
}

std::vector<unsigned int> front_end::options_in(option_group const group) const {
  /// Without those that do nothing on a phone, which has no window and no mouse, and flies by whatever moves
  std::vector<unsigned int> found;
  for(auto const &row : option_rows) {
    bool const desktop{row.id == 1 || row.id == 7 || row.id == 8 || row.id == 13};
    if(row.group == group && !(desktop && page_screen.thumb > 0)) found.push_back(row.id);
  }
  return found;
}
unsigned int front_end::chosen_option() const {
  if(settings.classic_menus) return selection;
  auto const shown{options_in(options_group)};
  return shown.at(std::min<size_t>(selection, shown.size() - 1));
}
void front_end::choose_options(option_group const group) {
  options_group = group;
  selection = 0;
  list_top.reset();
}
void front_end::step_options(int const by) {
  /// The arrows go on from the end of one group to the start of the next, so that they alone reach every option
  int const next{static_cast<int>(selection) + by};
  if(next >= 0 && next < static_cast<int>(choice_count())) {
    selection = static_cast<unsigned int>(next);
    settle_list();
    return;
  }
  choose_options(static_cast<option_group>((std::to_underlying(options_group) + 4 + by) % 4));
  if(by < 0) selection = choice_count() - 1;
}
void front_end::switch_menus() {
  /// Each kind of menu has its own list, in which the switch stays the choice
  settings.classic_menus = !settings.classic_menus;
  if(!session_running) remembered_selection.erase(interface_page::menu);       // A paused flight's menu is the same in both.
  list_top.reset();
  options_group = option_group::game;
  auto const shown{options_in(options_group)};
  selection = settings.classic_menus ? classic_switch : static_cast<unsigned int>(std::ranges::find(shown, classic_switch) - shown.begin());
}
std::string front_end::option_value(unsigned int const option) const {
  auto const &s{settings.scene};
  auto either{[](bool const on, std::string_view const yes = "On", std::string_view const no = "Off"){return std::string{on ? yes : no};}};
  if(auto const look{look_of(option)}) return either(s.*modern_looks[std::to_underlying(*look)].value);
  switch(option) {
  case 1:
    return either(controls.joystick_device == -2, "Keyboard", "Joystick");
  case 2:
    return either(controls.beginner_flight, "Beginner", "Advanced");
  case 3:
    return std::format("{:.0f}\xf8", s.horizontal_fov);
  case 4:
    return s.draw_distance == 0 ? "Unlimited" : std::format("{:.0f} km", s.draw_distance);
  case 5:
    return std::format("{:.3g} x DOS", static_cast<double>(s.ground_points) / graphics::scene_settings::original_ground_points);
  case 6:
    return settings.window_resolution ? std::string{page_screen.thumb > 0 ? "Match screen" : "Match window"} : std::format("{} x {}", s.resolution.width, s.resolution.height);
  case 7:
    return std::format("{:.0f}", settings.mouse_sensitivity);
  case 8:
    return either(settings.invert_mouse);
  case 9:
    return std::format("{:.2g} x DOS", s.ground_range);
  case 10:
    return std::format("{:.0f}%", s.gunsight_size * 100);
  case 11:
    return std::format("{:.0f}%", settings.music_volume);
  case 12:
    return std::format("{:.0f}%", settings.effects_volume);
  case 13:
    return either(settings.fullscreen);
  case 14:
    return either(settings.sustained_fire);
  case 22:
    return either(s.chase_hud);
  case classic_switch:
    return either(settings.classic_menus);
  case 31:
    return either(s.renderer == graphics::renderer_kind::gpu, "GPU", "CPU");
  case music_switch:
    return either(music_on);
  default:
    return {};
  }
}
std::string front_end::option_note(unsigned int const option, std::string_view const about) const {
  /// What an option does, unless something keeps it from doing it
  if(option == 31 && settings.scene.renderer == graphics::renderer_kind::gpu && !renderer_problem.empty()) return "The GPU is unavailable, so the CPU draws.";
  if(on_phone() && option == 0) return "What each button does, and the tilt.";
  if(option == 1 && controls.joystick_device != -2 && !joystick_found) return "None is connected, so the keyboard flies.";
  if(needs_gpu(option) && settings.scene.renderer == graphics::renderer_kind::cpu) return "Shows only with the GPU renderer.";
  return std::string{about};
}
void front_end::render_options(render::framebuffer &target) const {
  /// Each option with a line on what it does, and its value between what steps it down and up
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto const places{lay_out_list()};
  int const width{page_area().width};
  draw_heading(canvas, places.tabs / 2, "Options", "Saved as you change them");
  draw_tabs(canvas, places, std::array<std::string_view, 4>{"Controls", "Graphics", "Sound", "Game"}, option_tabs, std::to_underlying(options_group));
  auto const shown{options_in(options_group)};
  unsigned int const length{static_cast<unsigned int>(shown.size())};
  unsigned int const first{first_shown()};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), length)};
  for(unsigned int n{first}; n < end; ++n) {
    int const y{places.top + static_cast<int>(n - first) * places.pitch};
    page_canvas::box const area{8, y, width - 18, y + places.pitch - gap};
    auto const &row{*std::ranges::find(option_rows, shown[n], &option_row::id)};
    if(row.id == 0) {
      // Its page is the one thing here that isn't a value.
      int const halfway{(area.top + area.bottom) / 2};
      canvas.card(area, n == selection);
      canvas.text(20, halfway - (on_phone() ? 11 : 7), on_phone() ? "Controls and help" : row.name, label, n == selection ? page_canvas::yellow : page_canvas::white);
      canvas.text(20, halfway + (on_phone() ? 13 : 8), option_note(row.id, row.about), small, page_canvas::cyan);
      canvas.text(width - 46, halfway, "\x10", label, page_canvas::yellow, middle);
      spot(area, n);
      continue;
    }
    auto const look{look_of(row.id)};
    bool const by_default{look && settings.scene.*modern_looks[std::to_underlying(*look)].value && settings.gpu_drawing && !settings.chosen(*look)};
    draw_steps(canvas, area, n, row.name, option_note(row.id, row.about), option_value(row.id), by_default ? "GPU default" : "");
  }
  draw_scrolling(canvas, width - 14, places, first, end, length);
  draw_keys(canvas, "Up/Down: option   Left/Right: change it", "Esc: back");
}

} // namespace corncob::game
