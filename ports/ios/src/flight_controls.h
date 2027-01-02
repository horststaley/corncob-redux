#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "menu_settings.h"

namespace corncob::ios {

// The controls at the thumbs, in flight and on foot: how a finger's movement works the throttle, the brakes and the rudder, or
// walks the pilot and turns the view, how many shots a weapon has ready, and where each control is. Places are in the pad's points, and across, down and up are the
// screen's. Plain C++, so that it is checked on every platform.

// The game's throttle, in its own units.
unsigned int constexpr idle_throttle{20};
unsigned int constexpr full_throttle{200};

// The aircraft's engine and weapons, as the flight controls show them.
struct flight_readings {
  unsigned int throttle{idle_throttle};
  unsigned int most{full_throttle};                                            // The throttle's most, which damage lowers.
  // How many can be fired one after another, and the bombs left; none where nothing limits them.
  std::optional<unsigned int> missiles;
  std::optional<unsigned int> rounds;                                          // The guns' too, which heat with the cannon.
  std::optional<unsigned int> bombs;
  std::optional<unsigned int> charges;                                         // Those the pilot carries to plant, on foot.
};

// A finger's whole time on a slider, for the session's record.
struct throttle_drag {
  unsigned int from;                                                           // The engine's setting as the finger went down,
  unsigned int to;                                                             // and as it left, the same if it only rested.
  double held;                                                                 // Seconds.
  double braked;                                                               // Of those, with the brakes on.
  double steered;                                                              // The furthest it steered while braking, -1 to 1.
};
struct rudder_drag {
  double left;                                                                 // The furthest each way, 0 to 1.
  double right;
  double held;
};
// The record's lines of each, as its fields: the throttle's, then the brakes' if they were on; and the rudder's.
std::vector<std::string> describe(throttle_drag const &drag);
std::string describe(rudder_drag const &drag);

// The throttle's slider. It is dragged from anywhere on it, and moves the engine's own setting by as far as the finger
// moves: a touch alone does nothing. Whoever moved the throttle last wins: where a key, damage or a restart has changed it
// under the finger, the drag goes on from there, and a finger at rest asks for nothing. Pulled on below idle it brakes for
// as long as it is held there, whatever a key does to the throttle meanwhile, and the finger then steers by moving
// sideways, as one thumb can't be on the rudder too.
class throttle_slider {
public:
  static double constexpr slop{6.0};                                           // How far a finger moves before it drags.
  static double constexpr deepest{44.0};                                       // How far below idle it can be pulled,
  static double constexpr brakes_on{16.0};                                     // where the brakes go on,
  static double constexpr brakes_off{10.0};                                    // and where they come off again.
  static double constexpr steer_slack{12.0};                                   // Sideways, before the brakes' finger steers,
  static double constexpr steer_reach{72.0};                                   // and where it steers fully.

private:
  struct grip {
    double x;                                                                  // Where the finger is,
    double y;
    double from_y;                                                             // and where its movement is counted from.
    double steer_x{0};                                                         // Where it was as the brakes went on.
    double level{0};                                                           // The throttle it holds, between whole settings,
    std::optional<unsigned int> asked{};                                       // and what the engine was last asked for, once it drags.
    double pull{0};                                                            // Points below idle.
    bool dragging{false};
    bool braking{false};
    double began;
    double lifted_at{0};
    double brakes_since{0};
    double braked{0};
    double steered{0};
    std::optional<unsigned int> from{};                                        // The engine's setting at the first frame.
  };
  std::optional<grip> held;
  std::optional<grip> gone;                                                    // A finger that has lifted, its last movement not yet counted.
  double travel{1.0};
  unsigned int setting{idle_throttle};                                         // The engine's, as last seen.

  double steer_of(grip const &finger) const;
  void brake(grip &finger, bool on, double now);
  void drag(grip &finger, unsigned int engine, unsigned int most);
  throttle_drag summary(grip const &finger, double now) const;

public:
  // How many points the slider moves between idle and full.
  void measure(double points);
  // A finger goes down, moves or lifts at a place and a time, in seconds. One finger works it at once: false for another
  // while the first is dragging. One that only rests there, as a palm at the screen's edge may, gives way to the next.
  bool touch(double x, double y, double now);
  void move(double x, double y, double now);
  void lift(double x, double y, double now);
  // The touch is lost, as to a system gesture, or the slider has gone: its brakes come off, and nothing more comes of it.
  std::optional<throttle_drag> cancel(double now);

