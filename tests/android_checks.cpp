#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <future>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "platform/key_codes.h"
#include "ports/android/src/android_keys.h"
#include "ports/android/src/frame_queue.h"
#include "ports/android/src/game_thread.h"
#include "ports/android/src/gamepad.h"
#include "ports/android/src/line_buffer.h"
#include "ports/android/src/pad_drawing.h"
#include "ports/android/src/pad_record.h"
#include "ports/android/src/scene_gate.h"
#include "ports/android/src/side_thread.h"

namespace {

namespace android = corncob::android;
namespace ios = corncob::ios;
namespace keys = corncob::platform::key;
using corncob::game::control_id;
using ios::menu_place;
using ios::pad_button;
using ios::pad_context;

unsigned int failures{0};

void check(bool const passed, std::string_view const what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

// Android's own numbers, from KeyEvent and MotionEvent.
struct known_key {
  int android;
  int glfw;
};
std::array<known_key, 24> constexpr known_keys{{
  {7, keys::digit_0}, {16, keys::digit_0 + 9}, {29, keys::letter('A')}, {54, keys::letter('Z')}, {131, keys::function(1)}, {142, keys::function(12)},
  {144, keys::keypad_0}, {145, keys::keypad_1}, {153, keys::keypad_9}, {160, keys::keypad_enter}, {19, keys::up}, {20, keys::down}, {21, keys::left}, {22, keys::right},
  {62, keys::space}, {66, keys::enter}, {67, keys::backspace}, {112, keys::erase}, {111, keys::escape}, {61, keys::tab}, {59, keys::left_shift}, {114, keys::right_control},
  {55, keys::comma}, {76, keys::slash},
}};

void check_keys() {
  /// Each key is the game's of the same name, no two that print are one, and the phone's own keys stay the phone's
  for(auto const &[code, wanted] : known_keys) check(android::glfw_key(code) == wanted, std::format("Android's key {} is {}", code, wanted));
  std::map<int, int> given;
  for(int code{-10}; code < 400; ++code) {
    int const key{android::glfw_key(code)};
    check(keys::valid(key), std::format("key {} is given a code the game knows", code));
    // Back is Escape too, and the middle of a D-pad Enter.
    if(key == keys::unbound || code == 4 || code == 23) continue;
    auto const [other, fresh]{given.emplace(key, code)};
    check(fresh, std::format("keys {} and {} are two", code, other->second));
  }
  // Home, the volume, power, the camera, mute, and the media keys.
  for(int const code : {0, 3, 24, 25, 26, 27, 85, 87, 91, 164, 224}) check(android::glfw_key(code) == keys::unbound, std::format("key {} stays Android's", code));
  check(android::glfw_modifiers(0) == 0, "nothing held");
  // META_SHIFT_ON, META_ALT_ON, META_CTRL_ON and META_META_ON, each with its left key's own bit; and caps lock, which isn't one.
  check(android::glfw_modifiers(0x1 | 0x40) == corncob::platform::shift_modifier, "Shift");
  check(android::glfw_modifiers(0x2 | 0x10) == corncob::platform::alt_modifier, "Alt");
  check(android::glfw_modifiers(0x1000 | 0x2000) == corncob::platform::control_modifier, "Control");
  check(android::glfw_modifiers(0x10000 | 0x20000) == corncob::platform::super_modifier, "Meta");
  check(android::glfw_modifiers(0x100000) == 0, "caps lock is no modifier");
  check(android::glfw_modifiers(0x1001) == (corncob::platform::shift_modifier | corncob::platform::control_modifier), "two at once");
}

void check_gamepad() {
  /// Buttons, sticks and triggers however a maker sends them, and nothing held by a controller that has gone
  android::gamepad pad;
  check(!pad.state(), "there is none at first");
  check(pad.button(96, true), "A is a controller's");
  check(!pad.state(), "though none is known of yet");
  check(android::gamepad::has(96) && !android::gamepad::has(29), "and is known for one, as a keyboard's A is not");
  pad.connect(1);
  check(pad.state() && pad.state()->a, "A is held");
  check(pad.button(96, false) && !pad.state()->a, "and let go");
  struct pressed {
    int code;
    bool ios::controller_state::*what;
  };
  for(auto const &[code, what] : std::array<pressed, 11>{{
    {96, &ios::controller_state::a}, {97, &ios::controller_state::b}, {99, &ios::controller_state::x}, {100, &ios::controller_state::y}, {108, &ios::controller_state::menu},
    {104, &ios::controller_state::throttle_down}, {105, &ios::controller_state::throttle_up}, {19, &ios::controller_state::up}, {20, &ios::controller_state::down},
    {21, &ios::controller_state::left}, {22, &ios::controller_state::right},
  }}) {
    pad.button(code, true);
    auto held{*pad.state()};
    check(held.*what, std::format("button {} does its own", code));
    held.*what = false;
    check(!(held.a || held.b || held.x || held.y || held.menu || held.throttle_down || held.throttle_up || held.up || held.down || held.left || held.right),
          std::format("and button {} nothing else", code));
    pad.button(code, false);
  }
  for(int const code : {98, 101, 102, 103, 106, 107, 109, 110}) check(pad.button(code, true), std::format("button {} is a controller's, and does nothing", code));
  for(int const code : {4, 24, 25, 29, 62, 66}) check(!pad.button(code, true), std::format("key {} is no controller's button", code));
  check(!pad.state()->a && !pad.state()->menu, "none of those held anything");

  pad.move({.x{0.1F}, .y{-0.1F}, .z{0.05F}});
  check(pad.state()->stick_x == 0 && pad.state()->stick_y == 0 && pad.state()->rudder == 0, "a stick at rest is at rest");
  pad.move({.x{1}, .y{-1}, .z{0.56F}});
  check(pad.state()->stick_x == 1 && pad.state()->stick_y == -1, "one all the way over is");
  check(std::abs(pad.state()->rudder - 0.5F) < 0.001F, "and between them it goes evenly");
  pad.move({.x{std::numeric_limits<float>::quiet_NaN()}, .y{std::numeric_limits<float>::infinity()}});
  check(pad.state()->stick_x == 0 && pad.state()->stick_y == 1, "a measure that is none does nothing");
  pad.move({.left_trigger{0.1F}, .right_trigger{0.9F}, .hat_x{-1}, .hat_y{1}});
  auto const now{*pad.state()};
  check(now.throttle_up && !now.throttle_down && now.left && !now.right && now.down && !now.up, "triggers and the D-pad as axes");
  pad.button(97, true);
  pad.let_go();
  check(!pad.state()->b && !pad.state()->throttle_up && !pad.state()->left, "nothing stays held as the app is left");
  pad.button(97, true);
  pad.connect(0);
  check(!pad.state(), "none once it has gone");
  pad.connect(1);
  check(!pad.state()->b, "and nothing held when it is back");
  pad.button(97, true);
  pad.connect(2);
  check(pad.state()->b, "a second one takes nothing from the first");
  pad.move({.y{1}});
  pad.connect(1);
  check(pad.state() && !pad.state()->b && pad.state()->stick_y == 0, "one of two that goes leaves nothing held");
}

// What was drawn, in order.
class drawn_canvas final : public android::pad_canvas {
public:
  struct text {
    std::string words;
    menu_place at;
    double size;
    double least;
  };
  struct filled {
    menu_place at;
    android::argb fill;
    double edge_width;
  };
  std::vector<text> texts;
  std::vector<filled> boxes;
  std::vector<std::vector<ios::outline_step>> shapes;
  std::vector<double> shape_lines;

  void box(menu_place const &at, double const corner, android::argb const fill, android::argb, double const edge_width) override {
    check(at.width >= 0 && at.height >= 0 && corner >= 0, "a box has a size");
    boxes.push_back({at, fill, edge_width});
  }
  void words(std::string const &text, menu_place const &at, double const size, double const least, android::argb, bool) override {
    check(!text.empty() && size >= least && least > 0, "words have a size");
    texts.push_back({text, at, size, least});
  }
  void shape(std::span<ios::outline_step const> const steps, android::argb, double const line_width) override {
    shapes.emplace_back(steps.begin(), steps.end());
    shape_lines.push_back(line_width);
  }
  bool says(std::string_view const words) const {return std::ranges::any_of(texts, [&](auto const &each){return each.words == words;});}
};

bool same(menu_place const &one, menu_place const &other) {
  return one.left == other.left && one.top == other.top && one.width == other.width && one.height == other.height;
}

double constexpr width{844};
double constexpr height{390};

drawn_canvas drawn(ios::pad const &pad) {
  drawn_canvas canvas;
  android::pad_drawing::draw(pad, canvas);
  for(auto const &[at, fill, edge_width] : canvas.boxes) {
    check(at.left >= 0 && at.top >= 0 && at.left + at.width <= width && at.top + at.height <= height, "a box is on the screen");
    check((fill >> 24) != 0, "a box can be seen");
  }
  return canvas;
}

void check_drawing() {
  /// Every button is drawn where a finger finds it, and drawn again only when it has changed
  ios::pad pad;
  android::pad_drawing drawing;
  pad.resize(width, height, {47, 0, 750, 369}, 1);
  ios::pad_scene scene;
  scene.context = pad_context::flight;
  scene.sensitivity = "TILT x1";
  scene.available.set();
  scene.pages = true;
  pad.show(scene, 1);
  check(drawing.changed(pad), "new buttons are drawn");
  check(!drawing.changed(pad), "once");
  auto canvas{drawn(pad)};
  std::size_t weapons{0};
  for(auto const &key : pad.keys()) {
    if(key.label.empty()) {
      ++weapons;
      continue;
    }
    check(std::ranges::any_of(canvas.texts, [&](auto const &text){
      return text.words == key.label && text.at.left >= key.frame.left && text.at.left + text.at.width <= key.frame.left + key.frame.width && text.at.top == key.frame.top;
    }), std::format("{} is on its button", key.label));
    check(std::ranges::any_of(canvas.boxes, [&](auto const &box){return same(box.at, key.frame);}), std::format("{} has its box", key.label));
  }
  // FAST is as round as they are, and the rudder's two arrows are shapes too.
  check(weapons == ios::pad_weapons.size() + 1 && canvas.shapes.size() == weapons + 2, "each weapon has its drawing, and FAST");
  check(canvas.says("FAST") && std::ranges::any_of(canvas.boxes, [&](auto const &box){return same(box.at, pad.flying()->fast);}), "FAST is on its button");
  for(auto const &weapon : ios::pad_weapons) {
    check(canvas.says(weapon.label), std::format("{} is named", weapon.label));
    // Its drawing is on its button: the guns' as lines, and the rest filled.
    auto const &on{(*pad.flying()).*weapon.place};
    auto const found{std::ranges::find_if(canvas.shapes, [&](auto const &steps){
      return !steps.empty() && std::ranges::all_of(steps, [&](ios::outline_step const &step){
        auto const &end{step.points[step.what == ios::outline_step::kind::quadratic ? 1 : step.what == ios::outline_step::kind::cubic ? 2 : 0]};
        return end.x > on.left && end.x < on.left + on.width && end.y > on.top && end.y < on.top + on.height;
      });
    })};
    check(found != canvas.shapes.end(), std::format("{}'s drawing is on its button", weapon.label));
    if(found == canvas.shapes.end()) continue;
    auto const [highest, lowest]{std::ranges::minmax(*found, {}, [](ios::outline_step const &step){return step.points[0].y;})};
    check(lowest.points[0].y - highest.points[0].y > on.height / 10, std::format("{}'s drawing has a size", weapon.label));
    bool const lines{canvas.shape_lines[static_cast<std::size_t>(found - canvas.shapes.begin())] > 0};
    check(lines == (weapon.id == control_id::gun), std::format("{}'s drawing is lines or filled", weapon.label));
  }
  check(canvas.says("FULL") && canvas.says("IDLE") && canvas.says("BRAKE") && canvas.says("RUDDER"), "the sliders are drawn, the throttle at idle");
  check(!canvas.says("2") && !canvas.says("0"), "no weapon is counted that isn't");

  ios::flight_readings readings;
  readings.missiles = 2;
  readings.bombs = 0;
  readings.throttle = ios::full_throttle;
  pad.read(readings);
  check(drawing.changed(pad) && !drawing.changed(pad), "an engine and weapons that changed are drawn again");
  canvas = drawn(pad);
  check(canvas.says("2") && canvas.says("0") && canvas.says("100%") && !canvas.says("IDLE"), "the counts and the throttle as they are");
  readings.most = (ios::idle_throttle + ios::full_throttle) / 2;
  std::size_t const whole{canvas.boxes.size()};
  pad.read(readings);
  check(drawing.changed(pad) && drawn(pad).boxes.size() == whole + 1, "what damage took of the throttle is marked");

  readings.throttle = ios::idle_throttle;
  pad.read(readings);
  drawing.changed(pad);
  auto const &throttle{pad.flying()->throttle};
  double const x{throttle.left + throttle.width / 2};
  pad.touch(1, x, pad.flying()->idle, 2, 2);
  check(drawing.changed(pad), "a slider that is held is drawn again");
  pad.move(1, x, pad.flying()->idle + 200, 2.1, 2.1);
  pad.slides(2.2);
  check(drawing.changed(pad) && pad.braking(), "and one that moved");
  canvas = drawn(pad);
  check(std::ranges::count_if(canvas.texts, [](auto const &each){return each.words == "BRAKE";}) == 2, "the knob says that it brakes");
  pad.let_go(2.3);
  check(drawing.changed(pad), "and let go");

  auto const &gun{pad.flying()->guns};
  pad.touch(2, gun.left + gun.width / 2, gun.top + gun.height / 2, 3, 3);
  check(drawing.changed(pad), "a weapon held is drawn again");
  pad.let_go(3.1);
  drawing.changed(pad);

  // The pop-out's buttons are over its ground.
  std::size_t const closed{drawn(pad).boxes.size()};
  pad.show_more(true, 4);
  check(drawing.changed(pad) && pad.tray(), "the pop-out is drawn");
  canvas = drawn(pad);
  check(canvas.boxes.size() > closed && pad.tray() && same(canvas.boxes.front().at, *pad.tray()), "beneath its buttons");

  scene.context = pad_context::menus;
  pad.show(scene, 5);
  check(drawing.changed(pad), "the menus' buttons are drawn");
  canvas = drawn(pad);
  check(canvas.shapes.empty() && !canvas.says("RUDDER") && canvas.texts.size() == pad.keys().size(), "and flight's are gone");
}

void check_walking_drawing() {
  /// On foot the stick, the pilot's round buttons and the hint are drawn where they are, and again only when they have changed
  ios::pad pad;
  android::pad_drawing drawing;
  pad.resize(width, height, {47, 0, 750, 369}, 1);
  ios::pad_scene scene;
  scene.context = pad_context::walking;
  scene.sensitivity = "TILT x1";
  scene.available.set();
  scene.pages = true;
  pad.show(scene, 1);
  ios::flight_readings readings;
  readings.charges = 1;
  pad.read(readings);
  check(drawing.changed(pad) && !drawing.changed(pad), "on foot the new buttons are drawn once");
  auto canvas{drawn(pad)};
  auto const &places{*pad.walking()};
  for(auto const &action : ios::pad_actions) {
    auto const &at{places.*action.place};
    check(canvas.says(action.label) && std::ranges::any_of(canvas.boxes, [&](auto const &box){return same(box.at, at);}), std::format("{} is on its button", action.label));
  }
  check(canvas.says("FAST") && std::ranges::any_of(canvas.boxes, [&](auto const &box){return same(box.at, places.fast);}), "FAST is on its button on foot");
  // The five actions' drawings, FAST's, and the stick's four arrows, one each way: up, right, down and left.
  std::size_t constexpr round{ios::pad_actions.size() + 1};
  check(canvas.shapes.size() == round + 4, "each action has its drawing, and the stick its arrows");
  auto const &ring{places.stick};
  double const x{ring.left + ring.width / 2};
  double const y{ring.top + ring.height / 2};
  auto points_to{[&](std::vector<ios::outline_step> const &arrow, double const across, double const down){
    auto along{[&](std::size_t const step){return (arrow[step].points[0].x - x) * across + (arrow[step].points[0].y - y) * down;}};
    return arrow.size() == 3 && along(1) > along(0) && along(1) > along(2) && along(1) < ring.width / 2 && along(0) > ring.width * 0.21;
  }};
  double constexpr ways[4][2]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
  for(std::size_t way{0}; way != 4 && canvas.shapes.size() == round + 4; ++way) {
    check(points_to(canvas.shapes[round + way], ways[way][0], ways[way][1]), std::format("the stick's arrow {} points outwards, clear of the knob", way));
  }
  // The knob is drawn last, in the ring's middle.
  auto knob_at{[](drawn_canvas const &on, double const across, double const down){
    auto const &knob{on.boxes.back().at};
    return std::abs(knob.left + knob.width / 2 - across) < 0.01 && std::abs(knob.top + knob.height / 2 - down) < 0.01;
  }};
  check(same(canvas.boxes[canvas.boxes.size() - 2].at, ring) && knob_at(canvas, x, y), "the stick is at rest in its place");
  check(!canvas.says("RUDDER") && !canvas.says("FULL") && !canvas.says("1"), "no sliders show, nor how many charges");

  // A thumb takes the ring to where it lands, and the knob as far as it is moved.
  pad.touch(1, x + 12, y - 9, 2, 2);
  check(drawing.changed(pad) && !drawing.changed(pad), "a stick held is drawn again");
  pad.move(1, x + 12 + 25, y - 9, 2.1, 2.1);
  check(drawing.changed(pad), "and one moved");
  canvas = drawn(pad);
  auto const moved{pad.walked_by().knob()};
  check(moved.x > 0 && moved.y == 0 && knob_at(canvas, x + 12 + moved.x, y - 9), "the knob is where the thumb took it, to the right");
  auto const &about{canvas.boxes[canvas.boxes.size() - 2].at};
  check(std::abs(about.left - ring.left - 12) < 0.01 && std::abs(about.top - ring.top + 9) < 0.01, "the ring is about where the thumb landed");
  pad.let_go(2.2);
  check(drawing.changed(pad) && knob_at(drawn(pad), x, y), "let go, it is back in its place");

  pad.touch(2, places.fire.left + places.fire.width / 2, places.fire.top + places.fire.height / 2, 3, 3);
  check(drawing.changed(pad), "FIRE held is drawn again");
  pad.let_go(3.1);
  drawing.changed(pad);

  // PLANT is dim without a charge, as the words on it are.
  auto strength{[&](drawn_canvas const &on){
    auto const found{std::ranges::find_if(on.boxes, [&](auto const &box){return same(box.at, places.plant);})};
    return found == on.boxes.end() ? 0U : found->fill >> 24;
  }};
  auto const full{strength(canvas)};
  readings.charges = 0;
  pad.read(readings);
  check(drawing.changed(pad), "a charge planted is drawn");
  canvas = drawn(pad);
  check(strength(canvas) > 0 && strength(canvas) < full && canvas.says("PLANT") && !canvas.says("0"), "PLANT is dim with none left, and says no number");

  // What can't act isn't there.
  scene.available.reset(static_cast<std::size_t>(control_id::drop_through));
  scene.available.reset(static_cast<std::size_t>(control_id::detonate));
  pad.show(scene, 4);
  check(drawing.changed(pad), "buttons that go are drawn");
  canvas = drawn(pad);
  check(!canvas.says("DROP") && !canvas.says("BOOM") && canvas.says("JUMP"), "and have gone");

  // The hint is over the rest while it shows.
  std::string const hint{"Drag to look. Or tilt to turn."};
  check(!canvas.says(hint), "no hint shows unless there is one");
  pad.tell(hint);
  check(drawing.changed(pad) && !drawing.changed(pad), "the hint is drawn once");
  canvas = drawn(pad);
  check(canvas.texts.back().words == hint && same(canvas.boxes.back().at, places.hint), "in its place");
  pad.tell({});
  check(drawing.changed(pad) && !drawn(pad).says(hint), "and goes");

  scene.context = pad_context::flight;
  pad.show(scene, 5);
  check(drawing.changed(pad) && !drawn(pad).says("JUMP") && drawn(pad).says("GUNS"), "climbing in brings flight's");
}

void check_scene_gate() {
  /// A new scene's frames wait for its buttons, though never for longer than two seconds, and a wait that ran out is told of
  android::scene_gate gate;
  check(!gate.begun() && gate.open(10) && !gate.note(10), "before any scene there is nothing to draw or to wait for");
  auto const first{gate.draws(pad_context::flight, 10)};
  check(first && *first != 0 && gate.begun(), "the first scene's buttons are asked for by a number, which isn't 0");
  check(!gate.open(10) && !gate.open(11.9) && !gate.note(11.9), "and its frames wait for them");
  check(!gate.draws(pad_context::flight, 10.5) && !gate.open(10.9), "asked for once");
  gate.shown(*first, 10.9);
  check(gate.open(10.9) && !gate.note(10.9) && !gate.note(12), "until they are there, in time, which is nothing to tell");
  check(!gate.draws(pad_context::flight, 12) && gate.open(12), "the same scene goes on without a wait");

  auto const second{gate.draws(pad_context::menus, 20)};
  check(second && *second != *first && !gate.open(20), "a new scene waits again");
  gate.shown(*first, 20.1);
  check(!gate.open(20.1), "and not for the buttons before");
  gate.shown(*second + 1, 20.1);
  check(!gate.open(20.1), "nor for ones nobody asked for");
  auto const third{gate.draws(pad_context::walking, 20.5)};
  check(third && *third != *second && !gate.open(20.5), "one that comes meanwhile has buttons of its own");
  gate.shown(*second, 20.6);
  check(!gate.open(20.6), "which are those waited for");
  check(!gate.open(21.9) && gate.open(22), "but no longer than two seconds in all");
  check(gate.note(22) == "what=buttons late=2.00" && !gate.note(22.1), "which is told once");
  auto const fourth{gate.draws(pad_context::flight, 22.2)};
  check(fourth && gate.open(22.2) && !gate.note(22.2), "a scene that comes while they are late waits no more");
  gate.shown(*third, 22.3);
  check(gate.open(22.3) && !gate.note(22.3), "and they are late");
  gate.shown(*fourth, 22.5);
  check(gate.open(22.5) && gate.note(22.5) == "what=buttons took=2.50" && !gate.note(22.5), "until the last are there: how long that took is told once");
  auto const fifth{gate.draws(pad_context::menus, 30)};
  check(fifth && !gate.open(30.5), "after which a new scene waits again");
  gate.shown(*fifth, 30.6);
  gate.shown(*fourth, 30.7);
  check(gate.open(30.7) && !gate.note(31), "and an old drawing's word changes nothing");
}

void check_game_thread() {
  /// All that happened is done in order before the next frame, one frame at most waits for the one being drawn, and a game
  /// that is stuck keeps nobody waiting longer than they said
  double constexpr plenty{20};
  std::vector<double> order;                                                   // Work by its number, and a frame by its time below 0.
  std::thread::id drawn_on;
  std::atomic<bool> hold{false};
  std::binary_semaphore drawing{0};
  std::binary_semaphore go_on{0};
  auto game{std::make_unique<android::game_thread>(plenty, [&](double const at){
    order.push_back(-at);
    drawn_on = std::this_thread::get_id();
    if(!hold) return;
    drawing.release();
    go_on.acquire();
  })};
  check(game->wait(0) && !game->note(), "a game given nothing is waited for by nobody");
  for(int each{0}; each < 100; ++each) game->give([&, each]{order.push_back(each);});
  check(game->wait(plenty) && order.size() == 100 && std::ranges::is_sorted(order), "what happened is done in order");
  order.clear();
  game->refresh(1);
  check(game->wait(plenty) && order == std::vector<double>{-1} && drawn_on != std::this_thread::get_id(), "a refresh draws a frame, on another thread");

  // While a frame is drawn, two refreshes come, and touches between and after them.
  order.clear();
  hold = true;
  game->refresh(2);
  drawing.acquire();
  hold = false;
  game->give([&]{order.push_back(1);});
  game->refresh(3);
  game->give([&]{order.push_back(2);});
  game->refresh(4);
  game->give([&]{order.push_back(3);});
  check(!game->wait(0.01), "a frame being drawn is not done");
  go_on.release();
  check(game->wait(plenty) && order == std::vector<double>{-2, 1, 2, 3, -4}, "what happened meanwhile comes before the next frame, which is the latest refresh's alone");

  // The app is left while a frame is drawn and another waits.
  order.clear();
  hold = true;
  game->refresh(5);
  drawing.acquire();
  hold = false;
  game->refresh(6);
  game->skip();
  game->give([&]{order.push_back(1);});
  go_on.release();
  check(game->wait(plenty) && order == std::vector<double>{-5, 1}, "a frame taken back is not drawn, and what happened is still done");
  game->refresh(7);
  check(game->wait(plenty) && order.back() == -7, "and the next refresh draws again");

  // More happens while what happened before a frame is still being done.
  order.clear();
  hold = true;
  game->refresh(8);
  drawing.acquire();
  hold = false;
  game->give([&]{
    order.push_back(1);
    drawing.release();
    go_on.acquire();
  });
  game->refresh(9);
  go_on.release();
  drawing.acquire();
  game->give([&]{order.push_back(2);});
  go_on.release();
  check(game->wait(plenty) && order == std::vector<double>{-8, 1, 2, -9}, "that comes before the frame too");
  bool let_go{false};
  game->give([slow = std::shared_ptr<bool>{&let_go, [](bool *const gone){
    std::this_thread::sleep_for(std::chrono::milliseconds{30});
    *gone = true;
  }}]{});
  check(game->wait(plenty) && let_go, "work is done once what it owned is let go of");

  // It goes while a frame is stuck, with work left.
  std::promise<void> last;
  auto finished{last.get_future()};
  hold = true;
  game->refresh(10);
  drawing.acquire();
  game->give([&]{last.set_value();});
  game->refresh(11);
  game.reset();
  check(finished.wait_for(std::chrono::seconds{0}) == std::future_status::timeout, "a game that is gone has work left");
  go_on.release();
  check(finished.wait_for(std::chrono::duration<double>{plenty}) == std::future_status::ready && order.back() == -10, "which is still done, without another frame");

  std::promise<void> ended;
  auto thread_over{ended.get_future()};
  std::make_unique<android::game_thread>(plenty, [until_then = std::shared_ptr<void>{nullptr, [&](void *){ended.set_value();}}](double){}).reset();
  check(thread_over.wait_for(std::chrono::duration<double>{plenty}) == std::future_status::ready, "and the thread ends with it");

  android::game_thread late{0.05, [](double){}};
  std::promise<void> stuck;
  auto const owned{std::make_shared<int>(1)};
  std::binary_semaphore begun{0};
  late.give([&begun, until = stuck.get_future().share(), owned]{
    begun.release();
    until.wait();
  });
  // Its time is counted from when it begins, and what is said of it is allowed much less than is waited here: a wait may end a little early.
  begun.acquire();
  check(!late.wait(0.2), "a wait for a stuck game runs out");
  check(late.note() == "what=game late=0.05" && !late.note(), "that it is late is told once");
  stuck.set_value();
  check(late.wait(plenty) && owned.use_count() == 1, "once done, what it owned is let go of");
  auto const took{late.note()};
  check(took && took->starts_with("what=game took=") && std::stod(took->substr(15)) >= 0.1 && !late.note(), "and how long it took is told once");
}

void check_line_buffer() {
  /// Threads that write to one buffer piece by piece leave each other's lines whole
  std::mutex guard;
  std::map<std::string, int> lines;
  android::line_buffer buffer{[&](std::string const &line){
    std::lock_guard const lock{guard};
    ++lines[line];
  }};
  int constexpr times{2000};
  {
    std::vector<std::jthread> threads;
    for(char const *const name : {"screen", "sound", "game"}) threads.emplace_back([&buffer, name]{
      // A stream of each thread's own, as only the standard ones may be shared.
      std::ostream said{&buffer};
      for(int each{0}; each < times; ++each) said << name << ": " << "late" << '\n';
    });
  }
  check(lines == std::map<std::string, int>{{"game: late", times}, {"screen: late", times}, {"sound: late", times}}, "every thread's lines are whole");
  lines.clear();
  std::ostream said{&buffer};
  said << "one\ntwo\n\nthree";
  check(lines == std::map<std::string, int>{{"", 1}, {"one", 1}, {"two", 1}}, "several lines at once are several, and one that hasn't ended waits");
  said << 4 << std::endl;
  check(lines.contains("three4") && lines.size() == 4, "for the rest of it");
}

void check_pad_record() {
  /// A drawing kept is drawn later as it was, all of it and in order
  struct written final : android::pad_canvas {
    std::vector<std::string> all;

    void box(menu_place const &at, double const corner, android::argb const fill, android::argb const edge, double const edge_width) override {
      all.push_back(std::format("box {} {} {} {} {} {:x} {:x} {}", at.left, at.top, at.width, at.height, corner, fill, edge, edge_width));
    }
    void words(std::string const &text, menu_place const &at, double const size, double const least, android::argb const colour, bool const even) override {
      all.push_back(std::format("words {} {} {} {} {} {} {} {:x} {}", text, at.left, at.top, at.width, at.height, size, least, colour, even));
    }
    void shape(std::span<ios::outline_step const> const steps, android::argb const colour, double const line_width) override {
      std::string said{std::format("shape {:x} {}", colour, line_width)};
      for(auto const &[what, points] : steps) {
        said += std::format(" {}", static_cast<int>(what));
        for(auto const &point : points) said += std::format(" {} {}", point.x, point.y);
      }
      all.push_back(said);
    }
  };
  ios::pad pad;
  pad.resize(width, height, {47, 0, 750, 369}, 1);
  ios::pad_scene scene;
  scene.available.set();
  for(auto const context : {pad_context::menus, pad_context::flight}) {
    scene.context = context;
    pad.show(scene, 1);
    written at_once;
    android::pad_drawing::draw(pad, at_once);
    android::pad_record record;
    android::pad_drawing::draw(pad, record);
    written later;
    record.play(later);
    check(!at_once.all.empty() && later.all == at_once.all, "a drawing kept is the same drawing");
  }
  written nothing;
  android::pad_record{}.play(nothing);
  check(nothing.all.empty(), "a drawing of nothing draws nothing");
}

void check_frame_queue() {
  /// The GPU has two frames at the most to draw, and one that takes long is told of
  android::frame_queue queue;
  check(queue.takes() && !queue.note(1), "a GPU with nothing to draw takes a frame");
  queue.drawn(1);
  check(queue.waiting() == 0, "and has none to have drawn");
  queue.give(2);
  check(queue.takes(), "and another behind it");
  queue.give(2.1);
  check(!queue.takes() && !queue.note(2.2), "but not a third");
  queue.drawn(2.2);
  check(queue.takes() && queue.waiting() == 1 && !queue.note(2.3), "until the first is drawn");
  check(queue.note(2.35) == "what=gpu late=0.25" && !queue.note(2.4), "one that isn't drawn in a quarter of a second, by its own time, is told of once");
  queue.give(2.5);
  queue.drawn(2.6);
  check(queue.note(2.6) == "what=gpu took=0.50" && !queue.note(2.6), "and how long it took, once");
  queue.drawn(2.7);
  check(queue.takes() && !queue.note(9), "one drawn in time isn't");
}

void check_side_thread() {
  /// Work that never answers keeps nobody waiting longer than they said, and is told of once, and again once it is done
  using clock = std::chrono::steady_clock;
  auto const since{[](clock::time_point const from){return std::chrono::duration<double>(clock::now() - from).count();}};
  double constexpr plenty{20};                                                 // For a machine that is busy with other tests.
  std::vector<int> order;
  auto side{std::make_unique<android::side_thread>("screen")};
  check(side->done() && side->wait(0) && !side->late() && !side->note(), "nothing given, nothing to wait for");
  auto const here{std::this_thread::get_id()};
  bool elsewhere{false};
  for(int each{0}; each < 100; ++each) side->give(plenty, [&, each]{
    order.push_back(each);
    elsewhere = std::this_thread::get_id() != here;
  });
  check(side->wait(plenty) && order.size() == 100 && std::ranges::is_sorted(order) && elsewhere, "work is done in order, on another thread");
  check(!side->note(), "work done in time is nothing to tell");

  std::promise<void> stuck;
  auto const owned{std::make_shared<int>(1)};
  side->give(0.05, [until = stuck.get_future().share(), owned]{until.wait();});
  auto const began{clock::now()};
  check(!side->wait(0.2) && !side->done(), "a wait runs out");
  check(since(began) >= 0.15 && since(began) < plenty, "when it said it would");
  check(side->late(), "and the work is late");
  check(side->note() == "what=screen late=0.05" && !side->note(), "which is told once");
  side->give(plenty, [&]{order.push_back(100);});
  check(order.size() == 100, "what is given after it waits its turn");
  stuck.set_value();
  check(side->wait(plenty) && order.size() == 101 && !side->late(), "until the work is done");
  check(owned.use_count() == 1, "and what it owned is let go of");
  auto const took{side->note()};
  check(took && took->starts_with("what=screen took=") && std::stod(took->substr(17)) >= 0.1 && !side->note(), "how long it took is told once");
  side->give(0, []{std::this_thread::sleep_for(std::chrono::milliseconds{2});});
  check(side->wait(plenty), "late work that nobody waited for");
  check(side->note().value_or("").starts_with("what=screen took="), "is told of too");
  std::promise<void> again;
  side->give(0, [until = again.get_future().share()]{until.wait();});
  check(!side->wait(0.01) && side->note() == "what=screen late=0.00", "as is the next that is late");
  again.set_value();
  check(side->wait(plenty) && side->note().value_or("").starts_with("what=screen took="), "each by itself");

  // It goes while its work is stuck, and waits for none of it.
  std::promise<void> outlived;
  std::promise<void> last;
  auto finished{last.get_future()};
  side->give(plenty, [until = outlived.get_future().share()]{until.wait();});
  side->give(plenty, [&]{last.set_value();});
  side.reset();
  check(finished.wait_for(std::chrono::seconds{0}) == std::future_status::timeout, "one that is gone has work left");
  outlived.set_value();
  check(finished.wait_for(std::chrono::duration<double>{plenty}) == std::future_status::ready, "which is still done");
}

} // anonymous namespace

int main() {
  check_keys();
  check_gamepad();
  check_drawing();
  check_walking_drawing();
  check_frame_queue();
  check_scene_gate();
  check_side_thread();
  check_game_thread();
  check_pad_record();
  check_line_buffer();
  if(failures != 0) {
    std::cerr << failures << " checks of the Android app's parts failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "The Android app's parts passed\n";
  return EXIT_SUCCESS;
}
