#include "tilt_centre.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>
#include "screen_turn.h"

namespace corncob::ios {

namespace {

std::string_view name(tilt_orientation const orientation) {
  return orientation == TILT_LANDSCAPE_LEFT ? "landscape_left" : "landscape_right";
}

double constexpr degrees{180.0 / std::numbers::pi};

// The attitude held, fore and aft, but leaning to the side by lean instead, in radians. In the mounted screen's axes y runs
// across the screen. The device isn't held exactly on its side.
tilt_vec3 leaning(tilt_vec3 const &held, double const lean, tilt_orientation const orientation) {
  if(lean == 0) return {held.x, 0, held.z};
  double const share{std::cos(lean) / std::hypot(held.x, held.z)};
  return {held.x * share, orientation == TILT_LANDSCAPE_LEFT ? std::sin(lean) : -std::sin(lean), held.z * share};
}

} // anonymous namespace

void tilt_centre::level(double const now) {
  due = cause::level;
  last_used = now;
  ++levels;
}

void tilt_centre::shown(tilt_moment const &moment, double const now) {
  if(moment.started) {
    due = cause::flight;
    lean = 0;
  } else if(moment.flying && (!flying || stale(now))) {
    // A long time since the last frame in flight, or LEVEL, is a pause even with no frame shown in it, as with the app
    // suspended.
    double const paused{now - last_used};
    if(paused >= long_pause) {
      // Whatever was due, LEVEL included, was for a hold that is as long gone.
      due = cause::long_pause;
      away = paused;
      lean = 0;
    } else if(!due) {
      notes.push_back(std::format("event=kept cause={} away={:.1f}", only_radio ? "radio" : "menu", paused));
    }
  }
  if(moment.stepped_out && !due) due = cause::stepped_out;
  if(moment.boarded && !due) due = cause::boarded;
  if(moment.flying) last_used = now;
  only_radio = moment.flying || (only_radio && moment.radio);
  flying = moment.flying;
  aboard = moment.aboard;
}

bool tilt_centre::stale(double const now) const {
  return now - last_used >= long_pause;
}

bool tilt_centre::on_another(tilt_screen const &screen) const {
  return last_screen && (last_screen->width != screen.width || last_screen->height != screen.height || last_screen->quarters != screen.quarters);
}

void tilt_centre::start_afresh() {
  tilt_steady_reset(&steady);
  swing_rate.reset();
  swing = {};
}

void tilt_centre::walk(tilt_reading &reading, motion_sample const &sample, double const since, double const now) {
  double through{0};
  auto const finite{[](tilt_vec3 const &v){return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);}};
  if(!(since >= 0 && since <= TILT_SWING_GAP_SECONDS && now - walked_at <= TILT_SWING_GAP_SECONDS)) {
    // A longer time without samples, over which nobody knows how the device swung; nor is this sample's rate gone on from, as it
    // may be from before that time.
    swing = {};
    swing_rate.reset();
  } else if(!finite(sample.gravity) || !finite(sample.rotation)) {
    // Gravity or a rotation not measured is no sample, rather than none turned.
    swing_rate.reset();
  } else if(since != 0) {
    double const rate{tilt_swing_rate(sample.gravity, sample.rotation)};
    if(swing_rate) {
      // As far as at the mean of the two samples' rates; steadied as the tilt is. The angle steadied is measured from where the
      // last left it, so it never goes round.
      reading.swung = (*swing_rate + rate) / 2 * since;
      swing_waiting += reading.swung / degrees;
      swing_steady.roll.value = 0;
      through = tilt_steady_step(&swing_steady, {swing_waiting, 0}, since).roll;
      swing_waiting -= through;
    } else {
      // Primed, so that the first sample is steadied too.
      swing_steady = {.roll{.value{0}, .speed{0}, .primed{1}}, .pitch{}};
      swing_waiting = 0;
    }
    swing_rate = rate;
  }
  walked_at = now;
  reading.walk = tilt_walk_step(&swing, reading.deflection, reference, taken_in, through * degrees, std::max(since, 0.0));
  reading.kept = swing.swung;
}

void tilt_centre::settle(tilt_reading &reading, bool const fresh, double const now) {
  /// Only on foot, and not while paused, when the device may be anywhere; and only by samples not seen before, as a sensor that
  /// has stopped says nothing of the hold
  double const pitch{reading.deflection.pitch};
  if(!flying || aboard) {
    settling_since.reset();
  } else if(!looks && fresh) {
    if(!settling_since || now - settling.back().at > settling_gap) {
      settling_since = now;
      settling.clear();
    }
    settling.push_back({now, pitch});
    while(now - settling.front().at > settles_over) settling.pop_front();
    if(double const since{now - *settling_since}; since >= (middle ? settles_over : settles_by) && settling.size() >= 3 && now - settling.front().at >= settles_over * 0.8) {
      std::vector<double> held;
      for(auto const &each : settling) held.push_back(each.pitch);
      std::ranges::sort(held);
      double const median{held[held.size() / 2]};
      // The first is taken as it is, and another only from a steady hold.
      if(!middle || std::max(held.back() - median, median - held.front()) * degrees <= look_zone) {
        middle = median;
        settling_since = now;
        notes.push_back(std::format("event=middle pitch={:.1f}", median * degrees));
      }
    }
    if(middle && std::abs(pitch - *middle) * degrees <= look_zone) {
      looks = true;
      settling = {};
    }
  }
  reading.middle = middle.value_or(0);
  reading.looks = looks;
}

