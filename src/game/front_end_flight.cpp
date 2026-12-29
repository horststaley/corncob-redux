#include <algorithm>
#include <cctype>
#include <format>
#include <utility>
#include "front_end.h"
#include "game/report_format.h"
#include "graphics/page_canvas.h"
#include "maths/integer.h"
#include "render/palette.h"

// The pages of a flight and of what comes after it, in the large boxes of the main menu's: the controls, the tower's
// briefing and the reports. Paused and ending a sortie, which are boxes alone, are with the main menu.

namespace corncob::game {

namespace {

using graphics::page_canvas;
using enum page_canvas::size;
using enum page_canvas::align;

int constexpr gap{4};                                                          // Between one box and the next.
int constexpr narrow_words{142};                                               // Where what a control does begins, beside its name,
int constexpr wide_words{174};                                                 // and beside one in larger letters.
int constexpr small_line{17};                                                  // How high a line of text is,
int constexpr large_line{25};                                                  // and one in larger letters.
render::rgba_pixel constexpr red{255, 85, 85};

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

bool front_end::roomy() const noexcept {
  auto const area{page_area()};
  return on_phone() && area.width >= 740 && area.height >= 480;
}

// The controls.

void front_end::tell_touch(touch_words words) {
  touch = std::move(words);
}
void front_end::set_keyboard_found(bool const found) noexcept {
  if(keyboard_found == found) return;
  keyboard_found = found;
  if(!on_phone()) return;
  // The original page has no tabs, and stays as it is.
  bool const shown{(page == interface_page::notice ? notice_before : page) == interface_page::bindings && !settings.classic_menus};
  if(shown) ++acted;                                                           // The tabs have moved under a finger held there.
  if(found) return;
  binding_capture = false;                                                     // No key can end it.
  if(shown && page == interface_page::notice && feedback == reserved_keys) accept();
  if(controls_tab != touch_controls::keys) return;
  // Back to those of the flight or the walk, whichever would show without the keys.
  if(shown) choose_controls(touch_tab);
  else controls_tab = touch_tab;
}
void front_end::set_walking(bool const walking) noexcept {
  on_foot = walking;
}
void front_end::choose_touch_tab() noexcept {
  /// The controls open with those of whoever plays, or with the keys if those showed last
  touch_tab = session_running && on_foot ? touch_controls::walking : touch_controls::flying;
  if(controls_tab != touch_controls::keys) controls_tab = touch_tab;
}
bool front_end::shows_keys() const noexcept {
  /// A device with no keyboard has nothing to do with keys: its controls are those on its screen
  return !on_phone() || settings.classic_menus || (keyboard_found && controls_tab == touch_controls::keys);
}
void front_end::choose_controls(touch_controls const tab) {
  controls_tab = tab == touch_controls::keys && !keyboard_found ? touch_tab : tab;
  if(controls_tab != touch_controls::keys) touch_tab = controls_tab;
  selection = scroll = 0;
  list_top.reset();
}
bool front_end::shows_control_tabs() const noexcept {
  /// Whether they can be chosen now, by a letter or by going left and right
  return page == interface_page::bindings && fills_screen(page) && on_phone() && !binding_capture;
}
void front_end::step_controls(int const by) {
  int const count{keyboard_found ? 3 : 2};
  choose_controls(static_cast<touch_controls>((std::to_underlying(controls_tab) + count + by) % count));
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
  auto const letters{large_text() ? label : small};
  int const line_height{letters == label ? 24 : 16};
  int const words{letters == label ? wide_words : narrow_words};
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
    canvas.text(62, halfway, each.name, letters, page_canvas::yellow);
    auto const lines{wrapped(each.does, static_cast<size_t>((width - 24 - words) / canvas.letter(letters)))};
    int line{halfway - line_height / 2 * (static_cast<int>(lines.size()) - 1)};
    for(auto const &one : lines) {
      canvas.text(words, line, one, letters, page_canvas::white);
      line += line_height;
    }
  }
  draw_scrolling(canvas, width - 14, places, first, end, length);
}

// Texts longer than the page, by their lines.

bool front_end::reads_document() const noexcept {
  /// The manual's chapters are a list first
  return page == interface_page::menu_information || page == interface_page::registration || page == interface_page::airfield_information
    || (page == interface_page::documentation && (document_chapter != 0 || !fills_screen(page)));
}
bool front_end::scrolls_text() const noexcept {
  return fills_screen(page) && (page == interface_page::briefing || (page == interface_page::bindings && !shows_keys()) || reads_document());
}
bool front_end::large_text() const {
  /// Where every line of it still fits, in two for what a control does
  if(!roomy()) return false;
  if(page != interface_page::bindings) return true;
  size_t const columns{static_cast<size_t>((page_area().width - 24 - wide_words) / 12)};
  return std::ranges::all_of(controls_tab == touch_controls::walking ? touch.walking : touch.flying, [&](auto const &each){return wrapped(each.does, columns).size() <= 2;});
}
front_end::page_list front_end::lay_out_text() const {
  /// As many whole lines as fit
  bool const large{large_text()};
  int const line{page == interface_page::bindings ? (large ? 56 : 40) : large ? large_line : small_line};
  int const top{page == interface_page::bindings ? lay_out_keys().top : heading_height() + 2 * gap};
  int const foot{page_foot() - (page == interface_page::documentation ? page_screen.tall(46, 28) + gap : 0)}; // What goes on to the next chapter.
  int const rows{std::max(1, (foot - top) / line)};
  int const pitch{page == interface_page::bindings ? (foot - top) / rows : line};
  return {.tabs{0}, .tabs_foot{0}, .top{top}, .pitch{pitch}, .rows{rows}, .foot{top + rows * pitch}};
}
unsigned int front_end::text_length() const {
  if(page != interface_page::bindings) return static_cast<unsigned int>(page_text.size());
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

void front_end::write_text() {
  if(!scrolls_text()) return;
  if(page == interface_page::briefing) write_briefing();
  else if(page != interface_page::bindings) write_document();
}
void front_end::fit_text() {
  /// Written anew as it shows again, since the screen may have changed while another page was over it
  if(!scrolls_text()) return;
  write_text();
  scroll_text(0);
}
void front_end::write_document() {
  /// The original's words, without its marks of emphasis, whose lines are yellow instead. Those too long go on in the next
  page_text.clear();
  bool const large{large_text()};
  size_t const columns{static_cast<size_t>((page_area().width - 38) / (large ? 12 : 8))};
  auto note{[this](std::string_view const words){page_text.push_back({.words{words}, .marked{true}});}};
  if(on_phone() && page != interface_page::airfield_information) {
    note("This was written for a computer, so it names keys.");
    note("Controls and help tells what the buttons here do.");
  }
  if(page == interface_page::documentation || document_name == "Registration") note("Prices, orders and addresses here are those of 1992.");
  if(!page_text.empty()) page_text.emplace_back();
  bool marking{false};
  // In large letters its paragraphs are set anew, and its tables are as they were, in small ones where they are too wide.
  std::vector<text_line> paragraph;
  // A word or two that didn't fit their line in the text itself.
  auto stray{[](std::string_view const words){
    return !words.empty() && words.size() <= 12 && words.front() != ' ' && std::ranges::all_of(words, [](char const c){return std::isalpha(static_cast<unsigned char>(c)) || c == ' ' || c == '.' || c == ',';});
  }};
  auto set{[&]{
    auto indent{[](std::string_view const words){return std::min(words.size(), words.find_first_not_of(' '));}};
    auto spaced{[&](text_line const &each){return each.words.find("   ", indent(each.words)) != std::string::npos;}};
    if(std::ranges::any_of(paragraph, spaced)) {
      bool const narrow{std::ranges::any_of(paragraph, [&](auto const &each){return each.words.size() > columns;})};
      for(auto &each : paragraph) {
        each.narrow = narrow;
        page_text.push_back(std::move(each));
      }
      paragraph.clear();
      return;
    }
    size_t constexpr full{58};                                                 // A line as long goes on in the next.
    for(size_t n{0}; n < paragraph.size();) {
      auto joined{std::move(paragraph[n])};
      // A rule is as long as there is room for.
      auto const lettered{[](char const c){return c == ' ' || std::isalnum(static_cast<unsigned char>(c));}};
      if(joined.words.size() > columns && std::ranges::none_of(joined.words.substr(indent(joined.words)), lettered)) joined.words.resize(columns);
      size_t last{joined.words.size()};
      size_t margin{indent(joined.words)};
      while(++n < paragraph.size() && last >= full && std::isalnum(static_cast<unsigned char>(paragraph[n].words[indent(paragraph[n].words)]))) {
        auto const &next{paragraph[n]};
        if(!stray(next.words)) last = next.words.size();
        margin = std::min(margin, indent(next.words));
        joined.words += ' ' + next.words.substr(indent(next.words));
        joined.marked = joined.marked || next.marked;
      }
      margin = std::min(margin, columns / 4);
      auto const first{std::min(indent(joined.words), columns / 4)};
      bool begun{false};
      for(auto &part : wrapped(std::string_view{joined.words}.substr(indent(joined.words)), columns - std::max(first, margin))) {
        page_text.push_back({.words{std::string(begun ? margin : first, ' ') + part}, .marked{joined.marked}});
        begun = true;
      }
    }
    paragraph.clear();
  }};
  for(auto const &line : document_lines) {
    std::string plain;
    bool marked{marking};
    for(size_t n{0}; n < line.size(); ++n) {
      if(line[n] != '\\' || n + 1 == line.size()) {
        plain += line[n];
        continue;
      }
      char const mark{line[++n]};
      if(mark == '(' || mark == ')') marking = mark == '(';
      else plain += mark;
      marked = marked || marking;
    }
    plain.erase(plain.find_last_not_of(" \f") + 1);
    if(large) {
      if(page == interface_page::airfield_information) {
        // Its last column stands far from the rest, and what is to be done there far from the edge.
        if(auto const last{plain.rfind(" (")}; plain.ends_with(')') && last != std::string::npos) {
          if(auto const words{plain.find_last_not_of(' ', last)}; words != std::string::npos && last - words > 10) plain.erase(words + 1, 10);
        }
        if(plain.starts_with("         Mission")) plain.erase(0, 7);
      }
      if(plain.empty()) {
        set();
        page_text.emplace_back();
      } else {
        paragraph.push_back({.words{std::move(plain)}, .marked{marked}});
      }
      continue;
    }
    if(plain.empty()) page_text.emplace_back();
    // Such words go back to their line if they fit there now.
    if(stray(plain) && !page_text.empty() && page_text.back().words.size() > 50 && page_text.back().words.size() + 1 + plain.size() <= columns) {
      page_text.back().words += ' ' + plain;
      continue;
    }
    for(auto &part : wrapped(plain, columns)) page_text.push_back({.words{std::move(part)}, .marked{marked}});
  }
  set();
  while(!page_text.empty() && page_text.back().words.empty()) page_text.pop_back();
}
void front_end::render_text(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  int const width{page_area().width};
  bool const chapter{page == interface_page::documentation};
  bool const large{large_text()};
  auto const name{chapter ? chapters().at(document_chapter - 1) : document_name};
  // A name too long for the heading stands small beside it, as far as there is room.
  auto const place{std::format("Chapter {}", document_chapter)};
  bool const fits{static_cast<int>(name.size()) * canvas.letter(page_canvas::size::title) <= width - 180};
  auto const beside{static_cast<size_t>((width - 140) / canvas.letter(small)) - 2 * place.size()};
  if(page == interface_page::airfield_information) draw_heading(canvas, (heading_height() + gap) / 2, "Airfield", name);
  else draw_heading(canvas, (heading_height() + gap) / 2, fits ? name : place, !chapter ? std::string{} : fits ? std::format("{}/{}", document_chapter, chapters().size()) : name.substr(0, beside));
  auto const places{lay_out_text()};
  unsigned int const length{text_length()};
  unsigned int const first{first_line()};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), length)};
  for(unsigned int n{first}; n < end; ++n) {
    canvas.text(12, places.top + static_cast<int>(n - first) * places.pitch + places.pitch / 2, page_text[n].words, large && !page_text[n].narrow ? label : small, page_text[n].marked ? page_canvas::yellow : page_canvas::white);
  }
  draw_scrolling(canvas, width - 14, places, first, end, length);
  if(chapter) {
    bool const last{document_chapter == chapters().size()};
    draw_button(canvas, {8, page_foot() - page_screen.tall(46, 28), width - 8, page_foot()}, {.words{last ? "The chapters" : "Next chapter"}, .act{interface_command::accept}, .key{}, .entered{true}});
  }
  draw_keys(canvas, chapter ? "Up/Down, Page Up/Down: read on   Enter: next chapter" : "Up/Down, Page Up/Down: read on", "Esc: back");
}

