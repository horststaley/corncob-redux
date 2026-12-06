#include "ground_shadow.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace corncob::graphics {

void shadow_mask::resize(unsigned int const frame_width, unsigned int const frame_height, bool const full_colour) {
  /// A new frame size starts with nothing shaded; only the full-colour view needs coverage per pixel
  size_t const size{static_cast<size_t>(frame_width) * frame_height};
  if(frame_width != width || covered.size() != size) {
    width = frame_width;
    covered.assign(size, 0);
    first_row = std::numeric_limits<unsigned int>::max();
    last_row = 0;
    caster.clear();
    slot.clear();
    caster_pixels.clear();
    shaded.clear();
  }
  if(!full_colour) {
    caster = {};
    slot = {};
    caster_pixels.clear();
    shaded.clear();
  } else if(caster.size() != size) {
    caster.assign(size, 0);
    slot.assign(size, 0);
  }
}
void shadow_mask::clear() {
  /// Only the rows and pixels shadows reached need clearing
  for(auto const &pixel : shaded) slot[pixel.index] = 0;
  shaded.clear();
  if(first_row > last_row) return;
  std::fill(covered.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(first_row) * width),
            covered.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(last_row + 1) * width), uint8_t{0});
  first_row = std::numeric_limits<unsigned int>::max();
  last_row = 0;
}
void shadow_mask::cover(size_t const index, unsigned int const coverage, double const reciprocal_depth) {
  if(coverage == 0) return;
  auto &cell{caster[index]};
  if(cell == 0) caster_pixels.push_back(static_cast<uint32_t>(index));
  cell = static_cast<uint8_t>(std::min(255u, cell + coverage));
  if(slot[index] == 0) {
    shaded.push_back({static_cast<uint32_t>(index), 0, static_cast<float>(reciprocal_depth)});
    slot[index] = static_cast<uint32_t>(shaded.size());
  }
}
void shadow_mask::finish_caster(unsigned int const strength) {
  for(auto const index : caster_pixels) {
    auto &pixel{shaded[slot[index] - 1]};
    pixel.strength = static_cast<uint16_t>(std::max<unsigned int>(pixel.strength, (strength * caster[index] + 127) / 255));
    caster[index] = 0;
  }
  caster_pixels.clear();
}

bool casts_shadow(world::object_type const type) noexcept {
  /// Aircraft, ground vehicles and people on foot, the player among them
  using enum world::object_type;
  return type == aircraft || type == ground_vehicle || type == rescue_van || type == ground_crew;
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
  /// Shaded cells of each 4x4 ordered-dither block
  if(!(strength > 0.0)) return 0;
  return static_cast<unsigned int>(std::lround(std::min(strength, 1.0) * ground_shadow::full_coverage));
}

std::array<colour_index, 16> shadow_shades(std::array<render::rgba_pixel, 16> const &palette, bool const monochrome) noexcept {
  /// Colours brighter than the shade darken to it, and the rest to black; black, with nothing darker, takes the shade
  std::array<colour_index, 16> result{};
  if(monochrome) return result;
  auto luminance{[](render::rgba_pixel const &colour){
    return 299 * colour.red + 587 * colour.green + 114 * colour.blue;
  }};
  int const shade{luminance(palette[ground_shadow::shade])};
  for(unsigned int i{0}; i != palette.size(); ++i) {
    result[i] = luminance(palette[i]) > shade || i == 0 ? ground_shadow::shade : colour_index{0};
  }
  return result;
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
