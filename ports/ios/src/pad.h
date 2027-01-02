#pragma once

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "flight_controls.h"
#include "game/preferences.h"
#include "menu_settings.h"

namespace corncob::ios {

// The buttons over the game: which there are, where each is, and which finger holds what. Plain C++ that draws nothing, so
// that the iPhone's and the Android phone's apps share it and it is checked on every platform. Places are in points, and
// times are seconds of one steady clock.

// An on-screen button: held while a finger is on it, or tapped, acting when the finger lifts on it.
enum class pad_button {
  // One of the game's controls, held or tapped as its key is.
  control,
  // Flight and walking, tapped.
  view,
  recentre,
  menu,
  more,
  // Flight and walking, tapped: the pages the function keys show.
  mission,
  score,
  help,
  // Menus, tapped: each stands for a key.
  up,
  down,
  left,
  right,
  accept,
  back,
  keyboard,
  sensitivity,
  telemetry,
  sending,
  // Flight's sliders, and on foot the thumb stick and the picture, dragged: never a tap.
  throttle,
  rudder,
  stick,
  drag,
};

// Which button: the button, and for a control, which.
struct pad_tap {
  pad_button button;
  game::control_id control{};

  bool operator==(pad_tap const &) const = default;
};
// Its name in the session's record: for a control, the control's.
std::string_view pad_name(pad_tap tap);
// The key that a tap on it presses, by its GLFW code; none for the buttons that stand for no key.
std::optional<int> key_of(pad_button button);

struct pad_key {
  pad_tap id;
  std::string label;                                                           // Empty for a round one's, as a weapon's or FAST's, which is drawn.
  menu_place frame;
  bool held;                                                                   // Acts while held, rather than when tapped.
  bool lit;                                                                    // What it turns on is on, such as the flaps.
  bool quiet{false};                                                           // One of the row along the top, less marked.
};

// What the buttons are laid out for.
enum class pad_context {
  menus,
  flight,
  walking,
};

using control_set = std::bitset<game::control_count>;

// What the pad shows: the buttons for the context, those of the controls that apply, lit where they are on, kept off
// the gauges.
struct pad_scene {
  pad_context context{pad_context::menus};
  bool typing{false};                                                          // A page asking for typing: the keyboard's button.
  bool own_buttons{false};                                                     // The page has its own to tap: no arrows, OK or BACK show.
  bool picture{false};                                                         // One of the original's pictures: NEXT shows, and SKIP for BACK.
  bool report{false};                                                          // A flight's, which must show a while before a tap too.
  unsigned int message{0};                                                     // Which picture that is, where one may follow another, as shown_frame has it.
  bool back{true};                                                             // The page has one before it: BACK shows.
  bool settings{false};                                                        // The menu whose TILT, LOG and SEND show.
  std::string sensitivity;                                                     // The tilt button's label.
  control_set available;                                                       // The controls that apply now.
  control_set lit;                                                             // Those whose state is on.
  bool chasing{false};                                                         // The view is from outside: VIEW is lit.
  bool pages{false};                                                           // The mission, score and help pages can be shown.
  std::optional<menu_place> gauges;                                            // Where the gauges are, while they show.

  bool operator==(pad_scene const &) const = default;
};

// Whether a control acts while its button is held, as the throttle does, rather than once when it is tapped.
bool held_control(game::control_id id);

// Every button the pad may show, in flight, walking or the menus, each once, and those of them in MORE's pop-out, for the
// session's record to name; the one that turns sending on and off only where sessions can be sent.
struct pad_buttons {
  std::vector<pad_tap> every;
  std::vector<pad_tap> popped;
};
pad_buttons every_pad_button(bool sends);

// The weapons at the right thumb, in the order they are drawn in.
struct pad_weapon {
  game::control_id id;
  char const *label;
  menu_place flight_layout::*place;
};
std::array<pad_weapon, 4> constexpr pad_weapons{{
  {game::control_id::gun, "GUNS", &flight_layout::guns},
  {game::control_id::missile, "MISSILE", &flight_layout::missile},
  {game::control_id::cannon, "CANNON", &flight_layout::cannon},
  {game::control_id::bomb, "BOMB", &flight_layout::bomb},
}};

// FAST, as round and by the weapons or the actions.
pad_tap constexpr pad_fast{pad_button::control, game::control_id::fast_forward};

// The pilot's actions at the right thumb, round as those are and in the order they are drawn in.
struct pad_action {
  game::control_id id;
  char const *label;
  menu_place walk_layout::*place;
};
std::array<pad_action, 5> constexpr pad_actions{{
  {game::control_id::pistol, "FIRE", &walk_layout::fire},
  {game::control_id::jump, "JUMP", &walk_layout::jump},
  {game::control_id::drop_through, "DROP", &walk_layout::drop},
  {game::control_id::charge, "PLANT", &walk_layout::plant},
  {game::control_id::detonate, "BOOM", &walk_layout::boom},
}};

// What the sliders ask of the aircraft in a frame, and on foot the picture of the view.
struct pad_slides {
  std::optional<unsigned int> throttle;                                        // What to set the engine to, if a finger moved it.
  bool brakes{false};
  double rudder{0};                                                            // -1, left, to 1, right.
  view_drag view{};                                                            // How far a finger turned it since the last frame,
  bool dragging{false};                                                        // and whether one drags it still.
};

// The pad itself: laid out for flight, for walking or for the menus, with each finger tracked on its own so that throttle,
// fire and the rest can be held together. The controls used less sit in a pop-out that MORE opens and closes.
//
// On foot the picture itself is dragged, wherever nothing else is. A finger keeps to what it went down on: one that began on the
// picture presses no button it passes over, and one that began on the stick or a button turns no view, but for FIRE's, which
// aims as it fires.
class pad {
public:
  // A finger, by a number that is its own for as long as it is down.
  using finger_id = std::uintptr_t;

