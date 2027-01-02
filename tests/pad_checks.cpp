#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <numbers>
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
  // A finger on the stick, pushed so far from where it lands: at its middle, or so far off it.
  void push(ios::pad::finger_id const which, double const right, double const down, double const off_x = 0, double const off_y = 0) {
    auto const &ring{pad.walking()->stick};
    double const x{ring.left + ring.width / 2 + off_x};
    double const y{ring.top + ring.height / 2 + off_y};
    now += 0.1;
    pad.touch(which, x, y, now, now);
    to(which, x + right, y + down);
  }
  // Those of the ways the stick walks that it does.
  std::string ways() const {
    std::string found;
    for(auto const &[way, name] : {std::pair{control_id::forward, "forward"}, {control_id::backward, "back"}, {control_id::strafe_left, "left"}, {control_id::strafe_right, "right"}}) {
      if(holds(way)) found += (found.empty() ? "" : " ") + std::string{name};
    }
    return found;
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

// Whether two round places touch.
bool touching(menu_place const &one, menu_place const &other) {
  return std::hypot(one.left + one.width / 2 - other.left - other.width / 2, one.top + one.height / 2 - other.top - other.height / 2) + 1e-6 < (one.width + other.width) / 2;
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
            if(context == pad_context::walking) {
              std::string const name{ios::pad_name(key.id)};
              for(auto const &other : held.pad.keys()) {
                if(&other != &key && key.label.empty() && other.label.empty()) check(!touching(key.frame, other.frame), std::format("{} touches {} on {}", name, ios::pad_name(other.id), where));
                if(key.label.empty() && !other.label.empty()) check(!overlap(key.frame, other.frame), std::format("{} is over {} on {}", name, other.label, where));
              }
              check(!overlap(key.frame, held.pad.walking()->stick), std::format("{} is over the stick on {}", name, where));
              // The hint isn't shown over the pop-out.
              if(!more) check(!overlap(key.frame, held.pad.walking()->hint), std::format("{} is over the hint on {}", name, where));
            }
            // A finger on its middle has it.
            check(held.pad.touch(1, key.frame.left + key.frame.width / 2, key.frame.top + key.frame.height / 2, held.now, held.now) && held.pad.holding(key.id),
                  key.label + " isn't under its own middle on " + where);
            held.pad.cancel(1, held.now, held.now);
          }
          if(context != pad_context::walking || !whole) continue;
          check(held.pad.stick_shown() && inside(held.pad.walking()->stick, on.area()) && inside(held.pad.walking()->hint, on.area()), "the stick or the hint is outside " + where);
          check(!overlap(held.pad.walking()->stick, held.pad.walking()->hint), "the hint is over the stick on " + where);
          // The view gives a touch to the pad only where it takes one: on foot everywhere, for the picture and the stick.
          for(double const across : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            for(double const down : {0.0, 0.25, 0.5, 0.75, 1.0}) check(held.pad.takes(across * (on.width - 1), down * (on.height - 1)), "a finger on the picture isn't the pad's on " + where);
          }
        }
      }
    }
  }
}

void check_map_on_foot() {
  /// In the map nobody walks: a finger is the pad's on a button alone, and the map's elsewhere
  auto scene{scene_of(pad_context::walking)};
  scene.available.reset();
  scene.available.set(static_cast<std::size_t>(control_id::map));
  held_pad held{screens[3], scene};
  check(!held.pad.stick_shown() && !held.pad.keys().empty(), "the stick shows in the map");
  for(auto const &key : held.pad.keys()) check(held.pad.takes(key.frame.left + key.frame.width / 2, key.frame.top + key.frame.height / 2), "a finger isn't the pad's on " + key.label);
  auto const &places{*held.pad.walking()};
  for(auto const &at : {places.stick, places.between}) check(!held.pad.takes(at.left + at.width / 2, at.top + at.height / 2), "a finger on the map is the pad's");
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
  held.down(1, of(control_id::jump));
  check(held.holds(control_id::jump) && held.pad.held_controls().count() == 1, "a finger on JUMP jumps, and does nothing else");
  held.to(1, 450, 200);
  check(!held.holds(control_id::jump), "a finger that slid off lets go");
  auto const [fire_x, fire_y]{held.middle(of(control_id::pistol))};
  held.to(1, fire_x, fire_y);
  check(held.pad.held_controls().none(), "a finger that slid onto another button doesn't press it");
  auto const [jump_x, jump_y]{held.middle(of(control_id::jump))};
  held.to(1, jump_x, jump_y);
  check(held.holds(control_id::jump), "a finger that slid back has it again");
  held.down(2, of(control_id::jump));
  held.up(1, of(control_id::jump));
  check(held.holds(control_id::jump), "the second of two fingers still holds it");
  held.push(3, 0, -40);
  check(held.ways() == "forward" && held.holds(control_id::jump), "walking and jumping go together");
  held.pad.cancel(2, held.now, held.now);
  check(!held.holds(control_id::jump) && held.ways() == "forward", "a finger taken away lets go of its own button alone");
  held.now += 0.5;
  held.pad.let_go(held.now);
  check(held.pad.held_controls().none() && held.pad.take_taps().empty(), "nothing is held once the app is left, and nothing was tapped");
  held.to(3, 0, 0);
  held.up(3, of(control_id::jump));
  check(held.pad.held_controls().none() && held.pad.take_taps().empty(), "a finger forgotten does nothing more");
  check(held.notes.size() == 3, std::format("two presses and a push are recorded once each, not {}", held.notes.size()));
  check(!held.notes.empty() && held.notes[0] == "touch control=jump held=0.300", "the first was on its button for 0.1 s and then 0.2: " + (held.notes.empty() ? "" : held.notes[0]));
  check(held.notes.back().starts_with("slide control=stick forward=0.") && !held.notes.back().contains("forward=0.00"), "the push says how long it was forward: " + held.notes.back());
}

