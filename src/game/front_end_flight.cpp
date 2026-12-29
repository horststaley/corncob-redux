#include <algorithm>
#include <format>
#include <numeric>
#include <utility>
#include "maths/integer.h"
#include "front_end.h"
#include "game/report_format.h"
#include "graphics/page_canvas.h"
#include "render/palette.h"

// The pages of a flight and of what comes after it, in the large boxes of the main menu's: the controls, the tower's
// briefing and the reports. Paused and ending a sortie, which are boxes alone, are with the main menu.

namespace corncob::game {

namespace {

using graphics::page_canvas;
using enum page_canvas::size;
using enum page_canvas::align;

int constexpr gap{4};                                                          // Between one box and the next.
render::rgba_pixel constexpr red{255, 85, 85};

int total(quality_counts const &counts) {
  /// As the original's reports add them, signed and wrapping
  return maths::word(std::accumulate(counts.begin(), counts.end(), 0));
}
std::vector<std::string> wrapped(std::string_view text, size_t const columns) {
  std::vector<std::string> lines;
  while(text.size() > columns) {
    auto const space{text.rfind(' ', columns)};
    auto const end{space == std::string_view::npos || space == 0 ? columns : space};
    lines.emplace_back(text.substr(0, end));
    text.remove_prefix(end);
    text.remove_prefix(std::min(text.size(), text.find_first_not_of(' ')));
  }
  if(!text.empty()) lines.emplace_back(text);
  return lines;
}
std::string how_it_ended(sortie_statistics const &result) {
  std::string text;
  for(auto const &[flag, words] : std::array{
    std::pair{sortie_status::aborted, "Cancelled"},
    std::pair{sortie_status::killed, "Killed"},
    std::pair{sortie_status::captured, "Captured"},
    std::pair{sortie_status::home, "At home"},
    std::pair{sortie_status::rescued, "Rescued"},
    std::pair{sortie_status::crashed_away, "Crash-landed away from home"},
    std::pair{sortie_status::ejected, "Left the aircraft in the air"},
    std::pair{sortie_status::crashed_home, "Crash-landed at home"},
    std::pair{sortie_status::landed, "Landed"},
    std::pair{sortie_status::building_impact, "Hit a building"},
  }) {
    if(!result.has(flag)) continue;
    if(!text.empty()) text += ", ";
    text += words;
    if(text.size() != std::string_view{words}.size()) text[text.size() - std::string_view{words}.size()] += 'a' - 'A';
  }
  return text.empty() ? "Out in the field" : text;
}

// What a report counts.
struct report_row {
  std::string_view name;
  int (*value)(sortie_statistics const &);
};
std::array<report_row, 9> constexpr report_rows{{
  {"Mission objectives", [](auto const &s)->int {return maths::word(s.objectives_completed);}},
  {"TRFRUs and fuel dumps", [](auto const &s)->int {return maths::word(s.resource_kills);}},
  {"AAA batteries", [](auto const &s)->int {return total(s.aaa_kills);}},
  {"Other sites", [](auto const &s)->int {return maths::word(total(s.site_kills) + total(s.orb_kills));}},
  {"Ground transports", [](auto const &s)->int {return total(s.vehicle_kills);}},
  {"Enemy missiles", [](auto const &s)->int {return total(s.kla_kills);}},
  {"Planes lost", [](auto const &s)->int {return maths::word(s.aircraft_lost);}},
  {"Friendly sites lost", [](auto const &s)->int {return maths::word(s.friendly_destroyed);}},
  {"Total damage", [](auto const &s)->int {return maths::word(s.maximum_damage);}},
}};
unsigned int constexpr enemies{6};                                             // How many of the first are the enemy's.

} // anonymous namespace

// The controls.

void front_end::tell_touch(touch_words words) {
  touch = std::move(words);
}
void front_end::set_keyboard_found(bool const found) noexcept {
  if(keyboard_found == found) return;
  keyboard_found = found;
  if(found || !on_phone() || page != interface_page::bindings) return;
  binding_capture = false;                                                     // No key can end it.
  choose_controls(controls_tab);
}
bool front_end::shows_keys() const noexcept {
  /// A device with no keyboard has nothing to do with keys: its controls are those on its screen
  return !on_phone() || settings.classic_menus || (keyboard_found && controls_tab == touch_controls::keys);
}
void front_end::choose_controls(touch_controls const tab) {
  controls_tab = tab == touch_controls::keys && !keyboard_found ? touch_controls::flying : tab;
  selection = scroll = 0;
  list_top.reset();
}
front_end::page_list front_end::lay_out_keys() const noexcept {
  /// The list over what restores the controls and leads back, and under the tabs of a device with buttons on its screen
  int const row{page_screen.tall(38, 20) + gap};
  int const tabs{heading_height() + gap};
  int const top{on_phone() ? tabs + page_screen.tall(38, 20) + gap : tabs};
  int const buttons{page_screen.tall(38, 26) + gap};
  int const rows{std::max(1, (page_foot() - buttons - top) / row)};
  int const pitch{(page_foot() - buttons - top) / rows};
  return {.tabs{tabs}, .tabs_foot{top - gap}, .top{top}, .pitch{pitch}, .rows{rows}, .foot{top + rows * pitch - gap}};
}
void front_end::render_controls(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  bool const keys{shows_keys()};
  draw_heading(canvas, (heading_height() + gap) / 2, "Controls", binding_capture ? on_phone() ? "Press its key. Delete clears it." : "Press a key or a mouse button" : "");
  auto const places{lay_out_keys()};
  if(on_phone()) {
    std::array<std::string_view, 3> constexpr names{"In flight", "On foot", "Keyboard"};
    draw_tabs(canvas, places, std::span{names}.first(keyboard_found ? 3 : 2), control_tabs, std::to_underlying(controls_tab));
  }
  if(!keys) {
    draw_touch_controls(canvas);
    return;
  }
  unsigned int const count{static_cast<unsigned int>(settings.bindings.size())};
  unsigned int const first{first_shown()};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), count)};
  for(unsigned int n{first}; n < end; ++n) {
    auto const &binding{settings.bindings[n]};
    int const y{places.top + static_cast<int>(n - first) * places.pitch};
    page_canvas::box const area{8, y, width - 18, y + places.pitch - gap};
    int const halfway{(area.top + area.bottom) / 2};
    bool const chosen{n == selection};
    canvas.card(area, chosen);
    canvas.text(20, halfway, binding.name, label, chosen ? page_canvas::yellow : page_canvas::white);
    canvas.text(width * 48 / 100, halfway, binding.context == control_context::walking ? "On foot" : binding.context == control_context::flight ? "In flight" : "Both", small, page_canvas::cyan);
    std::string const key{binding_capture && chosen ? "..." : binding_name(binding)};
    canvas.text(area.right - 12, halfway, key, static_cast<int>(key.size()) * canvas.letter(label) > width * 32 / 100 ? small : label, page_canvas::yellow, right);
    spot(area, n);
  }
  draw_scrolling(canvas, width - 14, places, first, end, count);
  int const top{page_foot() - page_screen.tall(38, 26)};
  int const half{(width - 20) / 2};
  for(auto const &[n, words] : {std::pair{0, "Restore the defaults"}, {1, return_page == interface_page::control_setup ? "Back to options" : "Back"}}) {
    page_canvas::box const area{n == 0 ? 8 : width - 8 - half, top, n == 0 ? 8 + half : width - 8, page_foot()};
    bool const chosen{selection == count + static_cast<unsigned int>(n)};
    canvas.card(area, chosen);
    canvas.text((area.left + area.right) / 2, (area.top + area.bottom) / 2, words, label, chosen ? page_canvas::yellow : page_canvas::white, middle);
    spot(area, count + static_cast<unsigned int>(n));
  }
  draw_keys(canvas, binding_capture ? "Delete clears it" : "Enter or click: change it", binding_capture ? "Esc: leave it" : "Esc: back");
}
void front_end::draw_touch_controls(page_canvas &canvas) const {
  /// Each control on the screen, drawn much as it stands there, and what it does
  auto const &controls_shown{controls_tab == touch_controls::walking ? touch.walking : touch.flying};
  auto const places{lay_out_text()};
  int const width{page_area().width};
  unsigned int const length{static_cast<unsigned int>(controls_shown.size())};
  unsigned int const first{first_line()};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), length)};
  for(unsigned int n{first}; n < end; ++n) {
    auto const &each{controls_shown[n]};
    int const y{places.top + static_cast<int>(n - first) * places.pitch};
    int const halfway{y + (places.pitch - gap) / 2};
    if(n % 2 == 0) canvas.fill({8, y, width - 18, y + places.pitch - gap}, page_canvas::chosen_paper);
    int const x{34};
    using enum touch_words::shape;
    switch(each.drawn) {
    case button:
      canvas.outline({x - 14, halfway - 12, x + 14, halfway + 12}, page_canvas::white);
      break;
    case round:
      canvas.ring(x, halfway, 14, page_canvas::white);
      break;
    case slider_up:
      canvas.outline({x - 6, halfway - 16, x + 6, halfway + 16}, page_canvas::white);
      canvas.fill({x - 10, halfway - 2, x + 10, halfway + 3}, page_canvas::yellow);
      break;
    case slider_across:
      canvas.outline({x - 18, halfway - 6, x + 18, halfway + 6}, page_canvas::white);
      canvas.fill({x - 2, halfway - 10, x + 3, halfway + 10}, page_canvas::yellow);
      break;
    case tilt:
      canvas.outline({x - 14, halfway - 8, x + 14, halfway + 8}, page_canvas::white);
      canvas.text(x, halfway, "\x11\x10", small, page_canvas::yellow, middle);
      break;
    }
    canvas.text(62, halfway, each.name, small, page_canvas::yellow);
    int constexpr words{142};
    auto const lines{wrapped(each.does, static_cast<size_t>((width - 24 - words) / canvas.letter(small)))};
    int line{halfway - 8 * (static_cast<int>(lines.size()) - 1)};
    for(auto const &one : lines) {
      canvas.text(words, line, one, small, page_canvas::white);
      line += 16;
    }
  }
  draw_scrolling(canvas, width - 14, places, first, end, length);
}

