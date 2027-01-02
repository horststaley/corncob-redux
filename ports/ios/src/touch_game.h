#pragma once

#include <bitset>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "flight_controls.h"
#include "game/preferences.h"
#include "graphics/menu_screen.h"
#include "launch_options.h"
#include "platform/key_codes.h"
#include "render/framebuffer.h"
#include "tilt.h"
#include "walking_tilt.h"

namespace corncob::metal {
class chip_watch;
} // namespace corncob::metal

namespace corncob::ios {

namespace telemetry {
class recorder;
} // namespace telemetry

// What the player's hands give the game each frame, besides keys: the on-screen buttons held, the tilt, and a game
// controller's sticks and buttons.
struct hands {
  std::bitset<game::control_count> touched;                                   // The controls whose buttons are held on the screen.
  bool throttle_up{false};
  bool throttle_down{false};
  bool gun{false};
  bool missile{false};
  bool brakes{false};
  std::optional<tilt_reading> tilt;                                           // None while the device measures no tilt.
  bool tilts{false};                                                           // Whether tilt is on, measured or not.
  unsigned int centres{0};                                                     // How many centres the tilt has been measured from, with tilt off too, but for LEVEL's.
  bool keyboard{false};                                                        // A hardware keyboard connected.
  bool controller{false};                                                      // A controller connected, with its stick below.
  float stick_x{0};                                                            // -1 to 1: right rolls right.
  float stick_y{0};                                                            // -1 to 1: down pulls back.
  float rudder{0};                                                             // -1 to 1: right yaws right.
  std::optional<unsigned int> throttle;                                        // What the pad's slider has moved the engine to.
  double slid_rudder{0};                                                       // The pad's, -1 to 1: right yaws right.
  walking_drag drag;                                                           // On foot, a finger's of the picture.
};

// A rectangle of a frame, in its pixels.
struct frame_area {
  double left;
  double top;
  double width;
  double height;

  bool operator==(frame_area const &) const = default;
};

// What a frame shows: the processor's frame, or the GPU's finished frame, with the frame times' readout to go over it.
struct shown_frame {
  render::framebuffer const *pixels{nullptr};
  void *texture{nullptr};                                                      // id<MTLTexture>, the frame finished on the GPU.
  render::video_size texture_size{0, 0};
  render::framebuffer const *readout{nullptr};
  bool dropped{false};                                                         // None of these: the GPU was too far behind to draw it.
  bool flying{false};                                                          // In flight, rather than in the menus.
  bool halted{false};                                                          // In flight, but paused or in the map, so nothing flies.
  bool flight_started{false};                                                  // This is a flight's first frame.
  bool radio{false};                                                           // Out of flight for a radio message.
  bool menu_text{false};                                                       // A page asking for typing, such as a pilot's name.
  bool asks_typing{false};                                                     // It asks for the keyboard now, without a button for it.
  bool back{true};                                                             // BACK does something on the page.
  bool picture{false};                                                         // One of the original's pictures, with only the next to go to.
  bool report{false};                                                          // A flight's, right after its outcome.
  unsigned int message{0};                                                     // Which picture, of those one may follow another: the radio's by their number,
  static unsigned int constexpr outcome{~0u};                                  // and a flight's outcome, which an ending goes before.
  bool settings{false};                                                        // The main menu, a paused flight's too, where settings may be changed.
  bool naming{false};                                                          // Typing a name or number, rather than keys of a page.
  bool stepped_out{false};                                                     // The pilot left an aircraft since the last frame,
  bool boarded{false};                                                         // or climbed into one from on foot.
  // In flight, for the buttons: whether on foot, the controls that apply, those that are on, such as the flaps, whether
  // the view is from outside, and whether the mission, score and help pages that F2, F3 and F4 show can be.
  bool walking{false};
  std::bitset<game::control_count> available;
  std::bitset<game::control_count> lit;
  bool chasing{false};
  bool pages{false};
  double walked{0};                                                            // The seconds on foot that passed in this frame, none while paused.
  // How far a finger's drag moved the view on foot in this frame, up and down too, and the tilt turned it, each way counted, in
  // degrees.
  double dragged{0};
  double tilted{0};
  // What a finger asked of the view in a frame that took no time, as a flight's first does: the pad's to ask for again.
  view_drag undone{};
  flight_readings readings;                                                    // In flight, for the flight controls.
  // Where the gauges are in the frame shown, in its pixels, while flying an aircraft.
  std::optional<frame_area> gauges;
  render::video_size size{0, 0};                                               // The frame's, in the menus too.
  bool fills{false};                                                           // A menu that has the whole screen's shape and its own buttons,
  render::video_size places{0, 0};                                             // and in what places on a menu are given.
};

// The game, flown by touch, tilt, keyboard and controller, a frame at a time from the display's refresh, as
// src/main.cpp runs it in a GLFW window. Plain C++: what is Apple's is in the app around it.
class touch_game {
private:
  struct state;
  std::unique_ptr<state> self;

public:
  // device and queue are what the app's GPU renderer is made with: the Metal device and queue the screen is drawn with. The
  // watch limits its waits for them, and must outlive the game; without one they have no limit.
  touch_game(launch_options options, std::filesystem::path const &documents, void *device, void *queue, metal::chip_watch *watch);
  ~touch_game();
  // Goes on with a new queue and a GPU renderer made with it, the old one left as it is, never freed, as the chip may still
  // use what it has. With on_processor, or if none can be made, the processor draws for as long as the game runs, whatever
  // the settings say, which stay as they are. Whether it does now and didn't before. The watch must be new by then too.
  bool renew_graphics(void *queue, bool on_processor);
  // Whether the processor draws for as long as the game runs, whatever the settings say.
  bool without_gpu() const;
  // Why the GPU renderer failed as it drew, since when the processor draws; told once, and empty if it didn't.
  std::string take_gpu_failure();
  touch_game(touch_game const &) = delete;
  touch_game &operator=(touch_game const &) = delete;

