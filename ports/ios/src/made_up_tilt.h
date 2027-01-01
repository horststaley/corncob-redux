#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "game/preferences.h"
#include "maths/fixed.h"
#include "platform/key_codes.h"
#include "tilt.h"

namespace corncob::game {
class session;
}

namespace corncob::ios {

// Gravity in the device's frame for the screen held in landscape right, turned clockwise by roll and tilted back from
// upright by back, in degrees: what Core Motion measures, made up for the simulator, which measures none.
tilt_vec3 held_at(double roll, double back);
// That gravity, or a rotation in the same axes, as a device measures it in its own axes, its screen the way up given and
// mounted quarters quarter turns from its body.
tilt_vec3 as_measured(tilt_vec3 held, tilt_orientation orientation, int quarters);

// Core Motion's samples, 60 a second, as the app takes them.
double constexpr samples_per_second{60.0};

// A made-up shaky hand, to measure how steady the tilt flies: it holds the screen turned 4 degrees and tilted 44 back,
// a little off the default centre, as when trying to fly straight; turns it to 16 degrees at once from turn_from, rolling
// the aircraft into a bank, and back at turn_to, as the stick sets how fast it rolls and held there it would roll on and
// over; and shakes all the while with a hand's tremor, about a degree at 8 to 12 hertz, and the sensor's noise, a quarter
// of a degree, the same in every run.
struct shaky_hand {
  static double constexpr turn_from{26.0};
  static double constexpr turn_to{30.0};
  // Gravity for Core Motion's sample number sample, sample / samples_per_second seconds in.
  static tilt_vec3 gravity(std::int64_t sample);
  // The hold meant, without the shaking: roll and back in degrees.
  static double roll(double seconds);
  static double back(double seconds);
};

// A made-up hand for walking. Aboard an aircraft on the ground the screen is held 8.5 degrees left side down and tilted
// back 45, and for half a second as the pilot steps out of it, nearly upright, tilted back 10. Then, in stretches from when
// the pilot is first seen walking, it is level, turns the pilot left, then right, resting a few degrees to that side after each, which
// turns nothing, looks up, then down, coming back level after each, turns round to the right with the screen, as in a chair,
// then left as far, which turns nothing either, pushes the right side of the screen away and holds it, then the left, and,
// held level, holds the keys that turn right, then left as far, and pushes the pad's stick to strafe left, then right: so
// level walks straight only if left and right are measured from true level, and looks level only if stepping out took the
// centre. Last, tilted back 45 again, it strafes the pilot back into the aircraft, which ends the walk.
struct walking_stretch {
  enum class meant {level, left, right, up, down, strafe_left, strafe_right, climb_in};
  char const *name;
  double from;                                                                 // Seconds after walking began.
  double to;
  double roll;                                                                 // The hold, in degrees, as held_at takes it.
  double back;
  meant what;
  std::optional<game::control_id> pushed{};                                    // The way the pad's stick is pushed.
  double round{0};                                                             // How fast the hold turns to the right about the vertical,
                                                                               // in degrees a second.
  int key{platform::key::unbound};                                             // The keyboard's key held, as the bindings know it.
  double push{0};                                                              // How far the right side is pushed away, in degrees, over
                                                                               // walking_push_seconds, and back over the last of them.
};
double constexpr walking_push_seconds{0.5};
// How long after stepping out the hand still holds the screen left side down.
double constexpr stepping_out_seconds{0.5};
inline constexpr walking_stretch walking_stretches[]{
  {"level", 0, 5, 0, 10, walking_stretch::meant::level},
  {"turn left", 5, 11, -8, 10, walking_stretch::meant::left},
  {"resting to the left", 11, 15, -4, 10, walking_stretch::meant::level},
  {"turn right", 15, 21, 12, 10, walking_stretch::meant::right},
  {"resting to the right", 21, 25, 4, 10, walking_stretch::meant::level},
  {"look up", 25, 30, 0, 0, walking_stretch::meant::up},
  {"level after looking up", 30, 36, 0, 10, walking_stretch::meant::level},
  {"look down", 36, 41, 0, 25, walking_stretch::meant::down},
  {"level after looking down", 41, 47, 0, 10, walking_stretch::meant::level},
  {"turn round to the right", 47, 51, 0, 10, walking_stretch::meant::level, std::nullopt, 22.5},
  {"turn round to the left", 51, 55, 0, 10, walking_stretch::meant::level, std::nullopt, -22.5},
  {"right side pushed away", 55, 60, 0, 10, walking_stretch::meant::right, std::nullopt, 0, platform::key::unbound, 25},
  {"left side pushed away", 60, 65, 0, 10, walking_stretch::meant::left, std::nullopt, 0, platform::key::unbound, -25},
  {"right by key", 65, 68, 0, 10, walking_stretch::meant::right, std::nullopt, 0, platform::key::right},
  {"left by key", 68, 71, 0, 10, walking_stretch::meant::left, std::nullopt, 0, platform::key::left},
  // The pilot faces so that this goes past the aircraft and on, by more than the 40 metres after which nearing it boards it.
  {"strafe left", 71, 75, 0, 10, walking_stretch::meant::strafe_left, game::control_id::strafe_left},
  // Shorter, to stop more than the 20 metres short of the aircraft at which the pilot climbs in.
  {"strafe right", 75, 77, 0, 10, walking_stretch::meant::strafe_right, game::control_id::strafe_right},
  {"level after strafing", 77, 81, 0, 10, walking_stretch::meant::level},
  {"climb in", 81, 86, 0, 45, walking_stretch::meant::climb_in, game::control_id::strafe_right},
};

// The walking hand's gravity, seconds after walking began: negative before it has, and level after the last stretch.
tilt_vec3 walking_gravity(double seconds);
// How fast the walking hand turns then, in radians a second about each of the axes of that gravity.
tilt_vec3 walking_rotation(double seconds);
// The stretch the walking hand is in, seconds after walking began; none before or after them.
walking_stretch const *walking_stretch_at(double seconds);

// How far a move on the ground went to the right of a pilot at a heading, in metres.
double moved_right(maths::world_position const &from, maths::world_position const &to, maths::angle heading);

// What the pilot did over each of the walking hand's stretches: how far the heading turned, how far the pilot moved to the
// side and where the view looked, from a second in, once the steadying has followed the hand there.
class walking_record {
public:
  // A frame, seconds after walking began, with the pilot's turn and the metres moved sideways since then and the view's
  // pitch, in degrees, positive right and up. A line for the log for each stretch that ended before it.
  std::vector<std::string> frame(double seconds, double turned, double strafed, double pitch);

private:
  std::size_t stretch{0};                                                      // The stretch being measured,
  bool started{false};                                                         // whether its frames have begun,
  int frames{0};                                                               // how many,
  double first_at{0};                                                          // the first's and last's seconds,
  double last_at{0};
  double turned_from{0};                                                       // the pilot's turn then,
  double turned_last{0};
  double strafed_from{0};                                                      // the metres moved sideways then,
  double strafed_last{0};
  double pitch_least{0};                                                       // and the view's pitch between them.
  double pitch_most{0};
  std::string close() const;
};

// A stretch of a shaky-hand flight measured: its name, and from and to, in seconds.
struct shaky_window {
  char const *name;
  double from;
  double to;
};
inline constexpr shaky_window shaky_windows[]{{"near centre", 5.0, 25.0}, {"rolling into a bank", 26.5, 30.0}};

// Whether the shaky hand's aircraft, which starts 300 metres over the theatre's start, is still flying it: in the air, at
// least 100 metres up, and flown. Its flight is invulnerable, so a crash only sets it down level just over the ground,
// still flying.
bool flying_clear(game::session const &sortie);

// What a stretch of flight did with the tilt: the stick as each sample left it, and what the original's joystick response
// makes of it for the flight model, which takes each at 60 frames a second, as on the device; and the aircraft's attitude
// each frame.
class steadiness {
public:
  void stick(double seconds, tilt_axes axes);
  void aircraft(double seconds, double roll, double pitch);
  struct summary {
    double stick_sd[2];                                                        // Roll then pitch, of 32767.
    double engine_sd[2];                                                       // Through the joystick response, of 512.
    double engine_reversals[2];                                                // Times a second its movement turns back.
    double shake[2];                                                           // Degrees about the aircraft's half-second average.
    double wander[2];                                                          // Degrees about the aircraft's straight path.
  };
  std::optional<summary> summarise() const;

private:
  struct stick_sample {
    double seconds;
    tilt_axes axes;
  };
  struct attitude_sample {
    double seconds;
    double angles[2];
  };
  std::vector<stick_sample> sticks;
  std::vector<attitude_sample> attitudes;
};

// One line for the log: which stretch, steadied or raw, and its summary.
std::string describe(shaky_window const &window, bool raw, steadiness::summary const &summary);

// How long the steadied tilt trails the tilt measured, in milliseconds, at 60 samples a second and without shaking:
// reaching half and nine tenths of a step of 15 degrees made at once, and of a quick move of 15 degrees over 150 ms;
// and behind a slow drift of 5 degrees a second. NaN where the steadied tilt never got there.
struct steady_lag {
  double step_half;
  double step_most;
  double move_half;
  double move_most;
  double drift;
};
steady_lag measure_lag();
std::string describe(steady_lag const &lag);

} // namespace corncob::ios
