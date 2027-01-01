// Corncob Redux on Android phones and tablets: the game's side of GameActivity.java, which calls in here from Android's main
// thread alone, for every frame, finger, key and change of the screen, and is called back for what only Java can do. The game
// itself runs on a thread of its own, from which it calls back: the calls here only hand it what happened, and those that
// must wait for it, as the app is left, do so with a limit.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include <android/native_window_jni.h>
#include <jni.h>
#include <link.h>
#include "android_keys.h"
#include "device_motion.h"
#include "fingers.h"
#include "frame_pacer.h"
#include "game_thread.h"
#include "gamepad.h"
#include "log_lines.h"
#include "pad_drawing.h"
#include "pad_record.h"
#include "phone_app.h"
#include "platform/key_codes.h"
#include "scene_gate.h"
#include "screen_area.h"
#include "screen_presenter.h"
#include "sound_output.h"
#include "telemetry.h"

namespace corncob::android {

namespace {

namespace keys = platform::key;
namespace telemetry = ios::telemetry;
using platform::key_action;

double seconds_of(clockid_t const clock) {
  timespec now{};
  clock_gettime(clock, &now);
  return static_cast<double>(now.tv_sec) + static_cast<double>(now.tv_nsec) * 1e-9;
}

// The library's build ID, which the one with its symbols shares, for naming the calls of a crash's backtrace.
std::string build_id() {
  std::string found{"-"};
  dl_iterate_phdr([](dl_phdr_info *const info, std::size_t, void *const into){
    auto const here{reinterpret_cast<std::uintptr_t>(&seconds_of)};
    std::span const segments{info->dlpi_phdr, info->dlpi_phnum};
    bool ours{false};
    for(auto const &each : segments) {
      auto const from{info->dlpi_addr + each.p_vaddr};
      ours = ours || (each.p_type == PT_LOAD && here >= from && here < from + each.p_memsz);
    }
    if(!ours) return 0;
    for(auto const &each : segments) {
      if(each.p_type != PT_NOTE) continue;
      auto const *at{reinterpret_cast<char const *>(info->dlpi_addr + each.p_vaddr)};
      auto const *const end{at + each.p_memsz};
      while(at + sizeof(ElfW(Nhdr)) <= end) {
        ElfW(Nhdr) note{};
        std::memcpy(&note, at, sizeof(note));
        auto const *const name{at + sizeof(note)};
        auto const *const data{name + ((note.n_namesz + 3U) & ~3U)};
        if(note.n_type == NT_GNU_BUILD_ID && data + note.n_descsz <= end) {
          std::string text;
          for(char const byte : std::string_view{data, note.n_descsz}) text += std::format("{:02x}", static_cast<unsigned char>(byte));
          *static_cast<std::string *>(into) = text;
          return 1;
        }
        at = data + ((note.n_descsz + 3U) & ~3U);
      }
    }
    return 1;
  }, &found);
  return found;
}

// GameActivity's methods that are called from here, found once.
struct activity_methods {
  jmethodID announce;
  jmethodID show_keyboard;
  jmethodID is_typing;
  jmethodID setting;
  jmethodID keep;
  jmethodID feel;
  jmethodID redraw_pad;
  jmethodID write_still;
  jmethodID failed;
  jmethodID stopped;
  jmethodID leave;
};
// PadView's, by which the pad is drawn.
struct canvas_methods {
  jmethodID box;
  jmethodID words;
  jmethodID begin_shape;
  jmethodID add_step;
  jmethodID end_shape;
};
JavaVM *machine{nullptr};                                                      // All of these are set once, as the library is loaded.
activity_methods on_activity{};
canvas_methods on_canvas{};

// Android's Canvas, by way of PadView.
class java_canvas final : public pad_canvas {
private:
  JNIEnv *env;
  jobject view;

public:
  java_canvas(JNIEnv *const env, jobject const view) : env{env}, view{view} {}

