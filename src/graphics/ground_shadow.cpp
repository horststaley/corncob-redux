#include "ground_shadow.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace corncob::graphics {

void shadow_mask::resize(unsigned int const frame_width, unsigned int const frame_height, bool const full_colour,
                         std::vector<shadow_fragment> *const recorded) {
  /// A new frame size starts with nothing shaded; only the full-colour view, or recording, needs a slot per pixel
  /// (Each frame's shadows end with clear(), so nothing is shaded or recorded on entry.)
  size_t const size{static_cast<size_t>(frame_width) * frame_height};
  if(frame_width != width || covered.size() != size) {
    width = frame_width;
    covered.assign(size, 0);
  }
  by_strength = full_colour;
  fragments = recorded;
  if(!full_colour && !recorded) {
    slot = {};
  } else if(slot.size() != size) {
    slot.assign(size, 0);
  }
}
void shadow_mask::clear() {
  /// Only the rows and pixels shadows reached need clearing
  for(auto const &pixel : shaded) slot[pixel.index] = 0;
  shaded.clear();
  if(fragments) {
    for(auto const &fragment : *fragments) slot[static_cast<size_t>(fragment.y) * width + fragment.x] = 0;
  }
  fragments = nullptr;
  earlier.clear();
  clearness = {};
  if(first_row > last_row) return;
  std::fill(covered.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(first_row) * width),
            covered.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(last_row + 1) * width), uint8_t{0});
  first_row = std::numeric_limits<unsigned int>::max();
  last_row = 0;
}
void shadow_mask::cover(size_t const index, unsigned int const coverage, double const reciprocal_depth) {
  /// A caster's polygons can cover a pixel more than once, with seams or fringes; the most any of them covers it decides,
  /// so faces that overlap once flattened don't add up into a hard edge
  if(coverage == 0) return;
  if(slot[index] == 0) {
    shaded.push_back({static_cast<uint32_t>(index), 0, static_cast<float>(reciprocal_depth)});
    slot[index] = static_cast<uint32_t>(shaded.size());
  }
  auto &pixel{shaded[slot[index] - 1]};
  pixel.strength = static_cast<uint16_t>(std::max(static_cast<unsigned int>(pixel.strength), veiled(index, (caster_strength * std::min(255u, coverage) + 127) / 255)));
}

shadow_fragment *shadow_mask::record(unsigned int const x, unsigned int const y, double const reciprocal_depth, unsigned int const coverage) {
  /// The pixel's fragments go on in the order recorded, each showing where it is no nearer than the views' depth: the
  /// first to show gives the pixel its veil or level, and in full colour the strongest to show its strength
  uint32_t const value{by_strength ? (caster_strength * std::min(255u, coverage) + 127) / 255 : coverage};
  if(by_strength ? coverage == 0 : value == 0) return nullptr;
  float const nearest{shadow_nearest(reciprocal_depth)};
  auto &last{slot[static_cast<size_t>(y) * width + x]};
  for(uint32_t at{last}; at != 0; at = earlier[at - 1]) {
    auto const &before{(*fragments)[at - 1]};
    if(before.nearest >= nearest && (!by_strength || (before.data & 0xffffu) >= value)) return nullptr;
  }
  fragments->push_back({static_cast<uint16_t>(x), static_cast<uint16_t>(y), nearest, value});
  earlier.push_back(last);
  last = static_cast<uint32_t>(fragments->size());
  return &fragments->back();
}

float shadow_nearest(double const reciprocal_depth) noexcept {
  /// depth_raster::shadow shows a shadow where reciprocal_depth * 1.0001 >= the buffer's single-precision depth
  double const limit{reciprocal_depth * 1.0001};
  auto nearest{static_cast<float>(limit)};
  if(static_cast<double>(nearest) > limit) nearest = std::nextafter(nearest, -std::numeric_limits<float>::infinity());
  return nearest;
}

bool casts_shadow(world::object_type const type) noexcept {
  /// Aircraft, ground vehicles and people on foot, the player among them
  using enum world::object_type;
  return type == aircraft || type == ground_vehicle || type == rescue_van || type == ground_crew;
}

bool casts_static_shadow(world::object_type const type, bool const slalom) noexcept {
  /// Buildings and other structures that stay where they stand: the tower and its doorway, the radar, the generator orbs,
  /// the mindbender, the AAA, mortar and saucer sites, fuel dumps, the platform, survey markers and raised runways. Objects
  /// drawn only in lines (the KLA and vehicle sites, the fences, the outlined small-step forcefield and slalom's Tet
  /// markers) are left out, as lines cast no shadow.
  /// Slalom reuses three types: the saucer sites are its flying traffic, drawn as aircraft, which casts nothing here, while
  /// the saucer and the shell are its barn and trees, which stand still and cast. Portals, rings floating in the air to fly
  /// through, and the forcefield walls do not. A generator orb's wreck casts while it falls to rest, as the orb did, and
  /// the burning wreck that a destroyed fuel dump, aircraft, radar dish or tower leaves where it fell casts like a fuel dump.
  using enum world::object_type;
  switch(type) {
  case saucer_site:
    return !slalom;
  case saucer:
  case shell:
    return slalom;
  case generator_orb:
  case destroyed_generator_orb:
  case mindbender:
  case radar_dish:
  case radar_base:
  case control_tower:
  case tower_doorway:
  case runway_piece:
  case runway_end:
  case runway_end_1:
  case aaa_site:
  case fuel_dump:
  case mortar:
  case destroyed_fuel_dump:
  case survey_marker:
  case filled_small_step_forcefield:
    return true;
  default:
    return false;
  }
}