// Texts longer than the page, by their lines.

bool front_end::scrolls_text() const noexcept {
  return fills_screen(page) && (page == interface_page::briefing || (page == interface_page::bindings && !shows_keys()));
}
front_end::page_list front_end::lay_out_text() const noexcept {
  /// As many whole lines as fit
  int const line{page == interface_page::bindings ? 40 : 17};
  int const top{page == interface_page::bindings ? lay_out_keys().top : heading_height() + 2 * gap};
  int const rows{std::max(1, (page_foot() - top) / line)};
  return {.tabs{0}, .tabs_foot{0}, .top{top}, .pitch{line}, .rows{rows}, .foot{top + rows * line}};
}
unsigned int front_end::text_length() const {
  if(page != interface_page::bindings) return static_cast<unsigned int>(tower_lines.size());
  return static_cast<unsigned int>((controls_tab == touch_controls::walking ? touch.walking : touch.flying).size());
}
unsigned int front_end::first_line() const {
  /// As far as shows the end, on a screen that may have changed since
  unsigned int const rows{static_cast<unsigned int>(lay_out_text().rows)};
  return std::min(scroll, text_length() > rows ? text_length() - rows : 0);
}
void front_end::scroll_text(int const lines) {
  unsigned int const rows{static_cast<unsigned int>(lay_out_text().rows)};
  int64_t const last{text_length() > rows ? text_length() - rows : 0};
  scroll = static_cast<unsigned int>(std::clamp<int64_t>(static_cast<int64_t>(first_line()) + lines, 0, last));
  choose_start();
}

