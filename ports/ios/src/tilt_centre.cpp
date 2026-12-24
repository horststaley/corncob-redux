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

// The attitude held, fore and aft, but leaning to the side by lean instead, in radians. In the mounted screen's axes y runs
// across the screen.
tilt_vec3 leaning(tilt_vec3 const &held, double const lean, tilt_orientation const orientation) {
  double const upright{std::hypot(held.x, held.z)};
  if(lean == 0 || !(upright > 0)) return {held.x, 0, held.z};
  double const share{std::cos(lean) / upright};
  return {held.x * share, orientation == TILT_LANDSCAPE_LEFT ? std::sin(lean) : -std::sin(lean), held.z * share};
}

} // anonymous namespace

void tilt_centre::level() {
  due = cause::level;
}

void tilt_centre::shown(tilt_moment const &moment, double const now) {
  if(moment.started) {
    due = cause::flight;
    lean = 0;
  } else if(moment.flying && (!flying || now - last_flying >= long_pause)) {
    // A long time since the last frame in flight is a pause even with no frame shown in it, as with the app suspended.
    away = now - last_flying;
    if(away >= long_pause) lean = 0;
    if(due) {
      // Taken now that the flight goes on, for the reason it was already due.
    } else if(away >= long_pause) {
      due = cause::long_pause;
    } else {
      notes.push_back(std::format("event=kept cause={} away={:.1f}", only_radio ? "radio" : "menu", away));
    }
  }
  if(moment.stepped_out && !due) due = cause::stepped_out;
  if(moment.boarded && !due) due = cause::boarded;
  if(moment.flying) last_flying = now;
  only_radio = moment.flying || (only_radio && moment.radio);
  flying = moment.flying;
}

void tilt_centre::take(tilt_vec3 const &gravity, tilt_screen const &screen) {
  /// Where gravity can't tell the screen's turn, as with it held flat, the turn it was last found to have stands; until
  /// one has been found the centre stays due
  auto const found{screen_quarters(gravity, screen.orientation, screen.turnable)};
  if(!found && !turn_known) return;
  if(found && *found != quarters) notes.push_back(std::format("event=screen_turn quarters={}", *found));
  quarters = found.value_or(quarters);
  turn_known = true;
  auto const held{screen_gravity(gravity, quarters)};
  if(*due == cause::level) {
    lean = tilt_deflection(held, screen.orientation, {held.x, 0, held.z}).roll;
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

std::optional<std::string> tilt_centre::carried() const {
  if(due) return std::nullopt;
  return line("carried");
}

std::optional<tilt_reading> tilt_centre::read(std::optional<motion_sample> const &sample, tilt_screen const &screen, double const sensitivity, double const now) {
  if(last_screen && (last_screen->width != screen.width || last_screen->height != screen.height || last_screen->turnable != screen.turnable)) {
    turn_known = false;
    if(!due) due = cause::screen;
  }
  last_screen = screen;
  if(!due && screen.settled && screen.orientation != taken_in) {
    // The screen turned over from one landscape to the other: the same hold has the device's x and y the other way round.
    reference = {-reference.x, -reference.y, reference.z};
    taken_in = screen.orientation;
    tilt_steady_reset(&steady);
    notes.push_back(std::format("event=turn orientation={}", name(taken_in)));
  }
  // The steadying starts afresh after a screen not known to be in landscape, whether or not gravity is measured meanwhile.
  if(!screen.settled) tilt_steady_reset(&steady);
  if(!sample) return std::nullopt;
  // The first frame back from a long pause is read before the pause is known to have ended.
  bool const stale{now - last_flying >= long_pause};
  if(due && flying && !stale && screen.settled) take(sample->gravity, screen);
  if(!(sensitivity > 0)) {
    tilt_steady_reset(&steady);
    return std::nullopt;
  }
  if(due || stale || !screen.settled) {
    tilt_steady_reset(&steady);
    return tilt_reading{.sensitivity{sensitivity}, .measured{false}};
  }
  // Each sample is steadied once, by how long after the last it was measured: the same one again leaves the tilt as it is.
  auto const measured{tilt_deflection(screen_gravity(sample->gravity, quarters), screen.orientation, reference)};
  auto const steadied{tilt_steady_step(&steady, measured, sample->at - steadied_at)};
  steadied_at = sample->at;
  return tilt_reading{steadied, sensitivity};
}

std::vector<std::string> tilt_centre::take_notes() {
  return std::exchange(notes, {});
}

} // namespace corncob::ios
