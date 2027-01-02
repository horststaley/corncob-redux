#include "phone_app.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <format>
#include <iostream>
#include <limits>
#include <utility>
#include <vector>
#include "game/preferences.h"
#include "made_up_tilt.h"
#include "metal/chip_watch.h"

namespace corncob::ios {

namespace {

namespace keys = platform::key;
using platform::key_action;

// The tilt's sensitivity. One kept as tiltSensitivity, by builds before GEN-161, may be a stray touch's, so it goes unread
// and the tilt starts again at 1.
std::string_view constexpr sensitivity_setting{"tiltSensitivityChosen"};
// Whether play sessions are recorded, on unless turned off.
std::string_view constexpr telemetry_setting{"telemetry"};

// How many walks have counted for the hint on foot.
std::string_view constexpr hint_setting{"walkingHints"};

// How long the graphics chip may be stuck before the graphics are set up again, the most of it that one frame counts for,
// as the app may have been away since the last, and how often in a play: what is set up again is never freed.
double constexpr stuck_limit{5};
double constexpr longest_step{0.1};
unsigned int constexpr most_renewals{2};
char constexpr simpler_looks[]{"GRAPHICS TROUBLE: SIMPLER LOOKS UNTIL RESTART"};

std::string names_of(std::vector<pad_tap> const &taps) {
  std::string names;
  for(auto const tap : taps) names += (names.empty() ? "" : ",") + std::string{pad_name(tap)};
  return names;
}

// The key's text comes through the on-screen keyboard while that is up: a character, a new line or a deletion.
bool types(int const code, char32_t const typed) {
  return code == keys::enter || code == keys::keypad_enter || code == keys::backspace || (typed >= 0x20 && typed < 0x7f);
}

} // anonymous namespace

std::optional<frame_area> place_frame(frame_area const &area, render::video_size const size, bool const fills) {
  /// The frame is at most 1920 across, which a whole-number scale would leave small on wider screens
  if(size.width == 0 || size.height == 0) return std::nullopt;
  if(fills) return area;
  double const scale{std::min(area.width / size.width, area.height / size.height)};
  double const width{size.width * scale};
  double const height{size.height * scale};
  return frame_area{area.left + std::floor((area.width - width) / 2), area.top + std::floor((area.height - height) / 2), width, height};
}

phone_app::phone_app(phone_system &system, pad &buttons, launch_options options, std::filesystem::path documents, void *const device, void *const queue, metal::chip_watch *const chip) :
  system{system},
  buttons{buttons},
  chip{chip},
  options{std::move(options)},
  documents{std::move(documents)},
  game{std::make_unique<touch_game>(this->options, this->documents, device, queue, chip)} {
  if(this->options.show_more) buttons.show_more(true, system.time());
  buttons.pose(this->options.slides);
  if(auto const seen{system.setting(hint_setting)}; seen && *seen >= 0) {
    hint = walking_hint{static_cast<unsigned int>(std::min<double>(*seen, walking_hint::walks))};
  }
  // What the pad's fingers did, and where it is, as it tells them.
  buttons.record = [this](std::string_view const kind, std::string const &fields){
    if(recorded) recorded->write(kind, fields);
  };
  buttons.placed = [said = std::string{}](std::string const &places) mutable {
    if(places == said) return;
    said = places;
    std::cout << "flight controls: " << places << std::endl;
  };
}

phone_app::~phone_app() {
  buttons.record = nullptr;
  buttons.placed = nullptr;
  if(recorded) telemetry::records(nullptr);
}

void phone_app::start() {
  if(options.telemetry.value_or(system.flag(telemetry_setting).value_or(true))) start_session();
  label_recording();
  system.recording_changed();
  started = system.time();
}

void phone_app::resized() {
  /// The 3D view fills the clear part, in pixels, at most 1920 across: beyond that the CPU renderer slows more than the
  /// screen sharpens
  if(!game) return;
  auto const area{clear_pixels()};
  double const shrink{std::min(1.0, 1920.0 / std::max(area.width, 1.0))};
  auto const screen{system.screen()};
  game->set_view_size({static_cast<unsigned int>(area.width * shrink), static_cast<unsigned int>(area.height * shrink)},
                      options.no_controls ? 0.0 : guide_from_top(screen.clear, screen.reach));
}

void phone_app::attempt(auto const &work) {
  /// Each way into the game while it runs comes here: a failure, such as a save that can't be written, stops the game and
  /// says why, rather than ending the app with an exception nothing catches
  if(!game) return;
  try {
    work();
  } catch(std::exception const &error) {
    stop_for(error);
  }
}

void phone_app::stop_for(std::exception const &error) {
  std::string const reason{error.what()};
  if(recorded) recorded->line("stopped", "reason={}", telemetry::brief(reason));
  game.reset();
  // The game won't run again, so its session is written to its end now, not if the app is one day closed.
  end_session();
  system.stopped(reason);
}

void phone_app::finish(int const status) {
  game.reset();
  end_session();
  system.leave(status);
}

void phone_app::start_session() {
  /// The first session of a play
  play.clear();
  parts = 0;
  start_part();
}

void phone_app::start_part() {
  /// A new session's file, which begins with its place in the play, the app, the device and its screen, and the controls
  /// there are
  try {
    recorded = std::make_unique<telemetry::recorder>(documents / "telemetry", std::chrono::system_clock::now());
  } catch(std::exception const &error) {
    std::cerr << "WARNING: no telemetry: " << error.what() << std::endl;
    return;
  }
  if(play.empty()) play = recorded->path().stem().string();
  recorded->line("play", "first={} part={}", play, ++parts);
  system.describe(*recorded);
  auto const shown{every_pad_button(system.sends())};
  // With what the menus list, tapped itself.
  recorded->line("controls", "names={},item more={}", names_of(shown.every), names_of(shown.popped));
  recorded->line("setting", "tilt={:.2f} tilt_available={:d}", sensitivity(), system.measures_tilt());
  system.describe_state(*recorded);
  // A part begun as the play goes on may keep the centre an earlier one tells of.
  if(auto const carried{centre.carried(system.screen().tilt, system.long_time())}) recorded->write("tilt", *carried);
  if(game) game->record(recorded.get());
  telemetry::records(recorded.get());
  logging = true;
}

void phone_app::stop_session() {
  logging = false;
  // Before the session is closed, which would have it be the next to send.
  system.recording_changed();
  if(!recorded) return;
  recorded->line("telemetry", "state=off");
  telemetry::records(nullptr);
  if(game) game->record(nullptr);
  recorded.reset();
}

void phone_app::note_chip() {
  /// What the waits for the graphics chip have told, for the session: one that ran out, or the chip back from that
  if(!chip) return;
  for(auto const &note : chip->take_notes()) {
    if(recorded) recorded->write("chip", note);
  }
}

void phone_app::outlast_chip() {
  /// Counts how long the chip has been stuck, and after a while sets the graphics up again, the last time without the GPU
  /// renderer, in case it was what the chip was stuck on
  double const now{system.time()};
  if(stuck_at > 0) stuck_for += std::clamp(now - stuck_at, 0.0, longest_step);
  stuck_at = now;
  if(stuck_for < stuck_limit) return;
  stuck_for = 0;
  if(renewals == most_renewals) {
    if(!std::exchange(given_up, true)) system.announce("STILL NO PICTURE: TRY RESTARTING THE GAME", 10);
    return;
  }
  bool const last{++renewals == most_renewals};
  void *const queue{system.renew_graphics()};
  if(!queue) {
    if(recorded) recorded->line("chip", "state=not_renewed times={}", renewals);
    return;
  }
  // What the old queue was given may never complete, or late, and counts for the old watch alone.
  *chip = metal::chip_watch{};
  stuck_at = 0;
  bool const changed{game->renew_graphics(queue, last)};
  if(recorded) recorded->line("chip", "state=renewed times={} processor={:d}", renewals, game->without_gpu());
  if(changed) system.announce(simpler_looks, 5);
  // A stall that is still to go on is the chip's, not only the old queue's. Setting up has taken some of its time.
  if(double const left{stalled_until - system.time()}; left > 0) system.stall_gpu(left, options.stall_in_one);
}

void phone_app::end_session() {
  note_chip();
  telemetry::records(nullptr);
  recorded.reset();
  system.recording_changed();
}

void phone_app::part() {
  if(!recorded) return;
  recorded->line("left", "part={}", parts);
  telemetry::records(nullptr);
  if(game) game->record(nullptr);
  recorded.reset();
  system.recording_changed();
}

void phone_app::rejoin() {
  if(!game || !logging || recorded) return;
  start_part();
  if(recorded) return;
  logging = false;
  label_recording();
  system.recording_changed();
}

void phone_app::label_recording() {
  buttons.label_recording(recorded ? "LOG ON" : "LOG OFF", system.time());
  system.draw_pad();
}

double phone_app::sensitivity() {
  return system.setting(sensitivity_setting).value_or(1.0);
}

std::string phone_app::sensitivity_label() {
  double const chosen{sensitivity()};
  if(chosen <= 0) return "TILT OFF";
  if(!system.measures_tilt()) return "NO TILT";
  return std::format("TILT x{:.2g}", chosen);
}

std::optional<motion_sample> phone_app::measured() {
  /// The device's latest measure, where it has a reading of gravity that says which way it is, and a time; or a made-up
  /// hand's, as this device would measure it
  if(auto const hand{game->hand_gravity()}) {
    auto const [orientation, settled, quarters, width, height]{system.screen().tilt};
    return motion_sample{as_measured(*hand, orientation, quarters), game->hand_time(), as_measured(game->hand_rotation(), orientation, quarters)};
  }
  auto const now{system.motion()};
  if(!now || !std::isfinite(now->at)) return std::nullopt;
  auto const &held{now->gravity};
  bool const finite{std::isfinite(held.x) && std::isfinite(held.y) && std::isfinite(held.z)};
  if(!finite || (held.x == 0 && held.y == 0 && held.z == 0)) return std::nullopt;
  return now;
}

frame_area phone_app::clear_pixels() {
  auto const screen{system.screen()};
  return {screen.clear.left * screen.scale, screen.clear.top * screen.scale, screen.clear.width * screen.scale, screen.clear.height * screen.scale};
}

frame_area phone_app::frame_pixels() {
  /// Where the frame goes: a menu made to fill the screen on all of it, a flight's outcome as large as it can be, the others
  /// clear of their buttons, and all else, or one without buttons, in the whole of what is clear
  if(!shown_beside || (options.no_controls && !shown_filling)) return clear_pixels();
  auto const screen{system.screen()};
  if(shown_filling) return {0, 0, screen.width * screen.scale, screen.height * screen.scale};
  auto const menu{shown_picture.width > 0 ? lay_out_picture(screen.reach, shown_picture.width, shown_picture.height, screen.scale) : lay_out_menus(screen.reach).menu};
  return {menu.left * screen.scale, menu.top * screen.scale, menu.width * screen.scale, menu.height * screen.scale};
}

pad_scene phone_app::scene_of(shown_frame const &shown) {
  /// The buttons for the menus, for flight or for walking, lit as the game is, and where the gauges are on the screen
  pad_scene scene{
    .context{!shown.flying ? pad_context::menus : shown.walking ? pad_context::walking : pad_context::flight},
    .typing{shown.menu_text && !shown.fills},
    .own_buttons{shown.fills},
    .picture{shown.picture},
    .report{shown.report},
    .message{shown.message},
    .back{shown.back},
    .settings{shown.settings},
    .sensitivity{sensitivity_label()},
    .available{shown.available},
    .lit{shown.lit},
    .chasing{shown.chasing},
    .pages{shown.pages},
    .gauges{},
  };
  if(!shown.gauges) return scene;
  auto const placed{place_frame(clear_pixels(), shown.size)};
  if(!placed) return scene;
  // From the frame's pixels to the screen's, as the frame is placed, then to its points.
  double const across{placed->width / shown.size.width};
  double const down{placed->height / shown.size.height};
  double const scale{system.screen().scale};
  scene.gauges = {(placed->left + shown.gauges->left * across) / scale, (placed->top + shown.gauges->top * down) / scale, shown.gauges->width * across / scale,
                  shown.gauges->height * down / scale};
  return scene;
}

void phone_app::press_now(int const code) {
  game->key(code, key_action::press, 0);
  game->key(code, key_action::release, 0);
}

void phone_app::press(int const code) {
  attempt([&]{press_now(code);});
}

void phone_app::type(char32_t const character) {
  attempt([&]{
    if(character == U'\n') press_now(keys::enter);
    else game->character(character);
  });
}

bool phone_app::key(int const code, key_action const change, int const modifiers, char32_t const typed, bool const through_typing) {
  /// While the on-screen keyboard takes the keys that type, they are left alone here so as not to act twice. Each key's
  /// release goes the way its press went: Return that ends the prompt puts the keyboard away before the key is let go,
  /// and its release must not then reach the next page as a second Return
  if(!game || code == keys::unbound) return false;
  if(change != key_action::release) {
    if(through_typing && types(code, typed)) {
      left_to_typing.insert(code);
      return false;
    }
    // A press the game takes, such as a repeat once the keyboard has gone, gives it the release too.
    left_to_typing.erase(code);
  } else if(left_to_typing.erase(code) != 0) {
    return false;
  }
  attempt([&]{
    game->key(code, change, modifiers);
    bool const plain{(modifiers & (platform::control_modifier | platform::super_modifier)) == 0};
    if(change != key_action::release && plain && typed >= 0x20 && typed < 0x7f) game->character(typed, code);
  });
  return true;
}

render::frame_point phone_app::place_of(double const x, double const y) {
  /// Where a finger is on the menu shown, in its own places, however finely it is drawn
  auto const placed{place_frame(shown_area, shown_size, shown_filling)};
  if(!placed) return {-1, -1};
  double const scale{system.screen().scale};
  return render::point_in_frame(x * scale, y * scale, placed->left, placed->top, placed->width, placed->height, shown_places);
}

void phone_app::tell_taps() {
  /// Prints what the frame shown has to tap, and where, whenever that has changed
  auto targets{buttons.targets()};
  auto const screen{system.screen()};
  if(auto const placed{place_frame(shown_area, shown_size, shown_filling)}) {
    for(auto const &[name, middle] : game->to_tap()) {
      auto const at{render::point_on_screen(middle, placed->left, placed->top, placed->width, placed->height, shown_places)};
      targets.push_back({"item " + name, at.x / screen.scale, at.y / screen.scale});
    }
  }
  auto told{ios::tell_taps(game->page(), screen.width, screen.height, targets)};
  if(told == taps_told) return;
  std::cout << "to tap: " << told << std::endl;
  taps_told = std::move(told);
}

void phone_app::drop_moved_finger() {
  /// Lets go of a finger once the screen has changed under it, as when a phone unfolds: it is over another place of the
  /// page. So is one that went down since, until a frame shows that was made for the screen as it is now
  if(!on_menu || frame_pixels() == on_menu_area) return;
  on_menu.reset();
  if(game) game->cancel_menu_touch();
}

void phone_app::touch(finger_id const which, double const x, double const y, double const at) {
  if(!game || was_flying || on_menu) return;
  on_menu = which;
  on_menu_since = at;
  on_menu_area = shown_area;
  attempt([&]{game->touch_menu(place_of(x, y), at);});
}

void phone_app::move(finger_id const which, double const x, double const y) {
  drop_moved_finger();
  if(on_menu == which) attempt([&]{game->move_on_menu(place_of(x, y));});
}

void phone_app::lift(finger_id const which, double const x, double const y, double const at) {
  drop_moved_finger();
  if(on_menu != which) return;
  on_menu.reset();
  attempt([&]{game->lift_from_menu(place_of(x, y), at - on_menu_since, at);});
}

void phone_app::cancel(finger_id const which) {
  if(on_menu != which) return;
  on_menu.reset();
  if(game) game->cancel_menu_touch();
}

void phone_app::leave() {
  on_menu.reset();
  buttons.let_go(system.time());
  system.draw_pad();
  attempt([&]{
    game->leave();
    // Flight is left now, even if it goes on again before a frame shows the menu.
    centre.shown({}, system.long_time());
  });
}

void phone_app::hold_sound(bool const held) {
  attempt([&]{game->hold_sound(held);});
}

void phone_app::change_view() {
  /// From the cockpit to the view from outside the aircraft, and back
  game->control(game->chasing() ? game::control_id::first_person : game::control_id::third_person);
}

void phone_app::act_on(pad_tap const tap) {
  switch(tap.button) {
  case pad_button::control:
    game->control(tap.control);
    break;
  case pad_button::view:
    change_view();
    break;
  case pad_button::recentre:
    centre.level(system.long_time());
    break;
  case pad_button::keyboard:
    system.show_keyboard(!system.typing());
    break;
  case pad_button::sensitivity: {
    auto const chosen{stepper.tap(sensitivity(), system.time())};
    if(!chosen) {
      system.announce("TAP AGAIN: TILT OFF", tilt_steps::asks_for);
      break;
    }
    system.keep(sensitivity_setting, *chosen);
    if(recorded) recorded->line("setting", "tilt={:.2f}", *chosen);
    system.announce(sensitivity_label(), 2.5);
    break;
  }
  case pad_button::telemetry:
    if(recorded) stop_session();
    else start_session();
    system.keep_flag(telemetry_setting, recorded != nullptr);
    label_recording();
    system.recording_changed();
    break;
  case pad_button::sending:
    system.change_sending();
    break;
  default:
    // For the page it stood beside, not one that another tap or a key has since led to.
    if(auto const key{key_of(tap.button)}; key && game->page_seen()) press_now(*key);
    break;
  }
}

void phone_app::refresh(double const at, double const interval) {
  if(!game) return;
  double const began{system.time()};
  bool shown{false};
  attempt([&]{shown = advance();});
  // Told now, not with the next frame: the app may be suspended before that, and never run again.
  note_chip();
  // A frame the screen never showed is not one: the next that is shown counts the whole wait since the last.
  if(!shown) return;
  // The time since the frame before was shown, and the time this one took the app.
  if(recorded && last_shown > 0) recorded->frame(at - last_shown, system.time() - began, interval);
  last_shown = at;
}

bool phone_app::advance() {
  /// Whether the frame was put on the screen
  // While the graphics chip is behind, none can be: the game's time stands still, so that nothing flies unseen.
  bool const behind{chip && chip->behind(system.long_time())};
  note_chip();
  if(behind) {
    if(chip->tries(system.long_time())) {
      system.present(given, given_area);
      unseen();
    }
    outlast_chip();
    return false;
  }
  stuck_at = stuck_for = 0;
  for(auto const tap : buttons.take_taps()) act_on(tap);
  // Out of the aircraft by that or by a key, or in or out in a frame that was dropped: the pad still shows what the pilot has left,
  // whose fingers do nothing to what comes.
  if(auto const afoot{game->walking()}; afoot && (*afoot ? buttons.flying().has_value() : buttons.walking().has_value())) buttons.let_go(system.time());
  hands held;
  // The walking hand pushes the pad's stick as a finger would.
  if(options.tilt_walk) buttons.push_stick(game->hand_push(), std::numeric_limits<double>::infinity(), system.time());
  held.touched = buttons.held_controls();
  auto const slid{buttons.slides(system.time())};
  held.throttle = slid.throttle;
  held.brakes = slid.brakes;
  held.slid_rudder = slid.rudder;
  held.drag = {.by{slid.view}, .held{slid.dragging}, .levels{centre.levelled()}};
  double const read_at{system.long_time()};
  held.tilt = centre.read(measured(), system.screen().tilt, sensitivity(), read_at);
  held.tilts = sensitivity() > 0;
  held.centres = centre.taken();
  if(auto const pressed_now{system.gamepad()}) {
    auto const pressed{gamepad.work(*pressed_now, was_flying, held)};
    for(int const key : pressed.keys) press_now(key);
    if(pressed.view) change_view();
  }
  held.keyboard = system.hardware_keyboard();
  double const now{system.time()};
  if(options.crash_at >= 0 && now - started >= options.crash_at) {
    std::cout << "Crashing, as --crash-at asks" << std::endl;
    volatile int *const nowhere{nullptr};
    *nowhere = 1;
  }
  if(options.stall_at >= 0 && stalled_until == 0 && now - started >= options.stall_at) {
    stalled_until = now + options.stall_for;
    system.stall_gpu(options.stall_for, options.stall_in_one);
  }
  auto const screen{system.screen()};
  game->set_menu_screen(fill_screen(screen.width, screen.height, screen.reach));
  shown_frame shown;
  if(!game->frame(now, held, shown)) {
    // The game ended: --seconds, a scene's end or Quit. An app may not close itself for good, but this one is done; a
    // still asked for and not yet made fails the run.
    bool const missed{!options.capture.empty() && !captured};
    if(missed) std::cout << "Could not capture " << options.capture << ": the run ended first" << std::endl;
    finish(missed ? EXIT_FAILURE : EXIT_SUCCESS);
    return false;
  }
  // Its work ended in an error, as when the system stops it: the processor draws from here on.
  if(std::string const failure{game->take_gpu_failure()}; !failure.empty()) {
    if(recorded) recorded->line("chip", "state=failed reason={}", telemetry::brief(failure));
    system.announce(simpler_looks, 5);
  }
  buttons.put_back(shown.undone);
  centre.shown({.started{shown.flight_started}, .flying{shown.flying && !shown.halted}, .radio{shown.radio}, .stepped_out{shown.stepped_out}, .boarded{shown.boarded},
                .aboard{shown.flying && !shown.walking}}, read_at);
  was_flying = shown.flying;
  shown_beside = !shown.flying && !shown.radio;                                // A radio message shows over the flight's last frame.
  shown_filling = shown.fills;
  shown_picture = shown.picture && !shown.back ? shown.size : render::video_size{0, 0};
  shown_places = shown.places;
  for(auto const &note : centre.take_notes()) {
    if(recorded) recorded->write("tilt", note);
  }
  // Each time on foot is a walk, however often it is paused, and also one that a dropped frame begins.
  if(shown.flight_started || shown.stepped_out || shown.boarded) hint_due = true;
  show_hint(shown, held);
  if(shown.dropped) return false;
  naming = shown.naming;
  if(!shown.menu_text && system.typing()) system.show_keyboard(false);
  if(shown.asks_typing) system.show_keyboard(true);
  buttons.show(scene_of(shown), system.time());
  // Leaving the aircraft shut it, which a still of it on foot is after.
  if(options.show_more && shown.stepped_out) buttons.show_more(true, system.time());
  buttons.read(shown.readings);
  system.draw_pad();
  auto const area{frame_pixels()};
  given = shown;
  given_area = area;
  bool const seen{system.present(shown, area)};
  if(!seen) {
    unseen();
  } else {
    game->frame_seen(system.time());
    buttons.seen(system.time());
    shown_size = shown.size;
    shown_area = area;
    if(!presented) std::cout << "presented: the first frame" << std::endl;
    presented = true;
    if(options.tell_taps) tell_taps();
  }
  if(!options.capture.empty() && !captured && game->ready_to_capture(now - started)) {
    captured = true;
    game->end_frame_timing();
    bool const written{write_capture()};
    // A still is all a capture without --seconds is for; a capture that failed fails the run at once.
    if(options.seconds <= 0 || !written) finish(written ? EXIT_SUCCESS : EXIT_FAILURE);
  }
  return seen;
}

void phone_app::show_hint(shown_frame const &shown, hands const &held) {
  /// A still of the controls shows it always
  if(shown.flying && shown.walking && shown.pages && hint.frame(shown.walked, std::exchange(hint_due, false), shown.dragged, shown.tilted)) {
    system.keep(hint_setting, hint.walks_seen());
    if(recorded) recorded->line("hint", "walks={} shown={:d}", hint.walks_seen(), hint.shows());
  }
  bool const tilts{held.tilt && !held.controller};
  buttons.tell(!hint.shows() && options.slides == slides_shown::none ? "" : tilts ? "Drag to look. Or tilt to turn." : "Drag to look.");
}

void phone_app::unseen() {
  /// The frame last made never reached the screen, so nothing on it can be meant
  game->drop_frame_timing();
  game->menu_unseen();
  buttons.unseen();
}

bool phone_app::write_capture() {
  // Within the documents, even where its path begins at the root.
  auto const file{documents / std::filesystem::path{options.capture}.relative_path()};
  auto const *const still{game->captured()};
  bool const written{still && system.write_still(*still, file)};
  std::cout << (written ? "Captured " : "Could not capture ") << file.string() << std::endl;
  return written;
}

} // namespace corncob::ios