// The tower's briefing.

void front_end::write_briefing() {
  /// Its words as they are, without the rules and the empty lines between its missions, and a box to tap in place of each
  /// line that says where one starts, as high as a thumb
  tower_lines.clear();
  mission_starts.clear();
  unsigned int const box_lines{static_cast<unsigned int>((page_screen.tall(34, 24) + 2 * gap + 16) / 17)};
  std::string title;
  bool blank{true};
  unsigned int number{0};
  for(auto const &line : tower.lines()) {
    unsigned int const at{number++};
    std::string plain;
    for(size_t n{0}; n < line.size(); ++n) {
      if(line[n] != '\\') plain += line[n];
      else if(n + 1 < line.size() && (line[n + 1] == '(' || line[n + 1] == ')')) ++n;
      else if(n + 1 < line.size()) plain += line[++n];
    }
    if(plain.starts_with("---")) plain.erase(0, plain.find_first_not_of("- "));  // A rule, or a title set in one.
    plain.erase(plain.ends_with("---") ? plain.find_last_not_of("- ") + 1 : plain.find_last_not_of(' ') + 1);
    if(auto const start{tower.start_on(at)}) {
      if(!may_start) {
        tower_lines.emplace_back(" From an aircraft you can start there.");
        blank = false;
        continue;
      }
      mission_starts.push_back({.line{static_cast<unsigned int>(tower_lines.size())}, .lines{box_lines}, .to{*start}});
      tower_lines.insert(tower_lines.end(), box_lines, {});
      blank = true;
      continue;
    }
    bool const nothing{plain.find_first_not_of(" -") == std::string::npos};
    if(nothing && blank) continue;
    blank = nothing;
    // The one place where the towers name a key, which a finger's page has a box for.
    std::string_view constexpr by_key{"by hitting <CR>"};
    if(auto const named{plain.find(by_key)}; named != std::string::npos && page_screen.thumb > 0) plain.replace(named, by_key.size(), "with that box,");
    tower_lines.push_back(nothing ? std::string{} : std::move(plain));
  }
  while(!tower_lines.empty() && blank && tower_lines.back().empty() && (mission_starts.empty() || mission_starts.back().line + box_lines < tower_lines.size())) tower_lines.pop_back();
}
void front_end::choose_start() {
  /// The first that shows whole, or none
  if(page != interface_page::briefing) return;
  unsigned int const first{first_line()};
  unsigned int const end{first + static_cast<unsigned int>(lay_out_text().rows)};
  auto const found{std::ranges::find_if(mission_starts, [&](auto const &start){return start.line >= first && start.line + start.lines <= end;})};
  selection = static_cast<unsigned int>(found - mission_starts.begin());
}
void front_end::render_briefing(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  draw_heading(canvas, (heading_height() + gap) / 2, "Tower's briefing", flight_name());
  auto const places{lay_out_text()};
  unsigned int const length{text_length()};
  if(length == 0) canvas.text(16, places.top + 20, "The tower has nothing to tell here.", small, page_canvas::white);
  unsigned int const first{first_line()};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), length)};
  auto down{[&](unsigned int const line){return places.top + static_cast<int>(line - first) * places.pitch;}};
  for(unsigned int n{first}; n < end; ++n) {
    auto const &line{tower_lines[n]};
    canvas.text(16, down(n) + places.pitch / 2, line, small, line.contains("Mission Code Name") ? page_canvas::yellow : page_canvas::white);
  }
  for(unsigned int n{0}; n != mission_starts.size(); ++n) {
    auto const &start{mission_starts[n]};
    unsigned int const past{start.line + start.lines};
    if(past <= first || start.line >= end) continue;
    if(start.line < first || past > end) {
      // Not whole: its words alone, until it is scrolled to.
      if(start.line >= first) canvas.text(16, down(start.line) + places.pitch / 2, "...", small, page_canvas::yellow);
      continue;
    }
    page_canvas::box const area{8, down(start.line) + gap, width - 18, down(start.line) + static_cast<int>(start.lines) * places.pitch - gap};
    bool const chosen{n == selection};
    int const halfway{(area.top + area.bottom) / 2};
    canvas.card(area, chosen);
    canvas.text(20, halfway, "\x10", label, page_canvas::yellow);
    canvas.text(44, halfway, "Start there", label, chosen ? page_canvas::yellow : page_canvas::white);
    canvas.text(area.right - 12, halfway, start.to.title, small, page_canvas::cyan, right);
    spot(area, n);
  }
  draw_scrolling(canvas, width - 14, places, first, end, length);
  draw_keys(canvas, selection < mission_starts.size() ? "Up/Down: read on   Enter: start there" : "Up/Down: read on   Enter: keep flying", "Esc: keep flying");
}

