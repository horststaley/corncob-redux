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

/* How far an angle in radians is beyond a zone either way, in degrees, with its sign: 0 within it or for NaN. */
static double beyond_zone(double const angle_rad, double const zone) {
  if(isnan(angle_rad)) return 0.0;
  double const degrees = fabs(angle_rad) * 180.0 / pi;
  if(degrees <= zone) return 0.0;
  double const beyond = degrees - zone;
  return angle_rad < 0.0 ? -beyond : beyond;
}

/* A value kept within limit either way, an infinite one too. */
static double within(double const value, double const limit) {
  if(value > limit) return limit;
  if(value < -limit) return -limit;
  return value;
}

double tilt_walk_turn(double const roll_rad, double const sensitivity) {
  double const share = within(beyond_zone(roll_rad, TILT_WALK_TURN_ZONE_DEGREES) / (TILT_WALK_TURN_RANGE_DEGREES / effective_sensitivity(sensitivity)), 1.0);
  double const left = 1.0 - fabs(share);
  double const rate = TILT_WALK_TURN_RATE * (1.0 - left * left * left);
  return share < 0.0 ? -rate : rate;
}

double tilt_walk_look(double const pitch_rad, double const sensitivity) {
  double const degrees = beyond_zone(pitch_rad, TILT_DEAD_ZONE_DEGREES) * TILT_WALK_LOOK_GAIN * effective_sensitivity(sensitivity);
  return within(degrees, TILT_WALK_LOOK_LIMIT_DEGREES);
}

/* A usable gravity's direction. */
static tilt_vec3 direction(tilt_vec3 const g) {
  double const scale = largest(fabs(g.x), fabs(g.y), fabs(g.z));
  tilt_vec3 const scaled = {g.x / scale, g.y / scale, g.z / scale};
  double const length = sqrt(scaled.x * scaled.x + scaled.y * scaled.y + scaled.z * scaled.z);
  tilt_vec3 const down = {scaled.x / length, scaled.y / length, scaled.z / length};
  return down;
}

double tilt_swivel_rate_held(tilt_vec3 const g, tilt_vec3 const steadied, tilt_vec3 const rotation) {
  if(!usable(g) || !usable(steadied) || !isfinite(rotation.x) || !isfinite(rotation.y) || !isfinite(rotation.z)) return 0.0;
  tilt_vec3 const down = direction(g);
  tilt_vec3 const hold = direction(steadied);
  /* No faster about an axis than can be measured, which also keeps the sums below from overflowing. */
  double const fastest = TILT_SWIVEL_FASTEST * pi / 180.0;
  tilt_vec3 const turn = {within(rotation.x, fastest), within(rotation.y, fastest), within(rotation.z, fastest)};
  /* How flat the screen lies, by the square of gravity's share along it, as steadied; but a screen laid flat faster than
     that follows is at most twice as far from flat as it is now, which keeps what follows from nearing a division by 0. */
  double const along = down.x * down.x + down.y * down.y;
  double const steady = hold.x * hold.x + hold.y * hold.y;
  double const ratio = steady < 2.0 * along ? steady / along : 2.0;
  double const flat = steady < 2.0 * along ? steady : 2.0 * along;
  /* How much the wheel's turn counts, clockwise to the right as the player sees it: none but nearly flat, and all of it flat. */
  double const wheel = flat < TILT_SWIVEL_FLAT ? 1.0 - flat / TILT_SWIVEL_FLAT : 0.0;
  double const facing = wheel > 0.0 ? sqrt(1.0 - flat) : 0.0;
  /* The turn of the way the screen faces about the vertical, and the wheel's own turn, each counted by the steadied hold
     alone. Each comes back to where it was over a tremor, so the two add up to next to none, however they shake together.
     Where the hold is the steadied one, ratio is 1 and this is the turn about down less the wheel's part. */
  double const swivel = ((turn.x * down.x + turn.y * down.y) * ratio - wheel * facing * turn.z) / (wheel + (1.0 - wheel) * flat);
  return within(swivel * 180.0 / pi, TILT_SWIVEL_FASTEST);
}

