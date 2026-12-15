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
#include "graphics/world_backend.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

// Optional presentation-only ground shadows: models flattened onto the surface below along the sunlight.
struct ground_shadow {
  static double constexpr minimum_sun_elevation{5.0};                          // Degrees; a lower sun casts no shadows.
  static double constexpr full_height{30.0};                                   // Metres above the surface at full strength.
  static double constexpr fade_height{150.0};                                  // Metres above the surface where shadows vanish.
  static unsigned int constexpr full_coverage{16};                             // Steps of strength, and shaded cells of each 4x4 dither block in monochrome.
  // A full shadow is a darker shade of the colour it falls on, keeping this much of its light out of 256, in sixteen
  // colours as in full colour. What is nearly black, with no darker shade, lifts halfway towards palette colour `shade`
  // instead, so that shadows show faintly on black runways.
  static unsigned int constexpr kept_light{150};
  static colour_index constexpr shade{8};
  // In sixteen colours a shadow's level, out of `levels`, rides in an indexed pixel's high four bits until the frame is
  // shown, which shows the pixel's colour shaded by it.
  static unsigned int constexpr levels{15};
  // Buildings and other static objects: their shadows fade out with distance from the eye, horizontally, and their faces
  // lying on the surface they stand on, such as markings and runways, cast nothing.
  static double constexpr static_full_reach{8000.0};                           // Metres to full strength.
  static double constexpr static_reach{12000.0};                               // Metres where they vanish.
  static double constexpr resting_height{0.25};                                // Metres above the surface that a face lies on it within.
  // While the GPU draws, a static object's shadow also fades out along the ground with its distance from the part of the
  // object that casts it, so that under a low sun a tall tower's shadow ends rather than running to the horizon.
  static double constexpr long_full_reach{400.0};                              // Metres to full strength.
  static double constexpr long_reach{800.0};                                   // Metres where it vanishes.
};

// A step of a static shadow's fade along the ground: its coverage, in steps of ground_shadow::full_coverage, cast by the
// part of its caster up to `top` metres above the surface it lands on, from the step before's top, or the surface.
struct shadow_step {
  unsigned int coverage;
  double top;
};

// One shading pass per frame: each pixel darkens at most once, however many shadow polygons cover it. The indexed frame
// shades a pixel when a shadow first covers it, the strongest first. In full colour a caster covers a pixel as much as the most any of its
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
  bool by_strength{false};                                                     // Full colour's shading, rather than the palette's.
  // While recording, the fragments recorded for the backend to shade the frame by, and for each one the one recorded
  // before it on its pixel, one past its place, or none; the last on each pixel is in `slot`.
  std::vector<shadow_fragment> *fragments{nullptr};
  std::vector<uint32_t> earlier;
  unsigned int first_row{std::numeric_limits<unsigned int>::max()};  // Rows shaded since the last clear; none while first > last.
  unsigned int last_row{0};
  // Full colour only.
  unsigned int caster_strength{0};                                             // The current caster's, out of 256.
  std::vector<uint32_t> slot;                                                  // One past each pixel's place in `shaded`, or none.
  std::vector<shaded_pixel> shaded;
  std::span<uint8_t const> clearness;                                          // How much of each pixel shows through the clouds over it, out of 255; none for no clouds.

public:
  // While recording, shadows record each pixel they would shade into `recorded`, for a backend that tests them against
  // its views' depth itself, rather than testing them against the depth buffer and shading here; nothing is shaded.
  void resize(unsigned int frame_width, unsigned int frame_height, bool full_colour, std::vector<shadow_fragment> *recorded = nullptr);
  void clear();
  bool recording() const noexcept {return fragments != nullptr;}
  // Records a pixel that a shadow at `reciprocal_depth` would shade, wherever nothing nearer hides it: in full colour by
  // `coverage` out of 255 of the current caster's strength, in the palette's colours at `coverage` as its level. Leaves
  // out a pixel that could never change the frame: one that a pixel recorded before it, no nearer and no weaker, shows
  // wherever it would show. Returns the fragment recorded, or none.
  shadow_fragment *record(unsigned int x, unsigned int y, double reciprocal_depth, unsigned int coverage);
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
  // How much of a pixel shows through the clouds over it, out of 255: all of it where there are none.
  unsigned int clear(size_t const index) const noexcept {return clearness.empty() ? 255u : clearness[index];}
  // Whether the frame is drawn in full colour, where shadows darken by coverage, a smooth edge's fringe included.
  bool full_colour() const noexcept {return by_strength;}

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
std::vector<vec3<double>> clip_below(std::span<vec3<double> const> polygon, double height);
std::optional<vec3<double>> shadow_direction(world::sky_parameters const &sky, bool dark_sky) noexcept;
vec3<double> flatten(vec3<double> const &point, vec3<double> const &direction, double surface) noexcept;
double shadow_strength(double height) noexcept;
unsigned int shadow_coverage(double strength) noexcept;
std::vector<shadow_step> long_shadow_steps(double strength, vec3<double> const &direction);
unsigned int shadow_level(unsigned int coverage) noexcept;
render::rgba_pixel shaded_colour(render::rgba_pixel colour, unsigned int strength, render::rgba_pixel shade, render::rgba_pixel black) noexcept;
std::vector<vec3<double>> disc_shadow(vec3<double> const &centre, double radius, vec3<double> const &direction);
std::vector<vec3<double>> disc_outline(vec3<double> const &centre, double radius, vec3<double> const &direction);
std::vector<vec3<double>> clip_to_rectangle(std::span<vec3<double> const> polygon, double x_min, double x_max, double y_min, double y_max);

inline unsigned int level_strength(unsigned int const level) noexcept {
  /// A shadow's strength out of 256 at `level`
  return std::min(level, ground_shadow::levels) * 256 / ground_shadow::levels;
}

inline colour_index shadowed_index(unsigned int const colour, unsigned int const level) noexcept {
  /// An indexed pixel of palette colour `colour` under a shadow of `level`, until the frame is shown
  return static_cast<colour_index>((colour & 15u) | (std::min(level, ground_shadow::levels) << 4));
}

// The depth at most which a shadow at this reciprocal depth shows, in the depth buffer's single precision: the largest
// that passes depth_raster::shadow's test.
float shadow_nearest(double reciprocal_depth) noexcept;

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