// The reports.

int front_end::draw_going_on(page_canvas &canvas, std::string_view const words) const {
  /// What leads on from a page that says something, and to another flight if that is offered. Gives where they begin
  int const width{page_area().width};
  int const foot{page_foot()};
  int const top{foot - page_screen.tall(46, 28)};
  bool const again{may_fly_again()};
  int const half{(width - 20) / 2};
  page_canvas::box const on{again ? width - 8 - half : 8, top, width - 8, foot};
  canvas.card(on, true);
  canvas.text((on.left + on.right) / 2, (top + foot) / 2, words, label, page_canvas::yellow, middle);
  spot(on, interface_command::accept);
  if(again) {
    page_canvas::box const area{8, top, 8 + half, foot};
    canvas.card(area, false);
    canvas.text((area.left + area.right) / 2, (top + foot) / 2, "Fly again", label, page_canvas::white, middle);
    spot(area, 'f');
  }
  draw_keys(canvas, again ? "Almost any key: go on   F or Right: fly again" : "Almost any key: go on", "");
  return top;
}
void front_end::draw_report(page_canvas &canvas, sortie_statistics const &result, pilot_record const &after, pilot_record const &before, score_context const context, int const from, int const foot) const {
  /// A flight's score and what makes it, and all it counts beside the pilot's records. A heart marks one it broke
  int const width{page_area().width};
  auto const factors{calculate_score_factors(result, context)};
  auto const score{calculate_score(result, context)};
  auto const points{std::format("Score {}", score)};
  int const upper{from + 12};
  canvas.text(16, upper, points, page_canvas::size::title, page_canvas::yellow);
  if(score > before.best_sortie_score()) canvas.text(24 + static_cast<int>(points.size()) * canvas.letter(page_canvas::size::title), upper, "\x03", label, red);
  canvas.text(width - 16, upper - 8, std::format("Best {}", after.best_sortie_score()), small, page_canvas::white, right);
  canvas.text(width - 16, upper + 8, std::format("Career {}", after.career_score()), small, page_canvas::white, right);
  std::string sum{std::format("{} for targets, x {} for where it ended, x {} for the landing", factors.base, factors.present, factors.mission)};
  if(result.aircraft_lost != 0) sum += std::format(", / {} for planes", result.aircraft_lost + 1);
  canvas.text(16, from + 34, sum, small, page_canvas::cyan);
  std::array<std::pair<std::string_view, int>, 4> const columns{{{"This flight", width * 50 / 100}, {"Most ever", width * 66 / 100}, {"Best flight", width * 82 / 100}, {"Career", width - 20}}};
  int const heads{from + 54};
  for(auto const &[words, x] : columns) canvas.text(x, heads, words, small, page_canvas::cyan, right);
  int const top{heads + 10};
  int const pitch{std::min(26, (foot - top) / static_cast<int>(report_rows.size()))};
  auto const peaks{after.individual_records()};
  auto const best{after.best_sortie()};
  auto const career{after.career()};
  for(unsigned int n{0}; n != report_rows.size(); ++n) {
    auto const &row{report_rows[n]};
    int const y{top + static_cast<int>(n) * pitch};
    int const halfway{y + pitch / 2};
    if(n % 2 == 0) canvas.fill({8, y, width - 8, y + pitch}, page_canvas::chosen_paper);
    canvas.text(16, halfway, row.name, small, n < enemies ? page_canvas::white : page_canvas::grey);
    int const now{row.value(result)};
    std::array<int, 4> const values{now, row.value(peaks), row.value(best), row.value(career)};
    for(unsigned int column{0}; column != values.size(); ++column) canvas.text(columns[column].second, halfway, std::to_string(values[column]), small, column == 0 ? page_canvas::yellow : page_canvas::white, right);
    if(n < enemies && now > row.value(before.individual_records())) canvas.text(columns[0].second + 4, halfway, "\x03", small, red);
  }
}
void front_end::render_current_score(render::framebuffer &target) const {
  /// Reckoned as the original does, as though the pilot had just landed, and kept nowhere
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto result{latest_result.value_or(sortie_statistics{})};
  result.mark(sortie_status::home);
  result.mark(sortie_status::landed);
  auto const *record{campaign.active_pilot()};
  std::string about{"Training mission"};
  if(auto const active{campaign.active_theatre()}; !training_report && active && *active < saved_theatres.size()) {
    record = &saved_theatres[*active].pilot;
    about = saved_theatres[*active].title;
  }
  pilot_record const before{record ? *record : pilot_record{}};
  auto after{before};
  after.finish_sortie(result, score_context::flight_report);
  draw_heading(canvas, 20, "Score so far", about);
  canvas.text(16, 44, "What this flight would score if you had just landed at home.", small, page_canvas::white);
  int const foot{draw_going_on(canvas, "Keep flying")};
  draw_report(canvas, result, after, before, score_context::flight_report, 56, foot - gap);
}
void front_end::render_sortie_report(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto const result{latest_result.value_or(sortie_statistics{})};
  auto after{mission_prior};
  after.finish_sortie(result);
  draw_heading(canvas, 20, "Sortie report", pilot_in_short());
  canvas.text(16, 44, how_it_ended(result), small, page_canvas::white);
  canvas.text(page_area().width - 16, 44, std::format("{}:{:02}:{:02} in the air", result.elapsed_seconds / 3600, result.elapsed_seconds / 60 % 60, result.elapsed_seconds % 60), small, page_canvas::white, right);
  int const foot{draw_going_on(canvas, "Go on")};
  draw_report(canvas, result, after, mission_prior, score_context::campaign, 56, foot - gap);
}
void front_end::render_career_report(render::framebuffer &target) const {
  /// The pilot after the flight: the career so far, the flight's part in it, and the decorations worn
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  draw_heading(canvas, 20, "Your career", pilot_in_short());
  pilot_record const *const pilot{returned_pilot ? &*returned_pilot : nullptr};
  pilot_record const record{pilot ? *pilot : pilot_record{}};
  auto const career{record.career()};
  bool const confined{pilot && pilot->condition(report_time()) == pilot_condition::stockade};
  canvas.text(16, 46, "Status: " + duty_description(pilot) + (confined ? " until " + release_date(pilot->suspended_until()) : ""), small, page_canvas::white);
  canvas.text(16, 64, std::format("{} mission{}, {}.{} hours in the air", record.sorties(), record.sorties() == 1 ? "" : "s", career.elapsed_seconds / 3600, career.elapsed_seconds / 360 % 10), small, page_canvas::white);
  canvas.text(16, 82, std::format("Best score {}   Total score {}", record.best_sortie_score(), record.career_score()), small, page_canvas::yellow);
  int const foot{draw_going_on(canvas, "Go on") - gap};
  int const across{width / 2 - 4};
  int const heads{102};
  int const top{heads + 10};
  int const pitch{std::min(26, (foot - top) / static_cast<int>(medal_definitions.size()))};
  canvas.text(across - 80, heads, "This flight", small, page_canvas::cyan, right);
  canvas.text(across - 8, heads, "Career", small, page_canvas::cyan, right);
  auto const flight{record.last_sortie()};
  for(unsigned int n{0}; n != report_rows.size(); ++n) {
    int const y{top + static_cast<int>(n) * pitch};
    int const halfway{y + pitch / 2};
    if(n % 2 == 0) canvas.fill({8, y, across, y + pitch}, page_canvas::chosen_paper);
    canvas.text(16, halfway, report_rows[n].name, small, n < enemies ? page_canvas::white : page_canvas::grey);
    canvas.text(across - 80, halfway, std::to_string(report_rows[n].value(flight)), small, page_canvas::yellow, right);
    canvas.text(across - 8, halfway, std::to_string(report_rows[n].value(career)), small, page_canvas::white, right);
  }
  int const medals{across + 16};
  canvas.text(medals, heads, "Decorations", small, page_canvas::cyan);
  int y{top + pitch / 2};
  for(auto const &award : medal_definitions) {
    unsigned int const worn{record.awards(award.kind)};
    if(worn == 0) continue;
    canvas.text(medals, y, std::string_view{award.glyphs.data(), award.glyphs.size()}, small, render::ega_palette[award.colour]);
    canvas.text(medals + 24, y, award.name, small, page_canvas::white);
    if(worn > 1) canvas.text(width - 16, y, std::format("x {}", worn), small, page_canvas::yellow, right);
    y += pitch;
  }
  if(y == top + pitch / 2) canvas.text(medals, y, "None yet", small, page_canvas::grey);
}
void front_end::render_announcement(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto const &announcement{announcements.at(announcement_index)};
  int const width{page_area().width};
  draw_heading(canvas, 20, announcement.promotion ? "A promotion" : "A decoration", announcements.size() > 1 ? std::format("{} of {}", announcement_index + 1, announcements.size()) : std::string{});
  page_canvas::box const area{8, 40, width - 8, draw_going_on(canvas, "Go on") - 8};
  canvas.outline(area, page_canvas::yellow);
  canvas.outline({area.left + 3, area.top + 3, area.right - 3, area.bottom - 3}, page_canvas::yellow);
  int const centre{width / 2};
  int y{(area.top + area.bottom) / 2 - 64};
  // As large as the longest line lets them all be.
  bool const large{std::ranges::all_of(announcement.lines, [&](auto const &line){return static_cast<int>(line.size()) * canvas.letter(label) <= width - 48;})};
  for(auto const &line : announcement.lines) {
    canvas.text(centre, y, line, large ? label : small, page_canvas::white, middle);
    y += &line == &announcement.lines.front() ? 32 : 22;
  }
  y += 26;
  if(announcement.promotion) canvas.text(centre, y, rank_name(*announcement.promotion), page_canvas::size::title, page_canvas::yellow, middle);
  if(announcement.decoration) {
    auto const &award{*std::ranges::find(medal_definitions, *announcement.decoration, &medal_definition::kind)};
    canvas.text(centre, y, award.name, page_canvas::size::title, page_canvas::yellow, middle);
    canvas.text(centre, y + 36, std::string_view{award.glyphs.data(), award.glyphs.size()}, page_canvas::size::title, render::ega_palette[award.colour], middle);
  }
}
void front_end::render_victory(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  auto const *const pilot{campaign.active_pilot()};
  int const lives{pilot ? pilot->resurrections() : 0};
  draw_heading(canvas, 20, "Victory", pilot_in_short());
  page_canvas::box const area{8, 40, width - 8, draw_going_on(canvas, "Go on") - 8};
  canvas.outline(area, page_canvas::yellow);
  canvas.outline({area.left + 3, area.top + 3, area.right - 3, area.bottom - 3}, page_canvas::yellow);
  int const centre{width / 2};
  int y{(area.top + area.bottom) / 2 - 104};
  auto say{[&](std::string_view const words, page_canvas::size const letters, render::rgba_pixel const colour, int const by){
    canvas.text(centre, y, words, letters, colour, middle);
    y += by;
  }};
  say("General " + (pilot ? pilot->name() : std::string{"trainee"}), label, page_canvas::white, 20);
  if(lives != 0) say(std::format("with {} resurrection{},", lives, lives == 1 ? "" : "s"), small, page_canvas::white, 20);
  y += 6;
  say("having successfully completed all the relevant Theaters-of-Operation,", small, page_canvas::white, 18);
  say("and thereby OBLITERATING the alien threat, is hereby declared", small, page_canvas::white, 36);
  say("MASTER of", page_canvas::size::title, page_canvas::yellow, 32);
  say("Corncob Other Worlds", page_canvas::size::title, page_canvas::yellow, 40);
  if(lives != 0) {
    say("Now, don't you want to try to do it without resurrections?", small, page_canvas::white, 18);
  } else {
    say("There is no greater accomplishment in Corncob 3D. You have earned", small, page_canvas::white, 18);
    say("the utmost respect from all who risked their lives for Humankind.", small, page_canvas::white, 18);
  }
}

} // namespace corncob::game
