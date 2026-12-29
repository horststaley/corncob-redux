#pragma once

#import <UIKit/UIKit.h>
#include "pad.h"

// The translucent buttons over the game: the pad drawn, with the touches that UIKit tells of. The flight controls are drawn
// by views of their own.
@interface CorncobTouchPad : UIView
// What is laid out, and what the fingers hold.
- (corncob::ios::pad &)model;
// Lays out the buttons for the scene, if it changed.
- (void)show:(corncob::ios::pad_scene const &)scene;
// The label of the menus' button that turns the session's record on and off, and of the one below it that turns sending
// sessions on and off; without a label there is no such button.
- (void)labelRecording:(NSString *)label;
- (void)labelSending:(NSString *)label;
// Says the text over the middle of the pad for some seconds, whatever page shows, in place of what it said before.
- (void)announce:(NSString *)text for:(NSTimeInterval)seconds;
// Opens or closes the pop-out.
- (void)showMore:(BOOL)open;
// What the sliders ask of the aircraft, once a frame, in flight or not.
- (corncob::ios::pad_slides)slides;
// What the engine and the weapons then are, once a frame in flight.
- (void)read:(corncob::ios::flight_readings const &)readings;
// Lets go of every finger, as the app is left: their ends may never come.
- (void)letGo;
@end
