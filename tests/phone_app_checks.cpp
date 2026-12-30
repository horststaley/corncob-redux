#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include "game/campaign.h"
#include "metal/chip_watch.h"
#include "platform/audio_output.h"
#include "platform/key_codes.h"
#include "port_renderer.h"
#include "ports/ios/src/made_up_tilt.h"
#include "ports/ios/src/phone_app.h"

namespace {

int sounding{0};                                                               // How many sound devices are open.

} // anonymous namespace

// In place of a sound device, which a computer that tests may not have: one that is only counted, and plays nothing.
struct corncob::platform::audio_output::implementation {
  implementation() {++sounding;}
  ~implementation() {--sounding;}
};
corncob::platform::audio_output::audio_output(pcm_callback, void *) : state{std::make_unique<implementation>()} {}
corncob::platform::audio_output::~audio_output() = default;

namespace {

namespace game = corncob::game;
namespace ios = corncob::ios;
namespace keys = corncob::platform::key;
using corncob::platform::key_action;
using game::control_id;
using ios::menu_place;
using ios::pad_button;
using ios::pad_context;

unsigned int failures{0};

void check(bool const passed, std::string_view const what) {
  if(passed) return;
  std::cerr << "FAILED: " << what << '\n';
  ++failures;
}

// A phone made up: a clock that only frames move, and what the app asked of it.
class made_up_phone final : public ios::phone_system {
public:
  double now{100};
  double asleep{0};                                                            // Seconds the device has slept.
  ios::phone_screen part{
    .width{844},
    .height{390},
    .clear{47, 0, 750, 369},
    .reach{55, 6, 734, 357},
    .scale{2},
    .tilt{.orientation{TILT_LANDSCAPE_RIGHT}, .settled{true}, .quarters{0}, .width{780}, .height{1688}},
  };
  std::optional<ios::motion_sample> held;
  std::optional<ios::controller_state> sticks;
  bool shows{true};                                                            // Whether a frame can be shown,
  bool breaks{false};                                                          // or showing it fails the game.
  corncob::metal::chip_watch *stuck{nullptr};                                  // Of a graphics chip that a frame waits for in vain.
  unsigned int asked{0};                                                       // How many frames were given to show.
  std::vector<double> stalls;                                                  // The seconds the chip was to be stalled for, each time,
  double stalled_until{0};                                                     // and when the last of them ends.
  std::vector<int> queues;                                                     // The graphics set up again, a queue each,
  bool renews{true};                                                           // where they can be,
  double renewing{0};                                                          // which takes so many seconds.
  std::map<std::string, double, std::less<>> settings;
  std::map<std::string, bool, std::less<>> flags;
  std::vector<std::string> announced;
  bool keyboard{false};
  std::optional<std::string> stopped_for;
  std::optional<int> left;
  // The frame last given to show, and where.
  ios::shown_frame frame;
  ios::frame_area area{};
  unsigned int presented{0};

  double time() override {return now;}
  double long_time() override {return now + asleep;}
  ios::phone_screen screen() override {return part;}
  std::optional<ios::motion_sample> motion() override {return held;}
  bool measures_tilt() override {return true;}
  std::optional<ios::controller_state> gamepad() override {return sticks;}
  bool present(ios::shown_frame const &shown, ios::frame_area const &where) override {
    ++asked;
    if(stuck) {
      stuck->ran_out("screen", 3, long_time());
      return false;
    }
    if(breaks) throw std::runtime_error{"the picture could not be made: a test"};
    frame = shown;
    area = where;
    if(shows) ++presented;
    return shows;
  }
  void draw_pad() override {}
  void announce(std::string const &words, double) override {announced.push_back(words);}
  bool typing() override {return keyboard;}
  void show_keyboard(bool const shown) override {keyboard = shown;}
  std::optional<double> setting(std::string_view const name) override {
    auto const found{settings.find(name)};
    return found == settings.end() ? std::nullopt : std::optional{found->second};
  }
  void keep(std::string_view const name, double const value) override {settings[std::string{name}] = value;}
  std::optional<bool> flag(std::string_view const name) override {
    auto const found{flags.find(name)};
    return found == flags.end() ? std::nullopt : std::optional{found->second};
  }
  void keep_flag(std::string_view const name, bool const on) override {flags[std::string{name}] = on;}
  void describe(ios::telemetry::recorder &session) override {session.line("device", "model=made_up");}
  void describe_state(ios::telemetry::recorder &session) override {session.line("power", "level=made_up");}
  bool write_still(corncob::render::framebuffer const &still, std::filesystem::path const &file) override {
    std::ofstream{file} << still.width << 'x' << still.height;
    return true;
  }
  void stall_gpu(double const seconds) override {
    stalls.push_back(seconds);
    stalled_until = now + seconds;
  }
  void *renew_graphics() override {
    queues.push_back(0);
    now += renewing;
    return renews ? static_cast<void *>(this) : nullptr;
  }
  void stopped(std::string const &reason) override {stopped_for = reason;}
  void leave(int const status) override {left = status;}
};

// The app on that phone, with a folder of its own.
struct running {
  std::filesystem::path folder;
  made_up_phone phone;
  ios::pad pad;
  corncob::metal::chip_watch chip;
  std::optional<ios::phone_app> app;

