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

/* On foot, the degrees of tilt to a side that turn nothing, more than the stick's as a device at rest is often held a
   few degrees off level; those beyond them that give the full turn at sensitivity 1, and its rate in degrees a second;
   and the degrees the view looks up or down for each degree of forward or back tilt beyond the dead zone at sensitivity
   1, as far as the limit. */
#define TILT_WALK_TURN_ZONE_DEGREES 5.0
#define TILT_WALK_TURN_RANGE_DEGREES 20.0
#define TILT_WALK_TURN_RATE 90.0
#define TILT_WALK_LOOK_GAIN 2.0
#define TILT_WALK_LOOK_LIMIT_DEGREES 90.0

/* On foot, a tilt to a side is the screen turned like a wheel or one side of it pushed away. Each leans the device, which
   gravity shows and which alone decides which way the pilot turns; but nearly upright a push, and nearly flat a wheel's
   turn, is mostly a swing about the vertical, which gravity doesn't show. That swing, from a centre of its own, strengthens
   the lean that came with it. A swing that brought no lean is the player turning round, and does nothing.

   The swing counts by how much of a tilt gravity leaves out in that hold, from all of it to none where the smallest share
   below is left, about 31 to 59 degrees back; beyond the first few degrees; and by no more than so many degrees for each
   degree of lean beyond the first, so that a small lean gives at most a gentle turn. */
#define TILT_SWING_LEAST_SHARE 0.35
#define TILT_SWING_ZONE_DEGREES 2.0
#define TILT_SWING_GAIN 2.8
#define TILT_SWING_LEAN_DEGREES 1.0
/* Its centre follows the device at the first number of degrees a second while the tilt turns nothing, or at the second while the
   device also swings no faster than that itself, and is held still while the tilt turns the pilot, so that a tilt held never
   fades. The lean the device rests at follows its roll at the second too, while it is at that centre and still. */
#define TILT_SWING_FOLLOW 4.0
#define TILT_SWING_STILL_FOLLOW 15.0
/* A tilt leans the device by at least so many degrees and this share of its swing, if a moment later. A swing beyond that for
   longer than so many seconds, or at all with a lean to the other side, is the player turning round, or was measured wrongly,
   and the centre follows what is beyond it, at so many degrees a second. Once it has followed more than so many degrees, the
   swing does nothing until the centre has caught up with all of it. */
#define TILT_SWING_ROUND_LEAN_DEGREES 0.5
#define TILT_SWING_ROUND_SHARE 0.08
#define TILT_SWING_ROUND_SECONDS 0.3
#define TILT_SWING_ROUND_FOLLOW 120.0
#define TILT_SWING_ROUND_DEGREES 25.0
/* Over a gap between samples of up to so many seconds, as when a frame comes late, the swing goes on from what it was, by
   the rates at the gap's ends, so that a tilt held or made through it still turns the pilot. */
#define TILT_SWING_GAP_SECONDS 1.0
/* Where the screen leans over the player's face, a side pushed away leans the device the other way, so there a swing also
   counts with a lean to its other side, and then outweighs it: more and more from the first sine of that hold on, and wholly
   from the second. */
#define TILT_SWING_OVER_FROM 0.2
#define TILT_SWING_OVER_FULL 0.4
/* There a wheel's turn and a push to the same side lean the device to opposite sides, and only the swing tells them apart. So
   once a tilt turns the pilot, no swing turns them the other way until the lean is back within so many degrees of its rest. */
#define TILT_WAY_KEPT_DEGREES 2.0
/* The fastest swing counted, in degrees a second, is about the most a gyroscope measures. */
#define TILT_SWING_FASTEST 2000.0
/* From a reference that leans further to a side than this, the player lies on that side, where gravity shows both ways to
   tilt, and all of the tilt is taken from it. */
#define TILT_ON_SIDE_DEGREES 50.0

/* The tilt from the reference, in radians, before it is shaped into the stick: roll positive turning the screen
   clockwise, pitch positive tilting its top towards the player. */
typedef struct {
  double roll;
  double pitch;
} tilt_angles;

/* How the device has swung about the vertical on foot. One that is all zeros is reset. */
typedef struct {
  double swung;     /* From the swing's centre, in degrees, positive clockwise from above. */
  double rest;      /* The roll the device rests at when it is at that centre, in radians, */
  int rested;       /* and whether it has. */
  double beyond;    /* For how many seconds the swing has been more than the lean accounts for, */
  double followed;  /* how many degrees of that the centre has followed, negative for how many it may before they count, */
  int turned_round; /* and whether all of the swing is the player turning round. */
  int way;          /* Over the face, the way the tilt turns the pilot, 1 right and -1 left, or 0, */
  int leant;        /* and to which side of its rest the device leaned as that began. */
} tilt_swing;

