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
// That gravity as a device measures it in its own axes, its screen the way up given and mounted quarters quarter turns from
// its body.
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

// A made-up hand for walking. Aboard an aircraft on the ground the screen is held level, tilted back 45 degrees, until the
// pilot steps out of it. Then, in stretches from when the pilot is first seen walking, it is held level and nearly upright,
// then well to the left, to the right, back and forward, and as by a player lying on their side, none of which turns the pilot
// or moves the view; and, upright again, it holds the keys that turn right, then left as far, and pushes the pad's stick to
// strafe left, then right. Last, lying on its side, it strafes the pilot back into the aircraft, which ends the walk: so the
// stick is centred there only if climbing in took the centre from how the screen is then held.
struct walking_stretch {
  enum class meant {level, left, right, strafe_left, strafe_right, climb_in};
  char const *name;
  double from;                                                                 // Seconds after walking began.
  double to;
  double roll;                                                                 // The hold, in degrees, as held_at takes it.
  double back;
  meant what;
  std::optional<game::control_id> pushed{};                                    // The way the pad's stick is pushed.
  int key{platform::key::unbound};                                             // The keyboard's key held, as the bindings know it.
};
inline constexpr walking_stretch walking_stretches[]{
  {"level", 0, 5, 0, 10, walking_stretch::meant::level},
  {"tilted to the left", 5, 9, -25, 10, walking_stretch::meant::level},
  {"tilted to the right", 9, 13, 25, 10, walking_stretch::meant::level},
  {"tipped back", 13, 17, 0, 70, walking_stretch::meant::level},
  {"tipped forward", 17, 21, 0, -20, walking_stretch::meant::level},
  {"lying on the side", 21, 25, 80, 20, walking_stretch::meant::level},
  {"right by key", 25, 28, 0, 10, walking_stretch::meant::right, std::nullopt, platform::key::right},
  {"left by key", 28, 31, 0, 10, walking_stretch::meant::left, std::nullopt, platform::key::left},
  // Past the 40 metres from the aircraft after which nearing it boards it.
  {"strafe left", 31, 36, 0, 10, walking_stretch::meant::strafe_left, game::control_id::strafe_left},
  // Shorter, to stop more than the 20 metres short of the aircraft at which the pilot climbs in.
  {"strafe right", 36, 38, 0, 10, walking_stretch::meant::strafe_right, game::control_id::strafe_right},
  {"level after strafing", 38, 42, 0, 10, walking_stretch::meant::level},
  {"climb in", 42, 48, 70, 45, walking_stretch::meant::climb_in, game::control_id::strafe_right},
};

// The walking hand's gravity, seconds after walking began: negative before it has, and level after the last stretch.
tilt_vec3 walking_gravity(double seconds);
// The stretch the walking hand is in, seconds after walking began; none before or after them.
walking_stretch const *walking_stretch_at(double seconds);

// How far a move on the ground went to the right of a pilot at a heading, in metres.
double moved_right(maths::world_position const &from, maths::world_position const &to, maths::angle heading);

// What the pilot did over each of the walking hand's stretches: how far the heading turned, how far the pilot moved to the
// side and where the view looked, from a second in.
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