  // Told of each press as its finger lifts, or is taken away, and of each drag of a slider, for the session's record: a
  // line's kind and its fields.
  std::function<void(std::string_view kind, std::string const &fields)> record;
  // Told where the flight controls are, each time they are laid out, for the runs in a simulator.
  std::function<void(std::string const &)> placed;
  // Told of what a finger is to feel, where the phone can make it felt.
  enum class feeling {
    thud,                                                                      // A round button taken, or the brakes going on or off.
    click,                                                                     // A ninth of the throttle that the engine took: it refuses some.
    soon,                                                                      // A slider taken, whose clicks may come next.
  };
  std::function<void(feeling)> felt;

private:
  // A finger that went down on a button, where it is, whether that is still on it, and how long it has been on it.
  struct finger {
    pad_tap id;
    double x;
    double y;
    bool on;
    double on_since;
    double began;
    double held{0};
    std::optional<menu_place> fires_at{};                                      // For FIRE's, its button's place: it fires wherever it goes, until that
                                                                               // moves.
    double held_until(double const now) const {return held + (on ? now - on_since : 0);}
  };
  struct item;

  double width{0};                                                             // The whole pad's,
  double height{0};
  menu_place area{};                                                           // and its part clear of the screen's notch and corners.
  std::vector<pad_key> laid;
  bool laid_out{false};                                                        // Those, which may be none, are the scene's.
  std::map<finger_id, finger> fingers;
  std::vector<pad_tap> taps;
  pad_scene scene;
  std::string recording;
  std::string sending;
  bool more{false};                                                            // The pop-out is open.
  pad_context played{pad_context::menus};                                      // Flight or walking, as last shown; menus before.
  std::optional<menu_place> popped;                                            // Behind the pop-out's buttons, while it is open.
  settings_guard guard;                                                        // Of the buttons that change a setting.
  settings_guard next_guard;                                                   // Of NEXT and SKIP, which show where the weapons were.
  // The flight controls: each slider with its finger and the place it is at, none where it isn't shown.
  flight_readings readings;
  std::optional<flight_layout> flight;
  throttle_slider throttle;
  rudder_slider rudder;
  std::optional<finger_id> on_throttle;
  std::optional<finger_id> on_rudder;
  std::optional<menu_place> throttle_at;
  std::optional<menu_place> rudder_at;
  // The controls on foot, likewise.
  std::optional<walk_layout> walk;
  thumb_stick stick;
  look_slider look;
  std::optional<finger_id> on_stick;
  std::optional<menu_place> stick_at;
  std::optional<menu_place> look_at;                                           // The whole pad, which its buttons are over.
  struct made_up_push {
    game::control_id way;
    double until;
  };
  std::optional<made_up_push> pushed;                                          // By push_stick().
  std::string hint;
  slides_shown posed{slides_shown::none};
  int steps_asked{0};                                                          // Of the throttle, by step_throttle().
  bool asked_throttle{false};                                                  // By a finger or step_throttle(), in the last frame.
  bool felt_braking{false};
  unsigned int layouts_made{0};
  bool dirty{true};

  static std::vector<item> flight_row();
  static std::vector<item> flight_more();
  static std::vector<item> walking_row();
  static std::vector<item> walking_more();
  static bool applies(item const &each, control_set const &available, bool pages);
  friend pad_buttons every_pad_button(bool sends);