  void box(ios::menu_place const &at, double const corner, argb const fill, argb const edge, double const edge_width) override {
    env->CallVoidMethod(view, on_canvas.box, static_cast<jfloat>(at.left), static_cast<jfloat>(at.top), static_cast<jfloat>(at.width), static_cast<jfloat>(at.height),
                        static_cast<jfloat>(corner), static_cast<jint>(fill), static_cast<jint>(edge), static_cast<jfloat>(edge_width));
  }
  void words(std::string const &text, ios::menu_place const &at, double const size, double const least, argb const colour, bool const even) override {
    jstring const given{env->NewStringUTF(text.c_str())};
    env->CallVoidMethod(view, on_canvas.words, given, static_cast<jfloat>(at.left), static_cast<jfloat>(at.top), static_cast<jfloat>(at.width), static_cast<jfloat>(at.height),
                        static_cast<jfloat>(size), static_cast<jfloat>(least), static_cast<jint>(colour), static_cast<jboolean>(even));
    env->DeleteLocalRef(given);
  }
  void shape(std::span<ios::outline_step const> const steps, argb const colour, double const line_width) override {
    env->CallVoidMethod(view, on_canvas.begin_shape);
    for(auto const &[what, points] : steps) {
      env->CallVoidMethod(view, on_canvas.add_step, static_cast<jint>(what), static_cast<jfloat>(points[0].x), static_cast<jfloat>(points[0].y),
                          static_cast<jfloat>(points[1].x), static_cast<jfloat>(points[1].y), static_cast<jfloat>(points[2].x), static_cast<jfloat>(points[2].y));
    }
    env->CallVoidMethod(view, on_canvas.end_shape, static_cast<jint>(colour), static_cast<jfloat>(line_width));
  }
};

// What GameActivity knows of the app and the device, for a session's record.
struct device_facts {
  std::string version;
  std::string build;
  std::string model;
  std::string release;
  bool emulator{false};
};

// The Java machine's side of the thread that this is called on.
JNIEnv *java_here() {
  struct attached {
    JNIEnv *env{nullptr};

    attached() {machine->AttachCurrentThread(&env, nullptr);}
    // A thread must not end while it is still Java's too.
    ~attached() {machine->DetachCurrentThread();}
  };
  thread_local attached here;
  return here.env;
}

void with_text(JNIEnv *const env, std::string const &text, auto const &work) {
  jstring const given{env->NewStringUTF(text.c_str())};
  work(given);
  // A Java method that threw is said in the log, and is no failure of the game's.
  if(env->ExceptionCheck()) {
    env->ExceptionDescribe();
    env->ExceptionClear();
  }
  env->DeleteLocalRef(given);
}

// A Java object kept from being collected, until let go of on the game's thread.
using global_reference = std::shared_ptr<std::remove_pointer_t<jobject>>;
global_reference keep_object(JNIEnv *const env, jobject const object) {
  return {env->NewGlobalRef(object), [](jobject const kept){java_here()->DeleteGlobalRef(kept);}};
}

// What the game has for Android's main thread, which looks whenever it likes.
class shown_state {
private:
  std::mutex guard;                                                            // Held only to put or take one of what follows.
  std::shared_ptr<pad_record const> pad{std::make_shared<pad_record>()};
  std::vector<jint> kept_off;                                                  // Of the back gesture: see android_app::exclusions.

public:
  void set(std::shared_ptr<pad_record const> drawing, std::vector<jint> edges) {
    std::lock_guard const lock{guard};
    pad = std::move(drawing);
    kept_off = std::move(edges);
  }
  std::shared_ptr<pad_record const> drawing() {
    std::lock_guard const lock{guard};
    return pad;
  }
  std::vector<jint> exclusions() {
    std::lock_guard const lock{guard};
    return kept_off;
  }
};

// The game's app with Android around it, all of it on the game's thread.
class android_app final : public ios::phone_system {
private:
  JNIEnv *env{java_here()};
  global_reference kept;
  jobject activity{kept.get()};
  std::shared_ptr<shown_state> to_show;
  device_facts facts;
  screen_presenter presenter;
  device_motion moved;
  frame_pacer pacer;
  screen_facts shape;
  std::string layout_noted;
  pad_drawing drawing;
  scene_gate gate;
  ios::pad pad;
  // These use what is above, and so go before it.
  std::optional<ios::phone_app> app;
  std::optional<fingers> touched;