  // Once a frame, with the engine's setting and the most it may have now.
  struct outcome {
    std::optional<unsigned int> setting;                                       // What to set the engine to, if the finger has moved it.
    std::optional<throttle_drag> ended;                                        // The drag, once its finger has gone.
  };
  outcome frame(unsigned int engine, unsigned int most, double now);

  bool touched() const;
  bool braking() const;
  double pulled() const;                                                       // Points below idle.
  double steering() const;                                                     // -1, left, to 1, right.
};

// The rudder's slider: as far over as the finger has moved sideways from where it went down, and centred without one.
class rudder_slider {
public:
  static double constexpr slack{6.0};                                          // Sideways, before it moves.

private:
  struct grip {
    double from;
    double x;
    double began;
    double left{0};
    double right{0};
  };
  std::optional<grip> held;
  double reach{60.0};

public:
  // How many points from the centre it is over fully.
  void measure(double points);
  // As the throttle's.
  bool touch(double x, double now);
  void move(double x);
  // The finger has lifted or is lost: the rudder is centred at once.
  std::optional<rudder_drag> release(double now);

  bool touched() const;
  double value() const;                                                        // -1, left, to 1, right.
};

// Which ways the thumb stick walks the pilot: one, or two that go together.
struct stick_push {
  bool forward{false};
  bool backward{false};
  bool left{false};
  bool right{false};

  bool operator==(stick_push const &) const = default;
};
// A finger's whole time on the stick, for the session's record: the seconds it was down, and of those pushed each way.
struct stick_drag {
  double held{0};
  double forward{0};
  double backward{0};
  double left{0};
  double right{0};
};
std::string describe(stick_drag const &drag);

// The thumb stick: centred where the finger lands, and pushed from there in one of eight ways, as the pilot walks at one speed.
class thumb_stick {
public:
  static double constexpr slack{10.0};                                         // How far a finger moves before it pushes,
  static double constexpr released{7.0};                                       // and how near it comes back before it no longer does.
  static double constexpr firmness{6.0};                                       // Degrees past the middle of two ways before the one gives way.

private:
  struct grip {
    double from_x;
    double from_y;
    double x;
    double y;
    double began;
    double since;                                                              // When it was last pushed another way.
    std::optional<int> way{};                                                  // Eighths of a turn from the right, clockwise.
    stick_drag done{};
  };
  std::optional<grip> held;
  double reach{40.0};

  static stick_push push_of(std::optional<int> way);
  static void count(grip &finger, double now);

public:
  struct offset {
    double x{0};
    double y{0};

    bool operator==(offset const &) const = default;
  };
  // How many points from its centre the knob goes at most.
  void measure(double points);
  // As the throttle's: one finger works it, and one that only rests there gives way to the next.
  bool touch(double x, double y, double now);
  void move(double x, double y, double now);
  // The finger has lifted or is lost: the pilot stops at once.
  std::optional<stick_drag> release(double now);

