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

// The crew's authored silhouette, in model units: legs 40 wide from the ground to the belt at 120, a shirt 120 wide up
// to the shoulders at 240, arms 40 thick reaching 200 to each side, and a head 40 across at 260.
double constexpr hip_height{110};
double constexpr hip_side{40};
double constexpr thigh{55};
double constexpr shin{55};
double constexpr leg_width{40};
double constexpr leg_depth{34};
double constexpr belt_height{120};
double constexpr shoulder_height{240};
double constexpr shoulder_side{60};
double constexpr arm_joint{220};
double constexpr upper_arm{60};
double constexpr forearm{50};
double constexpr arm_width{40};
double constexpr hand{20};
double constexpr body_depth{44};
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

  // A box from `start` along unit `direction` for `length`, `width` across and `depth` deep; its width lies along
  // `reference` as nearly as it can, so that limbs never twist as they swing.
  void box(view_point const &start, view_point const &direction, double const length, double const width, double const depth,
           resources::colour_reference const colour, view_point const &reference = {0, 1, 0}) {
    auto const across{square_to(direction, reference, view_point{0, 0, 1})};
    auto const ahead{direction.cross(across)};
    auto const corner{[&](double const along, double const side, double const front){
      return start + direction * along + across * (side * width * 0.5) + ahead * (front * depth * 0.5);
    }};
    auto face{[&](std::array<view_point, 4> const &corners, view_point const &normal){
      shapes.boxes.push_back({.corners{corners}, .normal{view_point{normal}}, .colour{colour}});
    }};
    face({corner(0, -1, -1), corner(0, 1, -1), corner(0, 1, 1), corner(0, -1, 1)}, -direction);
    face({corner(length, -1, -1), corner(length, -1, 1), corner(length, 1, 1), corner(length, 1, -1)}, direction);
    face({corner(0, -1, -1), corner(0, -1, 1), corner(length, -1, 1), corner(length, -1, -1)}, -across);
    face({corner(0, 1, -1), corner(length, 1, -1), corner(length, 1, 1), corner(0, 1, 1)}, across);
    face({corner(0, -1, -1), corner(length, -1, -1), corner(length, 1, -1), corner(0, 1, -1)}, -ahead);
    face({corner(0, -1, 1), corner(0, 1, 1), corner(length, 1, 1), corner(length, -1, 1)}, ahead);
  }
  // An upright box between two heights.
  void block(double const bottom, double const top, double const width, double const depth, resources::colour_reference const colour) {
    box({0, 0, bottom}, {0, 0, 1}, top - bottom, width, depth, colour);
  }
  // Moves every point by `motion`, a function of a point that keeps directions as they are when given `direction`.
  template<typename motion_type> void move(motion_type const &motion) {
    auto direction{[&](view_point const &value){return motion(value) - motion(view_point{0, 0, 0});}};
    for(auto *list : {&shapes.boxes, &shapes.panels}) {
      for(auto &face : *list) {
        for(auto &corner : face.corners) corner = motion(corner);
        face.normal = direction(face.normal);
      }
    }
    shapes.head.centre = motion(shapes.head.centre);
    shapes.facing = direction(shapes.facing);
    for(auto &mark : shapes.marks) mark.position = motion(mark.position);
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
  auto result{crew_standing()};
  for(auto &arm : result.arms) {
    arm.spread = pi / 2 - 0.1;
    arm.bend = 0.95 + 0.7 * std::sin(phase * turn);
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
  /// Corncob's pilot covers ground at a sprint, so the stride is a run: knees fold through the swing, elbows bend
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
    result.arms[side] = {
      .swing{-amplitude * 0.55 * forward},
      .spread{0.12},
      .bend{0.2 + amplitude * 1.1},
    };
  }
  result.lean = amplitude * 0.12;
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

body_angles cutout_walking(double const phase, double const amplitude) noexcept {
  /// The original's arms stay out: they see-saw as the legs stride
  auto result{walking(phase, amplitude)};
  double const angle{phase * turn};
  for(unsigned int side{0}; side != 2; ++side) {
    double const sign{side == 0 ? 1.0 : -1.0};
    result.arms[side] = {.swing{0}, .spread{pi / 2 - 0.15 + sign * 0.25 * amplitude * std::sin(angle)}, .bend{0}};
  }
  result.lean = amplitude * 0.06;
  return result;
}

figure_shapes build_figure(figure_pose const &pose, double const heading, figure_colours const &colours, std::optional<double> const canopy_swing,
                           figure_look const look) {
  figure_builder build;
  bool const flat{look == figure_look::cutout || look == figure_look::card};
  build.shapes.flat_head = look != figure_look::solid;
  build.shapes.unlit = look == figure_look::flat_solid;
  build.shapes.face_both_sides = flat;
  // A forearm raised from the arm shows the original gesture's hand.
  auto raised{[](limb_pose const &limb){return limb.lower.dot(limb.upper) < std::cos(0.2);}};
  if(flat) {
    // The original's flat outline in pieces, each in the plane of the figure where it stands: trousers to the belt at 120 with
    // a notch between the legs, a shirt 120 wide up to 240, arms 40 thick reaching 200 to each side.
    auto panel{[&](view_point const &start, view_point const &direction, double const length, double const width, resources::colour_reference const colour){
      auto const across{unit(view_point{1, 0, 0}.cross(direction), view_point{0, 1, 0}) * (width * 0.5)};
      auto const end{start + direction * length};
      build.shapes.panels.push_back({.corners{start - across, start + across, end + across, end - across}, .colour{colour}});
    }};
    for(unsigned int side{0}; side != 2; ++side) {
      double const sign{side == 0 ? 1.0 : -1.0};
      build.shapes.panels.push_back({.corners{view_point{0, sign * 60, 80}, view_point{0, sign * 20, 80}, view_point{0, 0, 120}, view_point{0, sign * 60, 120}},
                                     .colour{colours.trousers}});
      auto const &leg{pose.legs[side]};
      view_point const hip{0, sign * 40, 80};
      panel(hip - leg.upper * 10, leg.upper, 50, 40, colours.trousers);
      auto const knee{hip + leg.upper * 40};
      panel(knee - leg.lower * 12, leg.lower, 52, 40, colours.trousers);
      auto const &arm{pose.arms[side]};
      view_point const shoulder{0, sign * 60, 220};
      panel(shoulder - arm.upper * 20, arm.upper, 80, 40, colours.shirt);
      auto const elbow{shoulder + arm.upper * 60};
      if(raised(arm)) {
        panel(elbow - arm.lower * 20, arm.lower, 60, 40, colours.shirt);
        auto const hand{elbow + arm.lower * 40};
        panel(hand, arm.lower, 10, 40, skin);
        panel(hand + arm.lower * 10, arm.lower, 20, 14, skin);
      } else {
        panel(elbow - arm.lower * 20, arm.lower, 100, 40, colours.shirt);
      }
    }
    build.shapes.panels.push_back({.corners{view_point{0, -60, 120}, view_point{0, 60, 120}, view_point{0, 60, 240}, view_point{0, -60, 240}}, .colour{colours.shirt}});
    build.shapes.strokes.push_back({.from{view_point{0, 60, 120}}, .to{view_point{0, -60, 120}}, .colour{black}, .on_body{true}});
  } else {
    // Legs and arms hang from their joints, each segment reaching back over the joint above it so that none opens a gap.
    // Arms keep their width along the figure's forward axis and legs theirs across it.
    auto limb_boxes{[&](view_point const &joint, limb_pose const &limb, double const upper_length, double const lower_length, double const overlap,
                        double const width, double const depth, resources::colour_reference const colour, bool const arm){
      view_point const reference{arm ? view_point{1, 0, 0} : view_point{0, 1, 0}};
      build.box(joint - limb.upper * overlap, limb.upper, upper_length + overlap, width, depth, colour, reference);
      auto const elbow{joint + limb.upper * upper_length};
      double const reach{width * 0.4};
      build.box(elbow - limb.lower * reach, limb.lower, lower_length + reach, width * 0.92, depth * 0.92, colour, reference);
      auto const end{elbow + limb.lower * lower_length};
      if(arm && (look == figure_look::solid || raised(limb))) build.box(end, limb.lower, hand, hand, hand, skin, reference);
    }};
    for(unsigned int side{0}; side != 2; ++side) {
      double const sign{side == 0 ? 1.0 : -1.0};
      limb_boxes({0, sign * hip_side, hip_height}, pose.legs[side], thigh, shin, 0, leg_width, leg_depth, colours.trousers, false);
      // The shoulder joint sits beside the shirt, so a hanging arm clears it and an arm held out meets it.
      limb_boxes({0, sign * (shoulder_side + arm_width * 0.5), arm_joint}, pose.arms[side], upper_arm, forearm, arm_width * 0.5,
                 arm_width, arm_width, colours.shirt, true);
    }
    build.block(80, belt_height, shoulder_side * 2, body_depth - 4, colours.trousers);
    build.block(belt_height - 4, belt_height + 4, shoulder_side * 2 + 2, body_depth + 2, black);
    build.block(belt_height + 4, shoulder_height, shoulder_side * 2, body_depth, colours.shirt);
  }
  build.shapes.head = {.centre{0, 0, head_height}, .diameter{head_diameter}, .colour{skin}};
  view_point const facing{std::cos(pose.head_turn), std::sin(pose.head_turn), 0};
  view_point const left{-facing.y, facing.x, 0};
  view_point const centre{0, 0, head_height};
  build.shapes.facing = facing;
  // The authored face: eyes 10 to each side and 6 up, and a mouth 10 down, on the front of the head.
  double const radius{head_diameter * 0.5};
  // On the flat figures the face lies on the head's disc, as the original's does.
  for(double const side : {1.0, -1.0}) {
    build.shapes.marks.push_back({.position{centre + facing * (flat ? 0.0 : std::sqrt(radius * radius - 136)) + left * (side * 10) + view_point{0, 0, 6}}, .diameter{5}, .colour{eyes}});
  }
  double const lips{flat ? 0.0 : std::sqrt(radius * radius - 200)};
  build.shapes.strokes.push_back({.from{centre + facing * lips + left * 10 - view_point{0, 0, 10}}, .to{centre + facing * lips - left * 10 - view_point{0, 0, 10}}, .colour{black}, .on_head{true}});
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
    for(auto const *list : {&build.shapes.boxes, &build.shapes.panels}) {
      for(auto const &face : *list) {
        for(auto const &corner : face.corners) lowest = std::min(lowest, corner.z);
      }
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

double turn_towards(double const from, double const to, double const weight) noexcept {
  return from + std::remainder(to - from, turn) * weight;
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
