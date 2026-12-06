#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>
#include "vectorstorm/vector/vector3.h"
#include "graphics/raster.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

// Optional presentation-only ground shadows: models flattened onto the surface below along the sunlight.
struct ground_shadow {
  static double constexpr minimum_sun_elevation{5.0};                          // Degrees; a lower sun casts no shadows.
  static double constexpr full_height{30.0};                                   // Metres above the surface at full strength.
  static double constexpr fade_height{150.0};                                  // Metres above the surface where shadows vanish.
  static unsigned int constexpr full_coverage{16};                             // Shaded cells of each 4x4 dither block.
  static colour_index constexpr shade{8};
};

// One shading pass per frame: each pixel darkens at most once, however many shadow polygons cover it. The indexed frame
// shades a pixel when a shadow first dithers it. In full colour each caster's coverage of a pixel adds up, a smooth
// edge's fringe included, so that its polygons' shared edges leave no seam; then the strongest shadow on a pixel darkens
// it, once, when the frame's shadows are done.
class shadow_mask {
public:
  struct shaded_pixel {
    uint32_t index;
    uint16_t strength;                                                         // Out of 256.
    float reciprocal_depth;                                                    // The shadow's, where it first covered the pixel.
  };

private:
  std::vector<uint8_t> covered;
  unsigned int width{0};
  unsigned int first_row{std::numeric_limits<unsigned int>::max()};  // Rows shaded since the last clear; none while first > last.
  unsigned int last_row{0};
  // Full colour only.
  std::vector<uint8_t> caster;                                                 // The current caster's coverage, out of 255.
  std::vector<uint32_t> caster_pixels;
  std::vector<uint32_t> slot;                                                  // One past each pixel's place in `shaded`, or none.
  std::vector<shaded_pixel> shaded;

public:
  void resize(unsigned int frame_width, unsigned int frame_height, bool full_colour);
  void clear();
  // The current caster covers a pixel by `coverage` out of 255, in full colour.
  void cover(size_t index, unsigned int coverage, double reciprocal_depth);
  // The current caster's polygons are drawn: it shades what it covered by its strength, out of 256, where no stronger shadow does.
  void finish_caster(unsigned int strength);
  // The pixels shadows cover in full colour, with the strongest shadow on each.
  std::span<shaded_pixel const> shaded_pixels() const noexcept {return shaded;}

  bool claim(unsigned int const x, unsigned int const y) {
    /// True the first time a pixel is shaded since the last clear
    auto &cell{covered[static_cast<size_t>(y) * width + x]};
    if(cell != 0) return false;
    cell = 1;
    first_row = std::min(first_row, y);
    last_row = std::max(last_row, y);
    return true;
  }
};

bool casts_shadow(world::object_type type) noexcept;
std::optional<vec3<double>> shadow_direction(world::sky_parameters const &sky, bool dark_sky) noexcept;
vec3<double> flatten(vec3<double> const &point, vec3<double> const &direction, double surface) noexcept;
double shadow_strength(double height) noexcept;
unsigned int shadow_coverage(double strength) noexcept;
std::array<colour_index, 16> shadow_shades(std::array<render::rgba_pixel, 16> const &palette, bool monochrome) noexcept;
std::vector<vec3<double>> disc_shadow(vec3<double> const &centre, double radius, vec3<double> const &direction);
std::vector<vec3<double>> clip_to_rectangle(std::span<vec3<double> const> polygon, double x_min, double x_max, double y_min, double y_max);

inline bool shadow_dithered(unsigned int const x, unsigned int const y, unsigned int const coverage) noexcept {
  /// A 4x4 Bayer matrix: coverage n shades exactly n pixels of every aligned block
  static std::array<std::array<uint8_t, 4>, 4> constexpr thresholds{{
    {0, 8, 2, 10},
    {12, 4, 14, 6},
    {3, 11, 1, 9},
    {15, 7, 13, 5},
  }};
  return thresholds[y & 3u][x & 3u] < coverage;
}

} // namespace corncob::graphics