double static_shadow_reach(double const distance) noexcept {
  /// Full strength near the eye, fading linearly to nothing at the static reach
  if(!(distance < ground_shadow::static_reach)) return 0.0;
  if(distance <= ground_shadow::static_full_reach) return 1.0;
  return (ground_shadow::static_reach - distance) / (ground_shadow::static_reach - ground_shadow::static_full_reach);
}

bool rests_on(std::span<vec3<double> const> const points, double const surface, double const tolerance) noexcept {
  /// Whether every point lies within tolerance of the surface's height, so that a face through them lies on it
  return std::ranges::all_of(points, [&](vec3<double> const &point){return std::abs(point.z - surface) <= tolerance;});
}

std::optional<vec3<double>> shadow_direction(world::sky_parameters const &sky, bool const dark_sky) noexcept {
  /// Sunlight's unit direction of travel; none at night or with the sun too low
  if(dark_sky) return std::nullopt;
  // The sun billboard sits at (0, -sin a, cos a) from the observer, a measured from the zenith.
  double const angle{sky.sun_angle * std::numbers::pi / 32768.0};
  vec3<double> const direction{0.0, std::sin(angle), -std::cos(angle)};
  if(-direction.z < std::sin(ground_shadow::minimum_sun_elevation * std::numbers::pi / 180.0)) return std::nullopt;
  return std::optional{direction};
}

vec3<double> flatten(vec3<double> const &point, vec3<double> const &direction, double const surface) noexcept {
  /// Moves a point along the sunlight until it reaches the surface's height; direction.z must be negative
  return point - direction * ((point.z - surface) / direction.z);
}

double shadow_strength(double const height) noexcept {
  /// Full strength low down, fading linearly to nothing at the fade height
  if(!(height < ground_shadow::fade_height)) return 0.0;
  if(height <= ground_shadow::full_height) return 1.0;
  return (ground_shadow::fade_height - height) / (ground_shadow::fade_height - ground_shadow::full_height);
}

unsigned int shadow_coverage(double const strength) noexcept {
  /// A shadow's strength in steps of ground_shadow::full_coverage
  if(!(strength > 0.0)) return 0;
  return static_cast<unsigned int>(std::lround(std::min(strength, 1.0) * ground_shadow::full_coverage));
}

std::vector<shadow_step> long_shadow_steps(double const strength, vec3<double> const &direction) {
  /// A static shadow of `strength` fades from full strength at the long full reach to nothing at the long reach, in the
  /// steps of shadow_coverage; a part of its caster h metres up casts h / tan(elevation) metres along the ground
  std::vector<shadow_step> result;
  unsigned int const coverage{shadow_coverage(strength)};
  // With the sun overhead every part casts beneath itself, at full strength.
  double const rise{-direction.z / std::hypot(direction.x, direction.y)};
  for(unsigned int step{coverage}; step != 0; --step) {
    // Where the faded strength rounds below this step.
    double const kept{std::min(1.0, (step - 0.5) / (ground_shadow::full_coverage * strength))};
    double const distance{ground_shadow::long_reach - (ground_shadow::long_reach - ground_shadow::long_full_reach) * kept};
    result.push_back({step, distance * rise});
  }
  return result;
}

unsigned int shadow_level(unsigned int const coverage) noexcept {
  /// A shadow's level in sixteen colours, out of ground_shadow::levels, from its coverage
  return (std::min(coverage, ground_shadow::full_coverage) * ground_shadow::levels + ground_shadow::full_coverage / 2) / ground_shadow::full_coverage;
}

render::rgba_pixel shaded_colour(render::rgba_pixel const colour, unsigned int const strength, render::rgba_pixel const shade,
                                 render::rgba_pixel const black) noexcept {
  /// A shown colour under a shadow of `strength` out of 256, in every renderer: towards black as the palette's effects
  /// show it, so that a full shadow keeps ground_shadow::kept_light of its light, or, when it is nearly that black,
  /// halfway from black to `shade`, which also keeps black's shadows when the palette's cycling shows it bright
  auto brightness{[](render::rgba_pixel const &c){return 299 * c.red + 587 * c.green + 114 * c.blue;}};
  auto apart{[&](render::rgba_pixel const &a, render::rgba_pixel const &b){return std::abs(brightness(a) - brightness(b));}};
  auto blend{[](render::rgba_pixel const &from, render::rgba_pixel const &to, unsigned int const weight){
    auto channel{[weight](uint8_t const a, uint8_t const b){return static_cast<uint8_t>((a * (256u - weight) + b * weight + 128u) >> 8);}};
    return render::rgba_pixel{channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue), from.alpha};
  }};
  auto const lowest{blend(black, shade, 128)};
  return blend(colour, 2 * apart(colour, black) < apart(lowest, black) ? lowest : black, std::min(strength, 256u) * (256 - ground_shadow::kept_light) / 256);
}

