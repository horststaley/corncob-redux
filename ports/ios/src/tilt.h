#ifndef CORNCOB_IOS_TILT_H
#define CORNCOB_IOS_TILT_H

/* Flying by tilting the device: the direction of gravity, as Core Motion measures it in the device's frame, becomes the
   stick's two axes, relative to a reference attitude the player sets by recentring. Plain C, so that it can be proved
   as well as tested. */

#ifdef __cplusplus
extern "C" {
#endif

/* Gravity in the device's frame, as CMDeviceMotion.gravity gives it: x towards the right edge and y towards the top
   edge of the device held upright in portrait, z out of the screen; about 1 long when the device is still. */
typedef struct {
  double x;
  double y;
  double z;
} tilt_gravity;

/* Which way up the game's landscape screen is: the interface orientations UIKit names landscape right, with the home
   end of the device on the right, and landscape left. */
typedef enum {
  tilt_landscape_right = 0,
  tilt_landscape_left = 1
} tilt_orientation;

/* The stick's deflection, each axis -32767 to 32767: x positive rolls right, y positive pulls back, nose up. */
typedef struct {
  int x;
  int y;
} tilt_stick;

/* Degrees of tilt from the reference that the stick ignores, and that give full deflection at sensitivity 1. */
#define TILT_DEAD_ZONE_DEGREES 2.0
#define TILT_FULL_DEGREES 30.0
/* The sensitivities the player can choose between: full deflection at 30 degrees divided by the sensitivity. */
#define TILT_LOWEST_SENSITIVITY 0.5
#define TILT_HIGHEST_SENSITIVITY 2.0

/* The sensitivity used: 1 where it is not a finite positive number, otherwise clamped to the range above. */
double tilt_sensitivity(double requested);

/* The reference before the player recentres, in the device's frame: the screen level, held in the orientation given,
   tilted back 40 degrees from upright. */
tilt_gravity tilt_default_reference(tilt_orientation orientation);

/* The new reference on recentring: the gravity measured now, unless it is not finite or has no length, when the old
   reference stays. */
tilt_gravity tilt_recentre(tilt_gravity measured, tilt_gravity reference);

/* The stick for the gravity measured, the reference, both in the device's frame, the screen's orientation and the
   sensitivity: centred where either gravity is not finite or has no length. Roll is the screen turned like a wheel,
   clockwise to roll right; pitch is the screen tilted back from upright, so that tilting the top towards the player
   pulls back. Within the dead zone of the reference an axis is centred; beyond it, the deflection grows in proportion,
   to full deflection at 30 degrees over the sensitivity, and stays full beyond. */
tilt_stick tilt_to_stick(tilt_gravity measured, tilt_gravity reference, tilt_orientation orientation, double sensitivity);

#ifdef __cplusplus
}
#endif

#endif /* CORNCOB_IOS_TILT_H */
