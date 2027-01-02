#include "pad.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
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
std::array<std::pair<pad_button, std::string_view>, 21> constexpr button_names{{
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
  {pad_button::stick, "stick"},
  {pad_button::drag, "drag"},
}};

// Whether the button changes a setting, which a stray touch mustn't.
bool changes_setting(pad_button const which) {
  return which == pad_button::sensitivity || which == pad_button::telemetry || which == pad_button::sending;
}

// Half open, so that of two places side by side one has their edge.
bool contains(menu_place const &place, double const x, double const y) {
  return x >= place.left && x < place.left + place.width && y >= place.top && y < place.top + place.height;
}

// The finger that push_stick() makes up.
pad::finger_id constexpr no_finger{std::numeric_limits<pad::finger_id>::max()};

menu_place grown(menu_place const &place, double const by) {
  return {place.left - by, place.top - by, place.width + 2 * by, place.height + 2 * by};
}

} // anonymous namespace

// A button to lay out.
struct pad::item {
  pad_tap id;
  char const *label;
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
  return {{{recentre}, "LEVEL"}, {{control, control_id::flaps}, "FLAPS"}, {{control, control_id::autopilot}, "AUTO"}, {{more}, "MORE"}, {{view}, "VIEW"}, {{menu}, "MENU"}};
}

std::vector<pad::item> pad::flight_more() {
  using enum pad_button;
  return {{{control, control_id::rocket}, "ROCKET"}, {{control, control_id::eject}, "EJECT"}, {{control, control_id::parachute}, "CHUTE"},
          {{control, control_id::look}, "LOOK"}, {{control, control_id::rear}, "REAR"}, {{control, control_id::cockpit}, "PANEL"},
          {{control, control_id::map}, "MAP"}, {{control, control_id::messages}, "RADIO"}, {{control, control_id::ground}, "GROUND"},
          {{control, control_id::remote}, "REMOTE"}, {{control, control_id::sound}, "SOUND"}, {{mission}, "MISSION"}, {{score}, "SCORE"}, {{help}, "HELP"}};
}

// And on foot.
std::vector<pad::item> pad::walking_row() {
  using enum pad_button;
  return {{{recentre}, "LEVEL"}, {{more}, "MORE"}, {{view}, "VIEW"}, {{menu}, "MENU"}};
}