  void returned() {
    if(!env->ExceptionCheck()) return;
    env->ExceptionDescribe();
    env->ExceptionClear();
  }

  // What the screen, the buttons' drawing and the sound have kept the game waiting for, or would have: said in the log and the session's record.
  void note_waits() {
    for(auto const &note : {presenter.note(), presenter.gpu_note(time()), sound_note(), gate.note(time())}) {
      if(note) tell_wait(*note);
    }
  }
  void tell_wait(std::string const &note) {
    std::cerr << "WARNING: the system is slow: " << note << std::endl;
    if(auto *const session{app ? app->session() : nullptr}) session->write("wait", note);
  }

  // Has Android draw the buttons, and say when they are on their way to the screen, by that number, if it isn't 0.
  void redraw_pad(int const number) {
    auto const record{std::make_shared<pad_record>()};
    // Before the first scene the pad has the menus' buttons, which may not be the ones to come.
    if(gate.begun()) pad_drawing::draw(pad, *record);
    to_show->set(record, exclusions());
    env->CallVoidMethod(activity, on_activity.redraw_pad, static_cast<jint>(number));
    returned();
  }

  void note_layout() {
    auto *const session{app ? app->session() : nullptr};
    if(!session) return;
    auto const &[width, height, clear, reach, scale, tilt, refresh]{shape};
    std::string const layout{std::format("screen={:.0f}x{:.0f} view={:.0f}x{:.0f} safe={:.0f},{:.0f},{:.0f},{:.0f} orientation={} turnable={:d}", tilt.width / scale,
                                         tilt.height / scale, width, height, clear.top, clear.left, height - clear.top - clear.height, width - clear.left - clear.width,
                                         tilt.orientation == TILT_LANDSCAPE_LEFT ? "landscape_left" : "landscape_right", tilt.quarters != 0)};
    if(layout == layout_noted) return;
    layout_noted = layout;
    session->write("layout", layout);
  }

public:
  android::gamepad sticks;
  bool keyboard{false};                                                        // One with letters is connected.

  android_app(global_reference owner, std::shared_ptr<shown_state> shown, device_facts about, ios::launch_options options, std::filesystem::path const &documents) :
    kept{std::move(owner)},
    to_show{std::move(shown)},
    facts{std::move(about)} {
    std::cout << "screen drawn with " << presenter.device() << std::endl;
    pad.felt = [this](ios::pad::feeling const what){
      env->CallVoidMethod(activity, on_activity.feel, static_cast<jint>(what));
      returned();
    };
    presenter.on_giving_up([this](std::string const &note){tell_wait(note);});
    app.emplace(*this, pad, std::move(options), documents, &presenter, nullptr);
    touched.emplace(pad, *app);
  }
  ~android_app() override {
    touched.reset();
    app.reset();
  }

