#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "tilt.h"

namespace corncob::ios {

// The tilt from the centre, steadied, and the sensitivity the player chose for it: shaped into the stick in flight.
struct tilt_reading {
  tilt_angles deflection{};
  double sensitivity{1};
  bool measured{true};                                                         // False, with no deflection and so a centred stick, while a
                                                                               // centre is due or which way the screen is held isn't known.
};

// Gravity in the device's axes, when Core Motion measured it, in seconds of its own clock.
struct motion_sample {
  tilt_vec3 gravity;
  double at;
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
  bool boarded{false};                                                         // The pilot climbed into an aircraft from on foot, or took one by
                                                                               // remote control, but not into one while flying so.
};

// Where the tilt is measured from. Side to side that is true level, so that a device held level never turns or banks;
// fore and aft it is how the device is held as a flight starts, kept through radio messages and short pauses. A pause of a
// minute or more, or another screen, as when a foldable folds, takes it again. LEVEL makes the whole attitude held the centre,
// side to side too, until the next is taken; and a lean of more than 12 degrees that it took, as when lying down, is kept as the
// level of the centres after it, until the next flight, a pause of a minute or more or LEVEL again. On foot the device may be held
// in any way. Climbing into an aircraft from on foot, or taking one by remote control, takes fore and aft again too, and goes by
// the hold for the side: within 12 degrees of the level in force, as held carelessly, that level stays; else within 12 of true
// level, as by who has sat up, it is true level again; and else, as when lying down, the whole attitude is taken as LEVEL does, and
// the stick stays in the middle. Climbing into one while flying by remote control keeps the centre: the tilt flies on.
class tilt_centre {
public:
  // Seconds out of flight after which the hold has most likely changed.
  static double constexpr long_pause{60.0};
  // Degrees of lean to a side, from true level or on climbing in from the level in force, beyond which it is how the player
  // lies, rather than a bank or a careless hold.
  static double constexpr least_lean{12.0};

  // LEVEL was pressed at now, in flight or in its map: the next reading is from the attitude then held, and a pause
  // counts as long from then.
  void level(double now);
  // A frame was shown at now, in seconds of a clock that runs on while the device sleeps: the time the tilt it was flown by
  // was read at, so that both find a pause long or neither does.
  void shown(tilt_moment const &moment, double now);
  // The tilt from the centre, steadied, taking the centre first if one is due; not measured until it can be taken. None
  // without gravity, or with tilt off, a sensitivity of 0.
  std::optional<tilt_reading> read(std::optional<motion_sample> const &sample, tilt_screen const &screen, double sensitivity, double now);
  // Why the centre was taken or kept, and that the screen turned over, since last asked: each a tilt line for the session.
  std::vector<std::string> take_notes();
  // The centre in force, and why it was taken, as a tilt line for a session begun now; none while one is due, or after a
  // long pause or on another screen, which end it.
  std::optional<std::string> carried(tilt_screen const &screen, double now) const;

private:
  enum class cause {flight, level, boarded, long_pause, screen};
  std::optional<cause> due{cause::flight};
  tilt_vec3 reference{tilt_default_reference(TILT_LANDSCAPE_RIGHT)};           // In the axes of the screen as mounted.
  tilt_orientation taken_in{TILT_LANDSCAPE_RIGHT};
  cause taken_for{cause::flight};
  double lean{0};                                                              // The lean that is kept as level, in radians, positive
                                                                               // clockwise as the player sees the screen; 0 for true level.
  int quarters{0};                                                             // The quarter turns of the screen it was taken on.
  std::optional<tilt_screen> last_screen;
  tilt_steady steady{};
  double sampled_at{0};                                                        // When the last sample read was measured.
  double last_read{0};                                                         // When the tilt was last asked for,
  bool returned{false};                                                        // and whether a time without that has ended with no sample since.
  bool flying{false};
  double last_used{0};                                                         // When a frame in flight was last shown, or LEVEL pressed.
  double away{0};                                                              // How long the last long pause was that a centre was due for.
  bool only_radio{true};                                                       // Whether the pause so far has been radio messages alone.
  std::vector<std::string> notes;

  // Whether the pause by now is a long one, which is so before a frame in flight has ended it.
  bool stale(double now) const;
  // Whether this is another screen than the last the tilt was read on.
  bool on_another(tilt_screen const &screen) const;
  // Takes the centre due from the attitude held, in the axes of the screen as mounted.
  void take(tilt_vec3 const &held, tilt_screen const &screen);
  // A cause as a session's lines name it.
  static std::string_view name(cause why);
  // The centre as a session's line gives it: the event, why it was taken and the attitude.
  std::string line(std::string_view event) const;
};

} // namespace corncob::ios
