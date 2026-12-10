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

// GEN-73's prototype directions, which only the capture tool chooses: the game draws `current`.
// flat: today's silhouettes in a solid darker shade of each colour they fall on, alike in sixteen colours and full colour.
// footprint: a blob straight beneath each aircraft, vehicle and person, and a short footprint beside each building.
// light: today's silhouettes in a lighter shade, buildings' half as long, aircraft's fading out lower down.
enum class shadow_style : uint8_t {
  current,
  flat,
  footprint,
  light,
};

// Optional presentation-only ground shadows: models flattened onto the surface below along the sunlight.
struct ground_shadow {
  static double constexpr minimum_sun_elevation{5.0};                          // Degrees; a lower sun casts no shadows.
  static double constexpr full_height{30.0};                                   // Metres above the surface at full strength.
  static double constexpr fade_height{150.0};                                  // Metres above the surface where shadows vanish.
  static unsigned int constexpr full_coverage{16};                             // Shaded cells of each 4x4 dither block.
  static colour_index constexpr shade{8};
  // Black, with nothing darker, takes the shade on a quarter as many cells, so that shadows show faintly on black runways
  // rather than as a grey patch lighter than the runway: the owner's choice.
  static unsigned int constexpr black_share{4};
  // Buildings and other static objects: their shadows fade out with distance from the eye, horizontally, and their faces
  // lying on the surface they stand on, such as markings and runways, cast nothing.
  static double constexpr static_full_reach{8000.0};                           // Metres to full strength.
  static double constexpr static_reach{12000.0};                               // Metres where they vanish.
  static double constexpr resting_height{0.25};                                // Metres above the surface that a face lies on it within.
};

// One shading pass per frame: each pixel darkens at most once, however many shadow polygons cover it. The indexed frame
// shades a pixel when a shadow first dithers it. In full colour a caster covers a pixel as much as the most any of its
// polygons does, a smooth edge's fringe included: its polygons' shared edges leave no seam, and faces that overlap once
// flattened don't add their fringes up into a hard edge. Then the strongest shadow on a pixel darkens it, once, when the
// frame's shadows are done.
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
  unsigned int caster_strength{0};                                             // The current caster's, out of 256.
  std::vector<uint32_t> slot;                                                  // One past each pixel's place in `shaded`, or none.
  std::vector<shaded_pixel> shaded;
  std::span<uint8_t const> clearness;                                          // How much of each pixel shows through the clouds over it, out of 255; none for no clouds.

public:
  shadow_style style{shadow_style::current};
  void resize(unsigned int frame_width, unsigned int frame_height, bool full_colour);
  void clear();
  // The caster whose polygons are drawn next shades by `strength`, out of 256, where it covers a pixel fully.
  void begin_caster(unsigned int const strength) noexcept {caster_strength = strength;}
  // The current caster covers a pixel by `coverage` out of 255, in full colour: the pixel takes the caster's strength in that
  // proportion, where no stronger shadow covers it.
  void cover(size_t index, unsigned int coverage, double reciprocal_depth);
  // The pixels shadows cover in full colour, with the strongest shadow on each.
  std::span<shaded_pixel const> shaded_pixels() const noexcept {return shaded;}
  // How much of each pixel shows through the clouds the GPU drew over it, out of 255, for this frame's shadows; empty for
  // none, as the CPU renderer's frames and frames without clouds have.
  void veil(std::span<uint8_t const> const value) noexcept {clearness = value;}
  // A shadow's amount on a pixel, its strength or its dither's cells, as much of it as shows through the pixel's clouds.
  unsigned int veiled(size_t const index, unsigned int const amount) const noexcept {
    return clearness.empty() ? amount : (amount * clearness[index] + 127) / 255;
  }
  // Whether the frame is drawn in full colour, where shadows darken by coverage rather than dither.
  bool full_colour() const noexcept {return !slot.empty();}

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
bool casts_static_shadow(world::object_type type, bool slalom) noexcept;
double static_shadow_reach(double distance) noexcept;
bool rests_on(std::span<vec3<double> const> points, double surface, double tolerance) noexcept;
std::vector<vec3<double>> clip_above(std::span<vec3<double> const> polygon, double surface);
std::optional<vec3<double>> shadow_direction(world::sky_parameters const &sky, bool dark_sky) noexcept;
vec3<double> flatten(vec3<double> const &point, vec3<double> const &direction, double surface) noexcept;
double shadow_strength(double height) noexcept;
unsigned int shadow_coverage(double strength) noexcept;
std::array<colour_index, 16> shadow_shades(std::array<render::rgba_pixel, 16> const &palette, bool monochrome) noexcept;
std::vector<vec3<double>> disc_shadow(vec3<double> const &centre, double radius, vec3<double> const &direction);
// The prototype's shades: how much of its light a surface keeps under a full shadow, out of 256, and a palette colour
// shaded by `level` out of 15 towards that, black lifting towards half of `lift` instead.
unsigned int kept_light(shadow_style style) noexcept;
render::rgba_pixel shaded_colour(render::rgba_pixel colour, unsigned int level, unsigned int kept, render::rgba_pixel lift) noexcept;
std::vector<vec3<double>> ellipse(vec3<double> const &centre, vec3<double> const &along, double length, double width);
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
