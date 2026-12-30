#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "platform/key_codes.h"
#include "ports/ios/src/controller.h"
#include "ports/ios/src/pad.h"
#include "ports/ios/src/weapon_outline.h"

namespace {

namespace game = corncob::game;
namespace ios = corncob::ios;
namespace keys = corncob::platform::key;
using game::control_id;
using ios::menu_place;
using ios::pad_button;
using ios::pad_context;
using ios::pad_tap;

unsigned int failures{0};

void check(bool const passed, std::string_view const what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

pad_tap constexpr of(control_id const id) {
  return {pad_button::control, id};
}

ios::control_set all_controls() {
  return ios::control_set{}.set();
}

// Screens in points, with the insets of a notch or a camera hole at each side, and of a gesture bar at the foot.
struct screen {
  std::string_view name;
  double width;
  double height;
  double side;
  double foot;
  menu_place area() const {return {side, 0, width - 2 * side, height - foot};}
};
std::array<screen, 9> constexpr screens{{
  {"a small phone", 640, 360, 24, 0},
  {"a small iPhone", 667, 375, 0, 0},
  {"a phone", 844, 390, 47, 21},
  {"a long phone", 915, 412, 40, 24},
  {"a folded phone", 748, 512, 20, 20},
  {"an unfolded phone", 841, 701, 0, 24},
  {"a tablet", 1280, 800, 0, 24},
  {"a square of a split screen", 420, 400, 0, 0},
  {"a sliver of a split screen", 280, 640, 0, 0},
}};

// The gauges over the foot of a screen, as wide as the cockpit's panel is drawn there.
menu_place gauges_on(screen const &on) {
  double const scale{std::min((on.width - 2 * on.side) / 640.0, on.height / 350.0)};
  return {(on.width - 640.0 * scale) / 2, on.height - 150.0 * scale, 640.0 * scale, 150.0 * scale};
}

ios::pad_scene scene_of(pad_context const context) {
  ios::pad_scene scene;
  scene.context = context;
  scene.sensitivity = "TILT x1";
  scene.available = all_controls();
  scene.pages = true;
  return scene;
}

// A pad on a screen, with what it recorded.
struct held_pad {
  ios::pad pad;
  std::vector<std::string> notes;
  double now{10};

  held_pad(screen const &on, ios::pad_scene const &scene) {
    pad.record = [this](std::string_view const kind, std::string const &fields){notes.push_back(std::string{kind} + ' ' + fields);};
    pad.resize(on.width, on.height, on.area(), now);
    show(scene, now);
  }
  // On the screen at once.
  void show(ios::pad_scene const &scene, double const at) {
    pad.show(scene, at);
    pad.seen(at);
  }
  ios::pad_key const *find(pad_tap const id) const {
    auto const found{std::ranges::find(pad.keys(), id, &ios::pad_key::id)};
    return found == pad.keys().end() ? nullptr : &*found;
  }
  std::pair<double, double> middle(pad_tap const id) const {
    auto const *const key{find(id)};
    if(!key) return {-1000, -1000};
    return {key->frame.left + key->frame.width / 2, key->frame.top + key->frame.height / 2};
  }
  void down(ios::pad::finger_id const which, pad_tap const on) {
    auto const [x, y]{middle(on)};
    now += 0.1;
    pad.touch(which, x, y, now, now);
  }
  void to(ios::pad::finger_id const which, double const x, double const y) {
    now += 0.1;
    pad.move(which, x, y, now, now);
  }
  void up(ios::pad::finger_id const which, pad_tap const on) {
    auto const [x, y]{middle(on)};
    now += 0.1;
    if(pad.lift(which, x, y, now, now)) pad.toggle_more(now);
  }
  bool holds(control_id const id) const {
    return pad.held_controls().test(static_cast<std::size_t>(id));
  }
};

bool inside(menu_place const &part, menu_place const &whole) {
  double constexpr slack{1e-6};
  return part.left >= whole.left - slack && part.top >= whole.top - slack && part.left + part.width <= whole.left + whole.width + slack
    && part.top + part.height <= whole.top + whole.height + slack;
}

bool overlap(menu_place const &one, menu_place const &other) {
  double constexpr slack{1e-6};
  return one.left + slack < other.left + other.width && other.left + slack < one.left + one.width && one.top + slack < other.top + other.height
    && other.top + slack < one.top + one.height;
}

void check_places() {
  /// Every button within the clear part of each screen, off the gauges, and none over another; a split screen may be too
  /// small for that, but gives places that can be drawn
  for(auto const &on : screens) {
    bool const whole{on.name.find("split") == std::string_view::npos};
    for(auto const context : {pad_context::menus, pad_context::walking, pad_context::flight}) {
      for(bool const more : {false, true}) {
        for(bool const gauges : {false, true}) {
          if(gauges && context != pad_context::flight) continue;
          auto scene{scene_of(context)};
          if(gauges) scene.gauges = gauges_on(on);
          held_pad held{on, scene};
          held.pad.show_more(more, held.now);
          std::string const where{std::format("{}, {}{}{}", on.name, context == pad_context::menus ? "menus" : context == pad_context::walking ? "walking" : "flight",
                                              more ? ", MORE open" : "", gauges ? ", gauges" : "")};
          check(!held.pad.keys().empty(), "no buttons on " + where);
          for(auto const &key : held.pad.keys()) {
            check(std::isfinite(key.frame.left + key.frame.top + key.frame.width + key.frame.height) && key.frame.width > 0 && key.frame.height > 0,
                  key.label + " can't be drawn on " + where);
            if(!whole) continue;
            check(inside(key.frame, on.area()), key.label + " is outside " + where);
            if(gauges) check(!overlap(key.frame, *scene.gauges), key.label + " is over the gauges on " + where);
            check(key.frame.width >= 25.0, key.label + " is too small on " + where);
            // A weapon's corners may be over the next's, as it is round.
            for(auto const &other : held.pad.keys()) {
              if(&other != &key && !key.label.empty() && !other.label.empty()) check(!overlap(key.frame, other.frame), key.label + " is over " + other.label + " on " + where);
            }
            if(key.label.empty()) continue;
            // A finger on its middle has it.
            auto const under{held.pad.control_under(key.label)};
            check(key.id.button != pad_button::control || under == key.id.control, key.label + " isn't under its own middle on " + where);
          }
        }
      }
    }
  }
}

void check_no_size() {
  /// A view not yet laid out has buttons nowhere in particular, but none that can't be drawn
  for(menu_place const &area : {menu_place{0, 0, 0, 0}, menu_place{10, 10, -20, -20}}) {
    for(auto const context : {pad_context::menus, pad_context::walking, pad_context::flight}) {
      ios::pad pad;
      pad.resize(0, 0, area, 0);
      pad.show(scene_of(context), 0);
      pad.show_more(true, 0);
      for(auto const &key : pad.keys()) check(std::isfinite(key.frame.left + key.frame.top + key.frame.width + key.frame.height), "a button without a size has no place");
    }
  }
}

void check_holding() {
  /// A control is held for as long as a finger that went down on it is on it
  held_pad held{screens[3], scene_of(pad_context::walking)};
  held.down(1, of(control_id::pistol));
  check(held.holds(control_id::pistol) && held.pad.held_controls().count() == 1, "a finger on FIRE fires, and nothing else");
  held.to(1, 450, 200);
  check(!held.holds(control_id::pistol), "a finger that slid off lets go");
  auto const [jump_x, jump_y]{held.middle(of(control_id::jump))};
  held.to(1, jump_x, jump_y);
  check(held.pad.held_controls().none(), "a finger that slid onto another button doesn't press it");
  auto const [fire_x, fire_y]{held.middle(of(control_id::pistol))};
  held.to(1, fire_x, fire_y);
  check(held.holds(control_id::pistol), "a finger that slid back has it again");
  held.down(2, of(control_id::pistol));
  held.up(1, of(control_id::pistol));
  check(held.holds(control_id::pistol), "the second of two fingers still holds it");
  held.down(3, of(control_id::forward));
  check(held.holds(control_id::forward), "walking and firing go together");
  held.pad.cancel(2, held.now, held.now);
  check(!held.holds(control_id::pistol) && held.holds(control_id::forward), "a finger taken away lets go of its own button alone");
  held.pad.let_go(held.now);
  check(held.pad.held_controls().none() && held.pad.take_taps().empty(), "nothing is held once the app is left, and nothing was tapped");
  held.to(3, 0, 0);
  held.up(3, of(control_id::forward));
  check(held.pad.held_controls().none() && held.pad.take_taps().empty(), "a finger forgotten does nothing more");
  check(held.notes.size() == 3, std::format("three presses are recorded once each, not {}", held.notes.size()));
  check(!held.notes.empty() && held.notes[0] == "touch control=pistol held=0.300", "the first was on its button for 0.1 s and then 0.2: " + (held.notes.empty() ? "" : held.notes[0]));
}

void check_same_number() {
  /// A finger whose end never came, and another with its number
  held_pad held{screens[3], scene_of(pad_context::walking)};
  held.down(1, of(control_id::pistol));
  held.down(1, of(control_id::forward));
  check(!held.holds(control_id::pistol) && held.holds(control_id::forward) && held.notes.size() == 1, "the later of two fingers with a number replaces the first");
  held.pad.touch(5, std::numeric_limits<double>::quiet_NaN(), 10, held.now, held.now);
  held.pad.touch(6, std::numeric_limits<double>::infinity(), 10, held.now, held.now);
  check(held.pad.held_controls().count() == 1, "a place that is none is on no button");
}

void check_taps() {
  held_pad held{screens[3], scene_of(pad_context::flight)};
  held.down(1, of(control_id::flaps));
  check(held.pad.take_taps().empty() && held.pad.held_controls().none(), "a tapped button does nothing until its finger lifts");
  held.up(1, of(control_id::flaps));
  check(held.pad.take_taps() == std::vector{of(control_id::flaps)}, "a tap acts once");
  check(held.pad.take_taps().empty(), "and is told of once");
  held.down(1, of(control_id::flaps));
  held.up(1, of(control_id::autopilot));
  held.down(1, of(control_id::flaps));
  held.pad.cancel(1, held.now, held.now);
  check(held.pad.take_taps().empty(), "neither a finger that lifts elsewhere nor one taken away taps");
  held.down(1, of(control_id::fast_forward));
  held.up(1, of(control_id::fast_forward));
  check(held.pad.take_taps().empty(), "a held control gives no tap");
  held.down(1, {pad_button::menu});
  held.down(2, of(control_id::flaps));
  held.up(2, of(control_id::flaps));
  held.up(1, {pad_button::menu});
  check(held.pad.take_taps() == std::vector{of(control_id::flaps), pad_tap{pad_button::menu}}, "taps come in the order the fingers lift");
}

void check_more() {
  held_pad held{screens[3], scene_of(pad_context::flight)};
  auto open{[&]{return held.pad.tray().has_value();}};
  auto tap_more{[&]{
    held.down(1, {pad_button::more});
    held.up(1, {pad_button::more});
  }};
  check(!open() && !held.find(of(control_id::eject)), "the pop-out starts shut");
  tap_more();
  check(open() && held.find(of(control_id::eject)) && held.pad.take_taps().empty(), "MORE opens it, and is no tap");
  held.down(1, of(control_id::eject));
  held.pad.show_more(false, held.now);
  held.up(1, of(control_id::eject));
  check(held.pad.take_taps().empty(), "a finger whose button has gone doesn't tap it");
  held.pad.show_more(true, held.now);
  // MORE and a button of the pop-out let go of in one event, in either order: the button is tapped and the pop-out shuts.
  for(bool const more_first : {true, false}) {
    held.pad.show_more(true, held.now);
    auto const [more_x, more_y]{held.middle({pad_button::more})};
    auto const [eject_x, eject_y]{held.middle(of(control_id::eject))};
    held.down(1, {pad_button::more});
    held.down(2, of(control_id::eject));
    bool toggled{false};
    if(more_first) toggled = held.pad.lift(1, more_x, more_y, held.now, held.now);
    check(!held.pad.lift(2, eject_x, eject_y, held.now, held.now), "a button of the pop-out isn't MORE");
    if(!more_first) toggled = held.pad.lift(1, more_x, more_y, held.now, held.now);
    check(toggled && open(), "MORE is tapped, and the pop-out waits for the event's other fingers");
    held.pad.toggle_more(held.now);
    check(!open() && held.pad.take_taps() == std::vector{of(control_id::eject)}, "then it shuts, and the other button was tapped");
  }
  held.pad.show_more(true, held.now);
  held.show(scene_of(pad_context::menus), held.now);
  check(!open(), "the menus have no pop-out");
  held.show(scene_of(pad_context::flight), held.now);
  check(open(), "it is still open after the menus");
  held.show(scene_of(pad_context::walking), held.now);
  check(!open(), "leaving the aircraft shuts it");
  tap_more();
  check(open() && held.find(of(control_id::rescue)) && !held.find(of(control_id::strafe_right)), "on foot it takes the inner buttons' place");
  auto scene{scene_of(pad_context::walking)};
  scene.available.reset();
  scene.pages = false;
  held.show(scene, held.now);
  check(!held.find({pad_button::more}) && !open(), "with nothing in it there is no MORE");
  check(held.find({pad_button::menu}) && !held.find({pad_button::view}) && !held.find(of(control_id::pistol)), "only what applies is shown");
}

void check_new_layout() {
  /// A button that moves from under its finger lets go, as when a phone unfolds
  held_pad held{screens[3], scene_of(pad_context::walking)};
  held.down(1, of(control_id::pistol));
  held.pad.resize(screens[6].width, screens[6].height, screens[6].area(), held.now);
  check(held.pad.held_controls().none(), "a finger holds nothing once its button has moved away");
  auto const [x, y]{held.middle(of(control_id::pistol))};
  held.to(1, x, y);
  check(held.holds(control_id::pistol), "until it is back on it");
  unsigned int const before{held.pad.layouts()};
  held.pad.resize(screens[6].width, screens[6].height, screens[6].area(), held.now);
  held.show(scene_of(pad_context::walking), held.now);
  check(held.pad.layouts() == before, "the same screen and scene aren't laid out again");
  held.show(scene_of(pad_context::menus), held.now);
  check(held.pad.held_controls().none() && held.notes.size() == 1, "the menu lets go of a flight's buttons");
}

void check_settings() {
  /// TILT, LOG and SEND, which only a touch that was meant works, and with no room around them
  auto scene{scene_of(pad_context::menus)};
  scene.settings = true;
  held_pad held{screens[3], scene};
  held.pad.label_recording("LOG ON", held.now);
  check(held.find({pad_button::sensitivity}) && held.find({pad_button::telemetry}) && !held.find({pad_button::sending}), "a button without a label isn't shown");
  double const shown{held.now};
  auto tap{[&](double const began, double const lifted){
    auto const [x, y]{held.middle({pad_button::sensitivity})};
    held.pad.touch(1, x, y, shown + began, shown + began);
    static_cast<void>(held.pad.lift(1, x, y, shown + lifted, shown + lifted));
    return held.pad.take_taps().size();
  }};
  check(tap(0.5, 0.7) == 0, "a tap as the menu comes up changes nothing");
  check(tap(2.0, 3.5) == 0, "nor does a thumb at rest");
  check(tap(4.0, 4.2) == 1, "a tap that was meant does");
  auto const frame{held.find({pad_button::sensitivity})->frame};
  check(!held.pad.takes(frame.left + frame.width + 4, frame.top + 4), "beside TILT is the menu's");
  auto const ok{held.find({pad_button::accept})->frame};
  check(held.pad.takes(ok.left - 4, ok.top + 4), "beside OK is still OK's");
}

void check_pages() {
  /// A page with buttons of its own has none of the pad's but TILT, LOG and SEND. One of the original's pictures has only
  /// NEXT, and SKIP where there is more to come, which no thumb still tapping where a weapon was sets off
  auto scene{scene_of(pad_context::menus)};
  scene.own_buttons = true;
  held_pad held{screens[2], scene};
  check(held.pad.keys().empty(), "a page's own buttons have the pad's beside them");
  auto const layouts{held.pad.layouts()};
  held.show(scene, held.now);
  check(held.pad.layouts() == layouts, "a page with none of the pad's buttons isn't laid out again");
  scene.settings = true;
  held.show(scene, held.now);
  check(held.pad.keys().size() == 1 && held.find({pad_button::sensitivity}), "the main menu keeps TILT");
  scene.settings = false;
  scene.picture = true;
  held.show(scene, held.now);
  check(held.pad.keys().size() == 2 && held.find({pad_button::accept})->label == "NEXT" && held.find({pad_button::back})->label == "SKIP", "a picture has NEXT and SKIP");
  scene.back = false;
  double shown{held.now += 5};
  auto tap{[&](double const began, double const lifted){
    auto const [x, y]{held.middle({pad_button::accept})};
    held.pad.touch(1, x, y, shown + began, shown + began);
    static_cast<void>(held.pad.lift(1, x, y, shown + lifted, shown + lifted));
    return held.pad.take_taps().size();
  }};
  held.show(scene, shown);
  check(held.pad.keys().size() == 1 && held.pad.targets().size() == 1 && held.pad.targets().front().name == "NEXT", "the last has NEXT alone");
  check(held.pad.targets().front().x == held.middle({pad_button::accept}).first && held.pad.targets().front().y == held.middle({pad_button::accept}).second, "told where it is");
  check(tap(0.5, 0.6) == 1, "which the same picture has had long enough");
  scene.message = 1;
  shown += 5;
  held.show(scene, shown);
  check(tap(0.5, 0.6) == 0 && tap(2.0, 3.5) == 0 && tap(4.0, 4.2) == 1, "but another message must show for a second, and a tap be brief");
  held.pad.unseen();
  check(tap(10.5, 10.6) == 0 && tap(30.0, 30.1) == 0, "nor is it meant, however late, after a frame that couldn't be shown");
  held.pad.seen(shown + 40);
  held.pad.seen(shown + 40.9);
  check(tap(40.5, 40.6) == 0 && tap(41.1, 41.2) == 1, "until a second after the first that could");
  // Two fingers on NEXT, the second still down as the first one's tap goes on to the report with an OK in its place.
  auto two{[&](bool const at_once){
    shown += 50;
    scene.picture = true;
    scene.report = false;
    scene.own_buttons = true;
    scene.message = 2;
    held.show(scene, shown);
    auto const [x, y]{held.middle({pad_button::accept})};
    for(ios::pad::finger_id const which : {1, 2}) held.pad.touch(which, x, y, shown + 2, shown + 2);
    static_cast<void>(held.pad.lift(1, x, y, shown + 2.1, shown + 2.1));
    if(!at_once) {
      scene.picture = false;
      scene.report = true;
      scene.own_buttons = false;
      scene.message = 0;
      held.show(scene, shown + 2.2);
      check(held.find({pad_button::accept})->label == "OK", "the original's report has OK");
    }
    static_cast<void>(held.pad.lift(2, x, y, shown + 2.3, shown + 2.3));
    return held.pad.take_taps().size();
  }};
  check(two(true) == 1, "two fingers' taps on NEXT before the next frame go on once");
  held.show(scene, shown + 2.4);
  check(tap(2.5, 2.6) == 1, "and one after it, on another of the story's pictures, at once");
  check(two(false) == 1, "and one held into the report doesn't leave it");
  check(tap(2.8, 2.9) == 0 && tap(3.3, 3.4) == 1, "which takes a tap once it has shown for a second");
  scene.report = false;
  scene.own_buttons = true;
  scene.settings = true;
  shown += 50;
  held.show(scene, shown);
  auto tilt{[&](double const began){
    auto const [x, y]{held.middle({pad_button::sensitivity})};
    held.pad.touch(1, x, y, shown + began, shown + began);
    static_cast<void>(held.pad.lift(1, x, y, shown + began + 0.1, shown + began + 0.1));
    return held.pad.take_taps().size();
  }};
  check(tilt(0.5) == 0 && tilt(1.5) == 1, "TILT must show for a second too");
  held.pad.unseen();
  check(tilt(5.5) == 0, "and not at all after a frame that couldn't");
  held.pad.seen(shown + 10);
  check(tilt(10.5) == 0 && tilt(11.5) == 1, "until a second after the first that could");
  // Unfolded, the buttons stand elsewhere, and must show for a second there.
  held.pad.resize(screens[6].width, screens[6].height, screens[6].area(), shown + 20);
  held.show(scene, shown + 20);
  held.pad.seen(shown + 20);
  check(tilt(20.5) == 0 && tilt(21.5) == 1, "a screen of a new shape starts TILT's second anew");
  scene.settings = false;
  scene.picture = true;
  shown += 50;
  held.show(scene, shown);
  check(tap(1.5, 1.6) == 1, "NEXT has shown long enough");
  held.pad.resize(screens[2].width, screens[2].height, screens[2].area(), shown + 2);
  held.show(scene, shown + 2);
  held.pad.seen(shown + 2);
  check(tap(2.5, 2.6) == 0 && tap(3.5, 3.6) == 1, "and so does it NEXT's");
}

void check_sliders() {
  /// The throttle, the brakes and the rudder by their fingers
  held_pad held{screens[3], scene_of(pad_context::flight)};
  ios::flight_readings engine;
  engine.throttle = 100;
  held.pad.read(engine);
  auto const &places{*held.pad.flying()};
  double const x{places.throttle.left + places.throttle.width / 2};
  double const foot{places.throttle.top + places.throttle.height};
  std::vector<ios::pad::feeling> felt;
  held.pad.felt = [&](ios::pad::feeling const what){felt.push_back(what);};
  held.pad.touch(1, x, foot - 100, held.now, held.now);
  check(felt == std::vector{ios::pad::feeling::soon}, "a finger is on the throttle");
  check(!held.pad.slides(held.now).throttle, "which a touch alone doesn't move");
  held.to(1, x, foot - 150);
  auto const up{held.pad.slides(held.now)};
  check(up.throttle && *up.throttle > 100 && !up.brakes, "up opens it");
  engine.throttle = 120;
  held.pad.read(engine);
  check(felt.size() == 2 && felt.back() == ios::pad::feeling::click, "a ninth that the engine takes is felt");
  held.pad.slides(held.now);
  held.pad.read(engine);
  check(felt.size() == 2, "and none that it doesn't");
  engine.throttle = 20;
  held.pad.read(engine);
  felt.clear();
  held.to(1, x, foot + 100);
  check(held.pad.slides(held.now).brakes, "below idle it brakes");
  check(felt == std::vector{ios::pad::feeling::thud}, "which is felt");
  held.now += 0.5;
  held.pad.let_go(held.now);
  check(!held.pad.slides(held.now).brakes && !held.pad.throttle_held(), "the brakes come off as the app is left");
  check(felt.size() == 1, "which isn't felt");
  auto const &rudder{places.rudder};
  held.pad.touch(2, rudder.left + rudder.width / 2, rudder.top + 10, held.now, held.now);
  held.to(2, rudder.left + rudder.width, rudder.top + 10);
  check(held.pad.slides(held.now).rudder > 0.5, "the rudder goes over with its finger");
  held.show(scene_of(pad_context::walking), held.now);
  auto const gone{held.pad.slides(held.now)};
  check(gone.rudder == 0 && !gone.brakes && !gone.throttle, "and back as the pilot steps out");
  check(held.notes.size() == 3 && held.notes[0].starts_with("slide control=throttle") && held.notes[1].starts_with("slide control=brakes") &&
        held.notes[2].starts_with("slide control=rudder"), "each drag is recorded once");
  // A phone that unfolds under a finger on the brakes.
  held.show(scene_of(pad_context::flight), held.now);
  held.pad.touch(3, x, foot - 100, held.now, held.now);
  held.to(3, x, foot + 100);
  check(held.pad.slides(held.now).brakes, "the brakes are on again");
  held.pad.resize(screens[6].width, screens[6].height, screens[6].area(), held.now);
  check(!held.pad.throttle_held() && !held.pad.slides(held.now).brakes, "they come off as the slider moves from under the finger");
  // Off its track to the screen's edge, but not where a button is.
  held.show(scene_of(pad_context::flight), held.now);
  check(held.pad.takes(1, held.pad.flying()->throttle.top + 20), "the throttle reaches to the screen's edge");
}

void check_weapons() {
  /// Round buttons: the corner of one's square is not its
  held_pad held{screens[3], scene_of(pad_context::flight)};
  held.down(1, of(control_id::gun));
  held.down(2, of(control_id::missile));
  check(held.holds(control_id::gun) && held.holds(control_id::missile), "the guns and a missile are held together");
  auto const guns{held.find(of(control_id::gun))->frame};
  held.to(1, guns.left + guns.width - 1, guns.top + guns.height - 1);
  check(!held.holds(control_id::gun), "the corner of its square isn't the guns'");
  ios::flight_readings ready;
  ready.missiles = 3;
  ready.bombs = 7;
  held.pad.read(ready);
  check(held.pad.ready(control_id::missile) == 3 && held.pad.ready(control_id::bomb) == 7 && !held.pad.ready(control_id::cannon), "each weapon has its own count");
}

// A drawing's steps as text: a letter for each kind, and its points in hundredths of the button's side.
std::string written(ios::weapon_drawing const drawing) {
  std::string text;
  for(auto const &[what, points] : ios::weapon_outline(drawing)) {
    auto const kind{static_cast<std::size_t>(what)};
    text += "MLQCO"[kind];
    for(std::size_t each{0}; each < std::array<std::size_t, 5>{1, 1, 2, 3, 2}[kind]; ++each) {
      text += std::format("{}{:.0f},{:.0f}", each == 0 ? "" : " ", points[each].x * 100 + 0.0, points[each].y * 100 + 0.0);
    }
    text += ' ';
  }
  return text;
}

void check_outlines() {
  /// The weapons as they have been drawn since the iPhone's first buttons for them
  check(written(ios::weapon_drawing::guns) == "O0,0 15,0 M9,0 L23,0 M-9,0 L-23,0 M0,9 L0,23 M0,-9 L0,-23 ", "the guns are a sight: " + written(ios::weapon_drawing::guns));
  check(written(ios::weapon_drawing::missile) == "M20,-20 L17,-10 L-7,14 L-7,22 L-13,17 L-20,20 L-17,13 L-22,7 L-14,7 L10,-17 ", "the missile has its fins: " + written(ios::weapon_drawing::missile));
  check(written(ios::weapon_drawing::cannon) == "M-9,20 L-9,-4 Q-8,-17 0,-24 Q8,-17 9,-4 L9,20 ", "the cannon is a shell: " + written(ios::weapon_drawing::cannon));
  check(written(ios::weapon_drawing::bomb) == "M-13,-24 L13,-24 L4,-10 C14,0 12,17 0,22 C-12,17 -14,0 -4,-10 ", "the bomb is nose down: " + written(ios::weapon_drawing::bomb));
}

void check_any_fingers() {
  /// Fingers at random: what is held always has a finger on it, and every press is recorded once
  std::mt19937 random{266};
  auto pick{[&](int const from, int const to){return std::uniform_int_distribution{from, to}(random);}};
  std::array constexpr contexts{pad_context::menus, pad_context::flight, pad_context::walking};
  held_pad held{screens[3], scene_of(pad_context::flight)};
  std::set<ios::pad::finger_id> down;
  std::size_t begun{0};
  for(int step{0}; step < 60'000; ++step) {
    held.now += 0.01;
    ios::pad::finger_id const which{static_cast<ios::pad::finger_id>(pick(1, 5))};
    double x{static_cast<double>(pick(-20, 940))};
    double y{static_cast<double>(pick(-20, 430))};
    if(!held.pad.keys().empty() && pick(0, 3) != 0) {
      auto const &frame{held.pad.keys()[static_cast<std::size_t>(pick(0, static_cast<int>(held.pad.keys().size()) - 1))].frame};
      x = frame.left + frame.width / 2;
      y = frame.top + frame.height / 2;
    }
    switch(pick(0, 12)) {
    case 0: case 1: case 2: case 3:
      if(held.pad.touch(which, x, y, held.now, held.now)) ++begun;
      down.insert(which);
      break;
    case 4: case 5: case 6: case 7:
      held.pad.move(which, x, y, held.now, held.now);
      break;
    case 8: case 9:
      if(held.pad.lift(which, x, y, held.now, held.now)) held.pad.toggle_more(held.now);
      down.erase(which);
      break;
    case 10:
      held.pad.cancel(which, held.now, held.now);
      down.erase(which);
      break;
    case 11:
      if(pick(0, 9) == 0) held.show(scene_of(contexts[static_cast<std::size_t>(pick(0, 2))]), held.now);
      break;
    default:
      if(pick(0, 19) == 0) {
        held.pad.let_go(held.now);
        down.clear();
      }
      break;
    }
    held.pad.slides(held.now);
    if(down.empty()) check(held.pad.held_controls().none() && !held.pad.braking() && held.pad.steered() == 0, "something is held without a finger");
    if(held.pad.held_controls().count() > down.size()) check(false, "more is held than there are fingers");
    if(failures != 0) return;
  }
  held.pad.let_go(held.now);
  auto const presses{std::ranges::count_if(held.notes, [](std::string const &note){return note.starts_with("touch ");})};
  check(static_cast<std::size_t>(presses) == begun, std::format("{} presses were recorded of {}", presses, begun));
  check(std::ranges::none_of(held.notes, [](std::string const &note){return note.contains("held=-");}), "no press lasts less than no time");
}

void check_names() {
  auto const buttons{ios::every_pad_button(true)};
  std::set<std::string_view> names;
  for(auto const each : buttons.every) names.insert(ios::pad_name(each));
  check(names.size() == buttons.every.size() && !names.contains("unknown"), "every button has a name of its own");
  check(ios::every_pad_button(false).every.size() + 1 == buttons.every.size(), "SEND is left out where nothing is sent");
  check(ios::key_of(pad_button::menu) == keys::escape && ios::key_of(pad_button::help) == keys::function(4) && !ios::key_of(pad_button::more), "buttons stand for keys");
}

void check_controller() {
  ios::controller controller;
  auto frame{[&](ios::controller_state const &now, bool const flying){
    ios::hands held;
    auto const made{controller.work(now, flying, held)};
    return std::pair{made, held};
  }};
  check(frame({.a{true}}, false).first.keys == std::vector{keys::enter}, "A is OK in the menus");
  check(frame({.a{true}}, false).first.keys.empty(), "once a press");
  check(!frame({.a{true}}, true).second.gun, "A held over from the menu doesn't fire");
  frame({}, true);
  auto const fired{frame({.stick_x{0.5f}, .throttle_up{true}, .a{true}, .b{true}, .y{true}}, true)};
  check(fired.second.gun && fired.second.missile && fired.second.throttle_up && fired.second.stick_x == 0.5f && fired.second.controller && fired.first.view, "in flight it flies and fires");
  check(!frame({.y{true}}, true).first.view, "Y changes the view once a press");
  check(frame({.menu{true}}, true).first.keys == std::vector{keys::escape}, "Menu opens the menu");
  check(frame({.b{true}, .up{true}}, false).first.keys == std::vector{keys::up, keys::escape}, "the D-pad and B work the menus");
}

} // anonymous namespace

int main() {
  check_places();
  check_no_size();
  check_holding();
  check_same_number();
  check_taps();
  check_more();
  check_new_layout();
  check_settings();
  check_pages();
  check_sliders();
  check_weapons();
  check_outlines();
  check_any_fingers();
  check_names();
  check_controller();
  if(failures != 0) return EXIT_FAILURE;
  std::cout << "The pad's layout, fingers and controller passed\n";
  return EXIT_SUCCESS;
}
