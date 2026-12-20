#ifndef CORNCOB_IOS_TILT_H
#define CORNCOB_IOS_TILT_H

/* Flying by tilting the device: the direction of gravity, as Core Motion measures it in the device's frame, becomes the
   stick's two axes, relative to a reference attitude the player sets by recentring. Plain C, so that it can be proved
   as well as tested: Aristotle's spec for this folder states what it keeps. Built without contracting floating-point
   operations into fused multiply-adds, which the spec assumes. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Gravity, or a reference attitude, in the device's frame, as CMDeviceMotion.gravity gives it: x towards the right
   edge and y towards the top edge of the device held upright in portrait, z out of the screen; about 1 long when the
   device is still. Only its direction counts. It is usable when its components are finite and not all zero. */
typedef struct {
  double x;
  double y;
  double z;
} tilt_vec3;

/* Which way up the game's landscape screen is, as UIKit names the interface orientations: landscape right has the
   home end of the device on the right, landscape left on the left. */
typedef enum {
  TILT_LANDSCAPE_LEFT = 0,
  TILT_LANDSCAPE_RIGHT = 1
} tilt_orientation;

/* The stick's deflection, each axis -32767 to 32767: x positive rolls right, y positive pulls back, nose up. */
typedef struct {
  int16_t x;
  int16_t y;
} tilt_axes;

/* Degrees of tilt from the reference that the stick ignores, and the degrees beyond them that give full deflection at
   sensitivity 1. */
#define TILT_DEAD_ZONE_DEGREES 2.0
#define TILT_FULL_DEGREES 30.0
/* The sensitivities the player can choose between: full deflection at 30 degrees divided by the sensitivity beyond the
   dead zone. One that is not a finite positive number counts as 1; others are clamped to this range. */
#define TILT_LOWEST_SENSITIVITY 0.5
#define TILT_HIGHEST_SENSITIVITY 2.0

/* The reference before the player recentres, in the device's frame: the screen held in the orientation given, level,
   tilted back 40 degrees from upright. An orientation that is neither counts as landscape right. */
tilt_vec3 tilt_default_reference(tilt_orientation orientation);

/* The new reference on recentring: the gravity measured now if it is usable, otherwise the old reference. */
tilt_vec3 tilt_recentre(tilt_vec3 gravity, tilt_vec3 old_reference);

/* One axis's deflection for an angle from the reference, in radians: none within the dead zone, then growing in
   proportion to full deflection 30 degrees over the sensitivity beyond it, and full beyond that; none for NaN. */
int16_t tilt_shape_axis(double deflection_rad, double sensitivity);

/* The stick for the gravity measured and the reference, both in the device's frame, in the screen's orientation:
   centred where either is not usable or the orientation is neither landscape. Roll is the screen turned like a wheel,
   clockwise to roll right; pitch is the screen tilted back from upright, so that tilting the top towards the player
   pulls back. Each is shaped by tilt_shape_axis. */
tilt_axes tilt_to_axes(tilt_vec3 gravity, tilt_orientation orientation, tilt_vec3 reference, double sensitivity);

#ifdef __cplusplus
}
#endif

#endif /* CORNCOB_IOS_TILT_H */
