#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#include "graphics/raster.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

struct perspective_view;

using colour_table = std::array<render::rgba_pixel, 16>;
// Per-channel lookups that carry the frame's palette effects (a fade or colour cycling) over to any colour.
using channel_tables = std::array<std::array<uint8_t, 256>, 3>;

// How a theatre's air looks. The far distance and the foot of the sky fade to the horizon colour; the sky
// reaches the theatre's own colour part way up and deepens to the zenith colour overhead.
struct haze_profile {
  render::rgba_pixel horizon;
  render::rgba_pixel sky;
  render::rgba_pixel zenith;
  double distance;                                                             // Model units over which haze reaches 63%.
};

haze_profile theatre_haze(world::theatre const &theatre, colour_table const &palette);

// Sun lighting on polygon faces. A face's colour is scaled per channel by ambient + diffuse * (n . direction + 1) / 2,
// n being its unit normal turned towards the eye, so that faces turned away from the light keep shading by angle.
struct sun_light {
  vec3<double> direction{0, 0, 1};                                             // Unit vector towards the light, in camera space.
  std::array<double, 3> ambient{1, 1, 1};
  std::array<double, 3> diffuse{0, 0, 0};
  double brightest{2};                                                         // No face is scaled beyond this.
};

// The theatre's sun, or by night a dimmer moonlight, chosen so that level faces such as the ground keep their colour.
sun_light theatre_light(world::theatre const &theatre, colour_table const &palette, vec3<double> const &direction);
// How much a face with this unit normal, turned towards the eye, scales each channel of its colour, out of 256.
std::array<uint16_t, 3> face_light(sun_light const &light, vec3<double> const &normal) noexcept;

// How much light a glow adds around light sources: subtle by day, stronger at dusk and at night.
struct glow_profile {
  double strength;                                                             // The most a glow brightens a pixel, as a fraction of the way to white.
};

glow_profile theatre_glow(world::theatre const &theatre, colour_table const &palette);

// How colour_target::bloom spreads glow, which the GPU renderer spreads it by too: over cells about a pixel of the
// original display wide, a tight glow close to its source and a wide one around it, blurred by these radii in cells,
// the light multiplied by the gain before it saturates by a curve in steps of the square root of the light.
namespace glow_spread {
inline int constexpr tight_radius{2};
inline int constexpr wide_radius{8};
inline double constexpr tight_share{0.5};
inline double constexpr gain{6.0};
inline unsigned int constexpr curve_steps_per_root{1024};
// Whether its multiply-adds round once, fused, as they do where the processor fuses them fast, as on Apple silicon,
// rather than after the multiplication too: a GPU spreading glow must round as the processor's spreading does.
#if defined(__FP_FAST_FMAF) || defined(__ARM_FEATURE_FMA)
inline bool constexpr fused{true};
#else
inline bool constexpr fused{false};
#endif
inline float multiply_add(float const a, float const b, float const c) noexcept {
  if constexpr(fused) {
    return std::fma(a, b, c);
  } else {
    return a * b + c;
  }
}
// How far a glow of this profile brightens towards white, out of 256, at each step of that curve.
std::vector<float> levels(glow_profile const &profile);
} // namespace glow_spread

// Each output pixel's glow, one byte each, and the bounds of the pixels marked; kept from frame to frame, so that
// each frame clears only what the last one marked.
struct glow_sources {
  std::vector<uint8_t> strengths;
  unsigned int width{0};
  clip_rectangle marked{0, 0, 0, 0};
};

