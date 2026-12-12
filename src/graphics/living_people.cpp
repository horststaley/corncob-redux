#include "living_people.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace corncob::graphics {

namespace {

double constexpr pi{std::numbers::pi};
double constexpr turn{2 * pi};

// The crew's authored outline, in model units: legs 40 wide from the ground to the hips at 80, then widening to the belt
// at 120 around a notch between them, a shirt 120 wide up to the shoulders at 240, arms 40 thick reaching 200 to each
// side, and a head 40 across at 260. The gesture's forearm stands 40 above the elbow, under a hand 10 high and a finger
// 20 high and 14 wide.
double constexpr hip_height{80};
double constexpr hip_side{40};
double constexpr thigh{40};
double constexpr shin{40};
double constexpr leg_width{40};
double constexpr belt_height{120};
double constexpr shoulder_height{240};
double constexpr shoulder_side{60};
double constexpr arm_joint{220};
double constexpr upper_arm{60};
double constexpr forearm{80};
double constexpr raised_forearm{40};
double constexpr arm_width{40};
double constexpr hand{10};
double constexpr finger{20};
double constexpr finger_width{14};
double constexpr head_height{260};
double constexpr head_diameter{40};

resources::colour_reference constexpr skin{7};
resources::colour_reference constexpr eyes{1};
resources::colour_reference constexpr black{0};
resources::colour_reference constexpr cords{8};
std::array<resources::colour_reference, 2> constexpr canopy_colours{15, 12};

double smoothstep(double const from, double const to, double const value) noexcept {
  double const t{std::clamp((value - from) / (to - from), 0.0, 1.0)};
  return t * t * (3 - 2 * t);
}

view_point unit(view_point const &value, view_point const &fallback) noexcept {
  double const length{value.length()};
  return length > 1e-9 ? value / length : view_point{fallback};
}

// The part of `reference` square to unit `direction`.
view_point square_to(view_point const &direction, view_point const &reference, view_point const &fallback) noexcept {
  return unit(reference - direction * reference.dot(direction), fallback);
}

// A limb's segments from its angles; side is 1 for the left (+y) limb and -1 for the right.
limb_pose limb(limb_angles const &angles, double const side, bool const arm) noexcept {
  view_point const upper{
    std::sin(angles.swing) * std::cos(angles.spread),
    side * std::sin(angles.spread),
    -std::cos(angles.swing) * std::cos(angles.spread),
  };
  // An elbow raises the forearm forward when the arm hangs and upward when it is held out; a knee folds the shin back.
  double const out{std::clamp(angles.spread / (pi / 2), 0.0, 1.0)};
  view_point const reference{arm ? view_point{1 - out, 0, out} : view_point{-1, 0, 0}};
  auto const bend{square_to(upper, reference, view_point{0, 0, 1})};
  return {
    .upper{view_point{upper}},
    .lower{upper * std::cos(angles.bend) + bend * std::sin(angles.bend)},
  };
}

limb_angles mix(limb_angles const &from, limb_angles const &to, double const weight) noexcept {
  return {
    .swing{from.swing + (to.swing - from.swing) * weight},
    .spread{from.spread + (to.spread - from.spread) * weight},
    .bend{from.bend + (to.bend - from.bend) * weight},
  };
}

// A fraction of a turn from a seed, so each person sways out of step with the others.
double offset(uint32_t seed, unsigned int const index) noexcept {
  seed ^= index * 0x9e3779b9u;
  seed ^= seed >> 16;
  seed *= 0x7feb352du;
  seed ^= seed >> 15;
  seed *= 0x846ca68bu;
  seed ^= seed >> 16;
  return seed / 4294967296.0;
}

// Rotates a point about the y axis through `pivot`, carrying what is above it forward by `angle`.
view_point pitch_about(view_point const &point, view_point const &pivot, double const angle) noexcept {
  auto const p{point - pivot};
  return pivot + view_point{p.x * std::cos(angle) + p.z * std::sin(angle), p.y, -p.x * std::sin(angle) + p.z * std::cos(angle)};
}
// Rotates a point about the x axis through `pivot`, carrying what is above it to the left by `angle`.
view_point roll_about(view_point const &point, view_point const &pivot, double const angle) noexcept {
  auto const p{point - pivot};
  return pivot + view_point{p.x, p.y * std::cos(angle) + p.z * std::sin(angle), -p.y * std::sin(angle) + p.z * std::cos(angle)};
}

// Collects a figure's shapes in its own axes, then turns them to its heading.
class figure_builder {
public:
  figure_shapes shapes;