  running(std::filesystem::path const &within, std::string const &name, std::vector<std::string> arguments, bool const quick = true, bool const sound = false) : folder{within / name} {
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    if(std::ranges::find(arguments, std::string{"--renderer=gpu"}) == arguments.end()) arguments.emplace_back("--renderer=cpu");
    arguments.emplace_back("--save-dir=" + (folder / "saves").string());
    if(!sound) arguments.insert(arguments.end(), {"--no-sound", "--no-music"});
    if(quick) arguments.emplace_back("--resolution=320x200");                  // Rather than as sharp as the screen.
    app.emplace(phone, pad, ios::parse_launch_options(arguments), folder, nullptr, nullptr, &chip);
    pad.resize(phone.part.width, phone.part.height, phone.part.reach, phone.now);
    app->resized();
    app->start();
  }

  void step() {
    phone.now += 1.0 / 60.0;
    app->refresh(phone.now, 1.0 / 60.0);
  }
  void steps(int const count) {
    for(int each{0}; each < count; ++each) step();
  }
  // Until it is so, for some seconds at most: whether it came to be.
  bool until(auto const &so, double const seconds = 20) {
    for(double const end{phone.now + seconds}; phone.now < end;) {
      step();
      if(so()) return true;
    }
    return false;
  }
  bool flying() const {return phone.frame.flying;}
  bool walking() const {return phone.frame.flying && phone.frame.walking;}

