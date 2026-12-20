#include "tilt.h"
#include <math.h>

/* Gravity in the screen's frame, scaled so that its largest component is 1: x towards the screen's right, y towards its
   top, z out of it. */
typedef struct {
  double x;
  double y;
  double z;
} screen_gravity;

static int usable(tilt_gravity const g) {
  return isfinite(g.x) && isfinite(g.y) && isfinite(g.z) && (g.x != 0.0 || g.y != 0.0 || g.z != 0.0);
}

static double largest(double const a, double const b, double const c) {
  double const ab = a > b ? a : b;
  return ab > c ? ab : c;
}

/* Only for usable gravity: its largest component is then finite and not zero. */
static screen_gravity on_screen(tilt_gravity const g, tilt_orientation const orientation) {
  double const scale = largest(fabs(g.x), fabs(g.y), fabs(g.z));
  screen_gravity s;
  /* Landscape right turns the device's top to the screen's left; landscape left turns it to the right. */
  if(orientation == tilt_landscape_left) {
    s.x = g.y / scale;
    s.y = -g.x / scale;
  } else {
    s.x = -g.y / scale;
    s.y = g.x / scale;
  }
  s.z = g.z / scale;
  return s;
}

/* The screen turned clockwise, like a wheel, from upright: the angle whose sine is gravity's share to the right. */
static double roll_of(screen_gravity const s) {
  double const length = sqrt(s.x * s.x + s.y * s.y + s.z * s.z);
  double share = s.x / length;
  if(share > 1.0) share = 1.0;
  if(share < -1.0) share = -1.0;
  return asin(share);
}

/* The screen tilted back from upright, about its horizontal axis: 0 upright, a quarter turn lying face up. */
static double pitch_of(screen_gravity const s) {
  return atan2(-s.z, -s.y);
}

static double const pi = 3.14159265358979323846;

/* An angle in radians brought within half a turn either way. */
static double wrapped(double const angle) {
  double result = angle;
  if(result > pi) result -= 2.0 * pi;
  if(result < -pi) result += 2.0 * pi;
  return result;
}

static int axis(double const radians, double const sensitivity) {
  double const degrees = fabs(radians) * 180.0 / pi;
  if(degrees <= TILT_DEAD_ZONE_DEGREES) return 0;
  double const full = TILT_FULL_DEGREES / sensitivity;
  double share = (degrees - TILT_DEAD_ZONE_DEGREES) / (full - TILT_DEAD_ZONE_DEGREES);
  if(share > 1.0) share = 1.0;
  int const magnitude = (int)lround(share * 32767.0);
  return radians < 0.0 ? -magnitude : magnitude;
}

double tilt_sensitivity(double const requested) {
  if(!isfinite(requested) || requested <= 0.0) return 1.0;
  if(requested < TILT_LOWEST_SENSITIVITY) return TILT_LOWEST_SENSITIVITY;
  if(requested > TILT_HIGHEST_SENSITIVITY) return TILT_HIGHEST_SENSITIVITY;
  return requested;
}

tilt_gravity tilt_default_reference(tilt_orientation const orientation) {
  /* On the screen, gravity straight down its face and 40 degrees into it: none to its right, the rest towards its foot.
     The screen's foot is the device's left edge in landscape right, and its right edge in landscape left. */
  double const back = 40.0 * pi / 180.0;
  double const down = orientation == tilt_landscape_left ? cos(back) : -cos(back);
  tilt_gravity const reference = {down, 0.0, -sin(back)};
  return reference;
}

tilt_gravity tilt_recentre(tilt_gravity const measured, tilt_gravity const reference) {
  return usable(measured) ? measured : reference;
}

tilt_stick tilt_to_stick(tilt_gravity const measured, tilt_gravity const reference, tilt_orientation const orientation, double const sensitivity) {
  tilt_stick stick = {0, 0};
  if(!usable(measured) || !usable(reference)) return stick;
  double const chosen = tilt_sensitivity(sensitivity);
  screen_gravity const now = on_screen(measured, orientation);
  screen_gravity const centre = on_screen(reference, orientation);
  stick.x = axis(roll_of(now) - roll_of(centre), chosen);
  stick.y = axis(wrapped(pitch_of(centre) - pitch_of(now)), chosen);
  return stick;
}
