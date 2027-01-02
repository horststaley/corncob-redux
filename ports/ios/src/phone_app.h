#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include "controller.h"
#include "launch_options.h"
#include "menu_settings.h"
#include "pad.h"
#include "platform/key_codes.h"
#include "render/framebuffer.h"
#include "render/video_mode.h"
#include "telemetry.h"
#include "tilt_centre.h"
#include "touch_game.h"

namespace corncob::metal {
class chip_watch;
} // namespace corncob::metal

namespace corncob::ios {

// Where a frame of this size is shown in the area: as large as fits, square pixels, centred, in the area's units; none
// for a frame of no size. One made to fill the area does, though a frame of whole pixels has its shape only to within one.
std::optional<frame_area> place_frame(frame_area const &area, render::video_size size, bool fills = false);

// The app's part of the screen now, in points.
struct phone_screen {
  double width{0};
  double height{0};
  menu_place clear{};                                                          // Clear of the notch and the rounded corners: the game's picture's,
  menu_place reach{};                                                          // and the buttons' and the menus', within it.
  double scale{1};                                                             // Pixels a point.
  tilt_screen tilt;                                                            // As the tilt's centre goes by it.
};

// What the game's app needs of the phone's own system. Times are seconds of the clock that touches are timed by.
class phone_system {
public:
  virtual ~phone_system() = default;

  virtual double time() = 0;
  // A clock that runs on while the device sleeps, as a pause may be spent, which the other may not.
  virtual double long_time() = 0;
  virtual phone_screen screen() = 0;

  // The latest measure of how the device is held, in its own axes; none if there is none, or without a time.
  virtual std::optional<motion_sample> motion() = 0;
  virtual bool measures_tilt() = 0;
  // The game controller in use, if one is.
  virtual std::optional<controller_state> gamepad() = 0;
  // Whether a hardware keyboard is connected, for the controls to show its keys.
  virtual bool hardware_keyboard() {return false;}

  // Puts a frame on the screen, in the area, in the screen's pixels; false if it could not be.
  virtual bool present(shown_frame const &frame, frame_area const &area) = 0;
  // Brings what is drawn of the pad up to it.
  virtual void draw_pad() = 0;
  // Shows a few words over everything for so long.
  virtual void announce(std::string const &words, double seconds) = 0;
  // The on-screen keyboard: whether it is up, and to put it up or away.
  virtual bool typing() = 0;
  virtual void show_keyboard(bool shown) = 0;

  // A setting kept from run to run; none if it never was.
  virtual std::optional<double> setting(std::string_view name) = 0;
  virtual void keep(std::string_view name, double value) = 0;
  // One that is on or off, which a system may keep as such.
  virtual std::optional<bool> flag(std::string_view name) = 0;
  virtual void keep_flag(std::string_view name, bool on) = 0;
  // SEND was tapped.
  virtual void change_sending() {}
  // Whether sessions can be sent, so that the pad may show SEND.
  virtual bool sends() {return false;}

  // Writes what the system knows into a session just begun: first the app, the device and its screen, and, once the app has
  // told of its controls, how the device is now, such as its power, its controllers and the layout.
  virtual void describe(telemetry::recorder &session) = 0;
  virtual void describe_state(telemetry::recorder &session) = 0;
  // Whether a session is recorded has changed, or one is about to be closed for good.
  virtual void recording_changed() {}

  // Writes a frame as a PNG; false if it could not be.
  virtual bool write_still(render::framebuffer const &frame, std::filesystem::path const &file) = 0;
  // Keeps the graphics chip from finishing anything for so long, for --stall-chip; in one wait, which the system may end
  // sooner, for --stall-in-one.
  virtual void stall_gpu(double, bool) {}
  // Sets up the way to the screen and to the graphics chip again, the chip having been stuck for seconds: gives the new
  // queue, or null if it could not. The old ones are left as they are, never freed, as the chip may still use them.
  virtual void *renew_graphics() {return nullptr;}
  // The game failed, and runs no more: says why.
  virtual void stopped(std::string const &reason) = 0;
  // The game has ended, and the app with it.
  virtual void leave(int status) = 0;
};

// The game as an app on a phone: what its fingers, buttons, keys, controller and tilt do each frame, the session's record,
// and stopping, saying why, on a failure. Plain C++, so that the iPhone's and the Android phone's apps are one here. What is
// the system's is behind phone_system, and both the pad and the system outlive it.
class phone_app {
public:
  using finger_id = pad::finger_id;

  // Throws std::exception saying why the game cannot start. device, queue and chip are the GPU renderer's, as touch_game has it. While
  // the chip is behind, told by long_time's clock, the game's time stands still and no frame is made; stuck for 5 seconds,
  // the graphics are set up again, twice in a play at most, the second time with the processor drawing for the rest of it.
  phone_app(phone_system &system, pad &buttons, launch_options options, std::filesystem::path documents, void *device, void *queue, metal::chip_watch *chip = nullptr);
  ~phone_app();
  phone_app(phone_app const &) = delete;
  phone_app &operator=(phone_app const &) = delete;