  // A flat piece from `start` along unit `direction` for `length`, `width` across, lying square to the figure's forward
  // axis, as the original's flat figure does.
  void piece(view_point const &start, view_point const &direction, double const length, double const width,
             resources::colour_reference const colour) {
    if(length < 1e-6) return;
    auto const across{unit(view_point{1, 0, 0}.cross(direction), view_point{0, 1, 0}) * (width * 0.5)};
    auto const end{start + direction * length};
    shapes.panels.push_back({.corners{start - across, start + across, end + across, end - across}, .colour{colour}});
  }
  // Fills the outside of a joint between a piece ending along unit `before` and one starting along unit `after`, both
  // `width` across, out to where their outer edges meet, as the authored gesture's square elbow does, and no further than
  // a little past a right angle's. Every piece's ends lie across the figure, so the fill does too, sharing their edges.
  void joint(view_point const &at, view_point const &before, view_point const &after, double const width,
             resources::colour_reference const colour) {
    auto const across_before{unit(view_point{1, 0, 0}.cross(before), view_point{0, 1, 0})};
    auto const across_after{unit(view_point{1, 0, 0}.cross(after), view_point{0, 1, 0})};
    if(across_before.dot(across_after) > 1 - 1e-12) return;
    // Each end's outside half is the one away from the other piece.
    auto const outside_before{across_before * (across_before.dot(after) > 0 ? -width * 0.5 : width * 0.5)};
    auto const outside_after{across_after * (across_after.dot(before) < 0 ? -width * 0.5 : width * 0.5)};
    double const cosine{outside_before.dot(outside_after) / (width * width * 0.25)};
    double const reach{1 / std::max(1 + cosine, 1 + std::cos(1.8))};
    shapes.panels.push_back({
      .corners{view_point{at}, at + outside_before, at + (outside_before + outside_after) * reach, at + outside_after},
      .colour{colour},
    });
  }
  // Moves every point by `motion`.
  template<typename motion_type> void move(motion_type const &motion) {
    for(auto &panel : shapes.panels) {
      for(auto &corner : panel.corners) corner = motion(corner);
    }
    shapes.head.centre = motion(shapes.head.centre);
    for(auto &mark : shapes.marks) mark.centre = motion(mark.centre);
    for(auto &stroke : shapes.strokes) {
      stroke.from = motion(stroke.from);
      stroke.to = motion(stroke.to);
    }
  }
};

} // anonymous namespace

body_angles blend(body_angles const &from, body_angles const &to, double const weight) noexcept {
  body_angles result;
  for(unsigned int side{0}; side != 2; ++side) {
    result.legs[side] = mix(from.legs[side], to.legs[side], weight);
    result.arms[side] = mix(from.arms[side], to.arms[side], weight);
  }
  result.lean = from.lean + (to.lean - from.lean) * weight;
  result.tilt = from.tilt + (to.tilt - from.tilt) * weight;
  result.head_turn = from.head_turn + (to.head_turn - from.head_turn) * weight;
  return result;
}

figure_pose pose(body_angles const &angles) noexcept {
  return {
    .legs{limb(angles.legs[0], 1, false), limb(angles.legs[1], -1, false)},
    .arms{limb(angles.arms[0], 1, true), limb(angles.arms[1], -1, true)},
    .lean{angles.lean},
    .tilt{angles.tilt},
    .head_turn{angles.head_turn},
  };
}

