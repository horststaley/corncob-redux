#pragma once

#import <UIKit/UIKit.h>
#include <bitset>
#include <optional>
#include <string>
#include <vector>
#include "game/preferences.h"

namespace corncob::ios {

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
};

// Which button: the button, and for a control, which.
struct pad_tap {
  pad_button button;
  game::control_id control{};

  bool operator==(pad_tap const &) const = default;
};

struct pad_key {
  pad_tap id;
  std::string label;
  CGRect frame;                                                                // In the pad's points.
  bool held;                                                                   // Acts while held, rather than when tapped.
  bool lit;                                                                    // What it turns on is on, such as the flaps.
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
// on its own so that throttle, fire and the rest can be held together. The controls used less sit in a pop-out that
// MORE opens and closes.
@interface CorncobTouchPad : UIView
// Told of each press as its finger lifts, or is taken away, with how long it was held, for the session's record.
@property(nonatomic, copy) void (^pressed)(corncob::ios::pad_tap tap, NSTimeInterval held);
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
// The held controls with a finger on their buttons.
- (corncob::ios::control_set)heldControls;
// The control under the middle of the button with this label, as a finger there would hold it; none if none is laid out.
- (std::optional<corncob::game::control_id>)controlUnder:(std::string const &)label;
// The tapped buttons since the last call, in the order they were tapped.
- (std::vector<corncob::ios::pad_tap>)takeTaps;
@end