  ios::pad_key const *find(ios::pad_tap const which) const {
    auto const found{std::ranges::find(pad.keys(), which, &ios::pad_key::id)};
    return found == pad.keys().end() ? nullptr : &*found;
  }
  void down(ios::pad::finger_id const which, ios::pad_tap const on) {
    auto const *const key{find(on)};
    check(key != nullptr, std::format("{} is laid out", ios::pad_name(on)));
    if(key) pad.touch(which, key->frame.left + key->frame.width / 2, key->frame.top + key->frame.height / 2, phone.now, phone.now);
  }
  void tap(ios::pad_tap const on) {
    auto const *const key{find(on)};
    check(key != nullptr, std::format("{} is laid out to tap", ios::pad_name(on)));
    if(!key) return;
    double const x{key->frame.left + key->frame.width / 2};
    double const y{key->frame.top + key->frame.height / 2};
    pad.touch(9, x, y, phone.now, phone.now);
    step();
    if(pad.lift(9, x, y, phone.now, phone.now)) pad.toggle_more(phone.now);
    step();
  }
  // Taps the page shown, down its middle, until it is so: whether it came to be.
  bool tap_until(auto const &so) {
    // Where the frame is on the screen, in points.
    auto const &[left, top, width, height]{phone.area};
    double const scale{phone.part.scale};
    for(double down{top}; down < top + height; down += 14) {
      double const x{(left + width / 2) / scale};
      app->touch(5, x, down / scale, phone.now);
      step();
      app->lift(5, x, down / scale, phone.now);
      steps(3);
      if(so()) return true;
    }
    return false;
  }
  // How often the sessions' lines so far have this.
  unsigned int count(std::string_view const what) {
    std::string const text{session_text()};
    unsigned int found{0};
    for(auto at{text.find(what)}; at != std::string::npos; at = text.find(what, at + 1)) ++found;
    return found;
  }
  // The sessions' lines so far.
  std::string session_text() {
    if(app && app->session()) app->session()->flush();
    std::string text;
    for(auto const &each : ios::telemetry::sessions(folder / "telemetry")) {
      std::ifstream in{each.file};
      text += std::string{std::istreambuf_iterator<char>{in}, {}};
    }
    return text;
  }
};

std::vector<std::string> const aloft{"--theatre=white_sands", "--skip-intro", "--simulate-tilt=0,40"};
std::vector<std::string> const parked{"--theatre=white_sands", "--skip-intro", "--parked"};

// How the device is held: the screen turned clockwise by roll and tilted back from upright by back, in degrees.
ios::motion_sample held_at(double const roll, double const back, double const when) {
  return {ios::held_at(roll, back), when, {}};
}

void check_placement() {
  /// The frame as large as fits, in the middle, in whole pixels; and a page that fills the screen on all of it
  auto const wide{ios::place_frame({10, 0, 1000, 500}, {320, 200})};
  check(wide && wide->width == 800 && wide->height == 500 && wide->left == 110 && wide->top == 0, "a frame is centred");
  auto const tall{ios::place_frame({0, 0, 400, 1000}, {320, 200})};
  check(tall && tall->width == 400 && tall->height == 250 && tall->top == 375, "and as wide as a tall screen lets it be");
  check(ios::place_frame({5, 6, 70, 80}, {320, 200}, true) == ios::frame_area{5, 6, 70, 80}, "a page that fills the screen does");
  check(!ios::place_frame({0, 0, 100, 100}, {0, 200}) && !ios::place_frame({0, 0, 100, 100}, {320, 0}, true), "a frame of no size has no place");
}

void check_leaving(std::filesystem::path const &within) {
  /// Nothing stays pressed when the app is left, and the flight waits in the menu, whatever is still held
  running run{within, "leaving", parked};
  check(run.until([&]{return run.flying() && !run.walking();}), "a parked flight starts");
  run.steps(30);
  auto const &places{run.pad.flying()};
  check(places.has_value(), "with its controls at the thumbs");
  if(!places) return;
  double const x{places->throttle.left + places->throttle.width / 2};
  run.pad.touch(1, x, places->idle, run.phone.now, run.phone.now);
  run.pad.move(1, x, places->idle - places->travel, run.phone.now, run.phone.now);
  run.down(2, {pad_button::control, control_id::gun});
  run.steps(20);
  auto const opened{run.phone.frame.readings.throttle};
  check(opened > ios::idle_throttle, "the throttle opens with its slider");
  check(run.pad.throttle_held() && run.pad.held_controls().test(static_cast<std::size_t>(control_id::gun)), "it and the guns are held");
  run.app->leave();
  check(!run.pad.throttle_held() && run.pad.held_controls().none(), "nothing is held once the app is left");
  run.step();
  check(!run.flying(), "the flight waits in the menu");
  // The fingers' ends, or their moves, may still come.
  run.pad.move(2, 1, 1, run.phone.now, run.phone.now);
  check(!run.pad.lift(1, 1, 1, run.phone.now, run.phone.now), "a late lift does nothing");
  run.app->press(keys::escape);
  check(run.until([&]{return run.flying();}, 2), "Escape goes on with it");
  run.steps(30);
  check(run.pad.held_controls().none() && run.phone.frame.readings.throttle >= opened, "as it was, with nothing held");
}

void check_back(std::filesystem::path const &within) {
  /// Escape, which the back gesture of a phone stands for, opens the menu from flight rather than ending the app
  running run{within, "back", aloft};
  check(run.until([&]{return run.flying();}), "a flight starts aloft");
  run.app->press(keys::escape);
  run.steps(2);
  check(!run.flying() && run.app->runs() && !run.phone.left, "Escape opens the menu");
  check(run.find({pad_button::accept}) != nullptr, "with its buttons");
  run.tap({pad_button::back});
  check(run.until([&]{return run.flying();}, 2), "whose BACK goes on with the flight");
}

void check_keyboards(std::filesystem::path const &within) {
  /// Keys act once, by one way or the other, and a release goes the way its press went
  running run{within, "keyboards", parked};
  check(run.until([&]{return run.flying();}), "a flight starts");
  check(!run.app->key(keys::enter, key_action::press, 0, U'\r', true), "the on-screen keyboard takes Return");
  check(!run.app->key(keys::enter, key_action::release, 0, U'\r', false), "and its release, though it is put away by then");
  check(!run.app->key(keys::letter_a, key_action::press, 0, U'a', true), "and a letter");
  check(run.app->key(keys::letter_a, key_action::press, 0, U'a', false), "whose repeat is the game's once it is away");
  check(run.app->key(keys::letter_a, key_action::release, 0, U'a', false), "and the release with it");
  check(!run.app->key(keys::letter_a, key_action::repeat, 0, U'a', true), "a repeat is the keyboard's as its press was");
  check(!run.app->key(keys::letter_a, key_action::release, 0, U'a', false), "with its release");
  check(run.app->key(keys::escape, key_action::press, 0, 0, true), "but a key that types nothing is the game's");
  run.app->key(keys::escape, key_action::release, 0, 0, true);
  check(!run.app->key(keys::unbound, key_action::press, 0, 0, false), "a key the game doesn't know is not");
  run.steps(2);
  check(!run.flying(), "Escape opened the menu");
}

void check_menus(std::filesystem::path const &within) {
  /// A finger on the menu: a tap chooses, a second finger is let be, and one the screen changes under chooses nothing
  running run{within, "menus", {"--skip-intro"}};
  check(run.until([&]{return run.phone.presented > 5 && !run.flying();}), "the main menu shows");
  check(run.phone.frame.settings, "with its settings");
  auto const &screen{run.phone.part};
  auto const placed{[&]{
    // A page that fills the screen is on all of it, and any other clear of the menus' buttons.
    auto const menu{ios::lay_out_menus(screen.reach).menu};
    auto const &at{run.phone.area};
    if(run.phone.frame.fills) return at == ios::frame_area{0, 0, screen.width * screen.scale, screen.height * screen.scale};
    return at == ios::frame_area{menu.left * screen.scale, menu.top * screen.scale, menu.width * screen.scale, menu.height * screen.scale};
  }};
  check(placed(), "in its place");
  auto const page{[&]{return std::tuple{run.phone.frame.settings, run.flying(), run.phone.frame.menu_text, run.phone.frame.back};}};
  auto const was{page()};
  auto const clear{screen.reach};
  auto const whole{screen.width};
  // Folded or unfolded under the finger.
  auto const &[left, top, width, height]{run.phone.area};
  bool chosen{false};
  for(double down{top}; down < top + height; down += 14) {
    double const x{(left + width / 2) / screen.scale};
    run.app->touch(5, x, down / screen.scale, run.phone.now);
    run.step();
    run.phone.part.reach = {60, 6, 700, 357};
    run.phone.part.width = 880;
    run.app->lift(5, x, down / screen.scale, run.phone.now);
    run.phone.part.reach = clear;
    run.phone.part.width = whole;
    run.steps(3);
    chosen = chosen || page() != was;
  }
  check(!chosen, "a finger that the screen changes under chooses nothing");
  // A page that the screen never showed can't be tapped.
  run.phone.shows = false;
  run.step();
  check(!run.tap_until([&]{return page() != was;}), "nor does a tap on a page never shown");
  run.phone.shows = true;
  run.steps(2);
  // The first finger's end acts, not the second's.
  double const x{(left + width / 2) / screen.scale};
  run.app->touch(5, 1, 1, run.phone.now);
  for(double down{top}; down < top + height; down += 14) {
    run.app->touch(6, x, down / screen.scale, run.phone.now);
    run.app->lift(6, x, down / screen.scale, run.phone.now);
    run.step();
    chosen = chosen || page() != was;
  }
  run.app->cancel(5);
  check(!chosen, "nor does a second finger");
  check(run.tap_until([&]{return page() != was;}), "a tap on the menu chooses");
  check(run.session_text().contains("touch control=item"), "and is recorded");
  check(run.flying() || placed(), "and the next page is in its place");
}

void check_typing(std::filesystem::path const &within) {
  /// A pilot's name, typed on the on-screen keyboard and then on a hardware one
  running run{within, "typing", {"--skip-intro"}};
  check(run.until([&]{return run.phone.frame.settings;}), "the main menu shows");
  // The main menu's third choice is the pilots, whose first makes a new one.
  auto const letter{[&](int const code, char32_t const typed){
    run.app->key(code, key_action::press, 0, typed, false);
    run.app->key(code, key_action::release, 0, typed, false);
    run.steps(3);
  }};
  for(pad_button const each : {pad_button::down, pad_button::down, pad_button::accept, pad_button::accept}) run.tap({each});
  bool const asked{run.app->wants_capitals()};
  check(asked, "a page asks for a name");
  if(!asked) return;
  run.tap({pad_button::keyboard});
  check(run.phone.keyboard, "ABC puts the keyboard up");
  run.tap({pad_button::keyboard});
  check(!run.phone.keyboard, "and away");
  run.tap({pad_button::keyboard});
  for(char32_t const letter : std::u32string_view{U"ZEDX"}) run.app->type(letter);
  run.app->press(keys::backspace);
  letter(keys::letter_a + 1, U'B');
  run.app->type(U'\n');
  run.steps(5);
  check(!run.app->wants_capitals(), "a new line ends the name");
  check(!run.phone.keyboard, "and puts the keyboard away");
  run.tap({pad_button::accept});                                               // Activated.
  game::campaign_store const saved{run.folder / "saves"};
  check(saved.pilots().size() == 1 && saved.pilots().front().name() == "ZEDB", "and the pilot is saved with it");
}

void check_hands(std::filesystem::path const &within) {
  /// The sliders and a controller reach the aircraft, and the picture is in its place
  running run{within, "hands", parked};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.steps(5);
  auto const &screen{run.phone.part};
  check(run.phone.area == ios::frame_area{screen.clear.left * 2, screen.clear.top * 2, screen.clear.width * 2, screen.clear.height * 2}, "in the clear part of the screen");
  auto const &places{run.pad.flying()};
  check(places.has_value() && run.phone.frame.gauges.has_value(), "with its controls and its gauges");
  if(!places || !run.phone.frame.gauges) return;
  auto const drawn{ios::place_frame(run.phone.area, run.phone.frame.size)};
  double const pixels{drawn->width / run.phone.frame.size.width};
  double const gauges_top{(drawn->top + run.phone.frame.gauges->top * pixels) / 2};
  double const gauges_left{(drawn->left + run.phone.frame.gauges->left * pixels) / 2};
  double const gauges_right{gauges_left + run.phone.frame.gauges->width * pixels / 2};
  auto const clear_of_gauges{[&](menu_place const &at){
    return at.top + at.height <= gauges_top + 0.01 || at.left + at.width <= gauges_left + 0.01 || at.left >= gauges_right - 0.01;
  }};
  check(clear_of_gauges(places->throttle) && clear_of_gauges(places->rudder) && clear_of_gauges(places->guns), "the controls are off the gauges");
  double const x{places->throttle.left + places->throttle.width / 2};
  run.pad.touch(1, x, places->idle, run.phone.now, run.phone.now);
  run.pad.move(1, x, places->idle + 200, run.phone.now, run.phone.now);
  auto const &rudder{places->rudder};
  run.pad.touch(2, rudder.left + rudder.width / 2, rudder.top + 5, run.phone.now, run.phone.now);
  run.pad.move(2, rudder.left + rudder.width, rudder.top + 5, run.phone.now, run.phone.now);
  run.steps(130);
  auto const text{run.session_text()};
  check(text.contains(" brakes=1 rudder=-"), "the brakes hold and the rudder is over");
  run.app->leave();
  run.steps(2);
  check(run.session_text().contains("frames n="), "the frames are counted");
  run.app->press(keys::escape);
  run.steps(5);
  check(run.flying(), "the flight goes on");
  ios::controller_state now;
  now.stick_x = 0.5F;
  run.phone.sticks = now;
  run.steps(70);
  check(run.session_text().contains("stick source=controller x=0.500"), "a controller's stick flies");
  bool const outside{run.phone.frame.chasing};
  now.y = true;
  run.phone.sticks = now;
  run.steps(3);
  check(run.phone.frame.chasing != outside, "its Y changes the view, once");
  now.y = false;
  now.menu = true;
  run.phone.sticks = now;
  run.steps(3);
  check(!run.flying(), "and its Menu opens the menu");
}

void check_guns(std::filesystem::path const &within) {
  /// A button held is held in the game, until its finger lifts
  running run{within, "guns", aloft};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.steps(60);
  auto const before{run.phone.frame.readings.rounds};
  check(before.has_value(), "the guns' rounds are counted");
  run.steps(30);
  check(run.phone.frame.readings.rounds == before, "and stay while nothing fires");
  run.down(1, {pad_button::control, control_id::gun});
  run.steps(60);
  check(run.phone.frame.readings.rounds < before, "the guns fire while their button is held");
  check(run.pad.ready(control_id::gun) == run.phone.frame.readings.rounds, "and the pad shows how many are left");
}

void check_sharpness(std::filesystem::path const &within) {
  /// The view is as sharp as the clear part of the screen, but at most 1920 across
  running run{within, "sharpness", parked, false};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.steps(2);
  check(run.phone.frame.size.width == 1500 && run.phone.frame.size.height == 738, "as many pixels as the screen's");
  run.phone.part.scale = 3;
  run.app->resized();
  run.steps(2);
  check(run.phone.frame.size.width == 1920 && run.phone.frame.size.height == 944, "and no more than 1920 across");
}

void check_absence(std::filesystem::path const &within) {
  /// A long absence takes the tilt's centre anew, even if the flight goes on before a frame shows the menu
  running run{within, "absence", {"--theatre=white_sands", "--skip-intro"}};
  auto const hold{[&](double const back, int const frames){
    for(int each{0}; each < frames; ++each) {
      run.phone.held = held_at(0, back, run.phone.now + run.phone.asleep);
      run.step();
    }
  }};
  hold(40, 5);
  check(run.walking(), "free flight starts on foot");
  // The first radio message put away.
  hold(40, 120);
  if(!run.flying()) run.app->press(keys::enter);
  hold(40, 30);
  run.app->leave();
  run.app->press(keys::escape);
  hold(40, 5);
  check(run.walking() && !run.session_text().contains("cause=long_pause"), "a short absence keeps the centre");
  run.app->leave();
  run.phone.asleep += 120;
  run.app->press(keys::escape);
  hold(60, 5);
  check(run.session_text().contains("cause=long_pause"), "a long one doesn't");
  run.tap({pad_button::recentre});
  hold(60, 5);
  check(run.session_text().contains("cause=level"), "and LEVEL takes it when tapped");
}

void check_tilt(std::filesystem::path const &within) {
  /// Turned clockwise the aircraft rolls right, measured from how the phone was held; a measure that says nothing is none
  double constexpr nothing{std::numeric_limits<double>::quiet_NaN()};
  running run{within, "tilt", {"--theatre=white_sands", "--skip-intro"}};
  run.phone.held = held_at(0, 40, run.phone.now);
  check(run.until([&]{
    run.phone.held = held_at(0, 40, run.phone.now);
    return run.walking();
  }), "free flight starts on foot");
  run.steps(30);
  for(auto const &bad : {tilt_vec3{0, 0, 0}, tilt_vec3{nothing, 0, 0}, tilt_vec3{0, std::numeric_limits<double>::infinity(), 0}}) {
    run.phone.held = ios::motion_sample{bad, run.phone.now, {}};
    run.step();
  }
  run.phone.held = held_at(0, 40, nothing);
  run.steps(3);
  check(run.app->runs(), "measures that say nothing do no harm");
  run.phone.held.reset();
  run.steps(3);
  check(run.app->runs(), "nor does none");
}

void check_settings(std::filesystem::path const &within) {
  /// The menus' buttons that change a setting keep it, and the next run has it
  running run{within, "settings", {"--skip-intro"}};
  check(run.until([&]{return run.phone.frame.settings;}), "the main menu shows");
  run.steps(90);
  check(run.find({pad_button::sensitivity}) && run.find({pad_button::sensitivity})->label == "TILT x1", "the tilt starts at 1");
  run.tap({pad_button::sensitivity});
  check(run.phone.settings.contains("tiltSensitivityChosen") && run.phone.announced.size() == 1, "a tap changes the tilt, keeps it and says so");
  check(run.find({pad_button::telemetry}) && run.find({pad_button::telemetry})->label == "LOG ON" && run.app->session(), "sessions are recorded");
  run.tap({pad_button::telemetry});
  check(!run.app->session() && !run.app->logs() && !run.phone.flags.at("telemetry"), "until LOG is tapped");
  check(run.find({pad_button::telemetry})->label == "LOG OFF", "which says so");
  check(!run.find({pad_button::sending}), "there is no SEND where nothing can be sent");
  run.tap({pad_button::telemetry});
  check(run.app->session() && run.phone.flags.at("telemetry"), "and again from the next tap");
}

void check_session(std::filesystem::path const &within) {
  /// The record: a play's parts by name, and what the fingers did
  running run{within, "session", parked};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.steps(10);
  run.down(1, {pad_button::control, control_id::gun});
  run.steps(10);
  run.app->leave();
  run.app->part();
  check(!run.app->session() && run.app->logs(), "a long absence closes the session");
  run.app->rejoin();
  check(run.app->session() != nullptr, "and the return starts the play's next");
  run.app->rejoin();
  run.steps(5);
  run.app.reset();
  auto const text{run.session_text()};
  check(text.contains("touch control=gun held=0.1"), "a finger's hold is recorded");
  check(text.contains("left part=1\n"), "and that the play was left");
  check(text.contains(" part=1\n") && text.contains(" part=2\n") && !text.contains(" part=3\n"), "with the parts of the play");
  // A session begins as it always has.
  std::string kinds;
  std::istringstream lines{text};
  for(std::string line; std::getline(lines, line) && !line.contains(" context ");) {
    std::istringstream words{line};
    std::string at, kind;
    words >> at >> kind;
    if(kind != "frames" && kind != "slow") kinds += kind + ' ';
  }
  check(kinds.starts_with("session play device controls setting power "), "and what the system knows, on each side of the app's controls: " + kinds);
}

void check_frames(std::filesystem::path const &within) {
  /// A frame that can't be shown is no frame, and one that fails the game stops it, saying why
  running run{within, "frames", aloft};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.phone.shows = false;
  auto const presented{run.phone.presented};
  run.steps(10);
  check(run.app->runs() && run.phone.presented == presented, "frames that can't be shown do no harm");
  run.phone.shows = true;
  run.steps(10);
  check(run.phone.presented == presented + 10, "and the next are");
  run.phone.breaks = true;
  run.step();
  check(!run.app->runs() && run.phone.stopped_for == "the picture could not be made: a test", "a failure stops the game, and says why");
  // Whatever comes then does nothing.
  run.steps(2);
  run.app->press(keys::escape);
  run.app->type(U'A');
  run.app->touch(1, 100, 100, run.phone.now);
  run.app->move(1, 100, 100);
  run.app->lift(1, 100, 100, run.phone.now);
  run.app->hold_sound(true);
  run.app->leave();
  run.app->resized();
  run.app->rejoin();
  check(!run.app->session(), "and its session has ended");
  check(run.session_text().contains("stopped reason=the picture could not be made\n") || run.session_text().contains("stopped reason=the_picture"), "with the reason in it");
}

void check_chip(std::filesystem::path const &within) {
  /// While the graphics chip is behind, the game's time stands still, and the session says so at once
  std::vector<std::string> arguments{aloft};
  arguments.emplace_back("--stall-chip=6@2");
  running run{within, "chip", arguments};
  auto const count{[&](std::string_view const what){return run.count(what);}};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.steps(130);
  check(run.phone.stalls == std::vector{6.0}, "the chip is stalled as asked, once");
  auto const finished{run.chip.expect()};
  run.phone.stuck = &run.chip;
  run.step();
  run.phone.stuck = nullptr;
  check(count(" chip state=late wait=screen waited=3.000\n") == 1, "a wait that ran out is in the session before the next frame");
  auto const asked{run.phone.asked};
  auto const flown{count(" flight ")};
  run.steps(180);
  check(run.app->runs() && run.phone.asked == asked && count(" flight ") == flown, "nothing flies, nor is drawn, while the chip is behind");
  check(count(" chip ") == 1, "nor is more said of it");
  ++*finished;
  run.step();
  check(run.phone.asked == asked + 1 && count(" chip state=back after=") == 1, "the next frame after the chip's return is shown");
  run.steps(130);
  check(run.phone.asked == asked + 131 && count(" flight ") > flown, "and the flight goes on");
}

void check_stuck_chip(std::filesystem::path const &within) {
  /// A graphics chip that stays stuck has the graphics set up again, twice at most, the second time without the GPU renderer
  using ios::port_renderer;
  port_renderer::there = true;
  port_renderer::made = port_renderer::freed = 0;
  std::vector<std::string> arguments{aloft};
  arguments.insert(arguments.end(), {"--renderer=gpu", "--stall-chip=60@2"});
  {
    running run{within, "stuck", arguments};
    check(run.until([&]{return run.flying();}) && port_renderer::made == 1, "a flight starts, drawn by the GPU");
    check(run.until([&]{return !run.phone.stalls.empty();}), "the chip is stalled");
    // Each queue the chip is given gets stuck, with work on it that never completes.
    auto const stick{[&]{
      static_cast<void>(run.chip.expect());
      run.phone.stuck = &run.chip;
      run.step();
      run.phone.stuck = nullptr;
    }};
    stick();
    run.step();
    run.phone.now += 600;
    run.steps(285);
    check(run.phone.queues.empty(), "time away counts for no more than a frame, and nothing is set up again before 5 seconds");
    auto const asked{run.phone.asked};
    auto const flown{run.count(" flight ")};
    run.steps(15);
    check(run.phone.queues.size() == 1 && run.count(" chip state=renewed times=1 processor=0\n") == 1, "after 5 seconds the graphics are set up again");
    check(port_renderer::made == 2 && port_renderer::last_queue == &run.phone && port_renderer::freed == 0, "with a GPU renderer on the new queue, the old one never freed");
    check(run.phone.asked > asked && run.phone.announced.empty(), "and the flight is shown again, with nothing to say");
    run.steps(130);
    check(run.count(" flight ") > flown, "and goes on");
    stick();
    run.steps(310);
    check(run.phone.queues.size() == 2 && run.count(" chip state=renewed times=2 processor=1\n") == 1, "stuck again, they are set up again");
    check(port_renderer::made == 2 && port_renderer::freed == 0, "without a GPU renderer, the old one never freed");
    check(run.phone.announced.size() == 1, "which the screen says once");
    run.steps(130);
    check(run.count(" drawing=cpu") == 1 && run.count(" renderer=cpu ") == 0, "the processor draws, the setting being as it was");
    auto const before{run.phone.asked};
    stick();
    run.steps(1200);
    check(run.app->runs() && run.phone.queues.size() == 2 && run.phone.asked == before + 1, "stuck a third time, the game waits, and sets nothing up");
  }
  check(port_renderer::freed == 0, "nor are the old ones freed as the game goes");
  {
    port_renderer::made = 0;
    running run{within, "unrenewed", arguments};
    check(run.until([&]{return run.flying();}), "a flight starts");
    run.phone.renews = false;
    auto const finished{run.chip.expect()};
    run.phone.stuck = &run.chip;
    run.step();
    run.phone.stuck = nullptr;
    run.steps(1200);
    check(run.phone.queues.size() == 2 && run.count(" chip state=not_renewed ") == 2, "graphics that can't be set up again are tried twice");
    auto const asked{run.phone.asked};
    ++*finished;
    run.steps(130);
    check(run.phone.asked == asked + 130 && port_renderer::made == 1 && port_renderer::freed == 0, "and the old ones go on once the chip is back");
    check(run.count(" drawing=cpu") == 0 && run.phone.announced.empty(), "the GPU drawing as before, with nothing to say");
  }
  {
    port_renderer::made = port_renderer::freed = 0;
    running run{within, "unmade", arguments};
    check(run.until([&]{return run.flying();}) && port_renderer::made == 1, "a flight starts");
    port_renderer::there = false;
    static_cast<void>(run.chip.expect());
    run.phone.stuck = &run.chip;
    run.step();
    run.phone.stuck = nullptr;
    run.steps(310);
    port_renderer::there = true;
    check(run.count(" chip state=renewed times=1 processor=1\n") == 1 && run.phone.announced.size() == 1, "with no new GPU renderer to be made, the session and the screen say that the processor draws");
    run.steps(130);
    check(run.count(" drawing=cpu") == 1 && port_renderer::made == 1 && port_renderer::freed == 0, "which it does");
  }
  {
    port_renderer::there = false;
    running run{within, "without", arguments};
    check(run.until([&]{return run.flying();}), "a flight starts without a GPU renderer");
    static_cast<void>(run.chip.expect());
    run.phone.stuck = &run.chip;
    run.step();
    run.phone.stuck = nullptr;
    run.steps(310);
    port_renderer::there = true;
    check(run.count(" chip state=renewed times=1 processor=1\n") == 1 && run.phone.announced.empty(), "set up again, the processor draws on, which is nothing new to the screen");
  }
  {
    running run{within, "stalled", arguments};
    // It begins late, after a slow frame.
    run.step();
    run.phone.now += 10;
    check(run.until([&]{return !run.phone.stalls.empty();}), "the chip is stalled");
    double const until{run.phone.stalled_until};
    run.phone.renewing = 2;
    static_cast<void>(run.chip.expect());
    run.phone.stuck = &run.chip;
    run.step();
    run.phone.stuck = nullptr;
    run.steps(310);
    check(run.phone.queues.size() == 1 && run.phone.stalls.size() == 2, "a stall not yet over goes on on the new queue");
    check(std::abs(run.phone.stalled_until - until) < 0.1, "to end when it was to, however long setting up took");
  }
  port_renderer::there = false;
}

void check_sound(std::filesystem::path const &within) {
  /// The sound's device is let go of for as long as the system has it held, and no longer
  {
    running run{within, "sound", aloft, true, true};
    check(run.until([&]{return run.flying();}) && sounding == 1, "a flight has its sound");
    run.app->hold_sound(true);
    check(sounding == 0, "held, it lets go of the device at once");
    run.steps(10);
    check(sounding == 0 && run.flying(), "and flies on without");
    run.app->hold_sound(false);
    run.steps(2);
    check(sounding == 1, "and then has it again");
  }
  check(sounding == 0, "a game that has gone leaves no sound");
}

void check_captures(std::filesystem::path const &within) {
  /// A still, after which the app leaves; and a run that ends before its still, which fails
  auto with{[](std::vector<std::string> all, std::vector<std::string> const &more){
    all.insert(all.end(), more.begin(), more.end());
    return all;
  }};
  running run{within, "capture", with(aloft, {"--capture=still.png", "--capture-at=1"})};
  check(run.until([&]{return run.phone.left.has_value();}, 5) && run.phone.left == EXIT_SUCCESS, "the app leaves once its still is made");
  check(std::filesystem::exists(run.folder / "still.png"), "which is written");
  running rooted{within, "rooted", with(aloft, {"--capture=/rooted.png", "--capture-at=1"})};
  check(rooted.until([&]{return rooted.phone.left.has_value();}, 5) && std::filesystem::exists(rooted.folder / "rooted.png"), "in the documents, whatever its path");
  running late{within, "late", with(aloft, {"--capture=still.png", "--capture-at=9", "--seconds=1"})};
  check(late.until([&]{return late.phone.left.has_value();}, 5) && late.phone.left == EXIT_FAILURE, "a run without its still fails");
}

// A screen each way up, and each way mounted on the device.
struct mounting {
  std::string_view name;
  tilt_orientation orientation;
  int quarters;
};
std::array<mounting, 4> constexpr mountings{{
  {"right", TILT_LANDSCAPE_RIGHT, 0},
  {"left", TILT_LANDSCAPE_LEFT, 0},
  {"turned", TILT_LANDSCAPE_RIGHT, 1},
  {"turned-over", TILT_LANDSCAPE_LEFT, 1},
}};

void check_walk(std::filesystem::path const &within, mounting const &screen) {
  /// The whole way from the device's measure to the pilot's turn: the made-up walking hand steps out of its aircraft, turns
  /// left and right, looks up and down and strafes by the pad's buttons
  running run{within, "walk-" + std::string{screen.name}, {"--theatre=white_sands", "--skip-intro", "--simulate-tilt=walk"}};
  run.phone.part.tilt.orientation = screen.orientation;
  run.phone.part.tilt.quarters = screen.quarters;
  // The game's own log has a line for each stretch that says whether it went as meant.
  std::ostringstream said;
  auto *const usual{std::cout.rdbuf(said.rdbuf())};
  run.steps(60 * 90);
  std::cout.rdbuf(usual);
  std::istringstream lines{said.str()};
  unsigned int meant{0};
  for(std::string line; std::getline(lines, line);) {
    if(!line.starts_with("walking hand, ")) continue;
    if(line.contains(": as meant")) ++meant;
    else std::cerr << line << '\n';
  }
  check(meant == 18, std::format("all 18 stretches of the walk go as meant, and not {}", meant));
}

} // anonymous namespace

int main(int const argc, char *const argv[]) {
  std::string_view const part{argc == 3 ? argv[2] : ""};
  auto const mounted{std::ranges::find(mountings, part, &mounting::name)};
  if(part != "app" && mounted == mountings.end()) {
    std::cerr << "Usage: " << argv[0] << " FOLDER app|right|left|turned|turned-over\n";
    return EXIT_FAILURE;
  }
  std::filesystem::path const within{argv[1]};
  if(part == "app") {
    check_placement();
    check_leaving(within);
    check_back(within);
    check_keyboards(within);
    check_menus(within);
    check_typing(within);
    check_hands(within);
    check_guns(within);
    check_sharpness(within);
    check_absence(within);
    check_tilt(within);
    check_settings(within);
    check_session(within);
    check_frames(within);
    check_chip(within);
    check_stuck_chip(within);
    check_sound(within);
    check_captures(within);
  } else {
    check_walk(within, *mounted);
  }
  if(failures != 0) {
    std::cerr << failures << " checks of the phones' app failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "The phones' app checks passed\n";
  return EXIT_SUCCESS;
}
