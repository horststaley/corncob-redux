#include "walking_tilt.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>
#include <tuple>
#include <utility>
#include "game/key_input.h"
#include "game/session.h"

namespace corncob::ios {

namespace {

double constexpr units_per_degree{65'536.0 / 360.0};
// The least deflection of the stick, its roll and pitch together, that ends the swing under a parachute in the session.
int constexpr swing_ending{33};

// The furthest the session lets the pilot look, in degrees.
double constexpr look_limit{walking_look_limit / units_per_degree};

// The pilot's view, in degrees, positive up.
double view_of(game::person_state const &pilot) {
  return -std::bit_cast<int16_t>(pilot.attitude.pitch) / units_per_degree;
}

// How far up the device tipped from the view's middle looks, whether or not the tilt looks yet.
double look_from_middle(tilt_reading const &tilt) {
  /// tilt_walk_look has a zone of its own, the stick's, which this one is wider than
  double constexpr wider{(look_zone - TILT_DEAD_ZONE_DEGREES) * std::numbers::pi / 180.0};
  double const pitch{tilt.deflection.pitch - tilt.middle};
  return std::clamp(tilt_walk_look(std::copysign(std::max(std::abs(pitch) - wider, 0.0), pitch), tilt.sensitivity), -look_limit, look_limit);
}

} // anonymous namespace

double look_by_tilt(tilt_reading const &tilt) {
  return tilt.looks ? look_from_middle(tilt) : 0;
}

int16_t walking_turn(double const degrees_per_second) {
  double const per_step{degrees_per_second * units_per_degree * game::timing::seconds_per_step};
  return static_cast<int16_t>(std::lround(std::clamp(per_step, -32'767.0, 32'767.0)));
}

int walking_pitch(double const degrees_up) {
  return static_cast<int>(std::lround(std::clamp(-degrees_up * units_per_degree, -static_cast<double>(walking_look_limit), static_cast<double>(walking_look_limit))));
}

int16_t walking_strafe(bool const left, bool const right) {
  return static_cast<int16_t>(left - right);
}

void walk_by_tilt(game::input_state &input, tilt_reading const &tilt, game::person_state const &pilot, double const raised) {
  input.stick.roll = walking_turn(tilt_walk_turn(tilt.walk.tilt, tilt.sensitivity));
  if(pilot.swing_frames > 0) {
    // Tilted forward or back past the dead zone, the stick moves enough to end the swing, as the original's does; before the
    // hold has settled too, from how the device was held at the centre.
    double const tipped{look_from_middle(tilt)};
    if(tipped != 0 && std::abs(input.stick.roll) < swing_ending) input.stick.pitch = static_cast<int16_t>(tipped > 0 ? swing_ending : -swing_ending);
    return;
  }
  // Ejected, the pilot tumbles until it dies away, as the original's does.
  if(pilot.tumble.y != 0) return;
  input.look_pitch = static_cast<int16_t>(walking_pitch(look_by_tilt(tilt) + raised) - std::bit_cast<int16_t>(pilot.attitude.pitch));
}

walking_turned walking_steering::steer(game::input_state &input, game::walking_keys const &held, std::optional<tilt_reading> const &reading, unsigned int const centres,
                                       game::person_state const &pilot, double const now, bool const looking_around, walking_drag const &asked) {
  before_drag.reset();
  auto const tilt{reading && reading->measured ? reading : std::nullopt};
  auto const keys{looking_around ? game::walking_keys{} : held};
  auto drag{looking_around ? walking_drag{} : asked};
  if(keys.looking()) drag = {.by{.right{drag.by.right}, .up{0}}, .held{false}};  // A key before a finger.
  walking_turned turned{.by_key{keys.left != keys.right}};
  if(keys.turning()) key_turned = now;
  // What a look key did in the last frame it was held in: the view stays where the key held it, however the device moved
  // meanwhile. Where the tilt alone would hold it there too, as far up or down as it goes, it stays raised as it was.
  int const pitch{std::bit_cast<int16_t>(pilot.attitude.pitch)};
  if(looked_from) {
    if(pitch != walking_pitch(*looked_from + raised)) raised = view_of(pilot) - *looked_from;
  } else if(looked_at && pitch != *looked_at) {
    moved = true;
  }
  looked_from.reset();
  looked_at.reset();
  bool const centred{centres != centre};
  if(centred) {
    centre = centres;
    // LEVEL's, where the view has been level since the press, leaves what has moved it from there.
    if(!std::exchange(finger.early, false)) moved = false;
    raised = 0;
    unheld = true;
    if(tilt) finger.looked = false;                                            // It levels the view.
  }
  // With no tilt to hold it, a view that keys raised is where a stick or a swing has since moved it: the tilt goes on from
  // there, rather than raise it from its own place again. One that a finger has while a reading goes missing stays the finger's.
  if(!tilt && (raised != 0 || (drag.held && !unheld))) {
    moved = true;
    raised = 0;
  }
  // The session moves the view of a pilot who tumbles or swings, and a key's part in that is soon gone. So is a view that keys
  // raised with no tilt to hold it, which the swing levels.
  bool const thrown{pilot.swing_frames > 0 || pilot.tumble.y != 0};
  if(thrown) moved = false;
  if(thrown || !tilt) unheld = true;
  // The session's heading grows turning left, and wraps at a whole turn: more than half of one at once, as after a frame that
  // took long, ends where the rest of it the other way does.
  input.look_yaw = static_cast<int16_t>(std::lround(std::remainder(-drag.by.right * units_per_degree, 65'536.0)));
  // Where a tilt holds the view, the centre that LEVEL takes levels it, for which it may have to wait a frame or two for a sample:
  // the view is level from the press all the same. Looking around, LEVEL waits.
  unsigned int const levels{looking_around ? finger.levels : asked.levels};
  bool const levelled{levels != finger.levels};
  bool const straight{levelled && (finger.looked || reading) && !tilt && !thrown};
  if(straight) moved = false;
  finger_next = {.looked{!thrown && ((finger.looked && !levelled) || drag.by.up != 0)}, .levels{levels}, .early{finger.early || (straight && !centred)}};
  // How far up the drag turns the view: no further than that goes, and not at all while the session moves it.
  double looked_up{0};
  if(!thrown && (drag.held || drag.by.up != 0 || straight)) {
    if(tilt) {
      // A view the tilt is yet to hold, as after a centre, is to be level first.
      double const from{unheld && !moved ? look_by_tilt(*tilt) + raised : view_of(pilot)};
      before_drag = {raised, moved};
      double const to{std::clamp(from + drag.by.up, -look_limit, look_limit)};
      looked_up = to - from;
      raised = to - look_by_tilt(*tilt);
      moved = false;
    } else {
      double const from{straight ? 0 : view_of(pilot)};
      double const to{std::clamp(from + drag.by.up, -look_limit, look_limit)};
      looked_up = to - from;
      input.look_pitch = static_cast<int16_t>(std::lround((view_of(pilot) - to) * units_per_degree));
      if(drag.by.up != 0) moved = true;                                        // Not by a finger at rest, or LEVEL wouldn't level it.
    }
  }
  if(tilt) {
    auto steady{*tilt};
    if(key_turned && now - *key_turned < rest) steady.walk = {};
    if(std::exchange(moved, false)) raised = view_of(pilot) - look_by_tilt(*tilt);
    walk_by_tilt(input, steady, pilot, raised);
    if(!looking_around) {
      turned.by_tilt = input.stick.roll != 0;
      turned.by_lean = tilt_walk_turn(steady.walk.lean, steady.sensitivity);
      turned.by_swing = tilt_walk_turn(steady.walk.tilt, steady.sensitivity) - turned.by_lean;
    }
    // A key moves the view on from where the tilt held it, which it does first after a centre, a tumble or a swing.
    if(keys.looking() && !unheld) input.look_pitch = 0;
  }
  // A drag ends the swing under a parachute, as moving the stick does.
  if(pilot.swing_frames > 0 && (drag.by.right != 0 || drag.by.up != 0) && std::abs(input.stick.roll) < swing_ending) {
    input.stick.pitch = static_cast<int16_t>(drag.by.up < 0 ? -swing_ending : swing_ending);
  }
  turned.dragged = {.right{drag.by.right}, .up{looked_up}};
  if(keys.looking() && !thrown) {
    if(tilt) looked_from = look_by_tilt(*tilt);
    else looked_at = pitch;
  }
  holding = tilt && !thrown;
  game::walk_by_keys(input, keys);
  return turned;
}

walking_turned walking_steering::took(walking_turned const &asked, double const seconds, bool const freely) noexcept {
  if(seconds <= 0) {
    looked_from.reset();
    looked_at.reset();
    // Nor did a drag, which is asked for again.
    if(before_drag) std::tie(raised, moved) = *before_drag;
    return {};
  }
  finger = finger_next;
  if(holding) unheld = false;
  // A capture drops the stick, and with it the turn.
  return freely ? asked : walking_turned{};
}

bool walking_hint::frame(double const seconds, bool const begins, double const by_drag, double const by_tilt) {
  bool changed{false};
  if(begins) {
    walking = seen < walks;
    dragged = tilted = 0;
    walked = 0;
  }
  if(!walking) return false;
  if(walked < counts && (walked += seconds) >= counts) {
    ++seen;
    changed = true;
  }
  dragged += by_drag;
  tilted += by_tilt;
  if(std::max(dragged, tilted) < enough) return changed;
  walking = false;
  seen = walks;
  return true;
}

std::optional<std::string> walking_turn_notes::frame(double const now, double const degrees_per_second, tilt_reading const &tilt) {
  if(int const before{std::exchange(turning, (degrees_per_second > 0) - (degrees_per_second < 0))}; turning != before) reached = 0;
  reached = std::max(reached, std::abs(degrees_per_second));
  if(turning == side) fastest = std::max(fastest, reached);
  if(turning == side || (told && now - *told < apart)) return std::nullopt;
  std::string_view const name{turning > 0 ? "right" : turning < 0 ? "left" : "none"};
  auto line{std::format("side={} rate={:.1f} lean={:.1f} swing={:.1f} peak={:.1f}", name, degrees_per_second, tilt.walk.lean * 180.0 / std::numbers::pi, tilt.kept, fastest)};
  side = turning;
  told = now;
  fastest = reached;
  return line;
}

} // namespace corncob::ios