void check_same_number() {
  /// A finger whose end never came, and another with its number
  held_pad held{screens[3], scene_of(pad_context::walking)};
  held.down(1, of(control_id::pistol));
  held.down(1, of(control_id::jump));
  check(!held.holds(control_id::pistol) && held.holds(control_id::jump) && held.notes.size() == 1, "the later of two fingers with a number replaces the first");
  held.pad.touch(5, std::numeric_limits<double>::quiet_NaN(), 10, held.now, held.now);
  held.pad.touch(6, std::numeric_limits<double>::infinity(), 10, held.now, held.now);
  check(held.pad.held_controls().count() == 1, "a place that is none is on no button");
  held.push(1, 40, 0);
  held.pad.touch(1, 450, 200, held.now, held.now);
  check(held.pad.held_controls().none() && held.notes.size() == 3, "nor does the stick's finger outlast another with its number");
}

void check_stick() {
  /// The stick is where the thumb lands, about its ring, and walks one of eight ways from there until the thumb lifts
  for(auto const &on : screens) {
    held_pad held{on, scene_of(pad_context::walking)};
    double const far{held.pad.walking()->stick.width * 0.29};
    struct {
      double right;
      double down;
      std::string_view ways;
    } const eighths[]{{0, -1, "forward"}, {0.7, -0.7, "forward right"}, {1, 0, "right"}, {0.7, 0.7, "back right"}, {0, 1, "back"}, {-0.7, 0.7, "back left"}, {-1, 0, "left"}, {-0.7, -0.7, "forward left"}};
    for(auto const &[right, down, ways] : eighths) {
      held.push(1, right * far, down * far);
      check(held.ways() == ways, std::format("the stick pushed {} walks {} on {}", ways, held.ways(), on.name));
      check(held.pad.held_controls().count() <= 2 && held.pad.slides(held.now).view.right == 0 && !held.pad.slides(held.now).dragging, "the stick's finger does more than walk");
      check(!held.pad.lift(1, 0, 0, held.now, held.now), "the stick's lift opens MORE");
      check(held.ways().empty() && !held.pad.walked_by().touched(), "a pilot walks on once the thumb lifts");
    }
    // What Android keeps its back gesture off is all of where a thumb takes the stick.
    auto const &reach{held.pad.walking()->stick_reach};
    check(reach.left == 0 && std::abs(reach.top + reach.height - on.height) < 1e-9, std::format("the stick's reach ends before the edges of {}", on.name));
    for(double x{0.5}; x < on.width; x += 6) {
      for(double y{0.5}; y < on.height; y += 6) {
        held.pad.touch(1, x, y, held.now, held.now);
        if(held.pad.walked_by().touched()) check(x < reach.width && y >= reach.top, std::format("a thumb at {:.1f}, {:.1f} takes the stick beyond its reach on {}", x, y, on.name));
        held.pad.cancel(1, held.now, held.now);
      }
    }
  }
  held_pad held{screens[3], scene_of(pad_context::walking)};
  auto const ring{held.pad.walking()->stick};
  // Landing off its middle, it is centred there.
  held.push(1, 5, 5, 30, -30);
  auto const centre{held.pad.walked_by().centre()};
  check(held.ways().empty() && centre && std::abs(centre->x - (ring.left + ring.width / 2 + 30)) < 1e-9 && std::abs(centre->y - (ring.top + ring.height / 2 - 30)) < 1e-9,
        "the stick isn't centred where the thumb landed, or a thumb that rests walks");
  // Dragged far over the buttons and the picture it is still the stick's.
  auto const [fire_x, fire_y]{held.middle(of(control_id::pistol))};
  held.to(1, fire_x, fire_y);
  check(held.ways() == "right" && !held.holds(control_id::pistol) && held.pad.slides(held.now).view.right == 0, "the stick's finger fires or turns");
  // A second finger there does nothing, nor turns the view, while the first walks.
  held.push(2, -40, 0);
  check(held.ways().find("left") == std::string::npos && held.pad.slides(held.now).view.right == 0, "a second finger takes the stick");
  held.pad.cancel(1, held.now, held.now);
  check(held.ways().empty(), "a finger taken away still walks");
  held.pad.cancel(2, held.now, held.now);
  // The thumb's reach goes on to the corner of the screen, but no button is under it.
  held.pad.touch(3, 2, screens[3].height - 2, held.now, held.now);
  check(held.pad.takes(2, screens[3].height - 2) && held.pad.walked_by().touched(), "a thumb in the screen's corner has no stick");
  held.pad.cancel(3, held.now, held.now);
  // Climbing in, and the menu, let go.
  for(auto const to : {pad_context::flight, pad_context::menus}) {
    held.show(scene_of(pad_context::walking), held.now);
    held.push(1, 0, -40);
    check(held.ways() == "forward", "it walks");
    held.show(scene_of(to), held.now);
    held.show(scene_of(pad_context::walking), held.now);
    check(held.ways().empty(), "it still walks after a time off foot");
    held.to(1, 100, 100);
    check(held.ways().empty(), "a finger from before walks again");
  }
  // Without a finger, as a screen reader and the made-up hand do.
  held.pad.push_stick(control_id::strafe_left, held.now + 0.5, held.now);
  held.pad.slides(held.now + 0.4);
  check(held.ways() == "left", "pushed without a finger it walks " + held.ways());
  held.pad.slides(held.now + 0.6);
  check(held.ways().empty(), "and goes on past its time");
  held.pad.push_stick(control_id::forward, held.now + 100, held.now);
  held.pad.push_stick(std::nullopt, 0, held.now);
  check(held.ways().empty(), "let go of, it walks on");
  for(auto const &[way, name] : {std::pair{control_id::forward, "forward"}, {control_id::backward, "back"}, {control_id::strafe_left, "left"}, {control_id::strafe_right, "right"}}) {
    held.pad.push_stick(way, held.now + 1, held.now);
    check(held.ways() == name, std::format("pushed {} without a finger it walks {}", name, held.ways()));
  }
}