std::vector<vec3<double>> disc_shadow(vec3<double> const &centre, double const radius, vec3<double> const &direction) {
  /// A ball's shadow: an octagonal ellipse around centre, in its horizontal plane, drawn out along the sunlight
  double const across{std::hypot(direction.x, direction.y)};
  vec3<double> const along{across > 1e-9 ? vec3<double>{direction.x / across, direction.y / across, 0.0} : vec3<double>{1.0, 0.0, 0.0}};
  vec3<double> const side{-along.y, along.x, 0.0};
  double const stretch{radius / -direction.z};
  std::vector<vec3<double>> result;
  for(unsigned int n{0}; n != 8; ++n) {
    double const angle{n * std::numbers::pi / 4.0};
    result.push_back(centre + along * (std::cos(angle) * stretch) + side * (std::sin(angle) * radius));
  }
  return result;
}

std::vector<vec3<double>> disc_outline(vec3<double> const &centre, double const radius, vec3<double> const &direction) {
  /// A ball's outline as the sunlight meets it: the octagon around centre square to the sunlight, which flattens to
  /// disc_shadow's ellipse
  double const across{std::hypot(direction.x, direction.y)};
  vec3<double> const along{across > 1e-9 ? vec3<double>{direction.x / across, direction.y / across, 0.0} : vec3<double>{1.0, 0.0, 0.0}};
  vec3<double> const side{-along.y, along.x, 0.0};
  // Square to the sunlight in its vertical plane, rising towards the far end of the shadow.
  vec3<double> const up{along * -direction.z + vec3<double>{0.0, 0.0, across}};
  std::vector<vec3<double>> result;
  for(unsigned int n{0}; n != 8; ++n) {
    double const angle{n * std::numbers::pi / 4.0};
    result.push_back(centre + up * (std::cos(angle) * radius) + side * (std::sin(angle) * radius));
  }
  return result;
}

std::vector<vec3<double>> clip_above(std::span<vec3<double> const> const polygon, double const surface) {
  /// The part of a polygon at or above the surface's height
  std::vector<vec3<double>> result;
  for(size_t n{0}; n != polygon.size(); ++n) {
    auto const &a{polygon[n]};
    auto const &b{polygon[(n + 1) % polygon.size()]};
    double const da{a.z - surface};
    double const db{b.z - surface};
    if(da >= 0) result.push_back(a);
    if((da >= 0) != (db >= 0)) result.push_back(a + (b - a) * (da / (da - db)));
  }
  return result;
}

std::vector<vec3<double>> clip_below(std::span<vec3<double> const> const polygon, double const height) {
  /// The part of a polygon at or below the height
  std::vector<vec3<double>> result;
  for(size_t n{0}; n != polygon.size(); ++n) {
    auto const &a{polygon[n]};
    auto const &b{polygon[(n + 1) % polygon.size()]};
    double const da{height - a.z};
    double const db{height - b.z};
    if(da >= 0) result.push_back(a);
    if((da >= 0) != (db >= 0)) result.push_back(a + (b - a) * (da / (da - db)));
  }
  return result;
}

std::vector<vec3<double>> clip_to_rectangle(std::span<vec3<double> const> const polygon, double const x_min, double const x_max,
                                            double const y_min, double const y_max) {
  /// Sutherland-Hodgman against a horizontal rectangle; heights interpolate along each cut edge
  std::vector<vec3<double>> result{polygon.begin(), polygon.end()};
  for(unsigned int edge{0}; edge != 4 && !result.empty(); ++edge) {
    auto inside{[&](vec3<double> const &point){
      switch(edge) {
      case 0:
        return point.x - x_min;
      case 1:
        return x_max - point.x;
      case 2:
        return point.y - y_min;
      default:
        return y_max - point.y;
      }
    }};
    std::vector<vec3<double>> next;
    for(size_t n{0}; n != result.size(); ++n) {
      auto const &a{result[n]};
      auto const &b{result[(n + 1) % result.size()]};
      double const da{inside(a)};
      double const db{inside(b)};
      if(da >= 0) next.push_back(a);
      if((da >= 0) != (db >= 0)) next.push_back(a + (b - a) * (da / (da - db)));
    }
    result = std::move(next);
  }
  return result;
}

} // namespace corncob::graphics
