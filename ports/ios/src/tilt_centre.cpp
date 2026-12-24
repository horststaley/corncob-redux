#include "tilt_centre.h"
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

// The attitude held, fore and aft, but level from side to side. In the mounted screen's axes y runs across the screen. One
// held exactly on its side has no fore and aft, and counts as tilted back as before any centre.
tilt_vec3 levelled(tilt_vec3 const &held, tilt_orientation const orientation) {
  if(held.x == 0 && held.z == 0) return tilt_default_reference(orientation);
  return {held.x, 0, held.z};
}

// The same, but leaning to the side by lean, in radians.
tilt_vec3 leaning(tilt_vec3 const &held, double const lean, tilt_orientation const orientation) {
  auto const level{levelled(held, orientation)};
  if(lean == 0) return level;
  double const share{std::cos(lean) / std::hypot(level.x, level.z)};
  return {level.x * share, orientation == TILT_LANDSCAPE_LEFT ? std::sin(lean) : -std::sin(lean), level.z * share};
}

} // anonymous namespace

void tilt_centre::level(double const now) {
  due = cause::level;
  last_used = now;
}

void tilt_centre::shown(tilt_moment const &moment, double const now) {
  if(moment.started) {
    due = cause::flight;
    lean = 0;
  } else if(moment.flying && (!flying || stale(now))) {
    // A long time since the last frame in flight, or LEVEL, is a pause even with no frame shown in it, as with the app suspended.
    double const paused{now - last_used};
    if(paused >= long_pause) lean = 0;
    if(due) {
      // Taken now that the flight goes on, for the reason it was already due.
    } else if(paused >= long_pause) {
      due = cause::long_pause;
      away = paused;
    } else {
      notes.push_back(std::format("event=kept cause={} away={:.1f}", only_radio ? "radio" : "menu", paused));
    }
  }
  if(moment.stepped_out && !due) due = cause::stepped_out;
  if(moment.boarded && !due) due = cause::boarded;
  if(moment.flying) last_used = now;
  only_radio = moment.flying || (only_radio && moment.radio);
  flying = moment.flying;
}

bool tilt_centre::stale(double const now) const {
  return now - last_used >= long_pause;
}

bool tilt_centre::on_another(tilt_screen const &screen) const {
  return last_screen && (last_screen->width != screen.width || last_screen->height != screen.height || last_screen->quarters != screen.quarters);
}

void tilt_centre::take(tilt_vec3 const &gravity, tilt_screen const &screen) {
  quarters = screen.quarters;
  auto const held{screen_gravity(gravity, quarters)};
  if(*due == cause::level) {
    lean = tilt_deflection(held, screen.orientation, levelled(held, screen.orientation)).roll;
    if(!(std::abs(lean) * degrees > least_lean)) lean = 0;
  }
  reference = tilt_recentre(*due == cause::level ? held : leaning(held, lean, screen.orientation), tilt_default_reference(screen.orientation));
  taken_in = screen.orientation;
  tilt_steady_reset(&steady);
  switch(*due) {
  case cause::flight:
    taken_for = "flight";
    break;
  case cause::level:
    taken_for = "level";
    break;
  case cause::stepped_out:
    taken_for = "stepped_out";
    break;
  case cause::boarded:
    taken_for = "boarded";
    break;
  case cause::long_pause:
    taken_for = "long_pause";
    break;
  case cause::screen:
    taken_for = "screen";
    break;
  }
  notes.push_back(line("centre") + (*due == cause::long_pause ? std::format(" away={:.1f}", away) : ""));
  due.reset();
}

std::string tilt_centre::line(std::string_view const event) const {
  auto text{std::format("event={} cause={} orientation={} quarters={} x={:.3f} y={:.3f} z={:.3f}", event, taken_for, name(taken_in), quarters, reference.x, reference.y,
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
    tilt_steady_reset(&steady);
    notes.push_back(std::format("event=turn orientation={}", name(taken_in)));
  }
  // The steadying starts afresh after a screen not known to be in landscape, tilt off, or a time without readings, whether
  // or not gravity is measured meanwhile. The samples' own times don't show the last where the device slept in it.
  if(!screen.settled || !(sensitivity > 0) || now - last_read > TILT_STEADY_GAP_SECONDS) tilt_steady_reset(&steady);
  last_read = now;
  if(!sample) return std::nullopt;
  // Each sample counts once, by how long after the last it was measured: the same one again leaves the tilt as it is, and
  // is no hold to take a centre from, as back from a time away the last from before it may still be the latest there is.
  double const since{sample->at - std::exchange(sampled_at, sample->at)};
  // The first frame back from a long pause is read before the pause is known to have ended. LEVEL is for the hold as it is
  // pressed, paused or in the map too, not for the one flown on with.
  if(due && since > 0 && (flying || *due == cause::level) && !stale(now) && screen.settled) take(sample->gravity, screen);
  if(!(sensitivity > 0)) return std::nullopt;
  if(due || stale(now) || !screen.settled) {
    tilt_steady_reset(&steady);
    return tilt_reading{.sensitivity{sensitivity}, .measured{false}};
  }
  auto const measured{tilt_deflection(screen_gravity(sample->gravity, quarters), screen.orientation, reference)};
  auto const steadied{tilt_steady_step(&steady, measured, since)};
  return tilt_reading{steadied, sensitivity};
}

std::vector<std::string> tilt_centre::take_notes() {
  return std::exchange(notes, {});
}

} // namespace corncob::ios