body_angles crew_standing() noexcept {
  body_angles result;
  for(auto &arm : result.arms) arm.spread = pi / 2;
  return result;
}
body_angles crew_gesture() noexcept {
  auto result{crew_standing()};
  result.arms[0].bend = pi / 2;
  return result;
}
body_angles crew_waving(double const phase) noexcept {
  /// The forearms never come down so far that the hands fold away
  auto result{crew_standing()};
  for(auto &arm : result.arms) {
    arm.spread = pi / 2 - 0.1;
    arm.bend = 1.1 + 0.55 * std::sin(phase * turn);
  }
  return result;
}
body_angles idle(body_angles const &base, uint16_t const timer, uint32_t const seed) noexcept {
  /// Periods divide the sixteen-bit timer's range, so the sway carries on smoothly when it wraps
  auto wave{[&](double const period, unsigned int const index){return std::sin((timer / period + offset(seed, index)) * turn);}};
  auto result{base};
  double const shift{wave(8192, 0)};
  result.tilt += 0.025 * shift;
  result.lean += 0.012 * wave(4096, 1);
  result.head_turn += 0.12 * wave(16'384, 2);
  // Weight shifts onto one leg, the other knee easing.
  result.legs[0].bend += 0.08 * std::max(0.0, -shift);
  result.legs[1].bend += 0.08 * std::max(0.0, shift);
  double const breath{0.03 * wave(4096, 3)};
  for(auto &arm : result.arms) arm.spread += breath;
  return result;
}
body_angles walking(double const phase, double const amplitude) noexcept {
  /// Corncob's pilot covers ground at a sprint, so the stride is a run: knees fold through the swing
  double const angle{phase * turn};
  body_angles result;
  for(unsigned int side{0}; side != 2; ++side) {
    double const sign{side == 0 ? 1.0 : -1.0};
    double const forward{sign * std::sin(angle)};
    // A leg swings forward while sign * cos is positive, folding its knee most as it passes under the body.
    double const swinging{std::max(0.0, sign * std::cos(angle))};
    result.legs[side] = {
      .swing{amplitude * 0.55 * forward},
      .spread{0},
      .bend{amplitude * (0.2 + 1.2 * swinging)},
    };
    // The original's arms stay out, each dipping as its own leg swings forward.
    result.arms[side] = {
      .swing{0},
      .spread{pi / 2 - amplitude * (0.15 + 0.25 * forward)},
      .bend{0},
    };
  }
  result.lean = amplitude * 0.06;
  return result;
}
body_angles airborne(int16_t const climb, bool const parachute) noexcept {
  body_angles result;
  if(parachute) {
    // Hands up on the risers, legs hanging together.
    for(unsigned int side{0}; side != 2; ++side) {
      result.arms[side] = {.swing{0}, .spread{2.55}, .bend{0.35}};
      result.legs[side] = {.swing{0.1}, .spread{0.02}, .bend{0.15}};
    }
    return result;
  }
  body_angles tucked;
  body_angles spread;
  for(unsigned int side{0}; side != 2; ++side) {
    tucked.arms[side] = {.swing{0.3}, .spread{1.0}, .bend{0.5}};
    tucked.legs[side] = {.swing{0.35}, .spread{0.05}, .bend{0.65}};
    spread.arms[side] = {.swing{0}, .spread{2.2}, .bend{0.3}};
    spread.legs[side] = {.swing{0}, .spread{0.35}, .bend{0.3}};
  }
  // Rising from a jump, the pilot tucks; falling, they spread out, fully at a fast fall.
  return blend(tucked, spread, std::clamp(-climb / 3000.0, 0.0, 1.0));
}

double stride_length() noexcept {
  /// About two and a half times the figure's height for two steps, a sprinter's stride
  return 700;
}

figure_shapes build_figure(figure_pose const &pose, double const heading, figure_colours const &colours, std::optional<double> const canopy_swing) {
  figure_builder build;
  for(unsigned int side{0}; side != 2; ++side) {
    double const sign{side == 0 ? 1.0 : -1.0};
    // The trousers above each leg, out to the side and in to the notch between the legs.
    double const outside{hip_side + leg_width * 0.5};
    double const inside{hip_side - leg_width * 0.5};
    build.shapes.panels.push_back({
      .corners{view_point{0, sign * outside, hip_height}, view_point{0, sign * inside, hip_height}, view_point{0, 0, belt_height},
               view_point{0, sign * outside, belt_height}},
      .colour{colours.trousers},
    });
    // Each leg turns about the middle of the trousers' end above it, and each arm about the middle of the shirt's side,
    // so that nothing rises above the shoulders; every joint's outside is filled.
    auto const &leg{pose.legs[side]};
    view_point const hip{0, sign * hip_side, hip_height};
    build.piece(hip, leg.upper, thigh, leg_width, colours.trousers);
    build.joint(hip, view_point{0, 0, -1}, leg.upper, leg_width, colours.trousers);
    auto const knee{hip + leg.upper * thigh};
    build.piece(knee, leg.lower, shin, leg_width, colours.trousers);
    build.joint(knee, leg.upper, leg.lower, leg_width, colours.trousers);
    auto const &arm{pose.arms[side]};
    view_point const shoulder{0, sign * shoulder_side, arm_joint};
    build.piece(shoulder, arm.upper, upper_arm, arm_width, colours.shirt);
    build.joint(shoulder, view_point{0, sign, 0}, arm.upper, arm_width, colours.shirt);
    // As the forearm rises from the arm it shortens to the gesture's, and the gesture's hand and finger grow from it.
    auto const elbow{shoulder + arm.upper * upper_arm};
    double const bend{std::acos(std::clamp(arm.lower.dot(arm.upper), -1.0, 1.0))};
    double const raised{smoothstep(0, 0.5, bend)};
    double const length{forearm + (raised_forearm - forearm) * raised};
    build.piece(elbow, arm.lower, length, arm_width, colours.shirt);
    build.joint(elbow, arm.upper, arm.lower, arm_width, colours.shirt);
    auto const wrist{elbow + arm.lower * length};
    build.piece(wrist, arm.lower, hand * raised, arm_width, skin);
    build.piece(wrist + arm.lower * (hand * raised), arm.lower, finger * raised, finger_width, skin);
  }
  build.shapes.panels.push_back({
    .corners{view_point{0, -shoulder_side, belt_height}, view_point{0, shoulder_side, belt_height}, view_point{0, shoulder_side, shoulder_height},
             view_point{0, -shoulder_side, shoulder_height}},
    .colour{colours.shirt},
  });
  build.shapes.strokes.push_back({.from{view_point{0, shoulder_side, belt_height}}, .to{view_point{0, -shoulder_side, belt_height}}, .colour{black}, .on_body{true}});
  view_point const centre{0, 0, head_height};
  build.shapes.head = {.centre{0, 0, head_height}, .diameter{head_diameter}, .colour{skin}};
  if(colours.face) {
    // The authored face on the head's disc, turned with the head: eyes 10 to each side and 6 up, and a mouth 10 down.
    view_point const left{-std::sin(pose.head_turn), std::cos(pose.head_turn), 0};
    for(double const side : {1.0, -1.0}) {
      build.shapes.marks.push_back({.centre{centre + left * (side * 10) + view_point{0, 0, 6}}, .diameter{5}, .colour{eyes}});
    }
    build.shapes.strokes.push_back({.from{centre + left * 10 - view_point{0, 0, 10}}, .to{centre - left * 10 - view_point{0, 0, 10}}, .colour{black}, .on_head{true}});
  }
  if(canopy_swing) {
    // A dome of twelve gores over the pilot, its cords running down to the shoulders.
    unsigned int constexpr gores{12};
    double constexpr rim_height{600};
    double constexpr rim_radius{270};
    double constexpr crown_height{690};
    double constexpr crown_radius{185};
    double constexpr apex_height{725};
    auto ring{[](double const radius, double const height, unsigned int const index){
      double const angle{index * turn / gores};
      return view_point{radius * std::cos(angle), radius * std::sin(angle), height};
    }};
    for(unsigned int i{0}; i != gores; ++i) {
      auto const colour{canopy_colours[i % 2]};
      auto const next{(i + 1) % gores};
      build.shapes.panels.push_back({.corners{ring(rim_radius, rim_height, i), ring(rim_radius, rim_height, next), ring(crown_radius, crown_height, next), ring(crown_radius, crown_height, i)}, .colour{colour}});
      build.shapes.panels.push_back({.corners{ring(crown_radius, crown_height, i), ring(crown_radius, crown_height, next), view_point{0, 0, apex_height}, view_point{0, 0, apex_height}}, .colour{colour}});
      auto const rim{ring(rim_radius, rim_height, i)};
      view_point const shoulder{0, rim.y >= 0 ? shoulder_side : -shoulder_side, shoulder_height};
      build.shapes.strokes.push_back({.from{view_point{rim}}, .to{view_point{shoulder}}, .colour{cords}});
    }
  }
  view_point const feet{0, 0, 0};
  view_point const harness{0, 0, shoulder_height - 20};
  build.move([&](view_point const &point){
    auto result{roll_about(pitch_about(point, feet, pose.lean), feet, pose.tilt)};
    if(canopy_swing) result = pitch_about(result, harness, *canopy_swing);
    return result;
  });
  if(!canopy_swing) {
    // Standing, the lowest corner rests on the ground, so the body bobs as the legs swing and knees bend.
    double lowest{std::numeric_limits<double>::infinity()};
    for(auto const &panel : build.shapes.panels) {
      for(auto const &corner : panel.corners) lowest = std::min(lowest, corner.z);
    }
    build.move([&](view_point const &point){return point - view_point{0, 0, lowest};});
  }
  double const c{std::cos(heading)};
  double const s{std::sin(heading)};
  build.move([&](view_point const &point){return view_point{c * point.x - s * point.y, s * point.x + c * point.y, point.z};});
  return std::move(build.shapes);
}

crew_attention notice(maths::world_position const &crew, player_presence const &player, bool const near_runway) noexcept {
  /// World distances in centimetres; on foot the crew answer within a few contact ranges, aircraft from further off
  double const dx{static_cast<double>(player.position.x) - crew.x};
  double const dy{static_cast<double>(player.position.y) - crew.y};
  double const height{static_cast<double>(player.position.z) - crew.z};
  double const across{std::hypot(dx, dy)};
  double const distance{std::hypot(across, height)};
  crew_attention result{.heading{std::atan2(dy, dx)}};
  if(player.on_foot) {
    // Measured from the pilot's eye, as the game measures contact: the gesture is whole by the 20-metre contact range,
    // where the game turns it on, so nothing snaps, and a pilot falling or hanging overhead is not noticed.
    result.turn = smoothstep(6000, 2500, distance);
    result.gesture = smoothstep(4000, 2000, distance);
    return result;
  }
  result.turn = smoothstep(80'000, 30'000, distance);
  if(near_runway) result.wave = smoothstep(150'000, 90'000, distance) * smoothstep(25'000, 12'000, height);
  return result;
}


double crew_turn::follow(double const rest, double const bearing, double const attention, uint16_t const now) noexcept {
  /// Where the figure means to face is found from where it was drawn, not from its rest, so it never jumps as the player
  /// passes its side, as an aim from the rest or its opposite would; the original's timer runs at 1193182 / 1024 Hz
  double const seconds{static_cast<uint16_t>(now - timer) / (1193182.0 / 1024.0)};
  timer = now;
  // The player is faced from either side, and while they hold any attention the rest is too, as the flat figure looks
  // the same both ways round: a rest a full turn round would fight the player's pull where their lines meet, holding the
  // figure off both. Unnoticed, it comes back to the authored heading itself, so the pose is not left mirrored.
  // An exact half of either counts as forwards, so that two opposite halves never cancel and hold the figure edge-on.
  auto const short_way{[](double const angle, double const period){
    double const way{std::remainder(angle, period)};
    return way == -period / 2 ? period / 2 : way;
  }};
  double const back{attention > 0 ? pi : turn};
  double const pull{attention * short_way(bearing - heading, pi) + (1 - attention) * short_way(rest - heading, back)};
  double const most{seconds * pi};
  heading += std::clamp(pull * (1 - std::exp(-seconds / 0.15)), -most, most);
  return heading;
}

void stride_state::advance(maths::world_position const &position, double const heading, bool const walking, uint16_t const now) noexcept {
  /// The stride's phase follows the ground actually covered; walking eases the stride in and out over a quarter second
  double const target{walking ? 1.0 : 0.0};
  if(!last) {
    phase = 0.25;
    amplitude = target;
  } else {
    double const dx{static_cast<double>(position.x) - last->x};
    double const dy{static_cast<double>(position.y) - last->y};
    double const distance{std::hypot(dx, dy)};
    // However far a frame moves the pilot, fast-forwarded or slow: a move that is not a step only shifts the phase once.
    double const direction{dx * std::cos(heading) + dy * std::sin(heading) < 0 ? -1.0 : 1.0};
    phase += direction * distance * 0.5 / stride_length();
    phase -= std::floor(phase);
    double const ease{static_cast<uint16_t>(now - timer) / 300.0};
    amplitude = amplitude < target ? std::min(target, amplitude + ease) : std::max(target, amplitude - ease);
  }
  last = position;
  timer = now;
}

} // namespace corncob::graphics
