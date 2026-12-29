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

double tilt_walk_turn(double const tilt_rad, double const sensitivity) {
  double const share = within(beyond_zone(tilt_rad, TILT_WALK_TURN_ZONE_DEGREES) / (TILT_WALK_TURN_RANGE_DEGREES / effective_sensitivity(sensitivity)), 1.0);
  double const left = 1.0 - fabs(share);
  double const rate = TILT_WALK_TURN_RATE * (1.0 - left * left);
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

double tilt_swing_rate(tilt_vec3 const g, tilt_vec3 const rotation) {
  if(!usable(g) || !isfinite(rotation.x) || !isfinite(rotation.y) || !isfinite(rotation.z)) return 0.0;
  tilt_vec3 const down = direction(g);
  /* No faster about an axis than can be measured, which also keeps the sum from overflowing. */
  double const fastest = TILT_SWING_FASTEST * pi / 180.0;
  double const about = within(rotation.x, fastest) * down.x + within(rotation.y, fastest) * down.y + within(rotation.z, fastest) * down.z;
  return within(about * 180.0 / pi, TILT_SWING_FASTEST);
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

/* Down on a screen turned clockwise by lean and tilted back from upright by back, in radians. */
static screen_gravity down_at(double const lean, double const back) {
  screen_gravity const down = {sin(lean), -cos(lean) * cos(back), -cos(lean) * sin(back)};
  return down;
}

/* The tilt to a side, in radians, that turned the screen from one down to another by the smallest turn, taking as much of
   a turn like a wheel as of a side pushed away. Where one of them doesn't move gravity the other counts whole. */
static double smallest_tilt(screen_gravity const from, screen_gravity const to) {
  double const x = to.y * from.z - to.z * from.y;
  double const y = to.z * from.x - to.x * from.z;
  double const z = to.x * from.y - to.y * from.x;
  double const across = sqrt(x * x + y * y + z * z);
  if(!(across > 0.0)) return 0.0;
  double const angle = atan2(across, from.x * to.x + from.y * to.y + from.z * to.z);
  double const unseen = to.y - to.z;
  double const seen = unseen * unseen < 1.0 ? sqrt(2.0 - unseen * unseen) : 1.0;
  return angle * ((y - z) / across) / seen;
}

/* A value brought between two others. */
static double between(double const value, double const low, double const high) {
  return value < low ? low : value > high ? high : value;
}

/* How far back the device is held, but for what a tilt to a side changes of that itself: a turn like a wheel carries gravity
   from the screen's foot to its side, and a side pushed away from its face there. So it's as far back as the reference, where
   either or both could have brought it here from that, and otherwise the nearest to that from where they could. */
static double back_before(screen_gravity const down, double const lean, double const back) {
  double const across = down.x * down.x - sin(lean) * sin(lean);
  double const foot = sqrt(largest(down.y * down.y + across, 0.0, 0.0));
  double const face = sqrt(largest(down.z * down.z + across, 0.0, 0.0));
  double const by_wheel = atan2(-down.z, foot);
  double const by_push = atan2(down.z > 0.0 ? -face : face, -down.y);
  return by_wheel < by_push ? between(back, by_wheel, by_push) : between(back, by_push, by_wheel);
}

static tilt_walk_tilt no_tilt(tilt_swing *const swing) {
  tilt_swing const reset = {0.0, 0.0, 0, 0.0, 0.0, 0, 0, 0};
  tilt_walk_tilt const none = {0.0, 0.0};
  *swing = reset;
  return none;
}

/* The swing is at its centre again, or past it: no turning round goes on. What the centre followed on the way there moved it, so
   a tilt back to the other side swings the device further from it by as much, which is no turning round either. */
static void at_centre(tilt_swing *const swing) {
  swing->followed = swing->turned_round ? 0.0 : -fabs(swing->followed);
  swing->beyond = 0.0;
  swing->turned_round = 0;
}

tilt_walk_tilt tilt_walk_step(tilt_swing *const swing, tilt_angles const deflection, tilt_vec3 const reference, tilt_orientation const orientation, double const swung,
                              double const seconds) {
  if(!landscape(orientation) || !usable(reference) || !isfinite(deflection.roll) || !isfinite(deflection.pitch) || !isfinite(swung) || !(seconds >= 0.0) ||
     !isfinite(seconds) || !isfinite(swing->swung) || !isfinite(swing->rest) || !isfinite(swing->beyond) || !isfinite(swing->followed)) {
    return no_tilt(swing);
  }
  double const to_degrees = 180.0 / pi;
  double const reference_lean = roll_of(reference, orientation);
  double const reference_back = pitch_of(reference, orientation);
  if(fabs(reference_lean) * to_degrees > TILT_ON_SIDE_DEGREES) {
    double const tilt = smallest_tilt(down_at(reference_lean, reference_back), down_at(reference_lean + deflection.roll, reference_back - deflection.pitch));
    no_tilt(swing);
    tilt_walk_tilt const seen = {tilt, tilt};
    return seen;
  }
  double const back = back_before(down_at(reference_lean + deflection.roll, reference_back - deflection.pitch), reference_lean, reference_back);
  /* The lean, by how much of it is a tilt to that side: all of it from upright to flat, and over the face less and less, and
     then the other way round. */
  double const lean = deflection.roll * to_degrees * between(sin(back) + cos(back), -1.0, 1.0);
  /* How much of a tilt gravity leaves out, positive where a swing clockwise from above is one to the right. */
  double const unseen = sin(back) - cos(back);
  double const share = between((fabs(unseen) - TILT_SWING_LEAST_SHARE) / (1.0 - TILT_SWING_LEAST_SHARE), 0.0, 1.0);
  double const over = between((-sin(back) - TILT_SWING_OVER_FROM) / (TILT_SWING_OVER_FULL - TILT_SWING_OVER_FROM), 0.0, 1.0);
  if(!swing->rested) swing->rest = deflection.roll;
  swing->rested = 1;
  double const was = swing->swung;
  swing->swung = within(was + swung, TILT_SWING_FASTEST);
  if((was < 0.0 && swing->swung > 0.0) || (was > 0.0 && swing->swung < 0.0)) at_centre(swing);
  double const far = fabs(swing->swung);
  double const side = (swing->swung < 0.0) == (unseen < 0.0) ? 1.0 : -1.0;
  /* How far the device leaned to that side, from its rest and from the reference. */
  double const from_rest = side * (deflection.roll - swing->rest) * to_degrees;
  double const from_level = side * deflection.roll * to_degrees;
  double const leaned = largest(from_rest, -from_rest * over, 0.0);
  double const leans = largest(from_level, -from_level * over, 0.0);
  /* What the last tilt left to the other side, by a swing measured wrongly or missed, is no part of this one: it goes at once,
     and is no turning round. */
  int const other_side = leaned <= 0.0 && fabs(deflection.roll - swing->rest) * to_degrees >= TILT_SWING_LEAN_DEGREES;
  /* Followed however little it is, as it would otherwise strengthen a later lean. */
  double const beyond = largest(far - TILT_SWING_ZONE_DEGREES - largest(leaned - TILT_SWING_ROUND_LEAN_DEGREES, 0.0, 0.0) / TILT_SWING_ROUND_SHARE, 0.0, 0.0);
  swing->beyond = beyond > 0.0 && !other_side ? swing->beyond + seconds : 0.0;
  double const let_go = other_side || swing->beyond > TILT_SWING_ROUND_SECONDS ? within(beyond, TILT_SWING_ROUND_FOLLOW * seconds) : 0.0;
  if(swing->followed < 0.0) swing->followed = -largest(-swing->followed - TILT_SWING_FOLLOW * seconds, 0.0, 0.0);
  if(!other_side) swing->followed += let_go;
  if(swing->followed > TILT_SWING_ROUND_DEGREES) swing->turned_round = 1;
  double const most = TILT_SWING_GAIN * largest((leaned < leans ? leaned : leans) - TILT_SWING_LEAN_DEGREES, 0.0, 0.0);
  double const counted = largest(far - TILT_SWING_ZONE_DEGREES, 0.0, 0.0) * share;
  double const strength = swing->turned_round ? 0.0 : counted < most ? counted : most;
  double tilt = lean + side * strength;
  double const moved = (deflection.roll - swing->rest) * to_degrees;
  if(over == 0.0 || swing->leant * moved < TILT_WAY_KEPT_DEGREES) swing->way = swing->leant = 0;
  if(swing->way != 0) {
    /* No swing turns it round, as when the player turns round too: the lean that way is left, or none. */
    if(tilt * swing->way < 0.0) tilt = lean * swing->way > 0.0 ? lean : 0.0;
  } else if(over > 0.0 && fabs(tilt) > TILT_WALK_TURN_ZONE_DEGREES && fabs(moved) >= TILT_WAY_KEPT_DEGREES) {
    swing->way = tilt > 0.0 ? 1 : -1;
    swing->leant = moved > 0.0 ? 1 : -1;
  }
  /* The centre stays while the tilt turns the pilot, or while the swing alone would, held in check by a lean the other way. */
  int const resting = fabs(tilt) <= TILT_WALK_TURN_ZONE_DEGREES && strength <= TILT_WALK_TURN_ZONE_DEGREES;
  int const still = fabs(swung) <= TILT_SWING_STILL_FOLLOW * seconds;
  double const follow = largest((swing->turned_round ? TILT_SWING_ROUND_FOLLOW : resting ? still ? TILT_SWING_STILL_FOLLOW : TILT_SWING_FOLLOW : 0.0) * seconds, let_go, 0.0);
  double const left = far > follow ? far - follow : 0.0;
  swing->swung = swing->swung < 0.0 ? -left : left;
  if(left <= TILT_SWING_ZONE_DEGREES) {
    at_centre(swing);
    if(fabs(tilt) <= TILT_WALK_TURN_ZONE_DEGREES && still) swing->rest += within(deflection.roll - swing->rest, TILT_SWING_STILL_FOLLOW / to_degrees * seconds);
  }
  tilt_walk_tilt const result = {tilt / to_degrees, lean / to_degrees};
  return result;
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