// What a finger's drag turned since the last look.
std::string drawn(held_pad &held) {
  auto const slid{held.pad.slides(held.now)};
  return std::format("{:.1f} {:.1f}{}", slid.view.right + 0.0, slid.view.up + 0.0, slid.dragging ? " still" : "");
}

void check_drag() {
  /// A finger on the picture turns the view the way it goes, by 135 degrees for half the screen, on every screen; the buttons it
  /// passes over do nothing
  for(auto const &on : screens) {
    held_pad held{on, scene_of(pad_context::walking)};
    double const x{on.width * 0.45};
    double const y{on.height * 0.45};
    for(double const side : {1.0, -1.0}) {
      check(!held.pad.touch(1, x, y, held.now, held.now), "the picture is a button");
      held.to(1, x + side * 5.9, y);
      check(drawn(held) == "0.0 0.0", "a finger that rests turns the view");
      held.to(1, x + side * (6 + on.width / 4), y);
      auto const turned{held.pad.slides(held.now)};
      check(std::abs(turned.view.right - side * 67.5) < 0.1 && turned.view.up == 0 && turned.dragging, std::format("a quarter of {} turned the view {:+.1f}", on.name, turned.view.right));
      held.to(1, x + side * (6 + on.width / 4), y - side * on.width / 16);
      auto const looked{held.pad.slides(held.now)};
      check(looked.view.right == 0 && std::abs(looked.view.up - side * 16.875) < 0.1, std::format("up {} the view went {:+.1f}", on.name, looked.view.up));
      static_cast<void>(held.pad.lift(1, x + side * (6 + on.width / 4), y - side * on.width / 16, held.now, held.now));
      check(drawn(held) == "0.0 0.0", "a finger that lifted drags still, or the view turns on without it");
    }
    check(held.notes.size() == 2 && held.notes[0].starts_with("slide control=drag left="), "each drag is recorded once");
  }
  held_pad held{screens[3], scene_of(pad_context::walking)};
  held.pad.touch(1, 450, 180, held.now, held.now);
  for(auto const &key : held.pad.keys()) {
    held.to(1, key.frame.left + key.frame.width / 2, key.frame.top + key.frame.height / 2);
    check(held.pad.held_controls().none() && !held.pad.holding(key.id), "a drag presses a button it passes over");
  }
  check(!held.pad.lift(1, held.middle({pad_button::more}).first, held.middle({pad_button::more}).second, held.now, held.now), "a drag that ends on MORE opens it");
  auto const [menu_x, menu_y]{held.middle({pad_button::menu})};
  held.pad.touch(1, 450, 180, held.now, held.now);
  static_cast<void>(held.pad.lift(1, menu_x, menu_y, held.now, held.now));
  check(held.pad.take_taps().empty(), "a drag that ends on MENU taps it");
  held.pad.slides(held.now);
  // A second finger on the picture does nothing while the first drags, and may go on, from where it is, after it.
  held.pad.touch(1, 450, 180, held.now, held.now);
  held.pad.touch(2, 500, 180, held.now, held.now);
  held.to(1, 460, 180);
  held.pad.slides(held.now);
  held.to(2, 600, 180);
  check(drawn(held) == "0.0 0.0 still", "a second finger turns the view too");
  held.pad.cancel(1, held.now, held.now);
  held.to(2, 606, 180);
  check(drawn(held) == "0.0 0.0", "the second finger's way from before counts");
  held.to(2, 616, 180);
  check(drawn(held) != "0.0 0.0 still", "the second finger turns nothing once it is alone");
  held.pad.cancel(2, held.now, held.now);
  held.pad.slides(held.now);
  // Walking, turning and firing at once, each with a finger of its own.
  held.push(1, 0, -40);
  held.pad.touch(2, 450, 180, held.now, held.now);
  held.to(2, 480, 180);
  held.down(3, of(control_id::pistol));
  check(held.ways() == "forward" && held.holds(control_id::pistol) && drawn(held).ends_with(" still"), "a pilot can't walk, turn and fire at once");
  // Folded in the middle of it, nothing goes on, and nothing jumps.
  held.pad.resize(screens[4].width, screens[4].height, screens[4].area(), held.now);
  check(held.pad.held_controls().none() && held.pad.slides(held.now).view.right == 0 && !held.pad.slides(held.now).dragging, "a phone folded under the fingers walks, turns or fires on");
  held.to(1, 200, 200);
  held.to(2, 200, 200);
  check(held.ways().empty() && drawn(held) == "0.0 0.0", "fingers from before the fold go on");
  // Nor does what a finger moved since the last frame turn the view after it; what one that just lifted moved does.
  for(bool const folds : {true, false}) {
    held_pad quick{screens[3], scene_of(pad_context::walking)};
    quick.pad.touch(1, 450, 180, quick.now, quick.now);
    quick.to(1, 500, 180);
    if(folds) quick.pad.resize(screens[4].width, screens[4].height, screens[4].area(), quick.now);
    else static_cast<void>(quick.pad.lift(1, 500, 180, quick.now, quick.now));
    check((drawn(quick) == "0.0 0.0") == folds, folds ? "a drag just before a fold turns the view after it" : "a drag that lifts before the next frame is lost");
  }
}

