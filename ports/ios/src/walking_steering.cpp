#include "walking_steering.h"
#include <algorithm>
#include <bit>
#include <cmath>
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

} // anonymous namespace

int16_t walking_strafe(bool const left, bool const right) {
  return static_cast<int16_t>(left - right);
}

bool can_drop_through(game::person_state const &pilot, bool const before, bool const dropping) noexcept {
  return pilot.surface_height >= 100 || (before && dropping);
}

walking_turned walking_steering::steer(game::input_state &input, game::walking_keys const &held, game::person_state const &pilot, bool const looking_around, walking_drag const &asked) {
  before = *this;
  auto const keys{looking_around ? game::walking_keys{} : held};
  auto drag{looking_around ? view_drag{} : asked.by};
  if(keys.looking()) drag.up = 0;                                              // A key before a finger.
  // The session's heading grows turning left, and wraps at a whole turn: more than half of one at once, as after a frame that
  // took long, ends where the rest of it the other way does.
  input.look_yaw = static_cast<int16_t>(std::lround(std::remainder(-drag.right * units_per_degree, 65'536.0)));
  bool const levelled{asked.levels != levels.value_or(asked.levels)};
  // The session moves the view of a pilot who tumbles or swings, and neither a finger nor LEVEL does.
  bool const thrown{pilot.swing_frames > 0 || pilot.tumble.y != 0};
  bool const straight{!thrown && (to_level || (levelled && looked))};
  // How far up the drag turns the view: no further than that goes.
  double looked_up{0};
  if(!thrown && (drag.up != 0 || straight)) {
    double const view{view_of(pilot)};
    double const from{straight ? 0 : view};
    double const to{std::clamp(from + drag.up, -look_limit, look_limit)};
    looked_up = to - from;
    input.look_pitch = static_cast<int16_t>(std::lround((view - to) * units_per_degree));
  }
  // A drag ends the swing under a parachute, as moving the stick does.
  if(pilot.swing_frames > 0 && (drag.right != 0 || drag.up != 0) && std::abs(input.stick.roll) < swing_ending) {
    input.stick.pitch = static_cast<int16_t>(drag.up < 0 ? -swing_ending : swing_ending);
  }
  to_level = to_level && thrown;
  // A finger at rest, or one that asks for more where the view goes no further, hasn't looked.
  looked = !thrown && ((looked && !levelled) || looked_up != 0);
  levels = asked.levels;
  game::walk_by_keys(input, keys);
  return {.by_key{keys.left != keys.right}, .dragged{.right{drag.right}, .up{looked_up}}, .heeded{drag}};
}

walking_turned walking_steering::took(walking_turned const &asked, double const seconds, bool const freely) noexcept {
  if(seconds <= 0) {
    static_cast<walking_memory &>(*this) = before;
    return {};
  }
  // A capture drops the stick, and with it the turn, but for a finger's.
  return freely ? asked : walking_turned{.dragged{asked.dragged}};
}

bool walking_hint::frame(double const seconds, bool const begins, double const by_drag) {
  bool changed{false};
  if(begins) {
    walking = seen < walks;
    dragged = 0;
    walked = 0;
  }
  if(!walking) return false;
  if(walked < counts && (walked += seconds) >= counts) {
    ++seen;
    changed = true;
  }
  dragged += by_drag;
  if(dragged < enough) return changed;
  walking = false;
  seen = walks;
  return true;
}

} // namespace corncob::ios
