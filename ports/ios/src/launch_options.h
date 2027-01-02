#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "flight_controls.h"
#include "graphics/scene.h"
#include "render/video_mode.h"

namespace corncob::ios {

// What the app is started with: nothing, from the home screen, or arguments given to `xcrun simctl launch` or Xcode's
// scheme, for tests and stills. Each argument is --name or --name=value.
struct launch_options {
  std::string theatre{"white_sands"};
  bool theatre_chosen{false};                                                  // Given: the game starts in flight there, as the desktop game does.
  bool skip_intro{false};
  std::optional<graphics::renderer_kind> renderer;
  std::optional<render::video_size> resolution;                                // The 3D view's, rather than the screen's.
  std::string scene;                                                           // A named flight_scene, flown by itself.
  double hold_at{-1};                                                          // Seconds into the scene to stop it at, still drawn.
  std::string frame_times;                                                     // Where to log each flight frame's time, in Documents.
  double seconds{0};                                                           // Seconds after which the app ends itself; 0 never.
  // A tilt to fly by, made up for the simulator, which has no accelerometer: the screen turned clockwise by roll and
  // tilted back from upright by back, in degrees; or, waving, rolling and pitching to and fro in turn; or a shaky hand,
  // whose flight is measured. Free flight with it starts in an aircraft in the air rather than on foot. Or a walking
  // hand, whose pilot steps out of an aircraft on the ground, which the tilt then does nothing to, turns by keys and strafes,
  // and is measured.
  std::optional<double> tilt_roll;
  std::optional<double> tilt_back;
  bool tilt_wave{false};
  bool tilt_shaky{false};
  bool tilt_walk{false};
  bool raw_tilt{false};                                                        // The wave or the shaky hand flown unsteadied, as before GEN-144.
  // Whether the run flies by a made-up tilt.
  bool made_up_tilt() const noexcept {return tilt_wave || tilt_shaky || tilt_walk || tilt_roll.has_value();}
  bool parked{false};                                                          // Free flight starts in an aircraft on the ground, its engine idling.
  double throttle_seconds{0};                                                  // Seconds to hold the throttle open from the start, to take off.
  // Keys pressed and released at set times, by GLFW code, for runs without hands, such as dismissing the first radio call.
  struct timed_key {
    int code;
    double at;                                                                 // Seconds from the start.
  };
  std::vector<timed_key> presses;
  std::string capture;                                                         // A PNG in Documents of the frame shown at capture_at seconds, or once a
                                                                               // scene holds after that, or with the walking hand once its pilot
                                                                               // has walked that long; without --seconds the app then ends.
  double capture_at{-1};
  bool no_sound{false};
  bool no_music{false};
  bool no_controls{false};                                                     // No on-screen buttons, for stills of the game alone.
  bool show_more{false};                                                       // The buttons' pop-out open from the start, for stills of it.
  bool tell_taps{false};                                                       // Prints what there is to tap, and where, each time it changes.
  slides_shown slides{slides_shown::none};                                     // The flight sliders held so from the start, for stills of them; on foot the stick,
                                                                               // with every action's button.
  std::optional<std::filesystem::path> save_directory;
  std::optional<bool> telemetry;                                               // Whether to record the session, this run only, whatever the setting.
  double crash_at{-1};                                                         // Seconds after which the app crashes, to check the crash is recorded.
  double stall_at{-1};                                                         // Seconds after which the graphics chip is kept from finishing anything,
  double stall_for{0};                                                         // and for how many, to check that the game outlasts it.
  bool stall_in_one{false};                                                    // By one long wait, which the system may end, not many short ones.
};

// The options from the arguments after the program's name; throws std::invalid_argument saying what is wrong.
launch_options parse_launch_options(std::span<std::string const> arguments);

} // namespace corncob::ios
