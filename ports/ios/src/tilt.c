#include "tilt.h"
#include <math.h>

/* Gravity in the screen's frame, scaled: x towards the screen's right, y towards its top, z out of it. */
typedef struct {
  double x;
  double y;
  double z;
} screen_gravity;

static double const pi = 3.14159265358979323846;

static int usable(tilt_vec3 const g) {
  return isfinite(g.x) && isfinite(g.y) && isfinite(g.z) && (g.x != 0.0 || g.y != 0.0 || g.z != 0.0);
}

static int landscape(tilt_orientation const orientation) {
  return orientation == TILT_LANDSCAPE_LEFT || orientation == TILT_LANDSCAPE_RIGHT;
}

static double largest(double const a, double const b, double const c) {
  double const ab = a > b ? a : b;
  return ab > c ? ab : c;
}

/* Gravity divided by scale, which is finite and not zero, so that tiny and huge gravity neither underflow nor overflow
   in what is worked from it; adding 0 makes each zero +0, so that gravity equal to the reference as C compares them is
   the same on the screen, bit for bit, and so centres the stick. */
static screen_gravity on_screen(tilt_vec3 const g, tilt_orientation const orientation, double const scale) {
  screen_gravity s;
  /* Landscape right turns the device's top to the screen's left; landscape left turns it to the right. */
  if(orientation == TILT_LANDSCAPE_LEFT) {
    s.x = g.y / scale + 0.0;
    s.y = -(g.x / scale) + 0.0;
  } else {
    s.x = -(g.y / scale) + 0.0;
    s.y = g.x / scale + 0.0;
  }
  s.z = g.z / scale + 0.0;
  return s;
}

/* The screen turned clockwise, like a wheel, from upright: the angle whose sine is gravity's share to the right. Only for
   usable gravity, scaled by its largest component, so that its length is between 1 and the square root of 3. */
static double roll_of(tilt_vec3 const g, tilt_orientation const orientation) {
  screen_gravity const s = on_screen(g, orientation, largest(fabs(g.x), fabs(g.y), fabs(g.z)));
  double const length = sqrt(s.x * s.x + s.y * s.y + s.z * s.z);
  double share = s.x / length;
  if(share > 1.0) share = 1.0;
  if(share < -1.0) share = -1.0;
  return asin(share);
}

/* The screen tilted back from upright, about its horizontal axis: 0 upright, a quarter turn lying face up. From the two
   components it needs, the screen's y and z, scaled by the larger of them: scaled by the largest of all three, both could
   underflow to zero beside a large component across the screen, and leave atan2 nothing to go on. When both are zero,
   gravity lies across the screen and has no pitch; any answer will do. */
static double pitch_of(tilt_vec3 const g, tilt_orientation const orientation) {
  tilt_vec3 const upright = {g.x, 0.0, g.z};
  double const scale = largest(fabs(g.x), fabs(g.z), 0.0);
  screen_gravity const s = on_screen(upright, orientation, scale != 0.0 ? scale : 1.0);
  return atan2(-s.z, -s.y);
}

/* An angle in radians, within a whole turn either way, brought within half a turn either way. */
static double wrapped(double const angle) {
  double result = angle;
  if(result > pi) result -= 2.0 * pi;
  if(result < -pi) result += 2.0 * pi;
  return result;
}

static double effective_sensitivity(double const requested) {
  if(!isfinite(requested) || requested <= 0.0) return 1.0;
  if(requested < TILT_LOWEST_SENSITIVITY) return TILT_LOWEST_SENSITIVITY;
  if(requested > TILT_HIGHEST_SENSITIVITY) return TILT_HIGHEST_SENSITIVITY;
  return requested;
}

tilt_vec3 tilt_default_reference(tilt_orientation const orientation) {
  /* On the screen, gravity straight down its face and 40 degrees into it: none to its right, the rest towards its foot.
     The screen's foot is the device's left edge in landscape right, and its right edge in landscape left. The
     constants are the doubles nearest cos 40 and sin 40 degrees. */
  double const cos_40 = 0x1.8836fa2cf5039p-1;
  double const sin_40 = 0x1.491b7523c161dp-1;
  tilt_vec3 const reference = {orientation == TILT_LANDSCAPE_LEFT ? cos_40 : -cos_40, 0.0, -sin_40};
  return reference;
}

tilt_vec3 tilt_recentre(tilt_vec3 const gravity, tilt_vec3 const old_reference) {
  return usable(gravity) ? gravity : old_reference;
}

int16_t tilt_shape_axis(double const deflection_rad, double const sensitivity) {
  if(isnan(deflection_rad)) return 0;
  double const degrees = fabs(deflection_rad) * 180.0 / pi;
  if(degrees <= TILT_DEAD_ZONE_DEGREES) return 0;
  double share = (degrees - TILT_DEAD_ZONE_DEGREES) / (TILT_FULL_DEGREES / effective_sensitivity(sensitivity));
  if(share > 1.0) share = 1.0;
  int16_t const magnitude = (int16_t)lround(share * 32767.0);
  return deflection_rad < 0.0 ? (int16_t)-magnitude : magnitude;
}

tilt_axes tilt_to_axes(tilt_vec3 const gravity, tilt_orientation const orientation, tilt_vec3 const reference, double const sensitivity) {
  tilt_axes axes = {0, 0};
  if(!landscape(orientation) || !usable(gravity) || !usable(reference)) return axes;
  axes.x = tilt_shape_axis(roll_of(gravity, orientation) - roll_of(reference, orientation), sensitivity);
  axes.y = tilt_shape_axis(wrapped(pitch_of(reference, orientation) - pitch_of(gravity, orientation)), sensitivity);
  return axes;
}