void check_aiming() {
  /// A finger on FIRE that moves turns and looks as it goes on firing, wherever it goes; no other button's does
  held_pad held{screens[3], scene_of(pad_context::walking)};
  auto const [x, y]{held.middle(of(control_id::pistol))};
  held.down(1, of(control_id::pistol));
  held.to(1, x - 5, y);
  check(held.holds(control_id::pistol) && drawn(held) == "0.0 0.0", "a thumb that rests on FIRE turns the view");
  held.to(1, x - 200, y - 100);
  auto const aimed{held.pad.slides(held.now)};
  check(held.holds(control_id::pistol) && aimed.view.right < -50 && aimed.view.up > 20 && aimed.dragging, "FIRE's finger doesn't aim, or stops firing");
  auto const [jump_x, jump_y]{held.middle(of(control_id::jump))};
  held.to(1, jump_x, jump_y);
  check(held.holds(control_id::pistol) && !held.holds(control_id::jump), "FIRE's finger over JUMP jumps");
  // The stick may be held too, and a finger on the picture leaves the view to FIRE's.
  held.push(2, 40, 0);
  check(held.ways() == "right" && held.holds(control_id::pistol), "a pilot can't walk and aim at once");
  held.pad.slides(held.now);
  held.pad.touch(3, 450, 180, held.now, held.now);
  held.to(3, 480, 150);
  check(drawn(held) == "0.0 0.0 still", "a finger on the picture turns the view while FIRE's aims");
  held.pad.cancel(3, held.now, held.now);
  // BOOM's going moves nothing from under it.
  auto scene{scene_of(pad_context::walking)};
  scene.available.reset(static_cast<std::size_t>(control_id::detonate));
  held.show(scene, held.now);
  held.pad.slides(held.now);
  held.to(1, jump_x + 30, jump_y);
  check(held.holds(control_id::pistol) && held.ways() == "right" && drawn(held).ends_with(" still"), "a button that goes stops FIRE, its aim or the stick");
  held.up(1, of(control_id::pistol));
  check(!held.holds(control_id::pistol) && !held.pad.slides(held.now).dragging, "a finger that lifted fires on");
  check(std::ranges::count_if(held.notes, [](std::string const &note){return note.starts_with("touch control=pistol ") || note.starts_with("slide control=drag ");}) == 2, "a finger that fires and aims is recorded once as each");
  held.pad.slides(held.now);
  for(auto const &key : held.pad.keys()) {
    if(key.id == of(control_id::pistol)) continue;
    auto const [key_x, key_y]{held.middle(key.id)};
    held.pad.touch(3, key_x, key_y, held.now, held.now);
    held.to(3, 450, 200);
    held.to(3, 480, 150);
    check(drawn(held) == "0.0 0.0", std::string{ios::pad_name(key.id)} + "'s finger turns the view");
    held.pad.cancel(3, held.now, held.now);
  }
}