// The tower's briefing.

void front_end::write_briefing() {
  /// Its words as they are, without the rules and the empty lines between its missions, and a box to tap in place of each
  /// line that says where one starts, as high as a thumb. A line longer than the page goes on in the next; in large letters
  /// its paragraphs are set anew, as they were for 72 letters a line
  page_text.clear();
  mission_starts.clear();
  bool const large{large_text()};
  int const line_height{large ? large_line : small_line};
  size_t const columns{static_cast<size_t>((page_area().width - 38) / (large ? 12 : 8))};
  size_t constexpr full{58};                                                   // A line as long goes on in the next.
  bool goes_on{false};
  auto say{[&](std::string words){
    bool const joins{large && goes_on && !words.empty() && words.front() != ' '};
    goes_on = words.size() >= full;
    if(joins) page_text.back().words += ' ' + words;
    else page_text.push_back({.words{std::move(words)}});
    page_text.back().marked = page_text.back().words.contains("Mission Code Name");
    while(page_text.back().words.size() > columns) {
      auto rest{std::move(page_text.back().words)};
      auto const space{rest.rfind(' ', columns)};
      size_t const end{space == std::string::npos || space <= rest.find_first_not_of(' ') ? columns : space};
      page_text.back().words = rest.substr(0, end);
      page_text.push_back({.words{rest.substr(std::min(rest.size(), rest.find_first_not_of(' ', end)))}});
    }
  }};
  unsigned int const box_lines{static_cast<unsigned int>((page_screen.tall(34, 24) + 2 * gap + line_height - 1) / line_height)};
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
        say(" From an aircraft you can start there.");
        blank = false;
        continue;
      }
      mission_starts.push_back({.line{static_cast<unsigned int>(page_text.size())}, .lines{box_lines}, .to{*start}});
      page_text.insert(page_text.end(), box_lines, {});
      goes_on = false;
      blank = true;
      continue;
    }
    bool const nothing{plain.find_first_not_of(" -") == std::string::npos};
    if(nothing && blank) continue;
    blank = nothing;
    // The one place where the towers name a key, which a finger's page has a box for, and which starts nobody on foot.
    std::string_view constexpr by_key{"by hitting <CR>"};
    if(auto const named{plain.find(by_key)}; named != std::string::npos && (page_screen.thumb > 0 || !may_start)) plain.replace(named, by_key.size(), may_start ? "with that box," : "once in an aircraft,");
    say(nothing ? std::string{} : std::move(plain));
  }
  while(!page_text.empty() && blank && page_text.back().words.empty() && (mission_starts.empty() || mission_starts.back().line + box_lines < page_text.size())) page_text.pop_back();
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
  auto const letters{large_text() ? label : small};
  unsigned int const length{text_length()};
  if(length == 0) canvas.text(16, places.top + 20, "The tower has nothing to tell here.", letters, page_canvas::white);
  unsigned int const first{first_line()};
  unsigned int const end{std::min(first + static_cast<unsigned int>(places.rows), length)};
  auto down{[&](unsigned int const line){return places.top + static_cast<int>(line - first) * places.pitch;}};
  for(unsigned int n{first}; n < end; ++n) {
    canvas.text(16, down(n) + places.pitch / 2, page_text[n].words, letters, page_text[n].marked ? page_canvas::yellow : page_canvas::white);
  }
  for(unsigned int n{0}; n != mission_starts.size(); ++n) {
    auto const &start{mission_starts[n]};
    unsigned int const past{start.line + start.lines};
    if(past <= first || start.line >= end) continue;
    if(start.line < first || past > end) {
      // Not whole: its words alone, until it is scrolled to.
      if(start.line >= first) canvas.text(16, down(start.line) + places.pitch / 2, "...", letters, page_canvas::yellow);
      continue;
    }
    page_canvas::box const area{8, down(start.line) + gap, width - 18, down(start.line) + static_cast<int>(start.lines) * places.pitch - gap};
    bool const chosen{n == selection};
    int const halfway{(area.top + area.bottom) / 2};
    canvas.card(area, chosen);
    canvas.text(20, halfway, "\x10", label, page_canvas::yellow);
    canvas.text(44, halfway, "Start there", label, chosen ? page_canvas::yellow : page_canvas::white);
    // A longer title is in smaller letters, or cut: all of it is in the text above.
    int const room{area.right - 24 - (44 + 11 * canvas.letter(label))};
    std::string title{start.to.title};
    auto const lettering{static_cast<int>(title.size()) * canvas.letter(letters) <= room ? letters : small};
    if(size_t const most{static_cast<size_t>(room / canvas.letter(lettering))}; title.size() > most) title = title.substr(0, most - 3) + "...";
    canvas.text(area.right - 12, halfway, title, lettering, page_canvas::cyan, right);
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
int front_end::report_top() const noexcept {
  return roomy() ? 68 : 56;
}
void front_end::draw_report(page_canvas &canvas, sortie_statistics const &result, pilot_record const &after, pilot_record const &before, score_context const context, int const from, int const foot) const {
  /// A flight's score and what makes it, and all it counts beside the pilot's records. A heart marks one it broke
  int const width{page_area().width};
  auto const factors{calculate_score_factors(result, context)};
  auto const score{calculate_score(result, context)};
  auto const points{std::format("Score {}", score)};
  // Its lines stand further apart where they are larger.
  bool const large{roomy()};
  auto fitting{[&](std::string_view const words, int const room){return large && static_cast<int>(words.size()) * canvas.letter(label) <= room ? label : small;}};
  int const upper{from + (large ? 22 : 12)};
  int const beside{large ? 12 : 8};
  auto const aside{large ? label : small};
  canvas.text(16, upper, points, page_canvas::size::title, page_canvas::yellow);
  if(score > before.best_sortie_score()) canvas.text(24 + static_cast<int>(points.size()) * canvas.letter(page_canvas::size::title), upper, "\x03", label, red);
  canvas.text(width - 16, upper - beside, std::format("Best {}", after.best_sortie_score()), aside, page_canvas::white, right);
  canvas.text(width - 16, upper + beside, std::format("Career {}", after.career_score()), aside, page_canvas::white, right);
  std::string sum{std::format("{} for targets, x {} for where it ended, x {} for the landing", factors.base, factors.present, factors.mission)};
  if(result.aircraft_lost != 0) sum += std::format(", / {} for planes", result.aircraft_lost + 1);
  // A score of six figures takes fewer words.
  if(static_cast<int>(sum.size()) * canvas.letter(small) > width - 32) sum = std::format("{} for targets, x {} x {}, / {} for planes", factors.base, factors.present, factors.mission, result.aircraft_lost + 1);
  canvas.text(16, from + (large ? 58 : 34), sum, fitting(sum, width - 32), page_canvas::cyan);
  draw_counts(canvas, result, after, &before, "This flight", from + (large ? 86 : 54), foot);
}
void front_end::draw_counts(page_canvas &canvas, sortie_statistics const &result, pilot_record const &after, pilot_record const *const before, std::string_view const first, int const from, int const foot) const {
  /// All that a flight counts beside the pilot's records. A heart marks one it broke, if it is known what stood before
  int const width{page_area().width};
  std::array<std::pair<std::string_view, int>, 4> const columns{{{first, width * 50 / 100}, {"Most ever", width * 66 / 100}, {"Best flight", width * 82 / 100}, {"Career", width - 20}}};
  int const heads{from};
  for(auto const &[words, x] : columns) canvas.text(x, heads, words, small, page_canvas::cyan, right);
  int const top{heads + 10};
  int const pitch{std::min(roomy() ? 40 : 26, (foot - top) / static_cast<int>(report_rows.size()))};
  auto const letters{on_phone() && pitch >= 26 && width >= 740 ? label : small};
  auto const peaks{after.individual_records()};
  auto const best{after.best_sortie()};
  auto const career{after.career()};
  for(unsigned int n{0}; n != report_rows.size(); ++n) {
    auto const &row{report_rows[n]};
    int const y{top + static_cast<int>(n) * pitch};
    int const halfway{y + pitch / 2};
    if(n % 2 == 0) canvas.fill({8, y, width - 8, y + pitch}, page_canvas::chosen_paper);
    canvas.text(16, halfway, row.name, letters, n < enemies ? page_canvas::white : page_canvas::grey);
    int const now{row.value(result)};
    std::array<int, 4> const values{now, row.value(peaks), row.value(best), row.value(career)};
    for(unsigned int column{0}; column != values.size(); ++column) canvas.text(columns[column].second, halfway, std::to_string(values[column]), letters, column == 0 ? page_canvas::yellow : page_canvas::white, right);
    if(n < enemies && before && now > row.value(before->individual_records())) canvas.text(columns[0].second + 4, halfway, "\x03", small, red);
  }
}
void front_end::render_current_score(render::framebuffer &target) const {
  /// Reckoned as the original does, as though the pilot had just landed, and kept nowhere
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto result{latest_result.value_or(sortie_statistics{})};
  result.mark(sortie_status::home);
  result.mark(sortie_status::landed);
  auto const *record{campaign.active_pilot()};
  std::string about{flown ? flight_name() : practice};
  // Only a flight for the campaign, as the command line's is too, is in the world that is active, and has its record.
  bool const campaigning{!unscored() && !(flown && flown->training)};
  if(auto const active{campaign.active_theatre()}; practice.empty() && campaigning && active && *active < saved_theatres.size()) {
    record = &saved_theatres[*active].pilot;
    about = saved_theatres[*active].title;
  }
  pilot_record const before{record ? *record : pilot_record{}};
  auto after{before};
  after.finish_sortie(result, score_context::flight_report);
  draw_heading(canvas, 20, "Score so far", about);
  canvas.text(16, roomy() ? 50 : 44, "What this flight would score if you had just landed at home.", roomy() ? label : small, page_canvas::white);
  int const foot{draw_going_on(canvas, "Keep flying")};
  draw_report(canvas, result, after, before, score_context::flight_report, report_top(), foot - gap);
}
void front_end::render_sortie_report(render::framebuffer &target) const {
  page_canvas canvas{target, menu_font, page_area(), &said};
  auto const result{latest_result.value_or(sortie_statistics{})};
  auto after{mission_prior};
  after.finish_sortie(result);
  draw_heading(canvas, 20, "Sortie report", pilot_in_short());
  auto const letters{roomy() ? label : small};
  int const first{roomy() ? 50 : 44};
  int const width{page_area().width};
  auto const time{std::format("{}:{:02}:{:02} in the air", result.elapsed_seconds / 3600, result.elapsed_seconds / 60 % 60, result.elapsed_seconds % 60)};
  canvas.text(width - 16, first, time, letters, page_canvas::white, right);
  // A flight that ended in many ways takes another line for them.
  int const line_height{roomy() ? 24 : 16};
  int below{0};
  for(auto const &line : wrapped(how_it_ended(result), static_cast<size_t>((width - 32) / canvas.letter(letters)) - time.size() - 2)) {
    canvas.text(16, first + below, line, letters, page_canvas::white);
    below += line_height;
  }
  int const foot{draw_going_on(canvas, "Go on")};
  draw_report(canvas, result, after, mission_prior, score_context::campaign, report_top() + below - line_height, foot - gap);
}
void front_end::render_career_report(render::framebuffer &target) const {
  /// The pilot after the flight
  page_canvas canvas{target, menu_font, page_area(), &said};
  draw_heading(canvas, 20, "Your career", pilot_in_short());
  draw_career(canvas, returned_pilot ? &*returned_pilot : nullptr, "This flight", draw_going_on(canvas, "Go on") - gap);
}
int front_end::draw_standing(page_canvas &canvas, std::string_view const status, pilot_record const &record) const {
  /// Three lines on whoever or whatever a report is about. Gives where what stands under them is headed
  auto const career{record.career()};
  bool const large{roomy()};
  auto const letters{large ? label : small};
  int const apart{large ? 26 : 18};
  int const first{heading_height() + (large ? 14 : 10)};
  canvas.text(16, first, status, letters, page_canvas::white);
  canvas.text(16, first + apart, std::format("{} mission{}, {}.{} hours in the air", record.sorties(), record.sorties() == 1 ? "" : "s", career.elapsed_seconds / 3600, career.elapsed_seconds / 360 % 10), letters, page_canvas::white);
  canvas.text(16, first + 2 * apart, std::format("Best score {}   Total score {}", record.best_sortie_score(), record.career_score()), letters, page_canvas::yellow);
  return first + 2 * apart + (large ? 28 : 20);
}
void front_end::draw_career(page_canvas &canvas, pilot_record const *const pilot, std::string_view const first_heading, int const foot) const {
  /// The career so far, the last flight's part in it, and the decorations worn
  int const width{page_area().width};
  pilot_record const record{pilot ? *pilot : pilot_record{}};
  auto const career{record.career()};
  bool const large{roomy()};
  auto const letters{large ? label : small};
  int const heads{draw_standing(canvas, status_of(pilot), record)};
  int const across{large ? width * 54 / 100 : width / 2 - 4};
  int const top{heads + 10};
  int const pitch{std::min(large ? 36 : 26, (foot - top) / static_cast<int>(medal_definitions.size()))};
  canvas.text(across - 80, heads, first_heading, small, page_canvas::cyan, right);
  canvas.text(across - 8, heads, "Career", small, page_canvas::cyan, right);
  auto const flight{record.last_sortie()};
  // In larger letters only where a letter's room stays between a name and its numbers.
  auto const table{large && std::ranges::all_of(report_rows, [&](auto const &row){
    int const letter{canvas.letter(label)};
    int const now{across - 80 - static_cast<int>(std::to_string(row.value(flight)).size()) * letter};
    int const ever{across - 8 - static_cast<int>(std::to_string(row.value(career)).size()) * letter};
    return 16 + static_cast<int>(row.name.size() + 1) * letter <= now && across - 80 + letter <= ever;
  }) ? label : small};
  for(unsigned int n{0}; n != report_rows.size(); ++n) {
    int const y{top + static_cast<int>(n) * pitch};
    int const halfway{y + pitch / 2};
    if(n % 2 == 0) canvas.fill({8, y, across, y + pitch}, page_canvas::chosen_paper);
    canvas.text(16, halfway, report_rows[n].name, table, n < enemies ? page_canvas::white : page_canvas::grey);
    canvas.text(across - 80, halfway, std::to_string(report_rows[n].value(flight)), table, page_canvas::yellow, right);
    canvas.text(across - 8, halfway, std::to_string(report_rows[n].value(career)), table, page_canvas::white, right);
  }
  int const medals{across + 16};
  canvas.text(medals, heads, "Decorations", small, page_canvas::cyan);
  int y{top + pitch / 2};
  // All of one size, with room for how many of each.
  bool const roomy_names{large && std::ranges::all_of(medal_definitions, [&](auto const &award){
    return record.awards(award.kind) == 0 || medals + 30 + static_cast<int>(award.name.size() + 5) * canvas.letter(label) <= width - 16;
  })};
  auto const names{roomy_names ? label : small};
  for(auto const &award : medal_definitions) {
    unsigned int const worn{record.awards(award.kind)};
    if(worn == 0) continue;
    canvas.text(medals, y, std::string_view{award.glyphs.data(), award.glyphs.size()}, names, render::ega_palette[award.colour]);
    canvas.text(medals + (large ? 30 : 24), y, award.name, names, page_canvas::white);
    if(worn > 1) canvas.text(width - 16, y, std::format("x {}", worn), names, page_canvas::yellow, right);
    y += pitch;
  }
  if(y == top + pitch / 2) canvas.text(medals, y, "None yet", names, page_canvas::grey);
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
