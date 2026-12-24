#include "tilt_centre.h"
#include <format>
#include <utility>
#include "screen_turn.h"

namespace corncob::ios {

namespace {

std::string_view name(tilt_orientation const orientation) {
  return orientation == TILT_LANDSCAPE_LEFT ? "landscape_left" : "landscape_right";
}

} // anonymous namespace

void tilt_centre::level() {
  due = cause::level;
}

void tilt_centre::shown(tilt_moment const &moment, double const now) {
  if(moment.started) {
    due = cause::flight;
  } else if(moment.flying && (!flying || now - last_flying >= long_pause)) {
    // A long time since the last frame in flight is a pause even with no frame shown in it, as with the app suspended.
    away = now - last_flying;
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
  // In these axes y runs across the screen: without it, the hold is level from side to side.
  reference = tilt_recentre(*due == cause::level ? held : tilt_vec3{held.x, 0, held.z}, tilt_default_reference(screen.orientation));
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
  return std::format("event={} cause={} orientation={} quarters={} x={:.3f} y={:.3f} z={:.3f}", event, taken_for, name(taken_in), quarters, reference.x, reference.y,
                     reference.z);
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