void check_coming_up() {
  /// DROP and BOOM show only while they can do something, each in a place of its own: no other button moves, and a finger already
  /// there doesn't press the one that comes
  auto without{scene_of(pad_context::walking)};
  for(auto const id : {control_id::drop_through, control_id::detonate}) without.available.reset(static_cast<std::size_t>(id));
  for(auto const &on : screens) {
    held_pad held{on, without};
    auto const before{held.pad.keys()};
    check(!held.find(of(control_id::drop_through)) && !held.find(of(control_id::detonate)), "DROP or BOOM shows with nothing to do");
    held.show(scene_of(pad_context::walking), held.now);
    check(held.pad.keys().size() == before.size() + 2, "DROP and BOOM don't both come up");
    for(auto const &key : before) check(held.find(key.id) && held.find(key.id)->frame == key.frame, std::format("{} moves as DROP and BOOM come up on {}", ios::pad_name(key.id), on.name));
  }
  for(auto const id : {control_id::drop_through, control_id::detonate}) {
    held_pad shown{screens[3], scene_of(pad_context::walking)};
    auto const [x, y]{shown.middle(of(id))};
    held_pad held{screens[3], without};
    held.pad.touch(1, 400, 200, held.now, held.now);
    held.to(1, x, y);
    check(held.pad.slides(held.now).dragging, "a finger where a button will be drags the picture");
    held.show(scene_of(pad_context::walking), held.now);
    check(held.find(of(id)) && held.pad.held_controls().none() && !held.pad.holding(of(id)), "a button that comes up under a drag is held");
    held.pad.slides(held.now);
    held.to(1, x + 3, y);
    check(held.pad.slides(held.now).view.right > 0, "a button that comes up under a drag ends it");
    static_cast<void>(held.pad.lift(1, x + 3, y, held.now, held.now));
    check(held.pad.take_taps().empty(), "a button that comes up under a drag is tapped as it lifts");
    held.down(1, of(id));
    held.up(1, of(id));
    check((held.pad.take_taps() == std::vector{of(id)}) != ios::held_control(id), "and a finger that comes down on it then doesn't press it");
  }
}