  bool touched() const {return held.has_value();}
  stick_push push() const;
  std::optional<offset> centre() const;                                        // Where the finger landed, while one is on it,
  offset knob() const;                                                         // and how far from there the knob is.
};

// How far a finger has turned the view, in degrees.
struct view_drag {
  double right{0};
  double up{0};
};
// A finger's whole drag of the view, for the session's record: how far it went each way, there and back counted, in degrees.
struct look_drag {
  double held{0};
  double left{0};
  double right{0};
  double up{0};
  double down{0};
};
std::string describe(look_drag const &drag);

// The picture on foot, dragged to turn and to look up and down: the view goes the way the finger does, by as much for each point
// either way. Fingers are told apart by the pad's numbers: the first to move drags, alone until it lifts, and another that is
// down then may go on from where it is.
class look_slider {
public:
  using finger_id = std::uintptr_t;
  static double constexpr slop{6.0};                                           // How far a finger moves before it drags.
  static double constexpr half_screen{135.0};                                  // Degrees that a drag across half the screen turns.

private:
  struct grip {
    finger_id which;
    double x;                                                                  // Up to where its movement is counted.
    double y;
    double began;
    bool dragged{false};
    look_drag done{};
  };
  std::vector<grip> down;
  std::optional<finger_id> drags;
  view_drag waiting;                                                           // Not taken yet.
  double degrees{0.3};                                                         // A point's worth.

public:
  // How wide the screen is, in points.
  void measure(double width);
  void touch(finger_id which, double x, double y, double now);
  void move(finger_id which, double x, double y);
  // The finger has lifted or is lost: what it moved until then still counts. None for one that never dragged.
  std::optional<look_drag> release(finger_id which, double now);
  // Of every finger there is.
  std::vector<look_drag> release_all(double now);
  // How far the view was turned since the last call.
  view_drag take();
  // What was taken but couldn't be done waits again, with what comes.
  void put_back(view_drag const &undone);
  bool dragging() const {return drags.has_value();}
};

// How many can be fired one after another before the weapon is too hot, from the heat the game keeps of each: missiles, and
// the cannon's rounds, whose heat is the guns' too. The game counts out bombs alone.
unsigned int missiles_ready(unsigned int heat);
unsigned int rounds_ready(unsigned int heat);

// Buttons in rows as even as can be, in the middle of a place.
struct button_grid {
  double left;
  double top;
  double cell;                                                                 // Each button's side,
  double gap;                                                                  // and what is between them.
  std::size_t across;
  std::size_t down;

  menu_place place(std::size_t index) const;
  menu_place whole() const;
};
// For so many buttons of a size, smaller where the rows would otherwise not fit.
// Across, its middle is the place's, or about another, as near as the place lets it be.
button_grid lay_out_grid(menu_place const &place, std::size_t count, double size, double gap, std::optional<double> about = std::nullopt);

// What the sliders are held at, without a finger, for stills of them: the throttle about half open and the rudder fully
// right, or the brakes on.
enum class slides_shown {
  none,
  open,
  brakes,
};

// Where the flight controls are.
struct flight_layout {
  menu_place throttle;                                                         // The slider's whole track, the brakes' part at its foot,
  double knob;                                                                 // how high its knob is,
  double idle;                                                                 // the knob's middle at idle, as far down as this,
  double travel;                                                               // and how far above that it is at full.
  menu_place rudder;
  menu_place guns;                                                             // Round, as are the three round it.
  menu_place missile;
  menu_place cannon;
  menu_place bomb;
  menu_place fast;                                                             // Round too, by the missile and the cannon.
  std::array<menu_place, 6> row;                                               // Along the top: LEVEL, FLAPS, AUTO, MORE, VIEW and MENU.
  menu_place between;                                                          // What the pop-out may fill,
  double middle;                                                               // about where across,
  double cell;                                                                 // and the size of its buttons.
};

// The layout on a screen whose part clear of its notch and corners is area, off the gauges, where they show.
flight_layout lay_out_flight(menu_place const &area, std::optional<menu_place> const &gauges);

// Where the controls on foot are, in flight's style.
struct walk_layout {
  menu_place stick;                                                            // The thumb stick's ring at rest,
  menu_place stick_reach;                                                      // and where a thumb that lands takes it, about where it landed.
  menu_place fire;                                                             // Round, as are the four by it.
  menu_place jump;
  menu_place drop;
  menu_place plant;
  menu_place boom;
  menu_place fast;                                                             // By JUMP and DROP as it is by the missile and the cannon.
  std::array<menu_place, 4> row;                                               // Along the top, where flight has them: LEVEL, MORE, VIEW and MENU.
  menu_place hint;                                                             // The line that says how to turn,
  menu_place between;                                                          // what the pop-out may fill,
  double middle;                                                               // about where across,
  double cell;                                                                 // and the size of its buttons.
};

// The layout on foot, where no gauges show. Each button has its place whether or not it shows, so that none moves as others
// come and go.
walk_layout lay_out_walk(menu_place const &area);

// How far down the game's view, which fills `clear`, a mission on foot has its guide, as a part of the view's height: below the
// row and the hint of the controls laid out on area, and where a radio box, while one is up, is over all of it.
double guide_from_top(menu_place const &clear, menu_place const &area);

} // namespace corncob::ios