/* A tilt to a side on foot, in radians, positive to the right, and the part of it that the lean gives alone. */
typedef struct {
  double tilt;
  double lean;
} tilt_walk_tilt;

/* Steadying, a 1-euro filter on each angle (Casiez, Roussel and Vogel, CHI 2012): a low-pass whose cutoff, in hertz,
   is the least below while the tilt holds still and rises by the beta for each radian a second it moves, so that hand
   tremor and sensor noise are smoothed away while a deliberate move is followed at once. Its speed is smoothed at the
   derivative cutoff. Samples further apart than the gap start it afresh; those closer than the shortest count as that
   far apart. */
#define TILT_STEADY_LEAST_CUTOFF 1.0
#define TILT_STEADY_BETA 8.0
#define TILT_STEADY_DERIVATIVE_CUTOFF 1.0
#define TILT_STEADY_GAP_SECONDS 0.25
#define TILT_STEADY_SHORTEST_SECONDS 0.001

/* One angle's steadying: the value it gives, its smoothed speed in radians a second, and whether it has had a sample
   since it was last reset. */
typedef struct {
  double value;
  double speed;
  int primed;
} tilt_steady_axis;

/* Both angles' steadying. One that is all zeros is reset. */
typedef struct {
  tilt_steady_axis roll;
  tilt_steady_axis pitch;
} tilt_steady;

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

/* The roll and pitch that tilt_to_axes shapes, each within half a turn either way: none where either vector is not
   usable or the orientation is neither landscape. */
tilt_angles tilt_deflection(tilt_vec3 gravity, tilt_orientation orientation, tilt_vec3 reference);

/* The stick for angles from tilt_deflection, or steadied from them: each shaped by tilt_shape_axis. */
tilt_axes tilt_shape(tilt_angles deflection, double sensitivity);

/* On foot, the turn for a tilt to a side from tilt_walk_step, in degrees a second, positive turning right: none within
   TILT_WALK_TURN_ZONE_DEGREES or for NaN, then rising quickly for a small tilt beyond it and more slowly for a larger,
   reaching TILT_WALK_TURN_RATE at TILT_WALK_TURN_RANGE_DEGREES, over the sensitivity, beyond it, and no more further on. */
double tilt_walk_turn(double tilt_rad, double sensitivity);

/* On foot, the view's pitch for a pitch from tilt_deflection, or steadied from it, in degrees, positive looking up: none
   within the dead zone or for NaN, then TILT_WALK_LOOK_GAIN degrees, times the sensitivity, for each degree beyond it,
   as far as TILT_WALK_LOOK_LIMIT_DEGREES. It depends on the pitch held alone, so a level device gives a level view. */
double tilt_walk_look(double pitch_rad, double sensitivity);

/* How fast the device swings about the vertical, in degrees a second, positive clockwise from above: from gravity and the
   rotation Core Motion measures, in radians a second about each axis by the right-hand rule, both in the device's frame.
   None where gravity is not usable or the rotation is not finite. */
double tilt_swing_rate(tilt_vec3 gravity, tilt_vec3 rotation);

/* On foot, the tilt to a side for a deflection from the reference, steadied, once the device has swung by swung degrees in
   the seconds since the last sample. Clockwise as the player sees the screen, and the right side pushed away, are to the
   right, but for a push 5 to 20 degrees past upright, which may do nothing or go the other way. Anything not finite, a negative time, a reference that is not usable or an orientation that is
   neither landscape gives none and resets the swing. */
tilt_walk_tilt tilt_walk_step(tilt_swing *swing, tilt_angles deflection, tilt_vec3 reference, tilt_orientation orientation, double swung, double seconds);

/* Forgets the samples steadied so far: the next is taken as it is. */
void tilt_steady_reset(tilt_steady *steady);

/* The angles steadied, given a new sample of them seconds after the last: each first brought within half a turn either
   way, NaN counting as none. A sample that is the first since a reset, or follows a gap longer than
   TILT_STEADY_GAP_SECONDS or of no finite, non-negative length, is taken as it is. A gap of 0, the same sample again,
   changes nothing. Otherwise each angle moves from where it was towards the sample, never beyond it. */
tilt_angles tilt_steady_step(tilt_steady *steady, tilt_angles sample, double seconds);

#ifdef __cplusplus
}
#endif

#endif /* CORNCOB_IOS_TILT_H */
