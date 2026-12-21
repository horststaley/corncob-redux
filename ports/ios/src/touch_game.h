#pragma once

#include <bitset>
#include <memory>
#include <optional>
#include <string>
#include "launch_options.h"
#include "platform/key_codes.h"
#include "render/framebuffer.h"
#include "tilt.h"

namespace corncob::game {
enum class control_id;
} // namespace corncob::game

namespace corncob::ios {

// What the player's hands give the game each frame, besides keys: the on-screen buttons held, the tilt, and a game
// controller's sticks and buttons.
struct hands {
  bool throttle_up{false};
  bool throttle_down{false};
  bool gun{false};
  bool missile{false};
  bool brakes{false};
  std::optional<tilt_axes> tilt;                                              // None while the device measures no tilt.
  bool controller{false};                                                      // A controller connected, with its stick below.
  float stick_x{0};                                                            // -1 to 1: right rolls right.
  float stick_y{0};                                                            // -1 to 1: down pulls back.
  float rudder{0};                                                             // -1 to 1: right yaws right.
};

// What a frame shows: the processor's frame, or the GPU's finished frame, with the frame times' readout to go over it.
struct shown_frame {
  render::framebuffer const *pixels{nullptr};
  void *texture{nullptr};                                                      // id<MTLTexture>, the frame finished on the GPU.
  render::video_size texture_size{0, 0};
  render::framebuffer const *readout{nullptr};
  bool flying{false};                                                          // In flight, rather than in the menus.
  bool menu_text{false};                                                       // A page asking for typing, such as a pilot's name.
  bool naming{false};                                                          // Typing a name or number, rather than keys of a page.
};

// The game, flown by touch, tilt, keyboard and controller, a frame at a time from the display's refresh, as
// src/main.cpp runs it in a GLFW window. Plain C++: what is Apple's is in the app around it.
class touch_game {
private:
  struct state;
  std::unique_ptr<state> self;

public:
  // device and queue are the Metal device and queue the screen is drawn with, for the GPU renderer to draw on.
  touch_game(launch_options options, std::filesystem::path const &documents, void *device, void *queue);
  ~touch_game();
  touch_game(touch_game const &) = delete;
  touch_game &operator=(touch_game const &) = delete;

  // The 3D view's size, the screen's area clear of its rounded corners and notch in pixels, unless --resolution says.
  void set_view_size(render::video_size pixels);
  // A key of a hardware keyboard, or an on-screen button standing for one, by its GLFW code.
  void key(int code, platform::key_action change, int modifiers);
  // A character typed, on the hardware or the on-screen keyboard, by the key with this code where known.
  void character(uint32_t codepoint, int key = platform::key::unbound);
  // A flight control, as its binding's key would act on its release.
  void control(game::control_id id);
  // Whether the view is from outside, however it was chosen.
  bool chasing() const noexcept;
  // Leaving the screen, for the home screen or a call: flight pauses into the menu, as when the desktop window loses focus.
  void leave();
  // Advances to now, in seconds of a steady clock, and draws; false once the game has ended. A flight frame's timing ends
  // as the next frame begins, so as to count its presentation and the wait for the display.
  bool frame(double now, hands const &held, shown_frame &shown);
  // Ends the timing of the frame last shown now, before work that isn't the frame's, such as writing a capture.
  void end_frame_timing();
  // Drops the timing of the frame last drawn, as it wasn't shown.
  void drop_frame_timing();
  // The frame as last shown, for --capture: read back from the GPU if it is there; none if that fails.
  render::framebuffer const *captured();
  // Whether the frame shown is the one the launch options asked a scene to hold at, or no hold was asked.
  bool ready_to_capture() const noexcept;
  bool sound_enabled() const noexcept;
};

} // namespace corncob::ios