void check_hint() {
  held_pad held{screens[3], scene_of(pad_context::walking)};
  check(held.pad.hinted().empty(), "a hint nobody asked for shows");
  held.pad.tell("Drag to look.");
  check(held.pad.hinted() == "Drag to look.", "the hint doesn't show");
  held.pad.show_more(true, held.now);
  check(held.pad.hinted().empty(), "the hint is behind the pop-out");
  // Everything goes on working beside the pop-out, and where its last row has no more buttons nothing does.
  held.push(1, 0, -40);
  held.down(2, of(control_id::pistol));
  check(held.ways() == "forward" && held.holds(control_id::pistol), "the pop-out stops the stick or FIRE");
  held.pad.cancel(2, held.now, held.now);
  auto const tray{*held.pad.tray()};
  double const x{tray.left + tray.width - 2};
  double const y{tray.top + tray.height - 2};
  check(!held.pad.touch(3, x, y, held.now, held.now), "a finger beside the pop-out's last button presses one");
  held.to(3, x - 20, y);
  check(!held.pad.slides(held.now).dragging, "a finger beside the pop-out's last button drags the picture");
  static_cast<void>(held.pad.lift(3, x - 20, y, held.now, held.now));
  check(held.pad.take_taps().empty(), "a finger beside the pop-out's last button taps one");
  held.pad.show_more(false, held.now);
  check(held.pad.hinted() == "Drag to look.", "the hint doesn't come back");
  held.show(scene_of(pad_context::flight), held.now);
  check(held.pad.hinted().empty(), "the hint on foot shows in flight");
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
  check(open() && held.find(of(control_id::rescue)) && held.find(of(control_id::pistol)) && held.pad.stick_shown(), "on foot it opens beside the actions and the stick");
  auto scene{scene_of(pad_context::walking)};
  scene.available.reset();
  scene.pages = false;
  held.show(scene, held.now);
  check(!held.find({pad_button::more}) && !open(), "with nothing in it there is no MORE");
  check(held.find({pad_button::menu}) && !held.find({pad_button::view}) && !held.find(of(control_id::pistol)), "only what applies is shown");
}

void check_new_layout() {
  /// Another screen, as when a phone unfolds, lets go of every finger, also on a button that is still under it
  held_pad held{screens[3], scene_of(pad_context::walking)};
  held.down(1, of(control_id::pistol));
  held.pad.resize(screens[6].width, screens[6].height, screens[6].area(), held.now);
  check(held.pad.held_controls().none(), "a finger holds nothing once its button has moved away");
  auto const [x, y]{held.middle(of(control_id::pistol))};
  held.to(1, x, y);
  check(!held.holds(control_id::pistol), "a finger from before the phone unfolded presses the button it slides onto");
  unsigned int const before{held.pad.layouts()};
  held.pad.resize(screens[6].width, screens[6].height, screens[6].area(), held.now);
  held.show(scene_of(pad_context::walking), held.now);
  check(held.pad.layouts() == before, "the same screen and scene aren't laid out again");
  held.show(scene_of(pad_context::menus), held.now);
  check(held.pad.held_controls().none() && held.notes.size() == 1, "the menu lets go of a flight's buttons");
  for(auto const &[from, to] : {std::pair{4, 5}, {5, 4}}) {
    for(auto const context : {pad_context::flight, pad_context::walking}) {
      held_pad const laid{screens[from], scene_of(context)};
      for(auto const &key : laid.pad.keys()) {
        held_pad folding{screens[from], scene_of(context)};
        auto const [x, y]{folding.middle(key.id)};
        folding.down(1, key.id);
        folding.pad.resize(screens[to].width, screens[to].height, screens[to].area(), folding.now);
        std::string const name{ios::pad_name(key.id)};
        check(folding.pad.held_controls().none() && !folding.pad.holding(key.id), name + " is held on as the phone folds or unfolds");
        bool const popped{folding.pad.lift(1, x, y, folding.now, folding.now)};
        check(!popped && folding.pad.take_taps().empty(), name + " taps as a finger from before the fold lifts");
      }
    }
  }
}

void check_climbing() {
  /// Climbing in or out lets go of every finger, also on the buttons that both have at the same places, and none of them taps
  for(auto const &[from, to] : {std::pair{pad_context::flight, pad_context::walking}, {pad_context::walking, pad_context::flight}}) {
    for(pad_tap const each : {of(control_id::fast_forward), {pad_button::recentre}, {pad_button::more}, {pad_button::view}, {pad_button::menu}}) {
      std::string const name{ios::pad_name(each)};
      held_pad held{screens[3], scene_of(from)};
      held.down(1, each);
      check(held.pad.holding(each), name + " isn't held");
      held.show(scene_of(to), held.now);
      check(held.find(each) && !held.pad.holding(each) && held.pad.held_controls().none(), name + " is held on into the other's buttons");
      held.up(1, each);
      check(held.pad.take_taps().empty() && !held.pad.tray(), name + " taps as a finger from before lifts");
      check(held.notes.size() == 1, name + "'s finger isn't recorded once");
    }
  }
}