  double time() override {return seconds_of(CLOCK_MONOTONIC);}
  double long_time() override {return seconds_of(CLOCK_BOOTTIME);}
  ios::phone_screen screen() override {
    return {.width{shape.width}, .height{shape.height}, .clear{shape.clear}, .reach{shape.reach}, .scale{shape.scale}, .tilt{shape.tilt}};
  }
  std::optional<ios::motion_sample> motion() override {return moved.sample();}
  bool measures_tilt() override {return moved.measures();}
  std::optional<ios::controller_state> gamepad() override {return sticks.state();}
  bool hardware_keyboard() override {return keyboard;}
  bool present(ios::shown_frame const &frame, ios::frame_area const &area) override {
    // The pad has the frame's scene by now. A frame held back is one the screen never showed, as one it took too long for is.
    if(auto const number{gate.draws(pad.context(), time())}) redraw_pad(*number);
    return gate.open(time()) && presenter.present(frame, area);
  }
  void draw_pad() override {
    if(!drawing.changed(pad)) return;
    redraw_pad(0);
    // Where MORE is, for the runs in an emulator, which tap it at its upper edge.
    auto const more{std::ranges::find(pad.keys(), ios::pad_tap{ios::pad_button::more}, &ios::pad_key::id)};
    if(more == pad.keys().end()) return;
    auto const &[left, top, width, height]{more->frame};
    std::string said{std::format("MORE: {:.1f} {:.1f} {:.1f} {:.1f}", left, top, width, height)};
    if(said != more_reported) std::cout << said << std::endl;
    more_reported = std::move(said);
  }
  void announce(std::string const &words, double const seconds) override {
    with_text(env, words, [&](jstring const given){env->CallVoidMethod(activity, on_activity.announce, given, static_cast<jdouble>(seconds));});
  }
  bool typing() override {
    bool const typing{env->CallBooleanMethod(activity, on_activity.is_typing) == JNI_TRUE};
    returned();
    return typing;
  }
  void show_keyboard(bool const shown) override {
    env->CallVoidMethod(activity, on_activity.show_keyboard, static_cast<jboolean>(shown));
    returned();
  }
  std::optional<double> setting(std::string_view const name) override {
    double kept{std::nan("")};
    with_text(env, std::string{name}, [&](jstring const given){kept = env->CallDoubleMethod(activity, on_activity.setting, given);});
    return std::isnan(kept) ? std::nullopt : std::optional{kept};
  }
  void keep(std::string_view const name, double const value) override {
    with_text(env, std::string{name}, [&](jstring const given){env->CallVoidMethod(activity, on_activity.keep, given, static_cast<jdouble>(value));});
  }
  std::optional<bool> flag(std::string_view const name) override {
    auto const kept{setting(name)};
    return kept ? std::optional{*kept != 0} : std::nullopt;
  }
  void keep_flag(std::string_view const name, bool const on) override {keep(name, on ? 1 : 0);}
  void describe(telemetry::recorder &session) override {
    session.line("app", "version={} build={} uuid={}", telemetry::token(facts.version), telemetry::token(facts.build), build_id());
    session.line("device", "model={} kind=Android os=Android version={} simulator={:d}", telemetry::token(facts.model), telemetry::token(facts.release), facts.emulator);
    auto const &tilt{shape.tilt};
    session.line("display", "points={:.0f}x{:.0f} pixels={:.0f}x{:.0f} scale={:.2f} max_fps={:.0f}", tilt.width / shape.scale, tilt.height / shape.scale, tilt.width, tilt.height,
                 shape.scale, shape.refresh);
  }
  void describe_state(telemetry::recorder &session) override {
    // The manifest keeps everything of the app's out of Android's backups.
    session.line("storage", "backed_up=0");
    layout_noted.clear();
    note_layout();
  }
  bool write_still(render::framebuffer const &frame, std::filesystem::path const &file) override {
    if(frame.pixels.empty()) return false;
    jobject const pixels{env->NewDirectByteBuffer(const_cast<render::rgba_pixel *>(frame.pixels.data()), static_cast<jlong>(frame.pixels.size() * sizeof(frame.pixels[0])))};
    bool written{false};
    with_text(env, file.string(), [&](jstring const given){
      written = env->CallBooleanMethod(activity, on_activity.write_still, pixels, static_cast<jint>(frame.width), static_cast<jint>(frame.height), given) == JNI_TRUE;
    });
    env->DeleteLocalRef(pixels);
    return written;
  }
  void stopped(std::string const &reason) override {
    std::cerr << "ERROR: " << reason << std::endl;
    with_text(env, reason, [&](jstring const given){env->CallVoidMethod(activity, on_activity.stopped, given);});
  }
  void leave(int const status) override {
    // The test waits for this line.
    std::cout << "ended with status " << status << std::endl;
    env->CallVoidMethod(activity, on_activity.leave);
    returned();
  }