// levels[channel][level] is the effect's output for six-bit level `level`, expanded to eight bits as palettes are.
channel_tables interpolate_effects(std::array<std::array<uint8_t, 64>, 3> const &levels);
// Exact at palette colours, which are all expanded six-bit levels; colours between them interpolate.
template<typename effect_type> channel_tables palette_effect_tables(effect_type const &effect) {
  std::array<std::array<uint8_t, 64>, 3> levels{};
  for(unsigned int block{0}; block != 4; ++block) {
    colour_table colours{};
    for(unsigned int i{0}; i != colours.size(); ++i) {
      unsigned int const level{block * 16 + i};
      auto const value{static_cast<uint8_t>((level << 2) | (level >> 4))};
      colours[i] = {value, value, value};
    }
    effect(colours);
    for(unsigned int i{0}; i != colours.size(); ++i) {
      levels[0][block * 16 + i] = colours[i].red;
      levels[1][block * 16 + i] = colours[i].green;
      levels[2][block * 16 + i] = colours[i].blue;
    }
  }
  return interpolate_effects(levels);
}

// The modern look's full-colour 3D view, drawn straight into the output frame beside the indexed one.
// Each pixel is drawn in a colour, hazed by its distance when haze is on, then shown through the frame's palette effects.
class colour_target {
public:
  static unsigned int constexpr haze_steps{1024};
  static double constexpr haze_range{3.0};                                     // Haze lookups reach three haze distances, where it is whole.
  static unsigned int constexpr elevation_steps{4096};                         // Sky and ground colours by the sine of a ray's elevation, in steps of 1 / elevation_steps.
  static int constexpr interpolation_span{16};                                 // The sky's rays are measured exactly every interpolation_span pixels along a row.

  colour_target() = default;
  colour_target(render::framebuffer &output, colour_table const &palette, channel_tables const &effects, bool monochrome, haze_profile const &air,
                bool smooth_edges = false);

  // The colour of a palette index while drawing, before fades and cycling.
  render::rgba_pixel const &colour(uint8_t const index) const noexcept {return palette[index & 15u];}
  // What a renderer other than depth_raster draws the same view with: the palette effects' tables, the air, and haze's
  // weights out of 256 for each of haze_steps steps of distance, of which a model unit is haze_scale().
  channel_tables const &effect_tables() const noexcept {return effects;}
  haze_profile const &profile() const noexcept {return air;}
  double haze_scale() const noexcept {return steps_per_unit;}
  static std::span<uint16_t const, haze_steps> haze_weight_table() noexcept;
  // The levels that coverage blends in: each sRGB level in linear light, out of 65535, and each such linear level back.
  static std::span<uint16_t const, 256> linear_level_table() noexcept;
  static std::span<uint8_t const, 65536> srgb_level_table() noexcept;
  // Draw a pixel of the 3D world at a reciprocal view depth, as depth_raster measures it in `view`.
  void write(perspective_view const &view, int x, int y, render::rgba_pixel colour, double reciprocal_depth) noexcept;
  // Blend such a pixel over what the output already shows there, in linear light, by its coverage out of 256.
  void cover(perspective_view const &view, int x, int y, render::rgba_pixel colour, double reciprocal_depth, unsigned int coverage) noexcept;
  // Darken a drawn pixel of the 3D world, as a shadow of `strength` out of 256 on it does, less where haze, when it is
  // on, already veils it: a full shadow leaves the surface's darker shade, keeping ground_shadow::kept_light of its
  // light, as the indexed view's shades do. What is nearly black lifts halfway towards palette colour `floor` instead,
  // so that shadows still show on black runways.
  void darken(perspective_view const &view, int x, int y, double reciprocal_depth, unsigned int strength, uint8_t floor) noexcept;
  // A flat overlay such as a star or the gunsight: its palette colour, never hazed. It never glows, and hides any light
  // drawn there before it.
  void overlay(size_t const index, uint8_t const colour) noexcept {
    output->pixels[index] = shown[colour & 15u];
    if(sources) sources->strengths[index] = 0;
  }
  // A pixel of a view drawn in the palette's colours, shaded by a shadow of `level`, as the indexed frame shows it, the
  // ground texture's variation kept. Where clouds over it let only `clear` out of 255 of it show, only that share of the
  // pixel changes, and the clouds stay.
  void overlay_shaded(size_t index, uint8_t colour, unsigned int level, unsigned int clear) noexcept;
  // What darken and overlay_shaded shade by, for a renderer that shades the frame elsewhere: haze's weight out of 256 on
  // a pixel at a reciprocal depth, as darken veils it; for each such weight, the colours darken shades towards; and each
  // palette colour as shown, and black as shown after them, then each colour shaded at each level, 16 to a level.
  unsigned int shadow_haze(perspective_view const &view, int x, int y, double reciprocal_depth) const noexcept;
  void shadow_tones(uint8_t floor, std::span<render::rgba_pixel, 257> floors, std::span<render::rgba_pixel, 257> blacks) const noexcept;
  void shaded_palette(std::span<render::rgba_pixel, 17> colours, std::span<render::rgba_pixel, 256> shaded) const noexcept;
  // Light the pixels written next as a face with this unit normal, in camera space, turned towards the eye.
  void light_face(vec3<double> const &normal) noexcept;
  void unlit_face() noexcept {face = {256, 256, 256};}
  // The sky and ground colours that sky_and_ground() draws from, seen from this altitude: hazed, or without haze the
  // indexed view's flat sky and ground; shown through the palette's effects, or else as they are before them.
  std::vector<render::rgba_pixel> sky_colours(double altitude, render::rgba_pixel ground, bool shown = true) const;
  // Fill a view with the sky gradient above the horizon and the hazed ground below it, as the indexed horizon divides them;
  // without haze, with the indexed view's flat sky and ground.
  void sky_and_ground(perspective_view const &view, maths::rotation const &rotation, std::span<render::rgba_pixel const> colours);
  // Where sky_and_ground() splits a view's row y at the horizon: the first column of the row's second part, which is the
  // view's right edge when the horizon misses the row, and whether its first part is sky.
  struct horizon_split {
    int boundary;
    bool sky_first;
  };
  static horizon_split split_row(perspective_view const &view, maths::rotation const &rotation, int y) noexcept;
  // Glow: record which pixels are light sources in `sources`, one byte each, then spread their light over each view.
  void record_glow(glow_sources &sources);
  void bloom(perspective_view const &view, glow_profile const &profile);
  // While this copy draws a band of rows beside others on other threads, keep the bounds of the sources it marks in
  // `band` rather than with the frame's; add_glow_marks() adds them back once every band is drawn.
  void mark_glow_in(clip_rectangle &band) noexcept;
  void add_glow_marks(clip_rectangle const &band) noexcept;