  // The 3D view's size, the screen's area clear of its rounded corners and notch in pixels, unless --resolution says.
  // A mission on foot has its guide this far down it, as a part of its height, clear of the buttons.
  void set_view_size(render::video_size pixels, double guide_from_top = 0);
  // The screen that the menus' newer pages fill.
  void set_menu_screen(graphics::menu_screen const &screen);
  // A key of a hardware keyboard, or an on-screen button standing for one, by its GLFW code.
  void key(int code, platform::key_action change, int modifiers);
  // A character typed, on the hardware or the on-screen keyboard, by the key with this code where known.
  void character(uint32_t codepoint, int key = platform::key::unbound);
  // A flight control, as its binding's key would act on its release.
  void control(game::control_id id);
  // Whether the view is from outside, however it was chosen.
  bool chasing() const noexcept;
  // Whether the pilot is on foot, in flight; none in the menus.
  std::optional<bool> walking() const;
  // A finger on the menus, off the pad's buttons, in the pixels of the frame shown, at a time of frame()'s clock: a tap
  // chooses what it lifts on, and a drag scrolls. In flight they do nothing.
  void touch_menu(render::frame_point at, double now);
  void move_on_menu(render::frame_point at);
  void lift_from_menu(render::frame_point at, double held, double now);
  void cancel_menu_touch();
  // What the page last drawn has to tap, by the session's record's names, its middle in the frame's own places; none in flight.
  struct menu_item {
    std::string name;
    render::frame_point middle;
  };
  std::vector<menu_item> to_tap() const;
  // The page shown, as the record names it.
  std::string_view page() const;
  // The frame just made, of the menus or of flight, is on the screen, at a time of frame()'s clock.
  void frame_seen(double now);
  // Or it could not be shown, so nothing on it can be tapped.
  void menu_unseen();
  // Whether the page, or the flight, is still the one last on the screen.
  bool page_seen() const;
  // Leaving the screen, for the home screen or a call: flight pauses into the menu, as when the desktop window loses focus.
  void leave();
  // Closes the sound's device and keeps it closed, for a system that doesn't silence an app that is left or a call comes to;
  // or lets the next frame open it again.
  void hold_sound(bool held);
  // Advances to now, in seconds of a steady clock, and draws; false once the game has ended. A flight frame's timing ends
  // as the next frame begins, so as to count its presentation and the wait for the display.
  bool frame(double now, hands const &held, shown_frame &shown);
  // Ends the timing of the frame last shown now, before work that isn't the frame's, such as writing a capture.
  void end_frame_timing();
  // Drops the timing of the frame last drawn, as it wasn't shown.
  void drop_frame_timing();
  // The frame as last shown, for --capture: read back from the GPU if it is there; none if that fails.
  render::framebuffer const *captured();
  // The made-up hand's gravity now, for a run whose tilt the app reads as it does the device's: in the device's axes, its
  // screen in landscape right and mounted as its body. None for other runs.
  std::optional<tilt_vec3> hand_gravity() const;
  // How fast that hand turns now, in radians a second about each of the same axes.
  tilt_vec3 hand_rotation() const;
  // When, in seconds of that hand's own clock.
  double hand_time() const noexcept;
  // The way the walking hand pushes the pad's stick, if it does.
  std::optional<game::control_id> hand_push() const;
  // Whether the frame shown, at seconds from the start, is the one the launch options asked a capture of: once the
  // seconds asked have passed, the one a scene was asked to hold at, or any if no hold was asked; with the walking hand,
  // in a session it walks, once its pilot has walked those seconds.
  bool ready_to_capture(double seconds) const noexcept;
  // The play session being recorded, or none: the game writes into it where the player is, what happens to the aircraft
  // and its state once a second, and each sortie's result.
  void record(telemetry::recorder *session);
};

} // namespace corncob::ios