void tilt_centre::take(tilt_vec3 const &held, tilt_screen const &screen) {
  quarters = screen.quarters;
  if(*due == cause::level) {
    lean = tilt_deflection(held, screen.orientation, {held.x, 0, held.z}).roll;
    if(!(std::abs(lean) * degrees > least_lean)) lean = 0;
  }
  reference = tilt_recentre(*due == cause::level ? held : leaning(held, lean, screen.orientation), tilt_default_reference(screen.orientation));
  taken_in = screen.orientation;
  start_afresh();
  settling_since.reset();
  settling.clear();
  looks = *due == cause::level;
  middle = looks ? std::optional{0.0} : std::nullopt;
  taken_for = *due;
  if(taken_for != cause::level) ++centres;
  notes.push_back(line("centre") + (taken_for == cause::long_pause ? std::format(" away={:.1f}", away) : ""));
  due.reset();
}

std::string_view tilt_centre::name(cause const why) {
  switch(why) {
  case cause::flight:
    return "flight";
  case cause::level:
    return "level";
  case cause::stepped_out:
    return "stepped_out";
  case cause::boarded:
    return "boarded";
  case cause::long_pause:
    return "long_pause";
  case cause::screen:
    return "screen";
  }
  std::unreachable();
}

std::string tilt_centre::line(std::string_view const event) const {
  auto text{std::format("event={} cause={} orientation={} quarters={} x={:.3f} y={:.3f} z={:.3f}", event, name(taken_for), ios::name(taken_in), quarters, reference.x, reference.y,
                        reference.z)};
  if(lean != 0) text += std::format(" lean={:.1f}", lean * degrees);
  return text;
}

std::optional<std::string> tilt_centre::carried(tilt_screen const &screen, double const now) const {
  if(due || stale(now) || on_another(screen)) return std::nullopt;
  return line("carried");
}

std::optional<tilt_reading> tilt_centre::read(std::optional<motion_sample> const &sample, tilt_screen const &screen, double const sensitivity, double const now) {
  if(on_another(screen) && !due) due = cause::screen;
  last_screen = screen;
  if(!due && screen.settled && screen.orientation != taken_in) {
    // The screen turned over from one landscape to the other: the same hold has the device's x and y the other way round.
    reference = {-reference.x, -reference.y, reference.z};
    taken_in = screen.orientation;
    start_afresh();
    notes.push_back(std::format("event=turn orientation={}", ios::name(taken_in)));
  }
  // The steadying starts afresh after a screen not known to be in landscape, tilt off, or a time without readings, whether
  // or not gravity is measured meanwhile. The samples' own times don't show the last where the device slept in it.
  if(now - last_read > TILT_STEADY_GAP_SECONDS) returned = true;
  if(returned) tilt_steady_reset(&steady);
  if(!screen.settled || !(sensitivity > 0)) start_afresh();
  last_read = now;
  if(!sample) {
    swing_rate.reset();
    return std::nullopt;
  }
  // Each sample counts once, by how long after the last it was measured: the same one again leaves the tilt as it is, and
  // is no hold to take a centre from. Nor is the first after a time without readings, which may be from before it.
  double const between{sample->at - sampled_at};
  double const since{std::exchange(returned, false) ? 0 : between};
  sampled_at = sample->at;
  // Gravity straight across the screen says nothing of fore and aft: such a sample, passed through in a turn, is none.
  auto const held{screen_gravity(sample->gravity, screen.quarters)};
  bool const on_side{held.x == 0 && held.z == 0};
  // LEVEL is for the hold as it is pressed, in the map too, not for the one flown on with, nor for one come back to after a
  // long pause.
  if(due && since > 0 && !on_side && (flying || *due == cause::level) && !stale(now) && screen.settled) take(held, screen);
  if(!(sensitivity > 0)) return std::nullopt;
  // The first frame back from a long pause is read before the pause is known to have ended.
  if(due || on_side || stale(now) || !screen.settled) {
    swing_rate.reset();
    return tilt_reading{.sensitivity{sensitivity}, .measured{false}};
  }
  auto const measured{tilt_deflection(held, screen.orientation, reference)};
  auto const steadied{tilt_steady_step(&steady, measured, since)};
  tilt_reading reading{.deflection{steadied}, .sensitivity{sensitivity}};
  // The swing goes on through a short such time, by the rates at its ends.
  walk(reading, *sample, between, now);
  settle(reading, between > 0, now);
  return reading;
}

std::vector<std::string> tilt_centre::take_notes() {
  return std::exchange(notes, {});
}

} // namespace corncob::ios