void check_posed() {
  /// Posed for a still on foot, the stick is pushed forward, with no finger, and every button shows
  auto without{scene_of(pad_context::walking)};
  for(auto const id : {control_id::drop_through, control_id::detonate}) without.available.reset(static_cast<std::size_t>(id));
  for(auto const which : {ios::slides_shown::none, ios::slides_shown::open, ios::slides_shown::brakes}) {
    held_pad held{screens[3], scene_of(pad_context::walking)};
    held.pad.pose(which);
    held.pad.slides(held.now);
    check(held.ways() == (which == ios::slides_shown::none ? "" : "forward"), "the stick posed walks " + held.ways());
    held.show(without, held.now);
    for(auto const id : {control_id::pistol, control_id::jump, control_id::charge, control_id::detonate, control_id::drop_through}) {
      check((held.find(of(id)) != nullptr) == (which != ios::slides_shown::none || without.available.test(static_cast<std::size_t>(id))), std::string{ios::pad_name(of(id))} + " isn't in the still, or is there out of one");
    }
  }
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
  auto two{[&]{
    shown += 50;
    scene.picture = true;
    scene.report = false;
    scene.own_buttons = true;
    scene.message = 2;
    held.show(scene, shown);
    auto const [x, y]{held.middle({pad_button::accept})};
    for(ios::pad::finger_id const which : {1, 2}) held.pad.touch(which, x, y, shown + 2, shown + 2);
    static_cast<void>(held.pad.lift(1, x, y, shown + 2.1, shown + 2.1));
    scene.picture = false;
    scene.report = true;
    scene.own_buttons = false;
    scene.message = 0;
    held.show(scene, shown + 2.2);
    check(held.find({pad_button::accept})->label == "OK", "the original's report has OK");
    static_cast<void>(held.pad.lift(2, x, y, shown + 2.3, shown + 2.3));
    return held.pad.take_taps().size();
  }};
  check(two() == 1, "a finger held on NEXT into the report doesn't leave it");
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

void check_fast() {
  /// FAST by the weapons and by the actions: it is held for as long as a finger is on it or just off its edge, never from a finger
  /// on another button, and leaves the other hand free
  for(auto const &on : screens) {
    for(auto const context : {pad_context::flight, pad_context::walking}) {
      held_pad held{on, scene_of(context)};
      std::string const where{std::format("{}, {}", on.name, context == pad_context::flight ? "flight" : "walking")};
      auto const *const fast{held.find(ios::pad_fast)};
      check(fast && fast->label.empty(), "FAST isn't a round button on " + where);
      if(!fast) continue;
      check(inside(fast->frame, on.area()), "FAST is off the screen on " + where);
      // The narrowest split screen has the missile and FAST over the throttle, which takes the finger.
      if(held.pad.flying() && overlap(fast->frame, held.pad.flying()->throttle)) {
        check(on.width < 370, "FAST is over the throttle on " + where);
        continue;
      }
      auto const at{fast->frame};
      // A finger that comes down somewhere, from the middle of a round button to so far beyond its edge.
      auto holds_from{[&](menu_place const &button, double const beyond, int const part){
        double const angle{part * std::numbers::pi / 12};
        double const far{button.width / 2 + beyond};
        held.pad.touch(1, button.left + button.width / 2 + std::cos(angle) * far, button.top + button.height / 2 + std::sin(angle) * far, held.now, held.now);
        bool const found{held.holds(control_id::fast_forward)};
        held.pad.cancel(1, held.now, held.now);
        return found;
      }};
      for(int part{0}; part < 24; ++part) {
        for(double const beyond : {-at.width / 2, -at.width / 4, -0.5, 4.0, 7.5}) check(holds_from(at, beyond, part), std::format("a finger {} beyond FAST's edge doesn't hold it on {}", beyond, where));
        for(auto const &other : held.pad.keys()) {
          if(other.id == ios::pad_fast || !other.label.empty()) continue;
          for(double const beyond : {-other.frame.width / 4, -0.5, 7.5}) check(!holds_from(other.frame, beyond, part), std::format("a finger on {} holds FAST on {}", ios::pad_name(other.id), where));
        }
      }
      // The ways it ends, none of which needs a second press.
      held.down(1, ios::pad_fast);
      check(held.holds(control_id::fast_forward) && held.pad.held_controls().count() == 1, "FAST isn't held, or not alone, on " + where);
      held.up(1, ios::pad_fast);
      check(!held.holds(control_id::fast_forward) && held.pad.take_taps().empty(), "FAST stays on as its finger lifts on " + where);
      held.down(1, ios::pad_fast);
      held.pad.cancel(1, held.now, held.now);
      check(!held.holds(control_id::fast_forward), "FAST stays on as its finger is taken away on " + where);
      held.down(1, ios::pad_fast);
      held.pad.let_go(held.now);
      check(!held.holds(control_id::fast_forward), "FAST stays on as the app is left on " + where);
      held.down(1, ios::pad_fast);
      held.to(1, at.left - 30, at.top + at.height / 2);
      check(!held.holds(control_id::fast_forward) && !held.pad.slides(held.now).dragging, "FAST stays on, or the picture turns, as its finger slides off on " + where);
      held.pad.cancel(1, held.now, held.now);
    }
  }
  // The left thumb flies or walks on beside it.
  held_pad flying{screens[3], scene_of(pad_context::flight)};
  flying.down(1, ios::pad_fast);
  auto const &rudder{flying.pad.flying()->rudder};
  flying.pad.touch(2, rudder.left + rudder.width / 2, rudder.top + rudder.height / 2, flying.now, flying.now);
  flying.to(2, rudder.left + rudder.width * 0.9, rudder.top + rudder.height / 2);
  flying.pad.slides(flying.now);
  check(flying.holds(control_id::fast_forward) && flying.pad.steered() > 0, "the rudder isn't worked beside FAST");
  held_pad walking{screens[3], scene_of(pad_context::walking)};
  walking.down(1, ios::pad_fast);
  walking.push(2, 0, -40);
  check(walking.holds(control_id::fast_forward) && walking.ways() == "forward", "the stick isn't worked beside FAST");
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
  // The pilot's own.
  check(written(ios::weapon_drawing::jump) == "M0,-24 L17,-4 L7,-4 L7,11 L-7,11 L-7,-4 L-17,-4 L0,-24 M-17,17 L17,17 L17,22 L-17,22 ", "jumping is an arrow up: " + written(ios::weapon_drawing::jump));
  check(written(ios::weapon_drawing::drop) == "M0,22 L-16,3 L-6,3 L-6,-24 L6,-24 L6,3 L16,3 L0,22 M-21,-14 L-10,-14 L-10,-9 L-21,-9 L-21,-14 M10,-14 L21,-14 L21,-9 L10,-9 ", "dropping is one down through a floor: " + written(ios::weapon_drawing::drop));
  check(written(ios::weapon_drawing::charge) == "M5,-10 L12,-20 L22,-22 L22,-18 L14,-16 L10,-7 C23,3 17,22 0,22 C-20,22 -23,-8 5,-10 ", "the charge is round with a fuse: " + written(ios::weapon_drawing::charge));
  check(written(ios::weapon_drawing::fast) == "M-22,-18 L1,0 L-22,18 L-22,-18 M1,-18 L24,0 L1,18 L1,-18 ", "fast forward is two arrowheads: " + written(ios::weapon_drawing::fast));
  check(ios::weapon_outline(ios::weapon_drawing::blast).size() == 16 && written(ios::weapon_drawing::blast).starts_with("M0,-24 L4,-10 L17,-17 L10,-4 "), "its blast is a star: " + written(ios::weapon_drawing::blast));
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
    auto const asked{held.pad.slides(held.now)};
    if(down.empty()) check(held.pad.held_controls().none() && !held.pad.braking() && held.pad.steered() == 0 && !asked.dragging, "something is held without a finger");
    // The stick may push two ways.
    if(held.pad.held_controls().count() > down.size() + (held.pad.walked_by().touched() ? 1 : 0)) check(false, "more is held than there are fingers");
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
  check_map_on_foot();
  check_no_size();
  check_holding();
  check_same_number();
  check_stick();
  check_drag();
  check_aiming();
  check_coming_up();
  check_hint();
  check_taps();
  check_more();
  check_new_layout();
  check_climbing();
  check_posed();
  check_settings();
  check_pages();
  check_sliders();
  check_weapons();
  check_fast();
  check_outlines();
  check_any_fingers();
  check_names();
  check_controller();
  if(failures != 0) return EXIT_FAILURE;
  std::cout << "The pad's layout, fingers and controller passed\n";
  return EXIT_SUCCESS;
}