  // The app is on the screen: the session's record begins, if it is on, and so does time.
  void start();
  // Whether the game runs: not once it ended or failed.
  bool runs() const noexcept {return game != nullptr;}
  // The part of the screen given by the system has changed, or may have.
  void resized();
  // A refresh of the display, at a time of its own clock, the next so long after: a frame of the game is made and shown.
  void refresh(double at, double interval);
  // The time from here isn't a frame's, as while the app is left.
  void break_frames() {last_shown = 0;}

  // A key of a hardware keyboard, by its GLFW code, with the printable ASCII character it types, or 0. through_typing says
  // that the on-screen keyboard takes such keys itself, and gives them as text. False if it isn't the game's.
  bool key(int code, platform::key_action change, int modifiers, char32_t typed, bool through_typing);
  // A key pressed and let go.
  void press(int code);
  // Text typed on the on-screen keyboard, a character at a time, a new line as the key it is. Names are typed in capitals:
  // the menus' font has no lower case.
  void type(char32_t character);
  bool wants_capitals() const noexcept {return naming;}

  // A finger that is on none of the pad's buttons, in points. One at a time works the menus; in flight they do nothing.
  void touch(finger_id which, double x, double y, double at);
  void move(finger_id which, double x, double y);
  void lift(finger_id which, double x, double y, double at);
  void cancel(finger_id which);
  // The app is left, for another or a call: flight pauses, and everything held is let go of, as its end may never come.
  void leave();
  // Keeps the sound closed, or lets it open again.
  void hold_sound(bool held);

  // The session being recorded, or null, and whether one is meant to be, as after one closed in a long absence.
  telemetry::recorder *session() noexcept {return recorded.get();}
  bool logs() const noexcept {return logging;}
  // Closes the session, as the absence is a long one, and after it goes on with the play's next.
  void part();
  void rejoin();

private:
  phone_system &system;
  pad &buttons;
  metal::chip_watch *chip;
  launch_options options;
  std::filesystem::path documents;
  std::unique_ptr<touch_game> game;
  tilt_centre centre;
  unsigned int levels{0};                                                      // How often LEVEL was pressed on foot.
  tilt_steps stepper;
  controller gamepad;
  // The hardware keys whose presses the on-screen keyboard took, whose releases it takes too.
  std::set<int> left_to_typing;

  // The finger on the menus, when it went down, and where the frame it is on was placed.
  std::optional<finger_id> on_menu;
  double on_menu_since{0};
  frame_area on_menu_area{};
  // The frame last shown, which it touches: its size, where it was placed, whether beside the menus' buttons or over the
  // whole screen, with them on it, how large one with only NEXT on it is, and in what places on it are given.
  render::video_size shown_size{0, 0};
  frame_area shown_area{};
  bool shown_beside{false};
  bool shown_filling{false};
  render::video_size shown_picture{0, 0};
  render::video_size shown_places{0, 0};
  shown_frame given;                                                           // The frame last given to the screen, seen or not,
  frame_area given_area{};                                                     // and where.
  std::string taps_told;                                                       // What --tell-taps last printed.

  walking_hint hint{0};
  bool hint_due{true};                                                         // The next frame on foot begins a walk.
  bool was_flying{false};
  bool naming{false};                                                          // The last frame asked for a name.
  bool captured{false};
  double stalled_until{0};                                                     // When --stall-chip's stall of the graphics chip ends, 0 before it.
  double stuck_at{0};                                                          // When the chip was last found behind, 0 if it isn't,
  double stuck_for{0};                                                         // and for how many seconds, not counting the time away.
  unsigned int renewals{0};                                                    // How often the graphics were set up again.
  bool given_up{false};                                                        // That it was in vain has been said.
  bool presented{false};                                                       // A frame has been shown, which the log says once.
  double started{0};
  double last_shown{0};                                                        // When the frame before was shown, 0 after a pause.

  std::unique_ptr<telemetry::recorder> recorded;
  bool logging{false};                                                         // LOG is on, as it stays once a session has ended with the game.
  std::string play;                                                            // The play's first session, by name, and which of its
  unsigned int parts{0};                                                       // sessions this is: each long absence starts another.

  bool advance();
  void unseen();
  void act_on(pad_tap tap);
  void press_now(int code);
  void change_view();
  void drop_moved_finger();
  void attempt(auto const &work);
  void stop_for(std::exception const &error);
  void finish(int status);
  bool write_capture();

  void start_session();
  void start_part();
  void stop_session();
  void end_session();
  void note_chip();
  void outlast_chip();
  void label_recording();

  double sensitivity();
  std::string sensitivity_label();
  std::optional<motion_sample> measured();
  void show_hint(shown_frame const &shown);
  pad_scene scene_of(shown_frame const &shown);
  frame_area clear_pixels();
  frame_area frame_pixels();
  render::frame_point place_of(double x, double y);
  void tell_taps();
};

} // namespace corncob::ios
