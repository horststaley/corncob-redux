#include "walking_tilt.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>
#include <utility>
#include "game/key_input.h"
#include "game/session.h"

namespace corncob::ios {

namespace {

double constexpr units_per_degree{65'536.0 / 360.0};
// The least deflection of the stick, its roll and pitch together, that ends the swing under a parachute in the session.
int constexpr swing_ending{33};

// Where the tilt holds the view, in degrees, positive up: no further than the session lets the pilot look.
double look_of(tilt_reading const &tilt) {
  double constexpr limit{walking_look_limit / units_per_degree};
  return std::clamp(tilt_walk_look(tilt.deflection.pitch, tilt.sensitivity), -limit, limit);
}

// The pilot's view, in degrees, positive up.
double view_of(game::person_state const &pilot) {
  return -std::bit_cast<int16_t>(pilot.attitude.pitch) / units_per_degree;
}

} // anonymous namespace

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
  double const look{look_of(tilt)};
  if(pilot.swing_frames > 0) {
    // Tilted forward or back past the dead zone, the stick moves enough to end the swing, as the original's does.
    if(look != 0 && std::abs(input.stick.roll) < swing_ending) input.stick.pitch = static_cast<int16_t>(look > 0 ? swing_ending : -swing_ending);
    return;
  }
  // Ejected, the pilot tumbles until it dies away, as the original's does.
  if(pilot.tumble.y != 0) return;
  input.look_pitch = static_cast<int16_t>(walking_pitch(look + raised) - std::bit_cast<int16_t>(pilot.attitude.pitch));
}

walking_turned walking_steering::steer(game::input_state &input, game::walking_keys const &held, std::optional<tilt_reading> const &tilt, unsigned int const centres,
                                       game::person_state const &pilot, double const now, bool const looking_around) {
  auto const keys{looking_around ? game::walking_keys{} : held};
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
  if(centres != centre) {
    centre = centres;
    moved = false;
    raised = 0;
    unheld = true;
  }
  // With no tilt to hold it, a view that keys raised is where a stick or a swing has since moved it: the tilt goes on from
  // there, rather than raise it from its own place again.
  if(!tilt && raised != 0) {
    moved = true;
    raised = 0;
  }
  // The session moves the view of a pilot who tumbles or swings, and a key's part in that is soon gone. So is a view that keys
  // raised with no tilt to hold it, which the swing levels.
  bool const thrown{pilot.swing_frames > 0 || pilot.tumble.y != 0};
  if(thrown) moved = false;
  if(thrown || !tilt) unheld = true;
  if(tilt) {
    auto steady{*tilt};
    if(key_turned && now - *key_turned < rest) steady.walk = {};
    if(std::exchange(moved, false)) raised = view_of(pilot) - look_of(*tilt);
    walk_by_tilt(input, steady, pilot, raised);
    if(!looking_around) {
      turned.by_tilt = input.stick.roll != 0;
      turned.by_lean = tilt_walk_turn(steady.walk.lean, steady.sensitivity);
      turned.by_swing = tilt_walk_turn(steady.walk.tilt, steady.sensitivity) - turned.by_lean;
    }
    // A key moves the view on from where the tilt held it, which it does first after a centre, a tumble or a swing.
    if(keys.looking() && !unheld) input.look_pitch = 0;
  }
  if(keys.looking() && !thrown) {
    if(tilt) looked_from = look_of(*tilt);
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
    return {};
  }
  if(holding) unheld = false;
  // A capture drops the stick, and with it the turn.
  return freely ? asked : walking_turned{};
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