  bool haze{true};                                                             // Distance haze and the sky gradient, when haze is on.
  bool hazed{true};                                                            // False while drawing what haze must not touch, such as the sun.
  std::optional<sun_light> light;                                              // Sun lighting, when it is on.
  bool smooth_edges{false};                                                    // Blend a coverage fringe around polygon, line and disc edges.
  uint8_t glow{0};                                                             // How strongly the pixels written next glow, out of 255, while recording.

private:
  render::framebuffer *output{nullptr};
  colour_table palette{};
  colour_table shown{};
  channel_tables effects{};
  bool monochrome{false};
  haze_profile air{};
  double steps_per_unit{0};
  std::array<uint16_t, 3> face{256, 256, 256};                                // The lit face's per-channel scale, out of 256.
  glow_sources *sources{nullptr};                                              // Each output pixel's glow, while recording.
  clip_rectangle *marks{nullptr};                                              // The bounds of the sources marked, the frame's own or a band's.

  render::rgba_pixel show(render::rgba_pixel colour) const noexcept;
  unsigned int haze_weight(double distance) const noexcept;
  render::rgba_pixel shade(perspective_view const &view, int x, int y, render::rgba_pixel colour, double reciprocal_depth) const noexcept;
  unsigned int haze_at(perspective_view const &view, int x, int y, double reciprocal_depth) const noexcept;
  void mark_glow(perspective_view const &view, int x, int y, double reciprocal_depth, unsigned int coverage = 256) noexcept;
};

} // namespace corncob::graphics