double tilt_swivel_rate(tilt_vec3 const g, tilt_vec3 const rotation) {
  return tilt_swivel_rate_held(g, g, rotation);
}

double tilt_swivel_step(double *const behind, double const turned, double const seconds) {
  double const kept = *behind >= -TILT_SWIVEL_PLAY && *behind <= TILT_SWIVEL_PLAY ? *behind : 0.0;
  *behind = 0.0;
  if(!isfinite(turned) || !isfinite(seconds) || seconds < 0.0) return 0.0;
  double const leak = TILT_SWIVEL_LEAK * seconds;
  double const sum = kept + turned;
  double const left = sum > leak ? sum - leak : sum < -leak ? sum + leak : 0.0;
  *behind = within(left, TILT_SWIVEL_PLAY);
  return left - *behind;
}

tilt_angles tilt_deflection(tilt_vec3 const gravity, tilt_orientation const orientation, tilt_vec3 const reference) {
  tilt_angles angles = {0.0, 0.0};
  if(!landscape(orientation) || !usable(gravity) || !usable(reference)) return angles;
  angles.roll = roll_of(gravity, orientation) - roll_of(reference, orientation);
  angles.pitch = wrapped(pitch_of(reference, orientation) - pitch_of(gravity, orientation));
  return angles;
}

tilt_axes tilt_shape(tilt_angles const deflection, double const sensitivity) {
  tilt_axes axes;
  axes.x = tilt_shape_axis(deflection.roll, sensitivity);
  axes.y = tilt_shape_axis(deflection.pitch, sensitivity);
  return axes;
}

tilt_axes tilt_to_axes(tilt_vec3 const gravity, tilt_orientation const orientation, tilt_vec3 const reference, double const sensitivity) {
  return tilt_shape(tilt_deflection(gravity, orientation, reference), sensitivity);
}

/* A sample brought within half a turn either way, NaN counting as none. */
static double within_half_turn(double const angle) {
  if(isnan(angle)) return 0.0;
  if(angle > pi) return pi;
  if(angle < -pi) return -pi;
  return angle;
}

/* How far a low-pass at cutoff hertz moves towards its input over seconds: 0 to 1, for a positive cutoff and seconds. */
static double smoothing(double const cutoff, double const seconds) {
  return 1.0 / (1.0 + 1.0 / (2.0 * pi * cutoff * seconds));
}

/* Where the value moves by share of the way towards the target, kept between the two. */
static double towards(double const value, double const target, double const share) {
  double const moved = value + share * (target - value);
  double const low = value < target ? value : target;
  double const high = value < target ? target : value;
  if(moved < low) return low;
  if(moved > high) return high;
  return moved;
}

static double steady_axis(tilt_steady_axis *const axis, double const sample, double const seconds) {
  double const target = within_half_turn(sample);
  if(!axis->primed || !(seconds >= 0.0) || seconds > TILT_STEADY_GAP_SECONDS) {
    axis->value = target;
    axis->speed = 0.0;
    axis->primed = 1;
    return axis->value;
  }
  if(seconds == 0.0) return axis->value;
  double const step = seconds < TILT_STEADY_SHORTEST_SECONDS ? TILT_STEADY_SHORTEST_SECONDS : seconds;
  axis->speed = towards(axis->speed, (target - axis->value) / step, smoothing(TILT_STEADY_DERIVATIVE_CUTOFF, step));
  double const cutoff = TILT_STEADY_LEAST_CUTOFF + TILT_STEADY_BETA * fabs(axis->speed);
  axis->value = towards(axis->value, target, smoothing(cutoff, step));
  return axis->value;
}

void tilt_steady_reset(tilt_steady *const steady) {
  tilt_steady const reset = {{0.0, 0.0, 0}, {0.0, 0.0, 0}};
  *steady = reset;
}

tilt_angles tilt_steady_step(tilt_steady *const steady, tilt_angles const sample, double const seconds) {
  tilt_angles steadied;
  steadied.roll = steady_axis(&steady->roll, sample.roll, seconds);
  steadied.pitch = steady_axis(&steady->pitch, sample.pitch, seconds);
  return steadied;
}
