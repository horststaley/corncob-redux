#pragma once

#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "tilt.h"
#include "walking_tilt.h"

namespace corncob::ios {

// Gravity in the device's axes, when Core Motion measured it, in seconds of its own clock, and how fast the device then
// turned about each of those axes, in radians a second.
struct motion_sample {
  tilt_vec3 gravity;
  double at;
  tilt_vec3 rotation{};
};

// The screen the game is on: the way up it is, and whether that is known yet; the quarter turns it is mounted at from the
// device's body, as screen_gravity takes them; and its pixels as mounted, by which a foldable's screens differ.
struct tilt_screen {
  tilt_orientation orientation{TILT_LANDSCAPE_RIGHT};
  bool settled{false};
  int quarters{0};
  double width{0};
  double height{0};
};

// What a frame of the game was, as far as the tilt's centre goes by it.
struct tilt_moment {
  bool started{false};                                                         // A flight began.
  bool flying{false};                                                          // In flight, rather than in the menus, paused or in the map.
  bool radio{false};                                                           // Out of flight for a radio message.
  bool stepped_out{false};                                                     // The pilot left an aircraft.
  bool boarded{false};                                                         // The pilot climbed into one from on foot.
  bool aboard{false};                                                          // The player flies, from inside it or by remote control.
};

// Where the tilt is measured from. Side to side that is true level, so that a device held level never turns or banks;
// fore and aft it is how the device is held as a flight starts, kept through radio messages and short pauses. Stepping out
// of an aircraft, climbing into one, a pause of a minute or more, or another screen, as when a foldable folds, takes it as
// a flight's start does. LEVEL makes the whole attitude held the centre, side to side too, until the next is taken; and a
// lean of more than 12 degrees that it took, as when lying down, is kept as the level of the centres after it, until the
// next flight, a pause of a minute or more, or LEVEL again. The device's swing about the vertical has a
// centre of its own, which tilt_walk_step keeps, and which starts where the device is at a new centre, when the screen turns
// over and after more than a second without readings.
//
// The view on foot has a middle of its own, as a centre is often taken from a hold in motion, with a thumb just pressing EJECT:
// the median of how the device is held from two seconds after that to five, a pause between them, or 2 seconds
// without readings, starting it again. Until the
// device has then come near it the view stays level, so that it never jumps; and a hold elsewhere that is steady for as long, as
// of a player who has since sat up, is the middle instead. LEVEL's middle is the hold it takes, at once.
class tilt_centre {
public:
  // Seconds out of flight after which the hold has most likely changed.
  static double constexpr long_pause{60.0};
  // Degrees of lean to a side beyond which LEVEL's is how the player lies, rather than a bank or a careless hold.
  static double constexpr least_lean{12.0};

  // Seconds after a new centre until the view's middle is taken, and the last seconds before that it is taken from.
  static double constexpr settles_by{5.0};
  static double constexpr settles_over{3.0};
  static double constexpr settling_gap{2.0};                                   // Longer than this without a reading starts it again.

  // LEVEL was pressed at now, in flight or in its map: the next reading is from the attitude then held, and a pause
  // counts as long from then.
  void level(double now);
  // A frame was shown at now, in seconds of a clock that runs on while the device sleeps: the time the tilt it was flown by
  // was read at, so that both find a pause long or neither does.
  void shown(tilt_moment const &moment, double now);
  // The tilt from the centre, steadied, taking the centre first if one is due; not measured until it can be taken. None
  // without gravity, or with tilt off, a sensitivity of 0.
  std::optional<tilt_reading> read(std::optional<motion_sample> const &sample, tilt_screen const &screen, double sensitivity, double now);
  // How many centres were taken, with tilt off too, but for LEVEL's,
  unsigned int taken() const noexcept {return centres;}
  // and how often LEVEL was pressed, whose centre may be a few frames off.
  unsigned int levelled() const noexcept {return levels;}
  // Why the centre was taken or kept, and that the screen turned over, since last asked: each a tilt line for the session.
  std::vector<std::string> take_notes();
  // The centre in force, and why it was taken, as a tilt line for a session begun now; none while one is due, or after a
  // long pause or on another screen, which end it.
  std::optional<std::string> carried(tilt_screen const &screen, double now) const;

private:
  enum class cause {flight, level, stepped_out, boarded, long_pause, screen};
  std::optional<cause> due{cause::flight};
  tilt_vec3 reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};           // In the axes of the screen as mounted.
  tilt_orientation taken_in{TILT_LANDSCAPE_RIGHT};
  cause taken_for{cause::flight};
  double lean{0};                                                              // The lean LEVEL took that is kept, in radians, positive
                                                                               // clockwise as the player sees the screen; 0 for true level.
  int quarters{0};                                                             // The quarter turns of the screen it was taken on.
  std::optional<tilt_screen> last_screen;
  tilt_steady steady{};
  std::optional<double> swing_rate;                                            // The last sample's, in degrees a second; none to start afresh.
  tilt_steady swing_steady{};                                                  // The swing's steadying, on the roll's angle,
  double swing_waiting{0};                                                     // and what that hasn't yet let through, in radians.
  tilt_swing swing{};                                                          // How the device has swung on foot, as tilt_walk_step has it.
  struct pitch_held {
    double at;
    double pitch;
  };
  std::deque<pitch_held> settling;                                             // The last pitches held, for the view's middle,
  std::optional<double> settling_since;                                        // since when, none before the first reading,
  std::optional<double> middle;                                                // the middle once settled, in radians,
  bool looks{false};                                                           // and whether the device has come near it.
  double walked_at{0};                                                         // When the tilt on foot was last worked out.
  double sampled_at{0};                                                        // When the last sample read was measured.
  double last_read{0};                                                         // When the tilt was last asked for,
  bool returned{false};                                                        // and whether a time without that has ended with no sample since.
  bool flying{false};
  bool aboard{false};
  double last_used{0};                                                         // When a frame in flight was last shown, or LEVEL pressed.
  unsigned int centres{0};                                                     // How many centres were taken but for LEVEL's,
  unsigned int levels{0};                                                      // and how often that was pressed.
  double away{0};                                                              // How long the last long pause was that a centre was due for.
  bool only_radio{true};                                                       // Whether the pause so far has been radio messages alone.
  std::vector<std::string> notes;

  // Whether the pause by now is a long one, which is so before a frame in flight has ended it.
  bool stale(double now) const;
  // Whether this is another screen than the last the tilt was read on.
  bool on_another(tilt_screen const &screen) const;
  // Forgets the samples the tilt goes on from, and how the device has swung.
  void start_afresh();
  // Adds to the reading how far the device swung since the last sample, since seconds before this one, and the tilt to a side
  // that makes with its deflection.
  void walk(tilt_reading &reading, motion_sample const &sample, double since, double now);
  // Gives the reading the view's middle, settling it first by a fresh sample.
  void settle(tilt_reading &reading, bool fresh, double now);
  // Takes the centre due from the attitude held, in the axes of the screen as mounted.
  void take(tilt_vec3 const &held, tilt_screen const &screen);
  // A cause as a session's lines name it.
  static std::string_view name(cause why);
  // The centre as a session's line gives it: the event, why it was taken and the attitude.
  std::string line(std::string_view event) const;
};

} // namespace corncob::ios
