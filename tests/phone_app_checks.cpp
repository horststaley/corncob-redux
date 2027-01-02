#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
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
#include <regex>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include "game/campaign.h"
#include "graphics/chase_hud.h"
#include "metal/chip_watch.h"
#include "platform/audio_output.h"
#include "platform/key_codes.h"
#include "port_renderer.h"
#include "ports/android/src/fingers.h"
#include "ports/ios/src/flight_controls.h"
#include "ports/ios/src/made_up_tilt.h"
#include "ports/ios/src/phone_app.h"
#include "tests/no_renderer/port_renderer.h"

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
  corncob::metal::chip_watch *losing{nullptr};                                 // Of one whose pictures all end in an error,
  bool mends{false};                                                           // or do so no more.
  unsigned int asked{0};                                                       // How many frames were given to show.
  std::vector<double> stalls;                                                  // The seconds the chip was to be stalled for, each time,
  double stalled_until{0};                                                     // when the last of them ends,
  bool in_one_stall{false};                                                    // and whether it was asked for in one wait.
  std::vector<int> queues;                                                     // The graphics set up again, a queue each,
  bool renews{true};                                                           // where they can be,
  double renewing{0};                                                          // which takes so many seconds.
  std::map<std::string, double, std::less<>> settings;
  std::map<std::string, bool, std::less<>> flags;
  std::vector<std::string> announced;
  bool keyboard{false};                                                        // The on-screen one is up.
  bool keyboard_connected{false};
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
  bool hardware_keyboard() override {return keyboard_connected;}
  bool present(ios::shown_frame const &shown, ios::frame_area const &where) override {
    ++asked;
    if(stuck) {
      stuck->ran_out("screen", 3, long_time());
      return false;
    }
    if(losing) {
      auto const count{losing->expect()};
      bool const told{!losing->losing()};
      if(mends) *losing->lost_pictures() = 0;
      else ++*losing->lost_pictures();
      ++*count;
      frame = shown;
      area = where;
      return told;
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
  void stall_gpu(double const seconds, bool const in_one) override {
    in_one_stall = in_one;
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
  std::vector<std::string> given;

  running(std::filesystem::path const &within, std::string const &name, std::vector<std::string> arguments, bool const quick = true, bool const sound = false, bool const classic = false) : folder{within / name} {
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "saves");
    if(classic) std::ofstream{folder / "saves" / "redux.cfg"} << "classic_menus 1\n";
    if(std::ranges::find(arguments, std::string{"--renderer=gpu"}) == arguments.end()) arguments.emplace_back("--renderer=cpu");
    arguments.emplace_back("--save-dir=" + (folder / "saves").string());
    if(!sound) arguments.insert(arguments.end(), {"--no-sound", "--no-music"});
    if(quick) arguments.emplace_back("--resolution=320x200");                  // Rather than as sharp as the screen.
    given = std::move(arguments);
    launch();
  }

  // The app begun, or begun again.
  void launch() {
    app.reset();
    app.emplace(phone, pad, ios::parse_launch_options(given), folder, nullptr, nullptr, &chip);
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
  return {ios::held_at(roll, back), when};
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
  check(run.phone.frame.fills && !run.find({pad_button::accept}) && run.find({pad_button::sensitivity}), "with buttons of its own, and of the pad's only the settings'");
  run.steps(20);
  check(run.tap_until([&]{return run.flying();}), "whose first goes on with the flight");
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

void check_lost_keyboard(std::filesystem::path const &within) {
  /// A key held as its keyboard goes is let go of, as no release may come
  running run{within, "lost-keyboard", parked};
  run.phone.keyboard_connected = true;
  check(run.until([&]{return run.flying() && !run.walking();}), "a parked flight starts");
  auto const bindings{game::default_bindings()};
  auto const opens{std::ranges::find(bindings, control_id::throttle_up, &game::control_binding::id)};
  run.app->key(opens->key, key_action::press, 0, 0, false);
  auto const was{run.phone.frame.readings.throttle};
  // Not all the way, so that it could go on.
  check(run.until([&]{return run.phone.frame.readings.throttle > was;}, 2), "a key held opens the throttle");
  run.phone.keyboard_connected = false;
  run.steps(3);
  auto const gone{run.phone.frame.readings.throttle};
  check(gone < run.phone.frame.readings.most, "but not all the way at once");
  run.steps(60);
  check(run.phone.frame.readings.throttle == gone, "and no longer does once its keyboard has gone");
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

void check_controls_page(std::filesystem::path const &within) {
  /// The controls that the paused menu leads to are first those of whoever plays: a pilot on foot, or one in an aircraft
  for(bool const aboard : {false, true}) {
    auto arguments{parked};
    if(!aboard) std::erase(arguments, "--parked");
    running run{within, aboard ? "controls-aboard" : "controls-on-foot", arguments};
    check(run.until([&]{return run.flying() && run.walking() != aboard;}), "a flight starts, on foot or parked");
    run.steps(5);
    run.app->press(keys::escape);
    run.steps(2);
    run.app->type(U'c');
    run.steps(2);
    // The page as it opens, and with the tab of each letter chosen.
    auto drawn{[&]{
      std::vector<uint32_t> picture;
      for(auto const &pixel : run.phone.frame.pixels->pixels) picture.push_back(std::bit_cast<uint32_t>(pixel));
      return picture;
    }};
    auto chosen{[&](char32_t const tab){
      run.app->type(tab);
      run.steps(2);
      return drawn();
    }};
    check(!run.flying() && run.phone.frame.fills, "the paused menu leads to the controls");
    auto const opened{drawn()};
    auto const flying{chosen(U'f')};
    auto const walking{chosen(U'w')};
    check(flying != walking, "which have a tab in flight and one on foot");
    check(opened == (aboard ? flying : walking), aboard ? "and open in flight aboard an aircraft" : "and open on foot for one who walks");
  }
}

// A finger that taps what the app, run with --tell-taps, says there is: as iOS tells of it, or as Android does.
class finger {
private:
  running &run;
  std::optional<corncob::android::fingers> on_android;
  std::ostringstream told;
  std::unique_ptr<std::streambuf, void (*)(std::streambuf *)> const console{std::cout.rdbuf(told.rdbuf()), [](std::streambuf *const was){std::cout.rdbuf(was);}};

public:
  explicit finger(running &run, bool const android = false) : run{run} {
    if(android) on_android.emplace(run.pad, *run.app);
  }
  // The last line of what there is to tap.
  std::string line() const {
    std::string const text{told.str()};
    auto const last{text.rfind("to tap: ")};
    return last == std::string::npos ? std::string{} : text.substr(last, text.find('\n', last) - last);
  }
  // Where that is on the page named, if it is what shows.
  std::optional<std::pair<double, double>> place(std::string const &page, std::string const &target) const {
    std::string const all{line() + ";"};
    if(!all.starts_with("to tap: on " + page + " of 844x390 points")) return std::nullopt;
    if(target.empty()) return std::pair{0.0, 0.0};
    auto const at{all.find("; " + target + " ")};
    if(at == std::string::npos) return std::nullopt;
    std::istringstream numbers{all.substr(at + target.size() + 3)};
    std::pair<double, double> found;
    numbers >> found.first >> found.second;
    return found;
  }
  // Down for so many frames.
  void touch(std::pair<double, double> const &at, int const frames = 3) {
    auto const [x, y]{at};
    if(on_android) {
      on_android->down(0, x, y, run.phone.now, run.phone.now);
      run.steps(frames);
      on_android->lift(0, x, y, run.phone.now, run.phone.now);
      run.step();
      return;
    }
    bool const pads{run.pad.takes(x, y)};
    if(pads) run.pad.touch(9, x, y, run.phone.now, run.phone.now);
    else run.app->touch(9, x, y, run.phone.now);
    run.steps(frames);
    if(!pads) run.app->lift(9, x, y, run.phone.now);
    else if(run.pad.lift(9, x, y, run.phone.now, run.phone.now)) run.pad.toggle_more(run.phone.now);
    run.step();
  }
};

void check_typing(std::filesystem::path const &within) {
  /// A pilot's name, typed on the on-screen keyboard and then on a hardware one
  running run{within, "typing", {"--skip-intro", "--tell-taps"}};
  finger hand{run};
  check(run.until([&]{return run.phone.frame.settings;}), "the main menu shows");
  // The main menu's third choice is the pilots, whose first makes a new one.
  auto const letter{[&](int const code, char32_t const typed){
    run.app->key(code, key_action::press, 0, typed, false);
    run.app->key(code, key_action::release, 0, typed, false);
    run.steps(3);
  }};
  for(int const each : {keys::down, keys::down, keys::enter, keys::enter}) {
    run.app->press(each);
    run.steps(3);
  }
  bool const asked{run.app->wants_capitals()};
  check(asked, "a page asks for a name");
  if(!asked) return;
  check(run.phone.keyboard, "and puts the keyboard up");
  run.phone.keyboard = false;                                                  // As its own key puts it away.
  run.steps(20);
  check(!run.phone.keyboard, "which stays away once put away");
  auto const name{hand.place("pilot_name", "item any")};
  check(name.has_value(), "the name is there to tap");
  if(!name) return;
  hand.touch(*name);
  check(run.phone.keyboard, "until the name is tapped");
  for(char32_t const letter : std::u32string_view{U"ZEDX"}) run.app->type(letter);
  run.app->press(keys::backspace);
  letter(keys::letter_a + 1, U'B');
  run.app->type(U'\n');
  run.steps(5);
  check(!run.app->wants_capitals(), "a new line ends the name");
  check(!run.phone.keyboard, "and puts the keyboard away");
  run.steps(70);
  auto const activated{hand.place("pilot_activate", "item 0")};
  check(activated.has_value(), "and leads to whether the pilot is to fly");
  if(!activated) return;
  hand.touch(*activated);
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
  check(!run.session_text().contains("cause=level"), "LEVEL on foot takes the tilt's centre, which does nothing there");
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
    run.phone.held = ios::motion_sample{bad, run.phone.now};
    run.step();
  }
  run.phone.held = held_at(0, 40, nothing);
  run.steps(3);
  check(run.app->runs(), "measures that say nothing do no harm");
  run.phone.held.reset();
  run.steps(3);
  check(run.app->runs(), "nor does none");
}

// The value of a field in the last line of a kind in a session's text, or none.
std::string last_field(std::string const &text, std::string const &kind, std::string const &name) {
  std::string found;
  std::istringstream lines{text};
  std::regex const wanted{" " + kind + " (?:.* )?" + name + "=([^ ]*)"};
  for(std::string line; std::getline(lines, line);) {
    if(std::smatch field; std::regex_search(line, field, wanted)) found = field[1];
  }
  return found;
}

void check_on_foot(std::filesystem::path const &within) {
  /// On foot the thumb stick walks, a finger on the picture turns, FIRE's aims, and a hardware keyboard's arrows still turn, however
  /// the device is held, with the tilt on or off; the charge is planted, set off once from a way off, and not shown when there is none
  for(bool const tilting : {false, true}) {
    running run{within, tilting ? "on-foot-tilting" : "on-foot", parked};
    std::string const with{tilting ? ", tilt on" : ", tilt off"};
    if(!tilting) {
      run.phone.settings["tiltSensitivityChosen"] = 0;
      run.launch();
    }
    // Held level until the pilot is out, and then in any way, a little otherwise in every frame.
    bool out{false};
    auto steps{[&](int const count){
      for(int each{0}; each < count; ++each) {
        double const swung{out ? run.phone.now * 2 : 0};
        run.phone.held = held_at(80 * std::sin(swung), 40 + 50 * std::sin(swung / 3), run.phone.now);
        run.step();
      }
    }};
    auto heading{[&]{
      steps(125);                                                              // Until the next line.
      auto const said{last_field(run.session_text(), "pilot", "heading")};
      return said.empty() ? -1000.0 : std::stod(said);
    }};
    for(int wait{0}; wait != 600 && !run.flying(); ++wait) steps(1);
    // Past the radio's welcome, and out, which gives the pilot a charge.
    for(int wait{0}; wait != 30; ++wait) {
      steps(10);
      if(!run.flying()) run.app->press(keys::enter);
    }
    run.pad.show_more(true, run.phone.now);
    run.tap({pad_button::control, control_id::eject});
    steps(3);
    check(run.walking() && run.pad.stick_shown(), "stepping out doesn't bring the stick" + with);
    out = true;
    check(run.pad.hinted() == "Drag to look.", "the hint says what turns: " + std::string{run.pad.hinted()} + with);
    // Past the radio's welcome.
    for(int wait{0}; wait != 60; ++wait) {
      steps(10);
      if(!run.walking()) run.app->press(keys::enter);
    }
    check(run.walking() && run.phone.settings["walkingHints"] == 1 && !run.pad.hinted().empty(), "a radio message is another walk, or ends the hint" + with);
    // The tilt, as it swings from side to side and back and forth, turns nobody and looks nowhere.
    double const facing{heading()};
    check(heading() == facing && !run.session_text().contains(" walk source="), "the tilt turns the pilot, or is said to" + with);
    auto const so_far{run.session_text()};
    check(!so_far.substr(so_far.rfind(" to=walking")).contains(" stick "), "seconds on foot are told of as flown with a stick, or none" + with);
    // Across a quarter of the screen: 67.5 degrees.
    run.pad.touch(1, 400, 180, run.phone.now, run.phone.now);
    run.pad.move(1, 406, 180, run.phone.now, run.phone.now);
    run.pad.move(1, 406 + 211, 180, run.phone.now, run.phone.now);
    steps(1);
    check(run.phone.frame.dragged > 67 && run.phone.frame.dragged < 68, std::format("a drag of a quarter of the screen turns {:.1f}{}", run.phone.frame.dragged, with));
    check(run.pad.hinted().empty() && run.phone.settings["walkingHints"] == 5, "the hint isn't gone for good" + with);
    static_cast<void>(run.pad.lift(1, 617, 180, run.phone.now, run.phone.now));
    double const turned{std::remainder(heading() - facing, 360.0)};
    check(std::abs(turned - 67.5) < 0.6, std::format("a drag to the right turned the compass {:+.1f}{}", turned, with));
    auto const text{run.session_text()};
    check(last_field(text, "walk", "source") == "none", "a second that only a finger turned in has a source: " + last_field(text, "walk", "source") + with);
    check(text.contains("drag_turn=67.") && text.contains(" by=drag") && text.contains("slide control=drag left=0 right=68 up=0 down=0"), "the drag is recorded" + with);
    check(text.contains("hint walks=1 shown=1") && text.contains("hint walks=5 shown=0"), "so is the hint" + with);
    // Looking up and down alone turns nobody.
    run.pad.touch(1, 400, 180, run.phone.now, run.phone.now);
    run.pad.move(1, 400, 174, run.phone.now, run.phone.now);
    run.pad.move(1, 400, 142, run.phone.now, run.phone.now);
    steps(1);
    static_cast<void>(run.pad.lift(1, 400, 142, run.phone.now, run.phone.now));
    steps(70);
    check(run.session_text().contains(" drag_turn=0.0 drag_look=10.2 by=none"), "a finger that looked up is said to turn the pilot, or isn't recorded" + with);
    // LEVEL levels that view: from there a finger finds all the way down, and no more.
    run.tap({pad_button::recentre});
    steps(3);
    run.pad.touch(1, 400, 80, run.phone.now, run.phone.now);
    run.pad.move(1, 400, 86, run.phone.now, run.phone.now);
    run.pad.move(1, 400, 380, run.phone.now, run.phone.now);
    steps(1);
    check(std::abs(run.phone.frame.dragged - 87.89) < 0.1, std::format("after LEVEL a finger looks {:.2f} down{}", run.phone.frame.dragged, with));
    static_cast<void>(run.pad.lift(1, 400, 380, run.phone.now, run.phone.now));
    // Between two samples of the tilt too, or in a frame that has none, with what a finger drags as it is pressed kept, 6.4 up.
    // Pressed again as the next sample comes, it levels that as well.
    for(bool const measured : {true, false}) {
      for(bool const again : {false, true}) {
        run.tap({pad_button::recentre});
        steps(3);
        run.pad.touch(1, 400, 80, run.phone.now, run.phone.now);
        run.pad.move(1, 400, 74, run.phone.now, run.phone.now);
        run.pad.move(1, 400, 30, run.phone.now, run.phone.now);
        steps(1);
        static_cast<void>(run.pad.lift(1, 400, 30, run.phone.now, run.phone.now));
        auto const level{run.find({pad_button::recentre})->frame};
        auto press{[&]{run.down(9, {pad_button::recentre});}};
        auto lift{[&]{static_cast<void>(run.pad.lift(9, level.left + level.width / 2, level.top + level.height / 2, run.phone.now, run.phone.now));}};
        run.pad.touch(1, 400, 80, run.phone.now, run.phone.now);
        run.pad.move(1, 400, 74, run.phone.now, run.phone.now);
        press();
        steps(1);
        run.pad.move(1, 400, 54, run.phone.now, run.phone.now);
        lift();
        auto const last{run.phone.held};
        if(!measured) run.phone.held.reset();
        run.step();
        run.phone.held = last;
        if(again) {
          press();
          lift();
        }
        steps(3);
        run.pad.move(1, 400, 385, run.phone.now, run.phone.now);
        steps(1);
        check(std::abs(run.phone.frame.dragged - 87.89 - (again ? 0 : 6.4)) < 0.1, std::format("after LEVEL{} and 6.4 up at once{} a finger looks {:.2f} down{}", again ? " twice" : "",
                                                                                               measured ? "" : ", with no sample,", run.phone.frame.dragged, with));
        static_cast<void>(run.pad.lift(1, 400, 385, run.phone.now, run.phone.now));
      }
    }
    run.tap({pad_button::recentre});
    steps(3);
    // The arrow keys of a hardware keyboard.
    run.phone.keyboard_connected = true;
    double const by_keys{heading()};
    run.app->key(keys::right, key_action::press, 0, 0, false);
    steps(60);
    run.app->key(keys::right, key_action::release, 0, 0, false);
    double const keyed{std::remainder(heading() - by_keys, 360.0)};
    check(std::abs(keyed - 90) < 4, std::format("a second of the right arrow turned {:+.1f}{}", keyed, with));
    check(last_field(run.session_text(), "walk", "by") != "drag" && run.session_text().contains(" by=key"), "a key's turn is told as one" + with);
    // The charge: PLANT, away from it by the stick, and BOOM, which wasn't there before.
    ios::pad_tap constexpr plant{pad_button::control, control_id::charge};
    ios::pad_tap constexpr boom{pad_button::control, control_id::detonate};
    check(run.find(plant) && !run.find(boom) && !run.find({pad_button::control, control_id::drop_through}), "BOOM or DROP shows with nothing to do" + with);
    check(run.pad.ready(control_id::charge) == 1u, "a charge isn't ready" + with);
    run.tap(plant);
    steps(3);
    check(run.pad.ready(control_id::charge) == 0u && run.find(plant) && run.find(boom), "a planted charge doesn't bring BOOM up" + with);
    auto const &ring{run.pad.walking()->stick};
    run.pad.touch(2, ring.left + ring.width / 2, ring.top + ring.height / 2, run.phone.now, run.phone.now);
    run.pad.move(2, ring.left + ring.width / 2, ring.top + 5, run.phone.now, run.phone.now);
    run.down(3, {pad_button::control, control_id::pistol});
    steps(60 * 12);
    check(run.walking() && run.pad.walked_by().push().forward && run.pad.holding({pad_button::control, control_id::pistol}), "it doesn't walk and fire on" + with);
    run.pad.move(3, 400, 180, run.phone.now, run.phone.now);
    steps(1);
    check(run.phone.frame.dragged > 20 && run.pad.walked_by().push().forward && run.pad.holding({pad_button::control, control_id::pistol}), "FIRE's finger doesn't aim as it fires" + with);
    static_cast<void>(run.pad.lift(2, 0, 0, run.phone.now, run.phone.now));
    run.pad.cancel(3, run.phone.now, run.phone.now);
    check(run.find(boom) != nullptr, "BOOM has gone before the charge" + with);
    run.tap(boom);
    steps(30);
    check(run.walking() && !run.find(boom), "a pilot who has walked away sets the charge off, and BOOM goes" + with);
  }
}

void check_level(std::filesystem::path const &within) {
  /// LEVEL levels a view that a finger dragged on this walk, and leaves any other, with the tilt on, off, or a controller connected
  enum class holds {tilt, off, controller};
  for(auto const by : {holds::tilt, holds::off, holds::controller}) {
    std::string const with{by == holds::tilt ? ", tilt on" : by == holds::off ? ", tilt off" : ", a controller connected"};
    running run{within, by == holds::tilt ? "level-tilt" : by == holds::off ? "level-off" : "level-controller", parked};
    run.phone.settings["tiltSensitivityChosen"] = by == holds::off ? 0 : 1;
    run.launch();
    if(by == holds::controller) run.phone.sticks.emplace();
    auto steps{[&](int const count){
      for(int each{0}; each < count; ++each) {
        run.phone.held = held_at(0, 40, run.phone.now);
        run.step();
      }
    }};
    auto step_out{[&]{
      // Past the radio's messages.
      for(int wait{0}; wait != 30; ++wait) {
        steps(10);
        if(!run.flying()) run.app->press(keys::enter);
      }
      run.pad.show_more(true, run.phone.now);
      run.tap({pad_button::control, control_id::eject});
      for(int wait{0}; wait != 45; ++wait) {
        steps(10);
        if(!run.flying()) run.app->press(keys::enter);
      }
      check(run.walking(), "EJECT steps out for LEVEL" + with);
    }};
    // A finger so many points down the picture, past its slack: how far it looked.
    auto drag{[&](double const down){
      run.pad.touch(1, 400, 120, run.phone.now, run.phone.now);
      run.pad.move(1, 400, 120 + std::copysign(6, down), run.phone.now, run.phone.now);
      run.pad.move(1, 400, 120 + std::copysign(6, down) + down, run.phone.now, run.phone.now);
      steps(1);
      static_cast<void>(run.pad.lift(1, 400, 120 + std::copysign(6, down) + down, run.phone.now, run.phone.now));
      return run.phone.frame.dragged;
    }};
    auto level{[&]{
      run.tap({pad_button::recentre});
      steps(3);
    }};
    // How high the view is, by how far down there is from it, which leaves it all the way down.
    auto height{[&]{return drag(220) + drag(220) - 87.89;}};
    auto look_up{[&]{
      run.app->key(keys::up, key_action::press, 0, 0, false);
      steps(30);
      run.app->key(keys::up, key_action::release, 0, 0, false);
      steps(3);
    }};
    step_out();
    look_up();
    level();
    double const by_key{height()};
    check(std::abs(by_key - 30) < 1.5, std::format("LEVEL left a view that a key raised by 30 at {:.2f}{}", by_key, with));
    // Nor is one that keys have at its limit the finger's for a drag that can take it no further.
    level();
    for(int each{0}; each != 5; ++each) look_up();
    check(drag(-60) == 0, "a finger looks past the limit" + with);
    level();
    double const highest{drag(220) + drag(220)};
    check(highest > 130, std::format("LEVEL left a view that keys had at its limit, and a finger pushed at, {:.2f} above the lowest{}", highest, with));
    drag(-60);
    level();
    double const by_finger{height()};
    check(std::abs(by_finger) < 0.1, std::format("LEVEL left a view that a finger raised at {:.2f}{}", by_finger, with));
    if(by != holds::off) continue;
    // The view left dragged, away from the aircraft, on whose left the pilot stands a little behind the wing, and back into it.
    drag(-60);
    auto walk{[&](double const right, double const down, int const longest){
      auto const &ring{run.pad.walking()->stick};
      double const x{ring.left + ring.width / 2};
      double const y{ring.top + ring.height / 2};
      run.pad.touch(2, x, y, run.phone.now, run.phone.now);
      run.pad.move(2, x + right * ring.width / 2, y + down * ring.width / 2, run.phone.now, run.phone.now);
      for(int step{0}; step != longest && !(run.flying() && !run.walking()); ++step) {
        steps(1);
        if(!run.flying()) run.app->press(keys::enter);
      }
      static_cast<void>(run.pad.lift(2, x, y, run.phone.now, run.phone.now));
    }};
    walk(-1, 0, 60 * 3);
    walk(0, -1, 25);
    walk(1, 0, 60 * 5);
    check(run.flying() && !run.walking(), "the pilot doesn't climb in again");
    step_out();
    look_up();
    level();
    double const next{height()};
    check(std::abs(next - 30) < 1.5, std::format("LEVEL left a view that a key raised by 30, on the walk after one with a finger, at {:.2f}", next));
  }
}

// How high the view is on foot, by how far down there is from it, which leaves it all the way down.
double view_height(running &run) {
  double looked{0};
  for(int each{0}; each != 2; ++each) {
    run.pad.touch(1, 400, 120, run.phone.now, run.phone.now);
    run.pad.move(1, 400, 126, run.phone.now, run.phone.now);
    run.pad.move(1, 400, 346, run.phone.now, run.phone.now);
    run.step();
    static_cast<void>(run.pad.lift(1, 400, 346, run.phone.now, run.phone.now));
    looked += run.phone.frame.dragged;
  }
  return looked - 87.89;
}

void check_held_anyhow(std::filesystem::path const &within) {
  /// Lying down on foot, flying on by REMOTE and back on foot: the stick stays in the middle from the first frame, and the view
  /// where it was; aboard again LEVEL is the tilt's. Out of an aircraft that the tilt flies nose up, the view is soon level
  running run{within, "held-anyhow", parked};
  double roll{0};
  double back{40};
  auto steps{[&](int const count){
    for(int each{0}; each < count; ++each) {
      run.phone.held = held_at(roll, back, run.phone.now);
      run.step();
      if(!run.flying()) run.app->press(keys::enter);
    }
  }};
  auto step_out{[&]{
    run.pad.show_more(true, run.phone.now);
    run.tap({pad_button::control, control_id::eject});
  }};
  auto remote{[&]{
    run.pad.show_more(true, run.phone.now);
    run.tap({pad_button::control, control_id::remote});
  }};
  steps(300);
  step_out();
  steps(300);
  check(run.walking() && run.phone.settings["walkingHints"] == 1, "EJECT steps out, which is a walk");
  for(auto const &[over, leant] : {std::pair{75.0, 20.0}, {-30.0, 5.0}, {0.0, -50.0}}) {
    roll = over;
    back = leant;
    steps(60);
    double const walks{run.phone.settings["walkingHints"]};
    remote();
    steps(200);
    auto const how{std::format(", held {} to the side and {} back", roll, back)};
    check(run.flying() && !run.walking(), "REMOTE doesn't fly the aircraft left" + how);
    auto const text{run.session_text()};
    auto const since{text.substr(text.rfind("cause=boarded"))};
    check(since.contains(" stick source=tilt x=0 y=0 ") && !std::regex_search(since, std::regex{" stick source=tilt x=(-?[1-9]|0 y=-?[1-9])"}), "REMOTE jolts the stick" + how);
    remote();
    steps(200);
    check(run.walking() && run.phone.settings["walkingHints"] == walks, "REMOTE doesn't end, or is another walk" + how);
    check(std::abs(view_height(run)) < 0.1, std::format("REMOTE moved the view{}", how));
    run.tap({pad_button::recentre});
    steps(3);
  }
  check(run.count("cause=boarded") == 3 && !run.session_text().contains("cause=level"), "the tilt isn't centred once for each time REMOTE begins");
  remote();
  steps(3);
  run.tap({pad_button::recentre});
  steps(3);
  check(run.session_text().contains("cause=level"), "flying by REMOTE, LEVEL doesn't centre the tilt");
  // Up into the air, the nose held up.
  run.given = {"--theatre=white_sands", "--skip-intro", "--simulate-tilt=0,15", "--renderer=cpu", "--no-sound", "--no-music", "--resolution=320x200", "--save-dir=" + (run.folder / "saves").string()};
  run.launch();
  steps(150);
  auto const nose{last_field(run.session_text(), "flight", "pitch")};
  check(!nose.empty() && std::stod(nose) < -10, "the tilt doesn't hold the nose up: " + nose);
  step_out();
  steps(60 * 6);                                                               // No longer tumbling, and not down yet.
  check(run.walking(), "the pilot isn't out of the aircraft");
  double const left_at{view_height(run)};
  check(std::abs(left_at) < 0.1, std::format("out of an aircraft flown nose up, the view is {:.2f} up", left_at));
}

void check_boarded_by_remote(std::filesystem::path const &within) {
  /// An aircraft flown by REMOTE to the pilot, who climbs in as it passes: the tilt flies on from the centre that REMOTE took, and
  /// the stick stays where the hand has it
  running run{within, "boarded-by-remote", parked};
  auto steps{[&](double const back, int const count){
    for(int each{0}; each < count; ++each) {
      run.phone.held = held_at(0, back, run.phone.now);
      run.step();
    }
  }};
  steps(40, 60);
  run.pad.show_more(true, run.phone.now);
  run.tap({pad_button::control, control_id::eject});
  steps(40, 60);
  check(run.walking(), "EJECT doesn't step out");
  run.app->key(keys::letter('W'), key_action::press, 0, 0, false);
  steps(40, 60 * 20);
  run.app->key(keys::letter('W'), key_action::release, 0, 0, false);
  run.pad.show_more(true, run.phone.now);
  run.tap({pad_button::control, control_id::remote});
  steps(60, 30);
  // Along the runway, on which the pilot stands now.
  run.app->key(keys::equal, key_action::press, 0, 0, false);
  std::string_view constexpr climbed_in{"name=player from=walking to=flying"};
  for(int second{0}; second != 20 && !run.session_text().contains(climbed_in); ++second) steps(50, 60);
  steps(50, 60);
  auto const text{run.session_text()};
  auto const at{text.find(climbed_in)};
  check(at != std::string::npos, "the aircraft doesn't pick the pilot up");
  if(at == std::string::npos) return;
  auto const before{last_field(text.substr(0, at), "stick", "y")};
  check(run.count("cause=boarded") == 1, "the tilt isn't centred just once, as REMOTE begins");
  check(before != "0" && last_field(text, "stick", "y") == before, std::format("the stick goes from {} to {} as the pilot climbs in", before, last_field(text, "stick", "y")));
}

void check_missed_reading(std::filesystem::path const &within) {
  /// Out of an aircraft that the tilt flew nose up, in a frame that has no reading of it: the view is soon level all the same;
  /// but not with tilt off
  for(bool const on : {true, false}) {
    auto arguments{parked};
    arguments.emplace_back("--throttle-up=30");
    running run{within, on ? "missed-reading" : "missed-reading-tilt-off", arguments};
    auto steps{[&](double const back, int const count){
      for(int each{0}; each < count; ++each) {
        run.phone.held = held_at(0, back, run.phone.now);
        run.step();
      }
    }};
    steps(40, 60);
    run.pad.show_more(true, run.phone.now);
    run.tap({pad_button::control, control_id::flaps});
    steps(40, 60 * 29);
    steps(25, 60 * 6);
    auto const nose{last_field(run.session_text(), "flight", "pitch")};
    check(!nose.empty() && std::stod(nose) < -10, "the tilt doesn't take off, nose up: " + nose);
    if(!on) run.phone.settings["tiltSensitivityChosen"] = 0;
    run.pad.show_more(true, run.phone.now);
    run.phone.held.reset();
    run.tap({pad_button::control, control_id::eject});
    check(run.walking(), "EJECT doesn't step out");
    run.steps(60 * 6);
    double const left_at{view_height(run)};
    check((std::abs(left_at) < 0.1) == on, std::format("out of an aircraft in a frame without a reading, tilt {}, the view is {:.2f} up", on ? "on" : "off", left_at));
  }
}

void check_stepping_out(std::filesystem::path const &within) {
  /// Out of the aircraft with fingers on its controls: none of them walks, turns or fires, and the pilot's own work at once
  running run{within, "stepping-out", parked};
  check(run.until([&]{return run.flying() && !run.walking();}), "a parked flight starts");
  run.steps(10);
  auto const &places{*run.pad.flying()};
  run.pad.touch(1, places.throttle.left + 5, places.idle - 60, run.phone.now, run.phone.now);
  run.down(2, {pad_button::control, control_id::gun});
  run.pad.show_more(true, run.phone.now);
  run.tap({pad_button::control, control_id::eject});
  check(run.until([&]{return run.walking();}, 2), "EJECT steps out");
  run.pad.move(1, 300, 100, run.phone.now, run.phone.now);
  run.pad.move(2, 500, 100, run.phone.now, run.phone.now);
  run.steps(2);
  check(run.pad.held_controls().none() && run.phone.frame.dragged == 0 && !run.pad.walked_by().touched() && !run.pad.tray(), "a finger from the aircraft walks, turns or fires");
  check(run.pad.stick_shown() && run.find({pad_button::control, control_id::pistol}) && !run.pad.throttle_shown() && !run.pad.hinted().empty(), "the controls on foot aren't there");
  run.pad.touch(3, 400, 180, run.phone.now, run.phone.now);
  run.pad.move(3, 440, 180, run.phone.now, run.phone.now);
  run.steps(1);
  check(run.phone.frame.dragged > 5, "a finger doesn't turn the pilot at once");
  // Paused under the finger, nothing goes on.
  run.app->press(keys::escape);
  run.steps(200);
  run.pad.move(3, 600, 180, run.phone.now, run.phone.now);
  run.app->press(keys::escape);
  check(run.until([&]{return run.walking();}, 2) && run.phone.frame.dragged == 0, "a finger goes on turning after a pause");
  // Nor does what a finger asked for in a frame of no time, just before the menu came.
  run.pad.touch(4, 400, 180, run.phone.now, run.phone.now);
  run.pad.move(4, 500, 180, run.phone.now, run.phone.now);
  run.app->refresh(run.phone.now, 1.0 / 60.0);
  check(run.walking() && run.phone.frame.dragged == 0, "a frame of no time turns the pilot");
  run.app->press(keys::escape);
  run.steps(5);
  check(!run.flying(), "Escape doesn't open the menu");
  run.app->press(keys::escape);
  for(int frame{0}; frame != 30; ++frame) {
    run.step();
    check(run.phone.frame.dragged == 0, std::format("a drag from before the menu turns the view by {:.2f} after it", run.phone.frame.dragged));
  }
  check(run.walking(), "the walk doesn't go on after the menu");
  check(run.phone.settings["walkingHints"] == 0 && !run.pad.hinted().empty(), "the seconds of a pause count as a walk's");
  // What a finger asks for in a frame of no time while Ctrl looks around is gone too, once Ctrl is let go of.
  run.app->key(keys::left_control, key_action::press, 0, 0, false);
  run.pad.touch(5, 400, 180, run.phone.now, run.phone.now);
  run.pad.move(5, 500, 180, run.phone.now, run.phone.now);
  run.app->refresh(run.phone.now, 1.0 / 60.0);
  run.app->key(keys::left_control, key_action::release, 0, 0, false);
  run.steps(1);
  check(run.phone.frame.dragged == 0, std::format("a drag while Ctrl was held turns the view by {:.2f} after it", run.phone.frame.dragged));
  run.pad.move(5, 540, 180, run.phone.now, run.phone.now);
  run.steps(1);
  check(run.phone.frame.dragged > 5, "a finger that was there with Ctrl doesn't go on after it");
  run.pad.cancel(5, run.phone.now, run.phone.now);
  // An arrow key that looks goes before a finger in such a frame as well: once it is let go of, the finger's turn is done and
  // its look up is gone.
  run.app->key(keys::up, key_action::press, 0, 0, false);
  run.pad.touch(8, 400, 180, run.phone.now, run.phone.now);
  run.pad.move(8, 446, 180, run.phone.now, run.phone.now);
  run.pad.move(8, 446, 140, run.phone.now, run.phone.now);
  run.app->refresh(run.phone.now, 1.0 / 60.0);
  check(run.phone.frame.dragged == 0, "a finger turns the pilot in no time under a key");
  run.app->key(keys::up, key_action::release, 0, 0, false);
  run.steps(1);
  check(std::abs(run.phone.frame.dragged - 40 * 270 / run.phone.part.width) < 0.1,
        std::format("a drag of 40 points across and 40 up while Up was held moved the view by {:.2f} after it", run.phone.frame.dragged));
  run.pad.cancel(8, run.phone.now, run.phone.now);
  // What a finger asks for in a frame of no time is done in the next, once; and not after a fold between the two.
  for(bool const folds : {false, true}) {
    run.pad.touch(6, 400, 180, run.phone.now, run.phone.now);
    run.pad.move(6, 406, 180, run.phone.now, run.phone.now);
    run.pad.move(6, 446, 180, run.phone.now, run.phone.now);
    run.app->refresh(run.phone.now, 1.0 / 60.0);
    check(run.phone.frame.dragged == 0, "a finger turns the pilot in no time");
    auto const &part{run.phone.part};
    if(folds) {
      run.pad.resize(part.width - 40, part.height, {0, 0, part.width - 40, part.height}, run.phone.now);
      run.app->resized();
    }
    run.steps(1);
    check(std::abs(run.phone.frame.dragged - (folds ? 0 : 40 * 270 / part.width)) < 0.1,
          std::format("a drag of 40 points in a frame of no time turned the view by {:.2f} in the next{}", run.phone.frame.dragged, folds ? ", after a fold" : ""));
    run.steps(1);
    check(run.phone.frame.dragged == 0, "a drag in a frame of no time turns the view twice");
    run.pad.cancel(6, run.phone.now, run.phone.now);
  }
}

void check_hint_words(std::filesystem::path const &within) {
  /// The hint says what turns, the same with the tilt, without it and with a controller. Tilting teaches nothing. A still of the
  /// controls shows it all the same
  running run{within, "hint", parked};
  auto hold{[&](double const roll, double const back, double const seconds){
    for(int frame{0}; frame != std::lround(seconds * 60); ++frame) {
      run.phone.held = held_at(roll, back, run.phone.now);
      run.step();
      if(!run.flying()) run.app->press(keys::enter);
    }
  }};
  auto step_out{[&]{
    hold(0, 40, 5);
    run.pad.show_more(true, run.phone.now);
    run.tap({pad_button::control, control_id::eject});
    hold(0, 40, 7);
    check(run.walking(), "EJECT steps out for the hint");
  }};
  step_out();
  check(run.pad.hinted() == "Drag to look.", "with the tilt the hint is: " + std::string{run.pad.hinted()});
  run.phone.sticks.emplace();
  hold(0, 40, 0.1);
  check(run.pad.hinted() == "Drag to look.", "with a controller the hint is: " + std::string{run.pad.hinted()});
  run.phone.sticks.reset();
  hold(0, 20, 1);
  hold(40, 40, 1.5);
  check(run.pad.hinted() == "Drag to look." && run.phone.settings["walkingHints"] == 1, "tilting ends the hint");
  run.phone.settings["walkingHints"] = 0;
  run.phone.settings["tiltSensitivityChosen"] = 0;
  run.launch();
  step_out();
  check(run.pad.hinted() == "Drag to look.", "with tilt off the hint is: " + std::string{run.pad.hinted()});
  run.phone.settings["walkingHints"] = 5;
  run.given.emplace_back("--show-slides=open");
  run.launch();
  step_out();
  check(!run.pad.hinted().empty() && run.pad.walked_by().push().forward, "a still of the controls has no hint, or a stick at rest");
}

void check_dropped_frames(std::filesystem::path const &within) {
  /// Frames that the GPU drops hold up nothing on foot: the walk that begins in one has its hint
  using ios::port_renderer;
  port_renderer::there = true;
  std::vector<std::string> arguments{parked};
  arguments.emplace_back("--renderer=gpu");
  running run{within, "dropped-on-foot", arguments};
  auto step{[&]{
    run.phone.held = held_at(0, 40, run.phone.now);
    run.step();
    if(!run.flying()) run.app->press(keys::enter);
  }};
  for(int frame{0}; frame != 300; ++frame) step();
  check(run.flying() && !run.walking(), "a parked flight starts on a GPU");
  run.pad.show_more(true, run.phone.now);
  // FAST, under a finger as the pilot steps out, is let go of before the first frame on foot, dropped as it is.
  run.down(2, {pad_button::control, control_id::fast_forward});
  std::vector<bool> fast;
  port_renderer::draws = [&]{fast.push_back(run.pad.held_controls().test(static_cast<std::size_t>(control_id::fast_forward)));};
  port_renderer::drops = 4;                                                          // The one the pilot steps out in among them.
  run.tap({pad_button::control, control_id::eject});
  port_renderer::draws = nullptr;
  check(port_renderer::drops == 2 && !run.walking(), "the frames as the pilot steps out are shown");
  check(fast == std::vector{true, false}, "FAST goes on into the first frame on foot, or ends before it");
  for(int frame{0}; frame != 60 && !run.walking(); ++frame) step();
  check(run.walking() && !run.pad.hinted().empty(), "a walk that begins in a dropped frame has no hint");
  for(int frame{0}; frame != 60 * 12; ++frame) {
    if(frame % 60 == 0) port_renderer::drops = 1;
    step();
  }
  check(run.walking() && run.phone.settings["walkingHints"] == 1, "nor does it count");
  // A drag in a dropped frame teaches it as well as any, and the next run keeps to that.
  run.pad.touch(1, 400, 180, run.phone.now, run.phone.now);
  run.pad.move(1, 406, 180, run.phone.now, run.phone.now);
  run.pad.move(1, 506, 180, run.phone.now, run.phone.now);
  port_renderer::drops = 1;
  step();
  check(port_renderer::drops == 0 && run.phone.settings["walkingHints"] == 5 && run.pad.hinted().empty(), "a drag in a dropped frame doesn't end the hint");
  run.pad.cancel(1, run.phone.now, run.phone.now);
  run.launch();
  for(int frame{0}; frame != 300; ++frame) step();
  run.pad.show_more(true, run.phone.now);
  run.tap({pad_button::control, control_id::eject});
  for(int frame{0}; frame != 60 && !run.walking(); ++frame) step();
  check(run.walking() && run.pad.hinted().empty(), "the next run shows a hint that was learnt");
  port_renderer::there = false;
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

void check_unseen_outcome(std::filesystem::path const &within, double const away) {
  /// A flight's outcome that couldn't be shown at first takes no tap on NEXT until it has been seen for a second,
  /// also if the app was away for so long after the last frame that couldn't
  running run{within, "unseen", parked};
  check(run.until([&]{return run.flying();}), "a flight starts, to be ended");
  run.app->press(keys::escape);
  run.steps(2);
  run.app->type(U'e');
  run.steps(2);
  run.phone.shows = false;
  run.app->type(U'e');
  run.steps(70);
  check(run.phone.frame.picture && run.find({pad_button::accept}), "ending it leads to its outcome, with NEXT");
  run.phone.shows = true;
  run.phone.now += away;
  run.steps(10);
  run.tap({pad_button::accept});
  run.steps(2);
  check(run.phone.frame.picture, "which takes no tap just after it is first seen");
  run.steps(60);
  run.tap({pad_button::accept});
  run.steps(2);
  check(!run.phone.frame.picture, "but does a second later");
}

void check_one_step(std::filesystem::path const &within) {
  /// NEXT acts with the next frame, and on the picture it stood beside alone: not on the report that a tap on the picture, a
  /// key or another finger has led to by then, which the player has yet to see
  running run{within, "one-step", parked};
  for(std::string_view const other : {"a tap on the picture", "a key", "another finger"}) {
    check(run.until([&]{return run.flying();}), "a flight starts, to be ended");
    run.app->press(keys::escape);
    run.steps(2);
    run.app->type(U'e');
    run.steps(2);
    run.app->type(U'e');
    run.steps(70);
    check(run.phone.frame.picture && run.find({pad_button::accept}), "ending it leads to its outcome, with NEXT");
    if(!run.phone.frame.picture) return;
    auto const next{run.find({pad_button::accept})->frame};
    double const x{next.left + next.width / 2};
    double const y{next.top + next.height / 2};
    run.down(1, {pad_button::accept});
    run.down(2, {pad_button::accept});
    if(other == "a key") run.app->press(keys::enter);
    static_cast<void>(run.pad.lift(1, x, y, run.phone.now, run.phone.now));
    if(other == "a tap on the picture") {
      double const across{(run.phone.area.left + run.phone.area.width / 2) / run.phone.part.scale};
      double const down{(run.phone.area.top + run.phone.area.height / 2) / run.phone.part.scale};
      run.app->touch(5, across, down, run.phone.now);
      run.app->lift(5, across, down, run.phone.now);
    } else if(other == "another finger") {
      static_cast<void>(run.pad.lift(2, x, y, run.phone.now, run.phone.now));
    }
    run.pad.cancel(2, run.phone.now, run.phone.now);
    run.steps(2);
    check(run.phone.frame.report, std::format("NEXT and {} at once lead to the report, not past it", other));
    // On to the next flight.
    run.steps(70);
    for(int presses{0}; presses < 20 && !run.flying(); ++presses) {
      run.app->press(keys::enter);
      run.steps(2);
    }
  }
}

void check_classic_report(std::filesystem::path const &within) {
  /// The original's report after a flight, with the pad's OK where NEXT was, is left by no tap that was on its way before it
  running run{within, "classic-report", parked, true, false, true};
  check(run.until([&]{return run.flying();}), "a flight starts, to be ended");
  run.app->press(keys::escape);
  run.steps(2);
  for(int const key : {keys::down, keys::down, keys::down, keys::enter}) run.app->press(key);
  run.steps(2);
  run.app->press(keys::up);
  run.app->press(keys::enter);
  run.steps(2);
  check(run.phone.frame.picture, "ending it leads to its outcome");
  if(!run.phone.frame.picture) return;
  run.steps(70);
  run.down(1, {pad_button::accept});
  run.down(2, {pad_button::accept});
  auto const [x, y]{[&]{
    auto const &frame{run.find({pad_button::accept})->frame};
    return std::pair{frame.left + frame.width / 2, frame.top + frame.height / 2};
  }()};
  static_cast<void>(run.pad.lift(1, x, y, run.phone.now, run.phone.now));
  run.steps(2);
  check(run.phone.frame.report && !run.phone.frame.fills && run.find({pad_button::accept}), "NEXT leads to the original's report, with OK");
  static_cast<void>(run.pad.lift(2, x, y, run.phone.now, run.phone.now));
  run.steps(2);
  check(run.phone.frame.report, "which a finger still down from the outcome doesn't leave");
  run.tap({pad_button::accept});
  run.steps(2);
  check(run.phone.frame.report, "nor a tap just after it shows");
  run.steps(60);
  run.tap({pad_button::accept});
  run.steps(2);
  check(!run.phone.frame.report, "but one a second later does");
}

void check_unfolding(std::filesystem::path const &within) {
  /// A page takes no tap in the first second after the phone unfolds, as its boxes stand elsewhere
  running run{within, "unfolding", parked};
  check(run.until([&]{return run.flying();}), "a flight starts, to be paused");
  run.app->press(keys::escape);
  run.steps(70);
  check(!run.flying() && run.phone.frame.fills, "the paused menu shows");
  run.phone.part.width = 951;
  run.phone.part.height = 669;
  run.phone.part.reach = {0, 0, 951, 635};
  run.pad.resize(run.phone.part.width, run.phone.part.height, run.phone.part.reach, run.phone.now);
  run.app->resized();
  run.step();
  auto const since{run.phone.now};
  // Resume is the first and biggest, across the page's middle.
  auto resume{[&]{
    auto const &[left, top, width, height]{run.phone.area};
    double const x{(left + width / 2) / run.phone.part.scale};
    for(double const part : {0.2, 0.25, 0.3, 0.35}) {
      double const y{(top + height * part) / run.phone.part.scale};
      run.app->touch(5, x, y, run.phone.now);
      run.step();
      run.app->lift(5, x, y, run.phone.now);
      run.step();
      if(run.flying()) return true;
    }
    return false;
  }};
  while(run.phone.now < since + 0.8) check(!resume(), "a tap just after the phone unfolds does nothing");
  run.steps(20);
  check(resume(), "but one a second later goes on with the flight");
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
  arguments.insert(arguments.end(), {"--stall-chip=6@2", "--stall-in-one"});
  running run{within, "chip", arguments};
  auto const count{[&](std::string_view const what){return run.count(what);}};
  check(run.until([&]{return run.flying();}), "a flight starts");
  run.steps(130);
  check(run.phone.stalls == std::vector{6.0} && run.phone.in_one_stall, "the chip is stalled as asked, once");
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
  // The paused menu, as the chip falls behind again: what it last showed may never have reached the screen.
  run.app->press(keys::escape);
  run.steps(120);
  check(!run.flying() && run.phone.frame.fills, "the flight is paused");
  auto const later{run.chip.expect()};
  run.phone.stuck = &run.chip;
  run.step();
  run.phone.stuck = nullptr;
  check(!run.tap_until([&]{return count("touch control=item") > 0;}), "no tap on the menu counts while the chip is behind");
  ++*later;
  run.steps(2);
  check(!run.flying() && run.phone.frame.fills, "so the menu is still there once the chip is back");
  run.steps(70);
  check(run.tap_until([&]{return run.flying();}), "and a tap goes on with the flight, a second after");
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
    check(!run.phone.in_one_stall, "by short waits, unless told otherwise");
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
    check(run.phone.announced.size() == 2, "which the screen says once more");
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
    check(run.count(" drawing=cpu") == 0 && run.phone.announced.size() == 1, "the GPU drawing as before, the screen having said once that there was still no picture");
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
  {
    // The chip goes on, but the system ends every picture for the screen in an error.
    port_renderer::made = port_renderer::freed = 0;
    running run{within, "lost", arguments};
    check(run.until([&]{return run.flying();}), "a flight starts");
    run.phone.losing = &run.chip;
    run.steps(4);
    check(run.count(" chip state=late wait=screen lost=3\n") == 1, "pictures that end in an error are noticed");
    auto const asked{run.phone.asked};
    auto const flown{run.count(" flight ")};
    auto const size{run.phone.frame.size};
    run.phone.frame = {};
    run.steps(180);
    check(run.phone.asked - asked >= 2 && run.phone.asked - asked <= 3, "a picture a second is tried");
    check(size.width > 0 && run.phone.frame.size.width == size.width && run.phone.frame.size.height == size.height, "the last again");
    check(run.count(" flight ") == flown, "while nothing flies");
    run.steps(130);
    check(run.phone.queues.size() == 1 && run.count(" chip state=renewed times=1 processor=0\n") == 1, "after 5 seconds the graphics are set up again");
    run.steps(700);
    check(run.phone.queues.size() == 2 && run.phone.announced.size() == 2, "and again, and then the screen says that it was in vain");
    run.steps(1200);
    check(run.phone.queues.size() == 2 && run.phone.announced.size() == 2 && port_renderer::freed == 0, "once, and nothing more is set up, nor freed");
    check(run.count(" flight ") <= flown + 2, "nor has the flight gone on but for the frames after each");
    run.phone.mends = true;
    check(run.until([&]{return run.count(" chip state=back ") == 1;}, 2), "a picture tried that is shown brings the chip back");
    auto const later{run.phone.asked};
    auto const before{run.count(" flight ")};
    run.steps(130);
    check(run.phone.asked == later + 130 && run.count(" flight ") > before, "and the flight goes on");
  }
  {
    // The last picture is lost while a frame of another kind, which is dropped, is made.
    running run{within, "dropped", arguments};
    check(run.until([&]{return run.flying();}), "a flight starts");
    run.app->press(keys::escape);
    run.steps(60);
    auto const page{run.phone.area};
    check(!run.flying() && run.phone.frame.fills && page.width > run.phone.part.clear.width * run.phone.part.scale, "the paused menu has the whole screen");
    auto const asked{run.phone.asked};
    port_renderer::drops = 1;
    run.app->press(keys::escape);
    run.step();
    check(port_renderer::drops == 0 && run.phone.asked == asked, "the flight's next frame is dropped");
    run.phone.losing = &run.chip;
    run.phone.area = {};
    *run.chip.lost_pictures() = 3;
    run.step();
    check(run.phone.asked == asked + 1 && run.phone.frame.fills && run.phone.area.width == page.width && run.phone.area.left == page.left, "the menu is tried again where it was");
  }
  {
    // The system ends the renderer's work in an error.
    running run{within, "failed", arguments};
    check(run.until([&]{return run.flying();}), "a flight starts");
    check(run.count(" chip ") == 0 && run.phone.announced.empty(), "with nothing to say");
    port_renderer::fails = true;
    run.steps(130);
    port_renderer::fails = false;
    check(run.app->runs() && run.count(" chip state=failed reason=") == 1 && run.phone.announced.size() == 1, "a renderer that fails is told of once, in the session and on the screen");
    check(run.count(" drawing=cpu") == 1, "and the processor draws");
  }
  {
    // It does so in the last frame before the chip gets stuck.
    port_renderer::made = 0;
    running run{within, "failed-stuck", arguments};
    check(run.until([&]{return run.flying();}), "a flight starts");
    static_cast<void>(run.chip.expect());
    run.phone.stuck = &run.chip;
    port_renderer::fails = true;
    run.step();
    port_renderer::fails = false;
    run.phone.stuck = nullptr;
    check(run.count(" chip state=failed reason=") == 1, "a renderer that fails is told of in that frame");
    run.steps(310);
    check(run.count(" chip state=renewed times=1 processor=1\n") == 1 && port_renderer::made == 1, "and stays gone when the graphics are set up again");
    run.steps(130);
    check(run.count(" drawing=cpu") == 1 && run.count(" chip state=failed ") == 1 && run.phone.announced.size() == 1, "the processor drawing, which is told of once");
  }
  port_renderer::there = false;
}

void check_stuck_on_foot(std::filesystem::path const &within) {
  /// The graphics are set up again under a pilot on foot too, who stands still until then and goes on as the fingers have it
  using ios::port_renderer;
  port_renderer::there = true;
  std::vector<std::string> arguments{parked};
  arguments.emplace_back("--renderer=gpu");
  running run{within, "stuck-on-foot", arguments};
  run.phone.settings["tiltSensitivityChosen"] = 0;
  run.launch();
  check(run.until([&]{
    if(!run.flying()) run.app->press(keys::enter);
    return run.flying() && run.phone.now > 5;
  }), "a parked flight starts");
  run.pad.show_more(true, run.phone.now);
  run.tap({pad_button::control, control_id::eject});
  check(run.until([&]{return run.walking();}, 2), "EJECT steps out of it");
  auto const &ring{run.pad.walking()->stick};
  run.pad.touch(1, ring.left + ring.width / 2, ring.top + ring.height / 2, run.phone.now, run.phone.now);
  run.pad.move(1, ring.left + ring.width / 2, ring.top + 5, run.phone.now, run.phone.now);
  for(std::size_t time{1}; time != 3; ++time) {
    std::string const which{std::format(", time {}", time)};
    run.steps(130);
    static_cast<void>(run.chip.expect());
    run.phone.stuck = &run.chip;
    run.step();
    run.phone.stuck = nullptr;
    auto const asked{run.phone.asked};
    auto const told{run.count(" pilot ")};
    run.steps(280);
    check(run.phone.asked == asked && run.count(" pilot ") == told && run.phone.queues.size() == time - 1, "nobody walks unseen while the chip is stuck" + which);
    run.steps(30);
    check(run.phone.queues.size() == time && run.phone.asked > asked, "after 5 seconds on foot the graphics are set up again" + which);
    check(run.walking() && run.pad.stick_shown() && run.pad.walked_by().push().forward, "and the pilot walks on under the same finger" + which);
    run.pad.touch(2, 400, 180, run.phone.now, run.phone.now);
    run.pad.move(2, 406, 180, run.phone.now, run.phone.now);
    run.step();
    run.pad.move(2, 506, 180, run.phone.now, run.phone.now);
    run.step();
    check(run.phone.frame.dragged > 20, "a drag turns the view" + which);
    run.pad.cancel(2, run.phone.now, run.phone.now);
    run.steps(130);
    check(run.count(" pilot ") > told, "and the walk goes on" + which);
  }
  check(run.count(" drawing=cpu") == 1, "the processor draws the walk after the second time");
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

void check_errand_still(std::filesystem::path const &within, std::filesystem::path const &script, bool const buttons) {
  /// The keys that the simulator's run presses for its still of Lost Presents start the pilot on that mission from its page,
  /// on foot, with what it says below the row of buttons and their hint, or along the top where no buttons are shown
  std::ifstream file{script};
  std::string const text{std::istreambuf_iterator<char>{file}, {}};
  std::smatch found;
  check(std::regex_search(text, found, std::regex{R"re(take "controls-\$role-lost-presents" \d+ (\d+) ([^\\\n]*))re"}), "the simulator's script has the still of Lost Presents");
  if(found.empty()) return;
  std::istringstream words{found[2]};
  std::vector<std::string> options{std::istream_iterator<std::string>{words}, {}};
  std::erase(options, "--renderer=gpu");
  if(!buttons) options.push_back("--no-controls");
  running run{within, buttons ? "errand-still" : "errand-still-bare", options, false};
  run.steps(60 * std::stoi(found[1]));
  check(run.walking() && run.phone.frame.pixels, "the still of Lost Presents is of nobody on foot");
  if(!run.phone.frame.pixels) return;
  auto const &picture{*run.phone.frame.pixels};
  auto const gold{[&](unsigned int const row){
    auto constexpr wanted{corncob::graphics::guide_gold};
    return std::ranges::count_if(std::span{picture.pixels}.subspan(size_t{row} * picture.width, picture.width), [&](auto const &pixel){
      return pixel.red == wanted.red && pixel.green == wanted.green && pixel.blue == wanted.blue;
    });
  }};
  unsigned int first{0};
  while(first != picture.height && gold(first) < 5) ++first;
  if(!buttons) {
    check(first < picture.height * 26 / 350, std::format("without buttons what Lost Presents says begins {} rows down of {}", first, picture.height));
    return;
  }
  auto const &area{run.phone.area};
  auto const hint{ios::lay_out_walk(run.phone.part.reach).hint};
  double const top{(area.top + area.height * first / picture.height) / run.phone.part.scale};
  check(first != picture.height && top >= hint.top + hint.height, std::format("what Lost Presents says begins {:.0f} points down, and the hint ends at {:.0f}", top, hint.top + hint.height));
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
  /// The made-up walking hand steps out of its aircraft, stands still however the device is held, turns left and right by keys,
  /// strafes by the pad's stick and climbs in again, lying down, which centres the tilt on that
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
  check(meant == 11, std::format("all 11 stretches of the walk go as meant, and not {}", meant));
  check(run.flying() && !run.walking() && last_field(run.session_text(), "tilt", "cause") == "boarded", "the walking hand doesn't climb in again");
}

// A run of the simulator's script that a finger takes through the pages: its steps, PAGE:TARGET, and its app's options.
struct walk {
  std::vector<std::string> steps;
  std::vector<std::string> options;
};
walk read_walk(std::filesystem::path const &script, std::string const &name) {
  std::ifstream file{script};
  std::string const text{std::istreambuf_iterator<char>{file}, {}};
  auto const begun{text.find("\n" + name + "() {")};
  auto const from{text.find("\"$1\"", begun)};
  walk found;
  if(begun == std::string::npos || from == std::string::npos) return found;
  std::string const body{text.substr(from + 4, text.find("\n}", from) - from - 4)};
  static std::regex const word{R"re('([^']*)'|([^\s'\\]+))re"};
  bool options{false};
  for(std::sregex_iterator each{body.begin(), body.end(), word}; each != std::sregex_iterator{}; ++each) {
    std::string const said{(*each)[1].matched ? (*each)[1].str() : (*each)[2].str()};
    if(said == "--") options = true;
    else (options ? found.options : found.steps).push_back(said);
  }
  return found;
}

void check_pages(std::filesystem::path const &within, std::filesystem::path const &script, std::string const &walk, bool const android = false) {
  /// The walk that the simulator's finger takes: each page comes, and its own buttons, tapped where the app says they are,
  /// lead on to the next. NEXT takes no tap in its first second
  auto const [steps, options]{read_walk(script, walk)};
  check(steps.size() > 10 && !options.empty(), "the simulator's script has the walk " + walk);
  auto arguments{options};
  arguments.insert(arguments.end(), {"--tell-taps", "--telemetry=on"});
  running run{within, android ? walk + "_android" : walk, arguments};
  finger hand{run, android};
  for(auto const &step : steps) {
    auto const colon{step.find(':')};
    std::string const page{step.substr(0, colon)};
    std::string const target{step.substr(colon + 1)};
    std::optional<std::pair<double, double>> at;
    bool const came{run.until([&]{
      if(auto const next{hand.place("radio", "NEXT")}) {
        run.steps(70);
        hand.touch(*next);
      }
      at = hand.place(page, target);
      return at.has_value();
    })};
    check(came, std::format("{} comes with {} to tap: {}", page, target, hand.line()));
    if(!came) return;
    if(target.empty()) continue;
    if(target == "NEXT") {
      run.steps(20);
      hand.touch(*at);
      run.steps(10);
      check(hand.place(page, target).has_value(), "NEXT takes no tap in its first second");
    }
    run.steps(70);
    hand.touch(*at);
    if(page == "flight" || page == "outcome") continue;
    check(run.session_text().contains(std::format(" page={} item={}\n", page, target.substr(5))), std::format("the record tells of {} on {}", target, page));
  }
}

void check_questions(std::filesystem::path const &within, bool const android) {
  /// What can't be undone takes a short tap once its page has shown a while, and the way out takes one at once: a finger
  /// deletes a pilot whose name came from the on-screen keyboard, and ends a sortie
  std::string const by{android ? " on Android" : " on iOS"};
  int constexpr early{20};                                                     // Frames after which the way out counts, and
  int constexpr waited{45};                                                    // those after which the answer does.
  int constexpr rested{75};                                                    // A thumb's, that gives no answer.
  // Asks for the page, by what is tapped on the way to it, and gives each answer as it is not to count, and then as it is.
  auto const ask{[&](running &run, finger &hand, std::vector<std::pair<std::string, std::string>> const &way, std::string const &page, std::string const &ends, std::string const &back, auto const &done){
    auto const answer{[&](std::string const &with, int const after, int const down = 3){
      std::optional<std::pair<double, double>> at;
      auto const come{[&](std::string const &on, std::string const &target){
        check(run.until([&]{at = hand.place(on, target); return at.has_value();}, 5), std::format("{} comes with {} to tap{}: {}", on, target, by, hand.line()));
        return at.has_value();
      }};
      for(auto const &[on, target] : way) {
        if(!come(on, target)) return false;
        run.steps(70);
        hand.touch(*at);
      }
      if(!come(page, with)) return false;
      run.steps(after);
      hand.touch(*at, down);
      run.steps(5);
      return !hand.place(page, with).has_value();
    }};
    // As Android's Back does, and as Escape.
    auto const leave{[&]{
      run.app->press(keys::escape);
      run.steps(5);
      return !hand.place(page, ends);
    }};
    check(answer(back, early) && !done(), std::format("the way out of {} counts at once{}", page, by));
    check(!answer(ends, early) && !done(), std::format("a tap too early gives no answer to {}{}", page, by));
    check(leave() && !done(), std::format("Back leads out of {}{}", page, by));
    check(!answer(ends, waited, rested) && !done(), std::format("a thumb that rested gives no answer to {}{}", page, by));
    check(leave() && !done(), std::format("Back leads out of {} again{}", page, by));
    check(answer(ends, waited) && done(), std::format("a short tap answers {}{}", page, by));
  }};
  {
    running run{within, android ? "pilot_android" : "pilot_ios", {"--skip-intro", "--tell-taps"}};
    finger hand{run, android};
    // What Android's test on the emulator does: a finger a third of the way across and three quarters down, and then keys.
    check(run.until([&]{return hand.place("menu", "").has_value();}), "the main menu shows" + by);
    run.steps(70);
    auto const &clear{run.phone.part.clear};
    hand.touch({clear.left + clear.width * 0.32, clear.top + clear.height * 0.76});
    check(!hand.place("menu", ""), "a finger there taps one of the main menu's lines" + by);
    auto const typed{[&](std::string const &page, std::initializer_list<int> const keys_there){
      for(int const each : keys_there) {
        run.app->press(each);
        run.steps(3);
      }
      check(hand.place(page, "").has_value(), std::format("the keys lead to {}{}: {}", page, by, hand.line()));
    }};
    typed("menu", {keys::escape});
    typed("more", {keys::down, keys::enter});
    typed("menu", {keys::escape});
    typed("roster", {keys::up, keys::up, keys::enter});
    typed("pilot_name", {keys::enter});
    check(run.phone.keyboard, "the name's page puts the keyboard up" + by);
    for(char32_t const letter : std::u32string_view{U"ADA"}) run.app->type(letter);
    typed("pilot_activate", {keys::enter});
    check(!run.phone.keyboard, "and the name's end puts it away" + by);
    typed("roster", {keys::enter});
    auto const pilots{[&]{return game::campaign_store{run.folder / "saves"}.pilots().size();}};
    check(pilots() == 1, "a pilot is made" + by);
    ask(run, hand, {{"roster", "item 3"}, {"pilots", "item 0"}}, "pilot_delete", "item enter", "item escape", [&]{return pilots() == 0;});
  }
  running run{within, android ? "sortie_android" : "sortie_ios", {"--theatre=white_sands", "--skip-intro", "--parked", "--tell-taps"}};
  finger hand{run, android};
  bool over{false};
  ask(run, hand, {{"flight", "MENU"}, {"menu", "item 3"}}, "quit_confirmation", "item 0", "item 1", [&]{return over = over || hand.place("outcome", "").has_value();});
}

void check_fingers(std::filesystem::path const &within) {
  /// Android's one stream of fingers, each the pad's or the menus' for as long as it is down
  running run{within, "fingers", parked};
  corncob::android::fingers fingers{run.pad, *run.app};
  check(run.until([&]{return run.flying();}), "a flight starts, for the fingers");
  run.steps(5);
  auto const middle_of{[&](ios::pad_tap const on){
    auto const *const key{run.find(on)};
    check(key != nullptr, std::format("{} is laid out for a finger", ios::pad_name(on)));
    return key ? std::pair{key->frame.left + key->frame.width / 2, key->frame.top + key->frame.height / 2} : std::pair{-1000.0, -1000.0};
  }};
  ios::pad_tap constexpr gun{pad_button::control, control_id::gun};
  auto const [x, y]{middle_of(gun)};
  auto const at{[&]{return run.phone.now;}};
  fingers.down(0, x, y, at(), at());
  fingers.down(1, 422, 150, at(), at());
  check(run.pad.holding(gun), "a finger on a button holds it");
  fingers.move(1, x, y, at(), at());
  fingers.lift(1, x, y, at(), at());
  check(run.pad.holding(gun), "one that began off the buttons is none of theirs");
  fingers.lift(0, x, y, at(), at());
  check(!run.pad.holding(gun), "the finger lifts");
  // Android gives the next finger the same number, and may never have said that the last one lifted.
  fingers.down(0, x, y, at(), at());
  fingers.down(0, 422, 150, at(), at());
  check(!run.pad.holding(gun), "a number used again is another finger");
  fingers.cancel(0, at(), at());
  fingers.down(3, x, y, at(), at());
  auto const &throttle{run.pad.flying()->throttle};
  fingers.down(4, throttle.left + throttle.width / 2, run.pad.flying()->idle, at(), at());
  check(run.pad.holding(gun) && run.pad.throttle_held(), "two at once");
  fingers.cancel(4, at(), at());
  check(run.pad.holding(gun) && !run.pad.throttle_held(), "one taken back by itself");
  fingers.cancel(at(), at());
  check(!run.pad.holding(gun), "and all of them");
  fingers.move(3, x, y, at(), at());
  fingers.lift(3, x, y, at(), at());
  check(!run.pad.holding(gun) && run.pad.take_taps().empty(), "one taken back is over");

  // A palm on the menu button is no tap, and a finger is.
  auto const [menu_x, menu_y]{middle_of({pad_button::menu})};
  fingers.down(5, menu_x, menu_y, at(), at());
  run.step();
  fingers.cancel(5, at(), at());
  run.steps(3);
  check(run.flying(), "a palm opens no menu");
  fingers.down(5, menu_x, menu_y, at(), at());
  run.step();
  fingers.lift(5, menu_x, menu_y, at(), at());
  run.steps(3);
  check(!run.flying(), "a finger does");
  // The menu's first line goes on with the flight, wherever down the page it is.
  auto const &[left, top, across, down]{run.phone.area};
  double const scale{run.phone.part.scale};
  for(double each{top}; each < top + down && !run.flying(); each += 14) {
    double const line{(left + across / 2) / scale};
    if(run.pad.takes(line, each / scale)) continue;
    fingers.down(6, line, each / scale, at(), at());
    run.step();
    fingers.lift(6, line, each / scale, at(), at());
    run.steps(3);
  }
  check(run.flying(), "a finger off the buttons works the menus");
}

} // anonymous namespace

int main(int const argc, char *const argv[]) {
  std::string_view const part{argc == 3 || argc == 4 ? argv[2] : ""};
  bool const reads_script{part == "app" || part == "fingers" || part == "mission"};
  auto const mounted{std::ranges::find(mountings, part, &mounting::name)};
  if(reads_script ? argc != 4 : argc != 3 || mounted == mountings.end()) {
    std::cerr << "Usage: " << argv[0] << " FOLDER app|fingers|mission IOS_PORT\n       " << argv[0] << " FOLDER right|left|turned|turned-over\n";
    return EXIT_FAILURE;
  }
  std::filesystem::path const within{argv[1]};
  if(part == "app") {
    check_placement();
    check_leaving(within);
    check_back(within);
    check_keyboards(within);
    check_lost_keyboard(within);
    check_menus(within);
    check_controls_page(within);
    check_typing(within);
    check_hands(within);
    check_guns(within);
    check_sharpness(within);
    check_absence(within);
    check_tilt(within);
    check_on_foot(within);
    check_level(within);
    check_held_anyhow(within);
    check_missed_reading(within);
    check_boarded_by_remote(within);
    check_stepping_out(within);
    check_hint_words(within);
    check_dropped_frames(within);
    check_settings(within);
    check_session(within);
    for(double const away : {0.0, 5.0}) check_unseen_outcome(within, away);
    check_one_step(within);
    check_classic_report(within);
    check_unfolding(within);
    check_frames(within);
    check_chip(within);
    check_stuck_chip(within);
    check_stuck_on_foot(within);
    check_sound(within);
    check_captures(within);
    for(auto const walk : {"tap_pages", "tap_missions", "tap_records"}) check_pages(within, std::filesystem::path{argv[3]} / "simulator-run.sh", walk);
  } else if(part == "mission") {
    for(bool const buttons : {true, false}) check_errand_still(within, std::filesystem::path{argv[3]} / "simulator-run.sh", buttons);
  } else if(part == "fingers") {
    check_fingers(within);
    for(bool const android : {false, true}) check_questions(within, android);
    for(auto const walk : {"tap_pages", "tap_missions", "tap_records"}) check_pages(within, std::filesystem::path{argv[3]} / "simulator-run.sh", walk, true);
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