std::vector<pad::item> pad::walking_more() {
  using enum pad_button;
  return {{{control, control_id::rescue}, "RESCUE"}, {{control, control_id::parachute}, "CHUTE"}, {{control, control_id::map}, "MAP"},
          {{control, control_id::messages}, "RADIO"}, {{control, control_id::ground}, "GROUND"}, {{control, control_id::remote}, "REMOTE"},
          {{mission}, "MISSION"}, {{score}, "SCORE"}, {{help}, "HELP"}};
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
  note(found.every, pad_fast);
  for(auto const &row : {pad::flight_row(), pad::walking_row()}) {
    for(auto const &one : row) note(found.every, one.id);
  }
  for(pad_tap const slid : {pad_tap{stick}, pad_tap{drag}}) note(found.every, slid);
  for(auto const &each : pad_actions) note(found.every, {control, each.id});
  for(auto const &more : {pad::flight_more(), pad::walking_more()}) {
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
  let_go(now);                                                                 // Also of a button that is still under its finger.
  lay_out(now);
}

void pad::show(pad_scene const &next, double const now) {
  if(next == scene && laid_out) return;
  // The menus, leaving the aircraft and climbing into one let go of everything, also of a button that is there in both.
  if(next.context != scene.context) let_go(now);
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
  walk.reset();
  auto const stick_was{std::exchange(stick_at, std::nullopt)};
  auto const look_was{std::exchange(look_at, std::nullopt)};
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
  // So do the stick and the picture.
  if(stick_was != stick_at) drop_stick(now);
  if(look_was != look_at) drop_look(now);
  // A finger on a button that is gone acts no more, and one its button moved from under lets go of it until it slides
  // back, as if it had slid off.
  std::erase_if(fingers, [&](auto const &held){
    bool const gone{std::ranges::none_of(laid, [&](pad_key const &key){return key.id == held.second.id;})};
    if(gone) {
      note_press(held.second, now);
      end_look(held.first, now);
    }
    return gone;
  });
  for(auto &[which, held] : fingers) {
    auto const *const key{key_at(held.x, held.y)};
    auto const own{std::ranges::find(laid, held.id, &pad_key::id)};
    bool const on{held.on && held.fires_at == own->frame ? true : key && key->id == held.id};
    if(on && held.fires_at) held.fires_at = own->frame;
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

void pad::lay_out_more(std::vector<item> const &items, menu_place const &place, double const middle, double const size) {
  /// The pop-out's buttons in a place, on their tray
  double constexpr gap{8.0};
  auto const grid{lay_out_grid(place, items.size(), size, gap, middle)};
  popped = grown(grid.whole(), gap / 2);
  for(std::size_t index{0}; index < items.size(); ++index) add(items[index], grid.place(index));
}

void pad::lay_out_flying() {
  /// The throttle and the rudder at the left thumb, the weapons and FAST at the right, and the rest along the top; while it is
  /// open, the pop-out between them
  flight = lay_out_flight(area, scene.gauges);
  auto const &places{*flight};
  auto now{[&](item const &each){return applies(each, scene.available, scene.pages);}};
  auto one{[&](control_id const id){return now({{pad_button::control, id}, ""});}};
  auto items{flight_more()};
  std::erase_if(items, [&](item const &each){return !now(each);});
  if(more && !items.empty()) lay_out_more(items, places.between, places.middle, places.cell);
  auto const row{flight_row()};
  for(std::size_t index{0}; index < row.size(); ++index) {
    if(!now(row[index]) || (row[index].id.button == pad_button::more && items.empty())) continue;
    add(row[index], places.row[index]);
    laid.back().quiet = true;
  }
  for(auto const &each : pad_weapons) {
    if(one(each.id)) add({{pad_button::control, each.id}, ""}, places.*each.place);
  }
  if(one(pad_fast.control)) add({pad_fast, ""}, places.fast);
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
  /// The stick at the left thumb, the actions at the right, and the rest along the top, as in flight; while it is open, the
  /// pop-out between them; and all the picture besides to drag
  walk = lay_out_walk(area);
  // The stick's reach goes on to the screen's edges, as the throttle's. Android keeps its back gesture off all of it.
  auto &reach{walk->stick_reach};
  reach = {0, reach.top, reach.left + reach.width, std::max(height - reach.top, 0.0)};
  auto const &places{*walk};
  auto now{[&](item const &each){return applies(each, scene.available, scene.pages);}};
  auto one{[&](control_id const id){return now({{pad_button::control, id}, ""});}};
  auto items{walking_more()};
  std::erase_if(items, [&](item const &each){return !now(each);});
  if(more && !items.empty()) lay_out_more(items, places.between, places.middle, places.cell);
  auto const row{walking_row()};
  for(std::size_t index{0}; index < row.size(); ++index) {
    if(!now(row[index]) || (row[index].id.button == pad_button::more && items.empty())) continue;
    add(row[index], places.row[index]);
    laid.back().quiet = true;
  }
  // The rest of the actions apply wherever the pistol does, which a still of them all shows.
  bool const all{posed != slides_shown::none && one(control_id::pistol)};
  for(auto const &each : pad_actions) {
    if(all || one(each.id)) add({{pad_button::control, each.id}, ""}, places.*each.place);
  }
  if(one(pad_fast.control)) add({pad_fast, ""}, places.fast);
  if(one(control_id::forward)) {
    stick_at = places.stick;
    stick.measure(places.stick.width * 0.29);
  }
  if(one(control_id::turn_left)) {
    look_at = menu_place{0, 0, width, height};
    look.measure(width);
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
    // A weapon or FAST is round, and the corners of its frame, over its neighbours', aren't its.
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

bool pad::on_stick_reach(double const x, double const y) const {
  return stick_at && contains(walk->stick_reach, x, y);
}

bool pad::takes(double const x, double const y) const {
  return (look_at && contains(*look_at, x, y)) || on_stick_reach(x, y) || key_at(x, y) != nullptr || on_slider(throttle_at, x, y, true) || on_slider(rudder_at, x, y, false);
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

void pad::drop_stick(double const now) {
  on_stick.reset();
  pushed.reset();
  if(auto const ended{stick.release(now)}) note_slide(describe(*ended));
}

void pad::drop_look(double const now) {
  for(auto const &ended : look.release_all(now)) note_slide(describe(ended));
  look.take();                                                                 // What they moved since the last frame goes too.
}

void pad::end_look(finger_id const which, double const now) {
  if(auto const ended{look.release(which, now)}) note_slide(describe(*ended));
}

void pad::let_go(double const now) {
  drop_stick(now);
  drop_look(now);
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
  if(!key) {
    if(walk && popped && contains(*popped, x, y)) return false;                // Where its last row has no more buttons.
    if(on_stick_reach(x, y)) {
      if(stick.push() != stick_push{}) return false;                           // As on the rudder.
      drop_stick(now);
      if(stick.touch(x, y, now)) on_stick = which;
    } else if(look_at) {
      look.touch(which, x, y, now);
    }
    return false;
  }
  fingers[which] = {.id{key->id}, .x{x}, .y{y}, .on{true}, .on_since{at}, .began{at}};
  if(look_at && key->id == pad_tap{pad_button::control, control_id::pistol}) {
    fingers[which].fires_at = key->frame;
    look.touch(which, x, y, now);
  }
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
  if(which == on_stick) stick.move(x, y, now);
  look.move(which, x, y);
  auto const found{fingers.find(which)};
  if(found == fingers.end()) return;
  auto &held{found->second};
  held.x = x;
  held.y = y;
  if(held.on && held.fires_at) return;
  auto const *const key{key_at(x, y)};
  bool const on{key && key->id == held.id};
  if(on == held.on) return;
  if(on && held.fires_at) held.fires_at = key->frame;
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
  if(which == on_stick) drop_stick(now);
  look.move(which, x, y);
  end_look(which, now);
  auto const found{fingers.find(which)};
  if(found == fingers.end()) return false;
  // A tap acts where the finger lifts on the button it went down on, if it was meant where it changes a setting; MORE's
  // opens and closes the pop-out.
  finger const lifted{found->second};
  auto const *const key{key_at(x, y)};
  bool toggled{false};
  if(key && key->id == lifted.id && !key->held) {
    if(key->id.button == pad_button::more) toggled = true;
    else if(auto const *const guarded{scene.picture || scene.report ? &next_guard : changes_setting(key->id.button) ? &guard : nullptr};
            !guarded || guarded->meant(lifted.began, at)) taps.push_back(lifted.id);
  }
  note_press(lifted, at);
  fingers.erase(found);
  dirty = true;
  return toggled;
}

void pad::cancel(finger_id const which, double const at, double const now) {
  if(which == on_throttle) drop_throttle(now);
  if(which == on_rudder) drop_rudder(now);
  if(which == on_stick) drop_stick(now);
  end_look(which, now);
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

void pad::push_stick(std::optional<control_id> const way, double const until, double const now) {
  if(pushed && pushed->way == way) {
    pushed->until = until;
    return;
  }
  if(pushed) drop_stick(now);
  if(!way || !stick_at || on_stick) return;
  double const x{stick_at->left + stick_at->width / 2};
  double const y{stick_at->top + stick_at->height / 2};
  double const far{stick_at->width / 2};
  if(!stick.touch(x, y, now)) return;
  on_stick = no_finger;
  pushed = {*way, until};
  stick.move(x + far * ((*way == control_id::strafe_right) - (*way == control_id::strafe_left)), y + far * ((*way == control_id::backward) - (*way == control_id::forward)), now);
}

std::string_view pad::hinted() const {
  return walk && look_at && !popped ? std::string_view{hint} : std::string_view{};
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
  if(pushed && now >= pushed->until) drop_stick(now);
  if(posed != slides_shown::none && stick_at) push_stick(control_id::forward, std::numeric_limits<double>::infinity(), now);
  auto const moved{throttle.frame(readings.throttle, readings.most, now)};
  if(moved.ended) {
    for(auto const &line : describe(*moved.ended)) note_slide(line);
  }
  pad_slides asked{.throttle{moved.setting}, .brakes{throttle.braking()}, .rudder{steered()}, .view{look.take()}, .dragging{look.dragging()}};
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
  case control_id::charge:
    return readings.charges;
  case control_id::gun:
  case control_id::cannon:
    return readings.rounds;                                                    // Which heat together.
  default:
    return std::nullopt;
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
  auto const push{stick.push()};
  for(auto const &[way, on] : {std::pair{control_id::forward, push.forward}, {control_id::backward, push.backward}, {control_id::strafe_left, push.left},
                               {control_id::strafe_right, push.right}}) {
    if(on) held.set(static_cast<std::size_t>(way));
  }
  return held;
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
