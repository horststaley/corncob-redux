#pragma once

#import <UIKit/UIKit.h>
#include "pad.h"

// A touch's number, for as long as UIKit keeps it.
inline corncob::ios::pad::finger_id number_of(UITouch *const touch) {
  return reinterpret_cast<corncob::ios::pad::finger_id>((__bridge void *)touch);
}

// The translucent buttons over the game: the pad drawn, with the touches that UIKit tells of. The flight controls are drawn
// by views of their own.
@interface CorncobTouchPad : UIView
// What is laid out, and what the fingers hold.
- (corncob::ios::pad &)model;
// Brings what is drawn up to it, once a frame and whenever it has changed.
- (void)drawPad;
// Says the text over the middle of the pad for some seconds, whatever page shows, in place of what it said before.
- (void)announce:(NSString *)text for:(NSTimeInterval)seconds;
@end
