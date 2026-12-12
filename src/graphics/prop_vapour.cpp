#include "prop_vapour.h"
#include <algorithm>
#include <cmath>
#include "graphics/clouds.h"

namespace corncob::graphics {

namespace {

// A fixed-point rotation applied to a point, as the scene places model points.
view_point rotate(maths::rotation const &matrix, view_point const &point) noexcept {
  view_point result;
  for(unsigned int i{0}; i != 3; ++i) result[i] = (matrix.rows[i].x * point.x + matrix.rows[i].y * point.y + matrix.rows[i].z * point.z) / 32768.0;
  return result;
}

double smoothstep(double const from, double const to, double const value) noexcept {
  double const t{std::clamp((value - from) / (to - from), 0.0, 1.0)};
  return t * t * (3 - 2 * t);
}

render::rgba_pixel mix(render::rgba_pixel const &from, render::rgba_pixel const &to, double const amount) noexcept {
  auto channel{[amount](uint8_t const a, uint8_t const b){return static_cast<uint8_t>(std::lround(a + (b - a) * amount));}};
  return {channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue)};
}

// The models' own points, in model units: x forward, y left and z up. The propeller turns just ahead of the cowling's
// face, its blades reaching well past the cowling; the trails start at each wing's tip, behind its leading edge.
double constexpr disc_station{730};
double constexpr blade_reach{300};
view_point constexpr wing_tip{100, 1440, 0};
view_point constexpr experimental_tip{-600, 1000, -100};
// How fast the aircraft can move between two frames, in world units a second, beyond which it was moved, not flown.
double constexpr fastest{300'000};
double constexpr disc_opacity{0.42};
// A millisecond, more than one of the game clock's 0.86 ms ticks, by which frames' times may differ from the baselines
// and the half second that starts the path again.
double constexpr slack{0.001};
double constexpr vapour_opacity{0.5};

} // anonymous namespace

double engine_speed(uint16_t const throttle) noexcept {
  return std::clamp((static_cast<double>(throttle) - 10) / 190, 0.0, 1.0);
}

double load_factor(std::array<vec3<double>, 3> const &positions, std::array<double, 3> const &times, vec3<double> const &up, double const gravity) noexcept {
  double const early{times[1] - times[0]};
  double const late{times[2] - times[1]};
  if(gravity <= 0 || early <= 0 || late <= 0) return 1;
  auto const acceleration{((positions[2] - positions[1]) * (1 / late) - (positions[1] - positions[0]) * (1 / early)) * (2 / (early + late))};
  return (acceleration + vec3<double>{0, 0, gravity}).dot(up) / gravity;
}

double vapour_strength(double const load) noexcept {
  return smoothstep(3.5, 6, load);
}

void wingtip_vapour::advance(flown_aircraft const &aircraft, double const seconds) {
  /// The load at each frame from where the aircraft was a baseline and two baselines before, as those frames saw it
  vec3<double> const position{aircraft.position};
  auto const body{maths::make_inverse_rotation(aircraft.attitude)};
  auto const up{rotate(body, {0, 0, 1})};
  auto const tip{aircraft.experimental ? experimental_tip : wing_tip};
  // Model units are half world units.
  sample added{
    .time{seconds},
    .position{vec3<double>{position}},
    .tips{position + rotate(body, tip) * 2.0, position + rotate(body, {tip.x, -tip.y, tip.z}) * 2.0},
    .up{vec3<double>{up}},
    .load{1},
    .strength{0},
  };
  if(!samples.empty()) {
    auto const &last{samples.back()};
    double const gap{seconds - last.time};
    // Another aircraft, one moved further than it could fly, or one turned at the same moment, as a mission jump made
    // with the clock stopped does, starts it again; a frame drawn again at the same moment, as a retried or timed frame
    // is, adds nothing. The clock's ticks may make a frame half a second after the last read a tick later.
    bool const other{aircraft.object != object || aircraft.experimental != experimental};
    bool const moved{(position - last.position).length() > fastest * std::max(gap, slack)};
    // Turned: either wingtip moved about the aircraft, wherever the aircraft moved.
    bool const turned{gap == 0 && ((added.tips[0] - added.position - (last.tips[0] - last.position)).length() > 1
                                   || (added.tips[1] - added.position - (last.tips[1] - last.position)).length() > 1)};
    if(gap == 0 && !other && !moved && !turned) return;
    if(gap < 0 || gap > 0.5 + slack || other || moved || turned) samples.clear();
  }
  // The game clock counts the timer's ticks, so a frame a whole baseline back may read a tick later: the slack lets
  // every frame rate whose frames fall on the baselines measure over the same moments.
  auto const before{[this](double const time)->sample const * {
    auto const found{std::ranges::find_if(samples.rbegin(), samples.rend(), [time](sample const &earlier){return earlier.time <= time + slack;})};
    return found == samples.rend() ? nullptr : &*found;
  }};
  if(auto const *const middle{before(seconds - baseline)}) {
    if(auto const *const first{before(middle->time - baseline)}) {
      // The positions' second difference is the acceleration at the middle one, so along that frame's own up axis.
      added.load = load_factor({vec3<double>{first->position}, vec3<double>{middle->position}, vec3<double>{position}}, {first->time, middle->time, seconds},
                               middle->up, aircraft.gravity);
      added.strength = vapour_strength(added.load);
    }
  }
  samples.push_back(added);
  object = aircraft.object;
  experimental = aircraft.experimental;
  std::erase_if(samples, [seconds](sample const &old){return old.time < seconds - lifetime - 2 * baseline;});
}

void prop_vapour_frame::colour(world::theatre const &theatre, channel_tables const &frame_effects) {
  /// The theatre-wide sky that decides the clouds' night decides theirs, so they keep their colour from tile to tile
  auto const layer{theatre_clouds(theatre)};
  effects = frame_effects;
  if(layer.dark) {
    vapour = mix(layer.sky, {96, 104, 124}, 0.35);
    disc = {30, 30, 34};
    tips = {110, 92, 30};
    opacity = 0.6;
  } else {
    vapour = mix(vapour, layer.sky, 0.12);
  }
}

void prop_vapour_frame::add_disc(maths::rotation const &matrix, view_point const &origin, double const speed) {
  /// A square across the propeller's arc, which the backend rounds into the disc; fainter the slower it turns
  if(speed <= 0) return;
  auto place{[&](double const across, double const up){
    return rotate(matrix, {disc_station, across * blade_reach, up * blade_reach}) + origin;
  }};
  double const alpha{disc_opacity * std::sqrt(speed) * opacity * (1 - smoothstep(fade_start, fade_end, place(0, 0).length()))};
  if(alpha <= 0) return;
  std::array<std::pair<double, double>, 4> constexpr corners{{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
  for(auto const index : {0, 1, 2, 0, 2, 3}) {
    auto const [across, up]{corners[static_cast<size_t>(index)]};
    triangles.push_back({place(across, up), across, up, alpha, part::disc});
  }
}

void prop_vapour_frame::add_trails(wingtip_vapour const &vapour, maths::world_position const &eye, maths::rotation const &rotation, double const seconds) {
  /// A ribbon facing the eye through each wingtip's points, widening and fading as it ages, as strong as the load made it
  auto const path{vapour.path()};
  view_point const origin{eye};
  struct point {
    view_point at;
    double alpha;
    double half_width;
  };
  std::vector<point> points;
  for(unsigned int side{0}; side != 2; ++side) {
    points.clear();
    for(auto const &sample : path) {
      double const age{seconds - sample.time};
      if(age < 0 || age > wingtip_vapour::lifetime) continue;
      double const life{1 - age / wingtip_vapour::lifetime};
      auto const at{rotate(rotation, (sample.tips[side] - origin) * 0.5)};
      double const alpha{vapour_opacity * opacity * sample.strength * life * life * (1 - smoothstep(fade_start, fade_end, at.length()))};
      points.push_back({view_point{at}, alpha, 30 + 90 * age / wingtip_vapour::lifetime});
    }
    if(points.size() < 2) continue;
    // Across each point, square to the trail and to the eye's line of sight; where the trail runs straight along the
    // line of sight, square to the line of sight alone.
    std::vector<view_point> sides(points.size());
    for(size_t n{0}; n != points.size(); ++n) {
      auto const &at{points[n].at};
      view_point const along{points[std::min(n + 1, points.size() - 1)].at - points[n == 0 ? 0 : n - 1].at};
      view_point across{along.cross(at)};
      if(across.length() == 0) across = at.cross(view_point{0, 0, 1});
      if(across.length() == 0) across = at.cross(view_point{0, 1, 0});
      double const length{across.length()};
      sides[n] = length > 0 ? across * (points[n].half_width / length) : view_point{0, 0, 0};
    }
    for(size_t n{0}; n + 1 < points.size(); ++n) {
      if(points[n].alpha <= 0 && points[n + 1].alpha <= 0) continue;
      vertex const corners[4]{
        {points[n].at - sides[n], -1, 0, points[n].alpha, part::vapour},
        {points[n].at + sides[n], 1, 0, points[n].alpha, part::vapour},
        {points[n + 1].at + sides[n + 1], 1, 0, points[n + 1].alpha, part::vapour},
        {points[n + 1].at - sides[n + 1], -1, 0, points[n + 1].alpha, part::vapour},
      };
      for(auto const index : {0, 1, 2, 0, 2, 3}) triangles.push_back(corners[index]);
    }
  }
}

} // namespace corncob::graphics