  void start() {app->start();}
  void show_on(ANativeWindow *const window) {
    presenter.show_on(window);
    note_waits();
  }
  void set_screen(screen_facts const &now) {
    shape = now;
    pacer.set_refresh(now.refresh);
    auto const &screen{shape};
    pad.resize(screen.width, screen.height, screen.reach, time());
    app->resized();
    note_layout();
    draw_pad();
    std::string said{std::format("screen: {:.0f}x{:.0f} points at {:.6g}x, clear {:.0f},{:.0f} {:.0f}x{:.0f}, buttons within {:.0f},{:.0f} {:.0f}x{:.0f}, {}, "
                                 "mounted {} quarters, {:.0f} Hz",
                                 screen.width, screen.height, screen.scale, screen.clear.left, screen.clear.top, screen.clear.width, screen.clear.height, screen.reach.left,
                                 screen.reach.top, screen.reach.width, screen.reach.height, screen.tilt.orientation == TILT_LANDSCAPE_LEFT ? "landscape left" : "landscape right",
                                 screen.tilt.quarters, shape.refresh)};
    if(said != reported) std::cout << said << std::endl;
    reported = std::move(said);
  }
  void refresh(double const at) {
    note_waits();
    // While the GPU is behind, the game waits a refresh, and not for the GPU.
    if(presenter.shows() && pacer.due(at) && presenter.takes(time())) {
      app->refresh(at, pacer.interval());
      presenter.give(time());
    }
  }
  void pad_shown(int const number) {gate.shown(number, time());}
  device_motion &motions() {return moved;}
  fingers &touches() {return *touched;}
  ios::phone_app &game() {return *app;}
  // A character of the on-screen keyboard. Names are typed in capitals, as on the original's keyboard.
  void type(char32_t const character) {
    bool const small{character >= U'a' && character <= U'z'};
    app->type(small && app->wants_capitals() ? character - U'a' + U'A' : character);
  }
  void note_wait(std::string const &note) {
    if(auto *const session{app->session()}) session->write("wait", note);
  }
  // The places, in pixels, that Android's back gesture is kept off: four numbers each, left, top, right and bottom.
  std::vector<jint> exclusions() const {
    std::vector<ios::menu_place> controls;
    for(auto const &key : pad.keys()) controls.push_back(key.frame);
    if(auto const &flying{pad.flying()}) {
      if(pad.throttle_shown()) controls.push_back(flying->throttle);
      if(pad.rudder_shown()) controls.push_back(flying->rudder);
    }
    if(pad.stick_shown()) controls.push_back(pad.walking()->stick_reach);
    std::vector<jint> edges;
    for(auto const &[left, top, width, height] : gesture_exclusions(controls, shape)) {
      for(double const edge : {left, top, left + width, top + height}) edges.push_back(static_cast<jint>(std::lround(edge * shape.scale)));
    }
    return edges;
  }
  // What Android tells of the app's comings and goings.
  void note_state(std::string_view const state) {
    app->break_frames();
    pacer.start_afresh();
    if(state == "background") note_waits();
    if(auto *const session{app->session()}) {
      session->line("app", "state={}", state);
      // Android may end an app in the background at any time: what it has recorded is written first.
      if(state == "background") session->flush();
    }
  }
  void let_go() {
    moved.forget();
    sticks.let_go();
    app->leave();
  }

private:
  std::string reported;                                                        // The screen as last printed,
  std::string more_reported;                                                   // and where MORE was.
};

double constexpr late{1};                                                      // Seconds for a frame, or for anything else the game does.
// Seconds that Android's main thread waits for the game at the most between two frames asked for, however often it must: as
// the app is left its surface goes, all is written and the game may end, and Android wants an answer within 5.
double constexpr longest_wait{2};
double wait_left{longest_wait};                                                // The main thread's.

std::unique_ptr<android_app> running;                                          // The game's thread's alone.
std::shared_ptr<shown_state> shown;                                            // The main thread's, of the game it began last.

// One thread for one game after another, so that two are never there at once.
game_thread &game_side() {
  static game_thread &thread{*new game_thread{late, [](double const at){
    if(running) running->refresh(at);
  }}};
  return thread;
}

// Waits until the game has done all it was given, or no wait is left.
void wait_for_game() {
  double const began{seconds_of(CLOCK_MONOTONIC)};
  game_side().wait(wait_left);
  wait_left = std::max(wait_left - (seconds_of(CLOCK_MONOTONIC) - began), 0.0);
}

// Has the game do so on its own thread, if there is one by then.
void have_game(auto work) {
  game_side().give([work = std::move(work)]{
    if(running) work(*running);
  });
}

std::string text_of(JNIEnv *const env, jstring const given) {
  if(!given) return {};
  char const *const characters{env->GetStringUTFChars(given, nullptr)};
  if(!characters) return {};
  std::string text{characters};
  env->ReleaseStringUTFChars(given, characters);
  return text;
}

// The game begins, and says by itself if it can't.
void create(JNIEnv *const env, jclass, jobject const activity, jstring const saves, jstring const documents, jstring const arguments, jstring const version, jstring const build,
            jstring const model, jstring const release, jboolean const emulator) {
  log_standard_output();
  telemetry::install_crash_handler();
  shown = std::make_shared<shown_state>();
  game_side().give([state = shown, activity = keep_object(env, activity), saves = text_of(env, saves), folder = std::filesystem::path{text_of(env, documents)},
                    arguments = text_of(env, arguments),
                    about = device_facts{.version{text_of(env, version)}, .build{text_of(env, build)}, .model{text_of(env, model)}, .release{text_of(env, release)},
                                         .emulator{emulator == JNI_TRUE}}]{
    running.reset();
    try {
      std::vector<std::string> words;
      std::istringstream given{arguments};
      for(std::string word; given >> word;) words.push_back(word);
      auto options{ios::parse_launch_options(words)};
      // A folder asked for by name is one of the app's own.
      options.save_directory = options.save_directory ? folder / *options.save_directory : std::filesystem::path{saves};
      running = std::make_unique<android_app>(activity, state, about, std::move(options), folder);
    } catch(std::exception const &error) {
      std::cerr << "ERROR: " << error.what() << std::endl;
      auto *const env{java_here()};
      with_text(env, error.what(), [&](jstring const why){env->CallVoidMethod(activity.get(), on_activity.failed, why);});
    }
  });
}

void destroy(JNIEnv *, jclass) {
  game_side().skip();
  game_side().give([]{running.reset();});
  wait_for_game();
}

void start(JNIEnv *, jclass) {
  have_game([](android_app &game){game.start();});
}

void set_surface(JNIEnv *const env, jclass, jobject const surface) {
  ANativeWindow *const window{surface ? ANativeWindow_fromSurface(env, surface) : nullptr};
  if(!window) game_side().skip();
  game_side().give([window]{
    if(running) running->show_on(window);
    // The surface made on it keeps it.
    if(window) ANativeWindow_release(window);
  });
  // Android wants nothing drawn on a surface once it has been told that this is so.
  if(!window) wait_for_game();
}

// The screen, in pixels, as Android has it: the window's size and what of it is taken at the left, top, right and bottom, by
// the camera's hole and by the system's gestures; the radius of its corners; and the panel's own size.
void set_screen(JNIEnv *const env, jclass, jint const width, jint const height, jfloat const density, jintArray const cutout, jintArray const corners, jintArray const gestures,
                jint const rotation, jfloat const refresh, jint const mounted_width, jint const mounted_height) {
  if(width <= 0 || height <= 0) return;
  auto four{[&](jintArray const from){
    std::array<jint, 4> values{};
    env->GetIntArrayRegion(from, 0, 4, values.data());
    return std::array<double, 4>{static_cast<double>(values[0]), static_cast<double>(values[1]), static_cast<double>(values[2]), static_cast<double>(values[3])};
  }};
  window_facts window{
    .width{static_cast<double>(width)},
    .height{static_cast<double>(height)},
    .density{density},
    .cutout{four(cutout)},
    .corners{four(corners)},
    .gestures{four(gestures)},
    .rotation{rotation},
    .refresh{refresh},
    .mounted_width{static_cast<double>(mounted_width)},
    .mounted_height{static_cast<double>(mounted_height)},
  };
  window.gestures = gestures_taken(window);
  auto const measured{measure_screen(window)};
  have_game([measured](android_app &game){game.set_screen(measured);});
}

jintArray exclusions(JNIEnv *const env, jclass) {
  auto const edges{shown ? shown->exclusions() : std::vector<jint>{}};
  jintArray const given{env->NewIntArray(static_cast<jsize>(edges.size()))};
  if(given) env->SetIntArrayRegion(given, 0, static_cast<jsize>(edges.size()), edges.data());
  return given;
}

void frame(JNIEnv *, jclass, jlong const nanoseconds) {
  if(auto const note{game_side().note()}) {
    std::cerr << "WARNING: the system is slow: " << *note << std::endl;
    have_game([note = *note](android_app &game){game.note_wait(note);});
  }
  wait_left = longest_wait;
  game_side().refresh(static_cast<double>(nanoseconds) * 1e-9);
}

void draw(JNIEnv *const env, jclass, jobject const view) {
  if(!shown) return;
  java_canvas canvas{env, view};
  shown->drawing()->play(canvas);
}

void pad_shown(JNIEnv *, jclass, jint const number) {
  have_game([number](android_app &game){game.pad_shown(number);});
}

// A finger: 0 down, 1 up, 2 moved, 3 taken back by the system, 4 all of them taken back.
void touch(JNIEnv *, jclass, jint const action, jint const which, jfloat const x, jfloat const y, jdouble const at) {
  have_game([=](android_app &game){
    auto &fingers{game.touches()};
    double const now{game.time()};
    switch(action) {
    case 0:
      fingers.down(which, x, y, at, now);
      break;
    case 1:
      fingers.lift(which, x, y, at, now);
      break;
    case 2:
      fingers.move(which, x, y, at, now);
      break;
    case 3:
      fingers.cancel(which, at, now);
      break;
    default:
      fingers.cancel(at, now);
      break;
    }
    game.draw_pad();
  });
}

// Whether the key is the game's.
jboolean key(JNIEnv *, jclass, jint const code, jint const action, jint const meta, jint const typed) {
  int const known{glfw_key(code)};
  if(known == keys::unbound) return JNI_FALSE;
  auto const change{action == 0 ? key_action::release : action == 1 ? key_action::press : key_action::repeat};
  have_game([=](android_app &game){game.game().key(known, change, glfw_modifiers(meta), static_cast<char32_t>(typed), false);});
  return JNI_TRUE;
}

jboolean button(JNIEnv *, jclass, jint const code, jboolean const down) {
  if(!gamepad::has(code)) return JNI_FALSE;
  have_game([=](android_app &game){game.sticks.button(code, down == JNI_TRUE);});
  return JNI_TRUE;
}

void axes(JNIEnv *, jclass, jfloat const x, jfloat const y, jfloat const z, jfloat const left_trigger, jfloat const right_trigger, jfloat const hat_x, jfloat const hat_y) {
  have_game([=](android_app &game){game.sticks.move({x, y, z, left_trigger, right_trigger, hat_x, hat_y});});
}

void controllers(JNIEnv *, jclass, jint const count) {
  have_game([=](android_app &game){game.sticks.connect(count);});
}

void keyboard(JNIEnv *, jclass, jboolean const any) {
  have_game([=](android_app &game){game.keyboard = any == JNI_TRUE;});
}

void type(JNIEnv *, jclass, jint const character) {
  have_game([=](android_app &game){game.type(static_cast<char32_t>(character));});
}

// Android's back gesture or button: what Escape is, the menu from flight, and from a page of the menu the one before it.
void back(JNIEnv *, jclass) {
  have_game([](android_app &game){game.game().press(keys::escape);});
}

// A measure of one of the device's sensors: 0 gravity, 1 acceleration, 2 rotation.
void sensed(JNIEnv *, jclass, jint const sensor, jfloat const x, jfloat const y, jfloat const z, jlong const nanoseconds) {
  double const at{static_cast<double>(nanoseconds) * 1e-9};
  have_game([=](android_app &game){
    auto &motions{game.motions()};
    if(sensor == 0) motions.gravity(x, y, z, at);
    else if(sensor == 1) motions.acceleration(x, y, z, at);
    else motions.rotation(x, y, z, at);
  });
}

void sensors(JNIEnv *, jclass, jboolean const any) {
  have_game([=](android_app &game){game.motions().set_measures(any == JNI_TRUE);});
}

void leave(JNIEnv *, jclass) {
  have_game([](android_app &game){game.let_go();});
}

void hold_sound(JNIEnv *, jclass, jboolean const held) {
  have_game([=](android_app &game){game.game().hold_sound(held == JNI_TRUE);});
}

void state(JNIEnv *const env, jclass, jstring const name) {
  auto const text{text_of(env, name)};
  bool const left{text == "background"};
  // No frame begins once the app is off the screen.
  if(left) game_side().skip();
  have_game([text](android_app &game){game.note_state(text);});
  // Android may end the app at any time from here, so it isn't told to go on until all is written.
  if(left) wait_for_game();
}

} // anonymous namespace

} // namespace corncob::android

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM *const loader, void *) {
  using namespace corncob::android;
  machine = loader;
  JNIEnv *env{nullptr};
  if(machine->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
  jclass const game{env->FindClass("io/github/horststaley/corncobredux/Game")};
  jclass const activity{env->FindClass("io/github/horststaley/corncobredux/GameActivity")};
  jclass const view{env->FindClass("io/github/horststaley/corncobredux/PadView")};
  if(!game || !activity || !view) return JNI_ERR;
  auto native{[](char const *const name, char const *const signature, auto *const function){
    return JNINativeMethod{const_cast<char *>(name), const_cast<char *>(signature), reinterpret_cast<void *>(function)};
  }};
  std::array const methods{
    native("create",
           "(Lio/github/horststaley/corncobredux/GameActivity;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;"
           "Ljava/lang/String;Z)V", &create),
    native("destroy", "()V", &destroy),
    native("start", "()V", &start),
    native("setSurface", "(Landroid/view/Surface;)V", &set_surface),
    native("setScreen", "(IIF[I[I[IIFII)V", &set_screen),
    native("exclusions", "()[I", &exclusions),
    native("frame", "(J)V", &frame),
    native("draw", "(Lio/github/horststaley/corncobredux/PadView;)V", &draw),
    native("padShown", "(I)V", &pad_shown),
    native("touch", "(IIFFD)V", &touch),
    native("key", "(IIII)Z", &key),
    native("button", "(IZ)Z", &button),
    native("axes", "(FFFFFFF)V", &axes),
    native("controllers", "(I)V", &controllers),
    native("keyboard", "(Z)V", &keyboard),
    native("type", "(I)V", &type),
    native("back", "()V", &back),
    native("sensed", "(IFFFJ)V", &sensed),
    native("sensors", "(Z)V", &sensors),
    native("leave", "()V", &leave),
    native("holdSound", "(Z)V", &hold_sound),
    native("state", "(Ljava/lang/String;)V", &state),
  };
  if(env->RegisterNatives(game, methods.data(), static_cast<jint>(methods.size())) != JNI_OK) return JNI_ERR;
  on_activity = {
    .announce{env->GetMethodID(activity, "announce", "(Ljava/lang/String;D)V")},
    .show_keyboard{env->GetMethodID(activity, "showKeyboard", "(Z)V")},
    .is_typing{env->GetMethodID(activity, "isTyping", "()Z")},
    .setting{env->GetMethodID(activity, "setting", "(Ljava/lang/String;)D")},
    .keep{env->GetMethodID(activity, "keep", "(Ljava/lang/String;D)V")},
    .feel{env->GetMethodID(activity, "feel", "(I)V")},
    .redraw_pad{env->GetMethodID(activity, "redrawPad", "(I)V")},
    .write_still{env->GetMethodID(activity, "writeStill", "(Ljava/nio/ByteBuffer;IILjava/lang/String;)Z")},
    .failed{env->GetMethodID(activity, "failed", "(Ljava/lang/String;)V")},
    .stopped{env->GetMethodID(activity, "stopped", "(Ljava/lang/String;)V")},
    .leave{env->GetMethodID(activity, "leave", "()V")},
  };
  on_canvas = {
    .box{env->GetMethodID(view, "box", "(FFFFFIIF)V")},
    .words{env->GetMethodID(view, "words", "(Ljava/lang/String;FFFFFFIZ)V")},
    .begin_shape{env->GetMethodID(view, "beginShape", "()V")},
    .add_step{env->GetMethodID(view, "addStep", "(IFFFFFF)V")},
    .end_shape{env->GetMethodID(view, "endShape", "(IF)V")},
  };
  // A method that isn't there has left an exception, which fails the library's loading.
  return env->ExceptionCheck() ? JNI_ERR : JNI_VERSION_1_6;
}
