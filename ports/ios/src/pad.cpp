#include "pad.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>
#include "platform/key_codes.h"

namespace corncob::ios {

namespace {

using game::control_id;

// Each on-screen button by the name the session's record gives it, every one of them in order, those for the game's
// controls, MORE's pop-out's among them, by the control's name.
std::array<std::pair<control_id, std::string_view>, game::control_count> constexpr control_names{{
  {control_id::roll_left, "roll_left"},
  {control_id::roll_right, "roll_right"},
  {control_id::pitch_up, "pitch_up"},
  {control_id::pitch_down, "pitch_down"},
  {control_id::rudder_left, "rudder_left"},
  {control_id::rudder_right, "rudder_right"},
  {control_id::brakes, "brakes"},
  {control_id::throttle_up, "throttle_up"},
  {control_id::throttle_down, "throttle_down"},
  {control_id::forward, "forward"},
  {control_id::backward, "backward"},
  {control_id::strafe_left, "strafe_left"},
  {control_id::strafe_right, "strafe_right"},
  {control_id::jump, "jump"},
  {control_id::drop_through, "drop_through"},
  {control_id::gun, "gun"},
  {control_id::pistol, "pistol"},
  {control_id::cannon, "cannon"},
  {control_id::missile, "missile"},
  {control_id::autopilot, "autopilot"},
  {control_id::flaps, "flaps"},
  {control_id::rocket, "rocket"},
  {control_id::eject, "eject"},
  {control_id::parachute, "parachute"},
  {control_id::remote, "remote"},
  {control_id::rear, "rear"},
  {control_id::cockpit, "cockpit"},
  {control_id::ground, "ground"},
  {control_id::look, "look"},
  {control_id::map, "map"},
  {control_id::rescue, "rescue"},
  {control_id::messages, "messages"},
  {control_id::pause, "pause"},
  {control_id::bomb, "bomb"},
  {control_id::charge, "charge"},
  {control_id::detonate, "detonate"},
  {control_id::sound, "sound"},
  {control_id::fast_forward, "fast_forward"},
  {control_id::first_person, "first_person"},
  {control_id::third_person, "third_person"},
  {control_id::turn_left, "turn_left"},
  {control_id::turn_right, "turn_right"},
  {control_id::look_up, "look_up"},
  {control_id::look_down, "look_down"},
}};
static_assert([]{
  for(std::size_t at{0}; at < control_names.size(); ++at) {
    if(static_cast<std::size_t>(control_names[at].first) != at) return false;
  }
  return true;
}(), "control_names has each control once, in order");
std::array<std::pair<pad_button, std::string_view>, 19> constexpr button_names{{
  {pad_button::view, "view"},
  {pad_button::recentre, "level"},
  {pad_button::menu, "menu"},
  {pad_button::more, "more"},
  {pad_button::mission, "mission"},
  {pad_button::score, "score"},
  {pad_button::help, "help"},
  {pad_button::up, "up"},
  {pad_button::down, "down"},
  {pad_button::left, "left"},
  {pad_button::right, "right"},
  {pad_button::accept, "ok"},
  {pad_button::back, "back"},
  {pad_button::keyboard, "keyboard"},
  {pad_button::sensitivity, "tilt"},
  {pad_button::telemetry, "log"},
  {pad_button::sending, "send"},
  {pad_button::throttle, "throttle"},
  {pad_button::rudder, "rudder"},
}};

// Whether the button changes a setting, which a stray touch mustn't.
bool changes_setting(pad_button const which) {
  return which == pad_button::sensitivity || which == pad_button::telemetry || which == pad_button::sending;
}

// Half open, so that of two places side by side one has their edge.
bool contains(menu_place const &place, double const x, double const y) {
  return x >= place.left && x < place.left + place.width && y >= place.top && y < place.top + place.height;
}

menu_place grown(menu_place const &place, double const by) {
  return {place.left - by, place.top - by, place.width + 2 * by, place.height + 2 * by};
}

} // anonymous namespace

// A button to lay out, taller than the rest if tall.
struct pad::item {
  pad_tap id;
  char const *label;
  bool tall{false};
};

// A column of buttons at an edge of the screen: some from the top down, the rest from the bottom up.
struct pad::column {
  std::vector<item> top;
  std::vector<item> bottom;                                                    // From the bottom up.
};

// The buttons for walking: columns from the left and right edges inwards, a row across the middle of the top, and the
// pop-out's.
struct pad::walking_buttons {
  std::vector<column> left;
  std::vector<column> right;
  std::vector<item> middle;
  std::vector<item> more;
};

std::string_view pad_name(pad_tap const tap) {
  if(tap.button == pad_button::control) {
    auto const at{static_cast<std::size_t>(tap.control)};
    return at < control_names.size() ? control_names[at].second : "unknown";
  }
  auto const found{std::ranges::find(button_names, tap.button, &std::pair<pad_button, std::string_view>::first)};
  return found == button_names.end() ? "unknown" : found->second;
}

std::optional<int> key_of(pad_button const button) {
  namespace keys = platform::key;
  switch(button) {
  case pad_button::menu:
  case pad_button::back:
    return keys::escape;
  case pad_button::up:
    return keys::up;
  case pad_button::down:
    return keys::down;
  case pad_button::left:
    return keys::left;
  case pad_button::right:
    return keys::right;
  case pad_button::accept:
    return keys::enter;
  case pad_button::mission:
    return keys::function(2);
  case pad_button::score:
    return keys::function(3);
  case pad_button::help:
    return keys::function(4);
  default:
    return std::nullopt;
  }
}

bool held_control(control_id const id) {
  /// The controls the game reads as keys held each frame; the rest act once, as their keys do when released
  using enum control_id;
  switch(id) {
  case roll_left:
  case roll_right:
  case pitch_up:
  case pitch_down:
  case rudder_left:
  case rudder_right:
  case brakes:
  case throttle_up:
  case throttle_down:
  case forward:
  case backward:
  case strafe_left:
  case strafe_right:
  case jump:
  case drop_through:
  case gun:
  case pistol:
  case cannon:
  case missile:
  case fast_forward:
    return true;
  default:
    return false;
  }
}

pad::pad() = default;
pad::~pad() = default;

// Flight's buttons along the top, in the order lay_out_flight has their places, and its pop-out: the controls used less,
// with the pages F2, F3 and F4 show, the mission, the score and help.
std::vector<pad::item> pad::flight_row() {
  using enum pad_button;
  return {{{recentre}, "LEVEL"}, {{control, control_id::flaps}, "FLAPS"}, {{control, control_id::autopilot}, "AUTO"}, {{control, control_id::fast_forward}, "FAST"},
          {{more}, "MORE"}, {{view}, "VIEW"}, {{menu}, "MENU"}};
}

std::vector<pad::item> pad::flight_more() {
  using enum pad_button;
  return {{{control, control_id::rocket}, "ROCKET"}, {{control, control_id::eject}, "EJECT"}, {{control, control_id::parachute}, "CHUTE"},
          {{control, control_id::look}, "LOOK"}, {{control, control_id::rear}, "REAR"}, {{control, control_id::cockpit}, "PANEL"},
          {{control, control_id::map}, "MAP"}, {{control, control_id::messages}, "RADIO"}, {{control, control_id::ground}, "GROUND"},
          {{control, control_id::remote}, "REMOTE"}, {{control, control_id::sound}, "SOUND"}, {{mission}, "MISSION"}, {{score}, "SCORE"}, {{help}, "HELP"}};
}

pad::walking_buttons pad::walking_layout() {
  /// Walking and strafing under the left thumb, the pistol, jumping and the charges under the right
  using enum pad_button;
  return {
    .left{
      {.top{{{recentre}, "LEVEL"}}, .bottom{{{control, control_id::strafe_left}, "\u25C0"}}},
      {.top{}, .bottom{{{control, control_id::backward}, "\u25BC"}, {{control, control_id::forward}, "\u25B2"}}},
      {.top{}, .bottom{{{control, control_id::strafe_right}, "\u25B6"}}},
    },
    .right{
      {.top{{{menu}, "MENU"}}, .bottom{{{control, control_id::pistol}, "FIRE", true}, {{control, control_id::jump}, "JUMP"}}},
      {.top{{{view}, "VIEW"}},
       .bottom{{{control, control_id::drop_through}, "DROP"}, {{control, control_id::charge}, "PLANT"}, {{control, control_id::detonate}, "BOOM"}}},
    },
    .middle{{{control, control_id::fast_forward}, "FAST"}, {{more}, "MORE"}},
    .more{{{control, control_id::rescue}, "RESCUE"}, {{control, control_id::parachute}, "CHUTE"}, {{control, control_id::map}, "MAP"},
          {{control, control_id::messages}, "RADIO"}, {{control, control_id::ground}, "GROUND"}, {{control, control_id::remote}, "REMOTE"},
          {{mission}, "MISSION"}, {{score}, "SCORE"}, {{help}, "HELP"}},
  };
}

bool pad::applies(item const &each, control_set const &available, bool const pages) {
  /// A control among those that do now, VIEW with either view, and the pages where they show
  auto has{[&](control_id const id){return available.test(static_cast<std::size_t>(id));}};
  switch(each.id.button) {
  case pad_button::control:
    return has(each.id.control);
  case pad_button::view:
    return has(control_id::first_person) || has(control_id::third_person);
  case pad_button::mission:
  case pad_button::score:
  case pad_button::help:
    return pages;
  default:
    return true;
  }
}

pad_buttons every_pad_button(bool const sends) {
  pad_buttons found;
  auto note{[](std::vector<pad_tap> &into, pad_tap const tap){
    if(std::ranges::find(into, tap) == into.end()) into.push_back(tap);
  }};
  using enum pad_button;
  for(pad_tap const slid : {pad_tap{throttle}, pad_tap{control, control_id::brakes}, pad_tap{rudder}}) note(found.every, slid);
  for(auto const &each : pad_weapons) note(found.every, {control, each.id});
  for(auto const &one : pad::flight_row()) note(found.every, one.id);
  auto const walked{pad::walking_layout()};
  for(auto const *const side : {&walked.left, &walked.right}) {
    for(auto const &each : *side) {
      for(auto const &one : each.top) note(found.every, one.id);
      for(auto const &one : each.bottom) note(found.every, one.id);
    }
  }
  for(auto const &one : walked.middle) note(found.every, one.id);
  for(auto const &more : {pad::flight_more(), walked.more}) {
    for(auto const &one : more) {
      note(found.every, one.id);
      note(found.popped, one.id);
    }
  }
  for(pad_button const which : {up, down, left, right, accept, back, keyboard, sensitivity, telemetry}) note(found.every, {which});
  if(sends) note(found.every, {sending});
  return found;
}

void pad::resize(double const across, double const down, menu_place const &clear, double const now) {
  if(across == width && down == height && clear == area) return;
  width = across;
  height = down;
  area = clear;
  unseen();                                                                    // NEXT and the settings' buttons show elsewhere now.
  lay_out(now);
}

void pad::show(pad_scene const &next, double const now) {
  if(next == scene && laid_out) return;
  // The pop-out is for the buttons it was opened among: leaving the aircraft or climbing into one closes it.
  if(next.context != pad_context::menus) {
    if(played != pad_context::menus && next.context != played) more = false;
    played = next.context;
  }
  if(next.settings && !scene.settings) guard.hidden();
  if((next.picture || next.report) && ((!scene.picture && !scene.report) || next.message != scene.message)) next_guard.hidden();
  scene = next;
  lay_out(now);
}

void pad::seen(double const now) {
  guard.seen(now);
  next_guard.seen(now);
}

void pad::unseen() {
  guard.hidden();
  next_guard.hidden();
}

void pad::show_more(bool const open, double const now) {
  more = open;
  lay_out(now);
}

void pad::toggle_more(double const now) {
  show_more(!more, now);
}

void pad::label_recording(std::string const &label, double const now) {
  if(label == recording) return;
  recording = label;
  lay_out(now);
}

void pad::label_sending(std::string const &label, double const now) {
  if(label == sending) return;
  sending = label;
  lay_out(now);
}

void pad::pose(slides_shown const which) {
  posed = which;
}

void pad::lay_out(double const now) {
  /// Within the clear area, each button a comfortable thumb's width, smaller where a column would otherwise not fit
  laid.clear();
  laid_out = true;
  popped.reset();
  flight.reset();
  auto const throttle_was{std::exchange(throttle_at, std::nullopt)};
  auto const rudder_was{std::exchange(rudder_at, std::nullopt)};
  switch(scene.context) {
  case pad_context::menus:
    lay_out_menu();
    break;
  case pad_context::flight:
    lay_out_flying();
    break;
  case pad_context::walking:
    lay_out_walking();
    break;
  }
  // A slider that has gone, or moved, lets go of its finger, and so of the brakes.
  if(throttle_was != throttle_at) drop_throttle(now);
  if(rudder_was != rudder_at) drop_rudder(now);
  // A finger on a button that is gone acts no more, and one its button moved from under lets go of it until it slides
  // back, as if it had slid off.
  std::erase_if(fingers, [&](auto const &held){
    bool const gone{std::ranges::none_of(laid, [&](pad_key const &key){return key.id == held.second.id;})};
    if(gone) note_press(held.second, now);
    return gone;
  });
  for(auto &[which, held] : fingers) {
    auto const *const key{key_at(held.x, held.y)};
    bool const on{key && key->id == held.id};
    if(on && !held.on) held.on_since = now;
    if(!on && held.on) held.held += now - held.on_since;
    held.on = on;
  }
  ++layouts_made;
  dirty = true;
}

void pad::lay_out_menu() {
  /// The arrows at the left thumb and the choices at the right, off the menu, unless the page has its own to tap or is a
  /// picture, with only what goes on from it; where settings may be changed, their buttons in place of the arrows left and
  /// right
  auto const places{lay_out_menus(area)};
  auto place{[&](pad_button const which, std::string const &label, menu_place const &at){
    laid.push_back({.id{which}, .label{label}, .frame{at}, .held{false}, .lit{false}});
  }};
  if(scene.picture) {
    place(pad_button::accept, "NEXT", places.accept);
    if(scene.back) place(pad_button::back, "SKIP", places.back);
  } else if(!scene.own_buttons) {
    place(pad_button::up, "\u25B2", places.up);
    place(pad_button::down, "\u25BC", places.down);
    if(!scene.settings) {
      place(pad_button::left, "\u25C0", places.left);
      place(pad_button::right, "\u25B6", places.right);
    }
    place(pad_button::accept, "OK", places.accept);
    if(scene.back) place(pad_button::back, "BACK", places.back);
  }
  if(scene.settings) {
    place(pad_button::sensitivity, scene.sensitivity, places.settings[0]);
    if(!recording.empty()) place(pad_button::telemetry, recording, places.settings[1]);
    if(!sending.empty()) place(pad_button::sending, sending, places.settings[2]);
  }
  if(scene.typing) place(pad_button::keyboard, "ABC", places.keyboard);
}

void pad::add(item const &each, menu_place const &frame) {
  bool const lit{each.id.button == pad_button::control ? scene.lit.test(static_cast<std::size_t>(each.id.control))
                 : each.id.button == pad_button::view ? scene.chasing : each.id.button == pad_button::more && popped.has_value()};
  bool const held{each.id.button == pad_button::control && held_control(each.id.control)};
  laid.push_back({.id{each.id}, .label{each.label}, .frame{frame}, .held{held}, .lit{lit}});
}

void pad::lay_out_more(std::vector<item> const &items, menu_place const &place, double const size, double const gap) {
  /// The pop-out's buttons in a place, on their tray
  auto const grid{lay_out_grid(place, items.size(), size, gap)};
  popped = grown(grid.whole(), gap / 2);
  for(std::size_t index{0}; index < items.size(); ++index) add(items[index], grid.place(index));
}

void pad::lay_out_flying() {
  /// The throttle and the rudder at the left thumb, the weapons at the right, and the rest along the top; while it is open,
  /// the pop-out between them
  flight = lay_out_flight(area, scene.gauges);
  auto const &places{*flight};
  auto now{[&](item const &each){return applies(each, scene.available, scene.pages);}};
  auto one{[&](control_id const id){return now({{pad_button::control, id}, ""});}};
  auto items{flight_more()};
  std::erase_if(items, [&](item const &each){return !now(each);});
  if(more && !items.empty()) lay_out_more(items, places.between, places.cell, 8.0);
  auto const row{flight_row()};
  for(std::size_t index{0}; index < row.size(); ++index) {
    if(!now(row[index]) || (row[index].id.button == pad_button::more && items.empty())) continue;
    add(row[index], places.row[index]);
    laid.back().quiet = true;
  }
  for(auto const &each : pad_weapons) {
    if(one(each.id)) add({{pad_button::control, each.id}, ""}, places.*each.place);
  }
  if(one(control_id::throttle_up)) {
    throttle_at = places.throttle;
    throttle.measure(places.travel);
  }
  if(one(control_id::rudder_left)) {
    rudder_at = places.rudder;
    rudder.measure(places.rudder.width / 2);
  }
  if(!placed) return;
  auto say{[](menu_place const &each){return std::format("{:.1f} {:.1f} {:.1f} {:.1f}", each.left, each.top, each.width, each.height);}};
  placed(std::format("of {:.0f}x{:.0f} points, throttle {}, idle at {:.1f}, full {:.1f} above, rudder {}, guns {}", width, height, say(places.throttle), places.idle,
                     places.travel, say(places.rudder), say(places.guns)));
}

void pad::lay_out_walking() {
  /// Columns in from each edge, each stacking from the top down and from the bottom up, standing on the gauges where it
  /// is over them; a row across the middle of the top; and, while it is open, the pop-out between the outer columns in
  /// place of the inner ones
  auto chosen{walking_layout()};
  auto keep{[&](std::vector<item> &items){
    std::erase_if(items, [&](item const &each){return !applies(each, scene.available, scene.pages);});
  }};
  for(auto *const side : {&chosen.left, &chosen.right}) {
    for(auto &each : *side) {
      keep(each.top);
      keep(each.bottom);
    }
  }
  keep(chosen.more);
  keep(chosen.middle);
  if(chosen.more.empty()) std::erase_if(chosen.middle, [](item const &each){return each.id.button == pad_button::more;});
  bool const open{more && !chosen.more.empty()};
  std::size_t const columns{open ? std::size_t{1} : std::max(chosen.left.size(), chosen.right.size())};
  double const area_right{area.left + area.width};
  double const area_foot{area.top + area.height};
  auto heights{[](std::vector<item> const &items){
    double total{0};
    for(auto const &each : items) total += each.tall ? 1.4 : 1.0;
    return total;
  }};
  auto column_x{[&](bool const from_right, std::size_t const index, double const size){
    double const gap{size * 0.2};
    double const inwards{gap + static_cast<double>(index) * (size + gap)};
    return from_right ? area_right - inwards - size : area.left + inwards;
  }};
  // How far down a column at x may reach: to the gauges, where it is over them, or else the clear area's foot.
  auto floor_at{[&](double const x, double const size){
    bool const over{scene.gauges && x < scene.gauges->left + scene.gauges->width && x + size > scene.gauges->left};
    return over ? std::max(scene.gauges->top, area.top) : area_foot;
  }};
  // The size that lets every column fit, a little smaller each time one doesn't, as the gauges a column stands on depend
  // on where the size puts it.
  double size{std::clamp(area.height / 6.0, 44.0, 76.0)};
  for(int attempt{0}; attempt < 4; ++attempt) {
    double fits{size};
    for(bool const from_right : {false, true}) {
      auto const &side{from_right ? chosen.right : chosen.left};
      for(std::size_t index{0}; index < std::min(columns, side.size()); ++index) {
        auto const &each{side[index]};
        std::size_t const count{each.top.size() + each.bottom.size()};
        if(count == 0) continue;
        double const units{heights(each.top) + heights(each.bottom) + 0.2 * static_cast<double>(count + 1)};
        double const room{floor_at(column_x(from_right, index, size), size) - area.top};
        fits = std::min(fits, room / units);
      }
    }
    if(fits >= size - 0.5) break;
    size = std::max(std::floor(fits), 30.0);
  }
  double const gap{size * 0.2};
  double const top{area.top + gap};
  auto put{[&](item const &each, double const x, double const y){
    add(each, {x, y, size, each.tall ? size * 1.4 : size});
  }};
  // The pop-out: a grid as even as it can be, between the outer columns, below the top row and above the gauges.
  if(open) {
    double const inner_left{column_x(false, 0, size) + size + gap};
    double const inner_right{column_x(true, 0, size) - gap};
    double const ceiling{top + size + gap};
    double const foot{(scene.gauges ? std::max(scene.gauges->top, ceiling) : area_foot) - gap};
    lay_out_more(chosen.more, {inner_left, ceiling, inner_right - inner_left, foot - ceiling}, size, gap);
  }
  // The edges' columns, and how far in from each edge those with buttons at the top reach.
  double top_left{area.left};
  double top_right{area_right};
  for(bool const from_right : {false, true}) {
    auto const &side{from_right ? chosen.right : chosen.left};
    for(std::size_t index{0}; index < std::min(columns, side.size()); ++index) {
      auto const &each{side[index]};
      double const x{column_x(from_right, index, size)};
      double y{top};
      for(auto const &one : each.top) {
        put(one, x, y);
        y += (one.tall ? size * 1.4 : size) + gap;
      }
      if(!each.top.empty()) {
        if(from_right) top_right = std::min(top_right, x - gap);
        else top_left = std::max(top_left, x + size + gap);
      }
      y = floor_at(x, size) - gap;
      for(auto const &one : each.bottom) {
        y -= one.tall ? size * 1.4 : size;
        put(one, x, y);
        y -= gap;
      }
    }
  }
  // The middle row, centred between the columns' top buttons, or on the screen where it doesn't fit between them.
  double const row{static_cast<double>(chosen.middle.size()) * (size + gap) - gap};
  double x{top_right - top_left >= row ? (top_left + top_right - row) / 2 : area.left + area.width / 2 - row / 2};
  for(auto const &each : chosen.middle) {
    put(each, x, top);
    x += size + gap;
  }
}

pad_key const *pad::key_at(double const x, double const y) const {
  /// The button under the point, or else the nearest whose slack, a little room for a thumb that lands near, takes it in:
  /// the slack of neighbours overlaps between them
  pad_key const *nearest{nullptr};
  double nearest_distance{0};
  for(auto const &key : laid) {
    // A setting's button has none, so that a tap meant for a menu's item beside it can't change the setting.
    double const slack{changes_setting(key.id.button) ? 0.0 : 8.0};
    if(!contains(grown(key.frame, slack), x, y)) continue;
    // A weapon is round, and the corners of its frame, over its neighbours', aren't its.
    bool const round{key.label.empty()};
    double const across{std::max({key.frame.left - x, 0.0, x - (key.frame.left + key.frame.width)})};
    double const down{std::max({key.frame.top - y, 0.0, y - (key.frame.top + key.frame.height)})};
    double const off{std::hypot(x - (key.frame.left + key.frame.width / 2), y - (key.frame.top + key.frame.height / 2))};
    double const distance{round ? std::max(off - key.frame.width / 2, 0.0) : std::hypot(across, down)};
    if(round && distance > slack) continue;
    if(!nearest || distance < nearest_distance) {
      nearest = &key;
      nearest_distance = distance;
    }
  }
  return nearest;
}

bool pad::on_slider(std::optional<menu_place> const &place, double const x, double const y, bool const to_edge) const {
  /// On the slider, or, with no button there, near it. The throttle's reaches to the screen's edge, as a thumb there may be
  /// off its track
  if(!place) return false;
  if(contains(*place, x, y)) return true;
  auto reach{grown(*place, 8.0)};
  if(to_edge) {
    reach.width += reach.left;
    reach.left = 0;
  }
  return contains(reach, x, y) && !key_at(x, y);
}

bool pad::takes(double const x, double const y) const {
  return key_at(x, y) != nullptr || on_slider(throttle_at, x, y, true) || on_slider(rudder_at, x, y, false);
}

void pad::note_press(finger const &gone, double const now) const {
  if(record) record("touch", std::format("control={} held={:.3f}", pad_name(gone.id), gone.held_until(now)));
}

void pad::note_slide(std::string const &fields) const {
  if(record) record("slide", fields);
}

void pad::feel(feeling const what) const {
  if(felt) felt(what);
}

void pad::drop_throttle(double const now) {
  on_throttle.reset();
  felt_braking = false;                                                        // The brakes' end isn't felt when the finger was taken away.
  auto const ended{throttle.cancel(now)};
  if(!ended) return;
  for(auto const &line : describe(*ended)) note_slide(line);
}

void pad::drop_rudder(double const now) {
  on_rudder.reset();
  if(auto const ended{rudder.release(now)}) note_slide(describe(*ended));
}

void pad::let_go(double const now) {
  drop_throttle(now);
  drop_rudder(now);
  for(auto const &entry : std::exchange(fingers, {})) note_press(entry.second, now);
  dirty = true;
}

bool pad::touch(finger_id const which, double const x, double const y, double const at, double const now) {
  // One whose end never came.
  cancel(which, at, now);
  if(on_slider(throttle_at, x, y, true)) {
    if(throttle.touch(x, y, now)) on_throttle = which;
    feel(feeling::soon);
    return false;
  }
  if(on_slider(rudder_at, x, y, false)) {
    if(rudder.value() != 0) return false;                                      // A finger that has it over keeps it; one that hasn't gives way.
    drop_rudder(now);
    if(rudder.touch(x, now)) on_rudder = which;
    return false;
  }
  auto const *const key{key_at(x, y)};
  if(!key) return false;
  fingers[which] = {.id{key->id}, .x{x}, .y{y}, .on{true}, .on_since{at}, .began{at}};
  // The weapons and the sliders show their own fingers, with the next frame.
  if(key->label.empty()) feel(feeling::thud);
  else dirty = true;
  return true;
}

void pad::move(finger_id const which, double const x, double const y, double const at, double const now) {
  // A finger that slides off its button lets go of it, and takes it again if it slides back. The buttons need drawing again
  // only when one is let go or taken, as a thumb resting on one moves a little all the time.
  if(which == on_throttle) throttle.move(x, y, now);
  if(which == on_rudder) rudder.move(x);
  auto const found{fingers.find(which)};
  if(found == fingers.end()) return;
  auto &held{found->second};
  held.x = x;
  held.y = y;
  auto const *const key{key_at(x, y)};
  bool const on{key && key->id == held.id};
  if(on == held.on) return;
  if(on) held.on_since = at;
  else held.held += at - held.on_since;
  held.on = on;
  dirty = true;
}

bool pad::lift(finger_id const which, double const x, double const y, double const at, double const now) {
  if(which == on_throttle) {
    throttle.lift(x, y, now);
    on_throttle.reset();
  }
  if(which == on_rudder) {
    rudder.move(x);
    drop_rudder(now);
  }
  auto const found{fingers.find(which)};
  if(found == fingers.end()) return false;
  // A tap acts where the finger lifts on the button it went down on, if it was meant where it changes a setting; MORE's
  // opens and closes the pop-out.
  finger const lifted{found->second};
  auto const *const key{key_at(x, y)};
  bool toggled{false};
  if(key && key->id == lifted.id && !key->held) {
    if(key->id.button == pad_button::more) toggled = true;
    else if(scene.picture || scene.report) {
      // Each leads on to another page, which no other finger's tap is for before it shows.
      if(taps.empty() && next_guard.meant(lifted.began, at)) taps.push_back(lifted.id);
    } else if(!changes_setting(key->id.button) || guard.meant(lifted.began, at)) taps.push_back(lifted.id);
  }
  note_press(lifted, at);
  fingers.erase(found);
  dirty = true;
  return toggled;
}

void pad::cancel(finger_id const which, double const at, double const now) {
  if(which == on_throttle) drop_throttle(now);
  if(which == on_rudder) drop_rudder(now);
  auto const found{fingers.find(which)};
  if(found == fingers.end()) return;
  note_press(found->second, at);
  fingers.erase(found);
  dirty = true;
}

void pad::step_throttle(int const steps) {
  steps_asked += steps;
}

unsigned int pad::stepped() const {
  int const most{static_cast<int>(std::max(readings.most, idle_throttle))};
  return static_cast<unsigned int>(std::clamp(static_cast<int>(readings.throttle) + steps_asked * 20, static_cast<int>(idle_throttle), most));
}

double pad::steered() const {
  /// Added up, so that a finger at rest on the one takes nothing from the other
  return std::clamp(rudder.value() + throttle.steering(), -1.0, 1.0);
}

pad_slides pad::slides(double const now) {
  if(!throttle_at) steps_asked = 0;
  if(posed != slides_shown::none && throttle_at && rudder_at && !throttle.touched()) {
    // As fingers that went down, moved and stay there; again after a new layout, which lets go, but the throttle opens once.
    bool const brakes{posed == slides_shown::brakes};
    throttle.touch(0, 0, now);
    if(brakes || readings.throttle <= idle_throttle) throttle.move(0, throttle_at->height * (brakes ? 1.0 : -0.4), now);
    if(!brakes && rudder.touch(0, now)) rudder.move(rudder_at->width);
  }
  auto const moved{throttle.frame(readings.throttle, readings.most, now)};
  if(moved.ended) {
    for(auto const &line : describe(*moved.ended)) note_slide(line);
  }
  pad_slides asked{.throttle{moved.setting}, .brakes{throttle.braking()}, .rudder{steered()}};
  if(steps_asked != 0) {
    asked.throttle = stepped();
    steps_asked = 0;
    for(auto const &line : describe(throttle_drag{.from{readings.throttle}, .to{*asked.throttle}, .held{0}, .braked{0}, .steered{0}})) note_slide(line);
  }
  asked_throttle = asked.throttle.has_value();
  if(asked.brakes != felt_braking) feel(feeling::thud);
  felt_braking = asked.brakes;
  return asked;
}

void pad::read(flight_readings const &now) {
  if(asked_throttle && throttle_at && now.throttle / 20 != readings.throttle / 20) feel(feeling::click);
  readings = now;
}

std::optional<unsigned int> pad::ready(control_id const id) const {
  switch(id) {
  case control_id::missile:
    return readings.missiles;
  case control_id::bomb:
    return readings.bombs;
  default:
    return readings.rounds;                                                    // The guns' and the cannon's, which heat together.
  }
}

bool pad::holding(pad_tap const which) const {
  return std::ranges::any_of(fingers, [&](auto const &held){return held.second.on && held.second.id == which;});
}

control_set pad::held_controls() const {
  // Each finger's button is laid out: lay_out lets go of those that aren't.
  control_set held;
  for(auto const &entry : fingers) {
    finger const &each{entry.second};
    if(each.on && each.id.button == pad_button::control && held_control(each.id.control)) held.set(static_cast<std::size_t>(each.id.control));
  }
  return held;
}

std::optional<control_id> pad::control_under(std::string_view const label) const {
  auto const labelled{std::ranges::find(laid, label, &pad_key::label)};
  if(labelled == laid.end()) return std::nullopt;
  auto const *const under{key_at(labelled->frame.left + labelled->frame.width / 2, labelled->frame.top + labelled->frame.height / 2)};
  return under && under->id.button == pad_button::control ? std::optional{under->id.control} : std::nullopt;
}

std::vector<pad_tap> pad::take_taps() {
  return std::exchange(taps, {});
}

std::vector<tap_target> pad::targets() const {
  std::vector<tap_target> found;
  for(auto const &key : laid) found.push_back({key.label, key.frame.left + key.frame.width / 2, key.frame.top + key.frame.height / 2});
  return found;
}

bool pad::take_dirty() {
  return std::exchange(dirty, false);
}

} // namespace corncob::ios
