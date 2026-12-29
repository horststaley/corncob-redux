#pragma once

#import <UIKit/UIKit.h>
#include <bitset>
#include <optional>
#include <string>
#include <vector>
#include "flight_controls.h"
#include "game/preferences.h"
#include "menu_settings.h"

namespace corncob::ios {

// An on-screen button: held while a finger is on it, or tapped, acting when the finger lifts on it.
enum class pad_button {
  // One of the game's controls, held or tapped as its key is.
  control,
  // Flight, dragged: the throttle, whose pull below idle is the brakes' control, and the rudder.
  throttle,
  rudder,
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
};

// Which button: the button, and for a control, which.
struct pad_tap {
  pad_button button;
  game::control_id control{};

  bool operator==(pad_tap const &) const = default;
};

struct pad_key {
  pad_tap id;
  std::string label;                                                           // None for a weapon's, which draws itself.
  CGRect frame;                                                                // In the pad's points.
  bool held;                                                                   // Acts while held, rather than when tapped.
  bool lit;                                                                    // What it turns on is on, such as the flaps.
  bool quiet{false};                                                           // One of flight's row along the top, with round ends.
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
  unsigned int message{0};                                                     // Which that is, where one may follow another, as shown_frame has it.
  bool back{true};                                                             // The page has one before it: BACK shows.
  bool settings{false};                                                        // The menu whose TILT, LOG and SEND show.
  std::string sensitivity;                                                     // The tilt button's label.
  control_set available;                                                       // The controls that apply now.
  control_set lit;                                                             // Those whose state is on.
  bool chasing{false};                                                         // The view is from outside: VIEW is lit.
  bool pages{false};                                                           // The mission, score and help pages can be shown.
  CGRect gauges{CGRectNull};                                                   // The gauges, in the pad's points; null when none.

  bool operator==(pad_scene const &other) const;
};

// What the sliders ask for in a frame.
struct pad_slides {
  std::optional<unsigned int> throttle;                                        // The setting, only when a finger has moved it.
  bool brakes{false};
  double rudder{0};                                                            // -1, left, to 1, right.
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

} // namespace corncob::ios

// The translucent buttons over the game, laid out for flight, for walking or for the menus, with each finger tracked
// on its own so that throttle, fire and the rest can be held together. In flight the throttle and the rudder are sliders.
// The controls used less sit in a pop-out that MORE opens and closes.
@interface CorncobTouchPad : UIView
// Told of each press as its finger lifts, or is taken away, with how long it was held, for the session's record.
@property(nonatomic, copy) void (^pressed)(corncob::ios::pad_tap tap, NSTimeInterval held);
// Told of each drag of a slider once it is over, as the fields of a line of the session's record.
@property(nonatomic, copy) void (^slid)(std::string const &fields);
// Told, each time flight's controls are laid out, where they are, for the simulator's runs to touch them by.
@property(nonatomic, copy) void (^placed)(std::string const &places);
// The label of the menus' button that turns the session's record on and off.
@property(nonatomic, copy) NSString *recording;
// The label of the one below it that turns sending sessions on and off; without a label there is no such button.
@property(nonatomic, copy) NSString *sending;
// Lays out the buttons for the scene, if it changed.
- (void)show:(corncob::ios::pad_scene const &)scene;
// Says the text over the middle of the pad for some seconds, whatever page shows, in place of what it said before.
- (void)announce:(NSString *)text for:(NSTimeInterval)seconds;
// Opens or closes the pop-out.
- (void)showMore:(BOOL)open;
// Holds the sliders so whenever they show.
- (void)showSlides:(corncob::ios::slides_shown)which;
// What the aircraft's engine and weapons are at now, for the flight controls to show; kept until told again.
- (void)read:(corncob::ios::flight_readings const &)now;
// What the sliders ask for: once a frame, before the game's.
- (corncob::ios::pad_slides)slides;
// Lets go of every finger, as when the app is left: its touches may never end.
- (void)letGo;
// The held controls with a finger on their buttons.
- (corncob::ios::control_set)heldControls;
// The control under the middle of the button with this label, as a finger there would hold it; none if none is laid out.
- (std::optional<corncob::game::control_id>)controlUnder:(std::string const &)label;
// The buttons laid out, each by its label and its middle in the pad's points.
- (std::vector<corncob::ios::tap_target>)targets;
// The tapped buttons since the last call, in the order they were tapped.
- (std::vector<corncob::ios::pad_tap>)takeTaps;
@end
