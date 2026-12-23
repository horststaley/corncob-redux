#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "tilt.h"

namespace corncob::ios {

// Gravity in the device's frame for the screen held in landscape right, turned clockwise by roll and tilted back from
// upright by back, in degrees: what Core Motion measures, made up for the simulator, which measures none.
tilt_vec3 held_at(double roll, double back);

// Core Motion's samples, 60 a second, as the app takes them.
double constexpr samples_per_second{60.0};

// A made-up shaky hand, to measure how steady the tilt flies: it holds the screen turned 4 degrees and tilted 44 back,
// a little off the default centre, as when trying to fly straight; turns it to 16 degrees at once at step_at, for a
// steady turn; and shakes all the while with a hand's tremor, about a degree at 8 to 12 hertz, and the sensor's noise,
// a quarter of a degree, the same in every run.
struct shaky_hand {
  static double constexpr step_at{26.0};
  // Gravity for Core Motion's sample number sample, sample / samples_per_second seconds in.
  static tilt_vec3 gravity(std::int64_t sample);
  // The hold meant, without the shaking: roll and back in degrees.
  static double roll(double seconds);
  static double back(double seconds);
};

// A stretch of a shaky-hand flight measured: its name, and from and to, in seconds.
struct shaky_window {
  char const *name;
  double from;
  double to;
};
inline constexpr shaky_window shaky_windows[]{{"near centre", 5.0, 25.0}, {"in a turn", 28.0, 38.0}};

// What a stretch of flight did with the tilt: the stick as each sample left it, what the engine took from it through
// the original's joystick response, and the aircraft's attitude each frame.
class steadiness {
public:
  void stick(double seconds, tilt_axes axes);
  void aircraft(double seconds, double roll, double pitch);
  struct summary {
    double stick_sd[2];                                                        // Roll then pitch, of 32767.
    double engine_sd[2];                                                       // Of 512.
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
