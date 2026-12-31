#pragma once

#import <UIKit/UIKit.h>
#include <optional>
#include "flight_controls.h"
#include "weapon_outline.h"

// The controls at the thumbs as drawn, in flight and on foot, each a view of its own over the pad, which has their touches: what moves with a finger or
// the engine is a view that is moved, so that neither the pad nor the control is drawn again for it. They are plain colours
// rather than the system's blurred materials, which would be worked out again over every frame of the game. Nor does anything
// here or on the pad clip to its rounded corners, for the same reason: five labels that did made a frame wait 8 ms longer
// for the GPU in the simulator.

// Puts a ground behind a label that has its layer's rounded corners, which the label's own backgroundColor has only if clipped.
void set_ground(UILabel *label, UIColor *colour);

// The throttle's track, with idle and full marked and the brakes' part at its foot, and its knob.
@interface CorncobThrottleView : UIView
- (void)place:(corncob::ios::flight_layout const &)layout;
// The engine's setting and the most it may have now, and how far below idle a finger pulls the knob, braking or not.
- (void)showSetting:(unsigned int)setting most:(unsigned int)most pulled:(double)pulled braking:(bool)braking held:(bool)held;
@end

// The rudder's track and its knob, -1 to 1 across it.
@interface CorncobRudderView : UIView
- (void)place:(corncob::ios::menu_place const &)place;
- (void)showValue:(double)value held:(bool)held;
@end

// The thumb stick on foot: its ring, with an arrow each way, and its knob.
@interface CorncobStickView : UIView
// Lays the ring out where it is while no thumb is on it, and shows it at once as the line below does.
- (void)place:(corncob::ios::menu_place const &)place centre:(std::optional<corncob::ios::thumb_stick::offset>)centre knob:(corncob::ios::thumb_stick::offset)moved;
// Where the thumb landed, which the ring is then about, if it is on the stick, and how far from there the knob is.
- (void)showCentre:(std::optional<corncob::ios::thumb_stick::offset>)centre knob:(corncob::ios::thumb_stick::offset)moved;
@end

// The round button of a weapon or of the pilot's action: its drawing, its name, and, where they are counted, how many are ready.
@interface CorncobWeaponView : UIView
- (instancetype)initWithDrawing:(corncob::ios::weapon_drawing)drawing name:(NSString *)name;
- (void)showHeld:(bool)held;
- (void)showReady:(std::optional<unsigned int>)ready;
@end