  void lay_out(double now);
  void lay_out_menu();
  void lay_out_flying();
  void lay_out_walking();
  void lay_out_more(std::vector<item> const &items, menu_place const &place, double middle, double size);
  void add(item const &each, menu_place const &frame);
  pad_key const *key_at(double x, double y) const;
  bool on_slider(std::optional<menu_place> const &place, double x, double y, bool to_edge) const;
  bool on_stick_reach(double x, double y) const;
  void note_press(finger const &gone, double now) const;
  void note_slide(std::string const &fields) const;
  void feel(feeling what) const;
  void drop_throttle(double now);
  void drop_rudder(double now);
  void drop_stick(double now);
  void drop_look(double now);
  void end_look(finger_id which, double now);

public:
  pad();
  ~pad();

  // The pad's size, and its part clear of the screen's notch and corners.
  void resize(double across, double down, menu_place const &clear, double now);
  // Lays out the buttons for the scene, if it changed.
  void show(pad_scene const &next, double now);
  // The frame just drawn reached the screen, or never did. A button that must have shown a while counts from the first that
  // did.
  void seen(double now);
  void unseen();
  // Opens or closes the pop-out.
  void show_more(bool open, double now);
  void toggle_more(double now);
  // The labels of the menus' button that turns the session's record on and off, and of the one below it that turns sending
  // sessions on and off; without a label there is no such button.
  void label_recording(std::string const &label, double now);
  void label_sending(std::string const &label, double now);
  // The line on foot that says how to turn, shown while the pop-out is shut; none if empty.
  void tell(std::string_view const words) {hint = words;}
  // Holds the sliders without a finger, for stills of them; on foot the stick, with every button showing.
  void pose(slides_shown which);

  // Whether a finger at a place is the pad's, on a button or a slider, rather than the game's beneath.
  bool takes(double x, double y) const;
  // A finger goes down, moves, lifts or is taken away, as by a call or a gesture of the system's: where, when it did as the
  // system has it, and the time now, by which the sliders' frames go.
  // Whether one that goes down has a button to hold, rather than a slider or nothing.
  bool touch(finger_id which, double x, double y, double at, double now);
  void move(finger_id which, double x, double y, double at, double now);
  // Whether MORE was tapped: toggle_more() is then to follow, but only once every finger that lifted in the same event has,
  // as another may have been on a button of the pop-out.
  [[nodiscard]] bool lift(finger_id which, double x, double y, double at, double now);
  void cancel(finger_id which, double at, double now);
  // Every finger is let go of, as the app is left: their ends may never come.
  void let_go(double now);

  // Once a frame in flight: what the sliders ask, and what the engine and the weapons then are.
  pad_slides slides(double now);
  // What a finger asked of the view in a frame that took no time is asked for again in the next, unless it is let go of by then.
  void put_back(view_drag const &undone) {look.put_back(undone);}
  void read(flight_readings const &now);
  // Steps the throttle without a finger, as a screen reader does, each of the size a key's is.
  void step_throttle(int steps);
  unsigned int stepped() const;                                                // The setting once the steps are taken.

  // Pushes the stick a way without a finger, until a time, as a screen reader and the made-up hand do; or lets go of it.
  void push_stick(std::optional<game::control_id> way, double until, double now);

  // The held controls with a finger on their buttons, or on the stick.
  control_set held_controls() const;
  bool holding(pad_tap which) const;
  // The tapped buttons since the last call, in the order they were tapped.
  std::vector<pad_tap> take_taps();
  // The buttons laid out, each by its label and its middle.
  std::vector<tap_target> targets() const;

  // What to draw.
  pad_context context() const {return scene.context;}
  std::vector<pad_key> const &keys() const {return laid;}
  std::optional<menu_place> const &tray() const {return popped;}
  std::optional<flight_layout> const &flying() const {return flight;}          // In flight, where its controls are,
  bool throttle_shown() const {return throttle_at.has_value();}                // and whether each slider shows.
  bool rudder_shown() const {return rudder_at.has_value();}
  std::optional<walk_layout> const &walking() const {return walk;}             // On foot the same,
  bool stick_shown() const {return stick_at.has_value();}
  thumb_stick const &walked_by() const {return stick;}                         // with how the stick is held,
  std::string_view hinted() const;                                             // and the hint, empty if it isn't to show.
  flight_readings const &engine() const {return readings;}
  double pulled() const {return throttle.pulled();}                            // Points below idle.
  bool braking() const {return throttle.braking();}
  bool throttle_held() const {return throttle.touched();}
  double steered() const;                                                      // The rudder's finger and the brakes' together.
  bool rudder_held() const {return rudder.touched() || throttle.braking();}
  // How many of a weapon are ready, where they are counted.
  std::optional<unsigned int> ready(game::control_id id) const;
  unsigned int layouts() const {return layouts_made;}                          // How many times the buttons were laid out.
  // Whether a button has changed since last asked, so that they need drawing again. The sliders and the weapons aren't told of.
  bool take_dirty();
};

} // namespace corncob::ios
