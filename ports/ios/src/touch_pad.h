#pragma once

#import <UIKit/UIKit.h>
#include <string>
#include <vector>

namespace corncob::ios {

// An on-screen button: held while a finger is on it, or tapped, acting when the finger lifts on it.
enum class pad_button {
  // Flight, held.
  throttle_up,
  throttle_down,
  gun,
  missile,
  brakes,
  // Flight, tapped.
  view,
  recentre,
  menu,
  // Menus, tapped: each stands for a key.
  up,
  down,
  left,
  right,
  accept,
  back,
  keyboard,
  sensitivity,
};

struct pad_key {
  pad_button button;
  std::string label;
  CGRect frame;                                                                // In the pad's points.
  bool held;                                                                   // Acts while held, rather than when tapped.
};

} // namespace corncob::ios

// The translucent buttons over the game, laid out for flight or for the menus, with each finger tracked on its own so
// that throttle, fire and the rest can be held together.
@interface CorncobTouchPad : UIView
// Lays out the buttons for flight, or for the menus; the sensitivity button's label says how tilt is set.
- (void)showFlight:(BOOL)flying typing:(BOOL)typing sensitivity:(NSString *)sensitivity;
// Whether a held button has a finger on it.
- (BOOL)holding:(corncob::ios::pad_button)button;
// The tapped buttons since the last call, in the order they were tapped.
- (std::vector<corncob::ios::pad_button>)takeTaps;
@end
