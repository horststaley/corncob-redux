#include "full_colour.h"
#include "graphics/ground_shadow.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>
#include "graphics/depth_raster.h"

namespace corncob::graphics {

namespace {

double constexpr pi{3.141592653589793};
// Model units are half world centimetres.
double constexpr model_units_per_km{50'000};
// Glow spreads over cells about a pixel of the original display wide: a tight glow close to its source and a wide
// one around it, blurred by these radii in cells. Light from sources is multiplied by the gain before it saturates.
int constexpr glow_tight_radius{glow_spread::tight_radius};
int constexpr glow_wide_radius{glow_spread::wide_radius};
double constexpr glow_tight_share{glow_spread::tight_share};
static_assert(glow_tight_share == 0.5, "bloom's amount rounds as the GPU's only while both shares are exact halves");
double constexpr glow_gain{glow_spread::gain};
// How much of the way to its strength a glow reaches, 1 - exp(-light), encoded as pixels are, by steps of the square
// root of light, which are finest close to no light, where the encoded glow grows fastest.
unsigned int constexpr glow_curve_steps_per_root{glow_spread::curve_steps_per_root};
std::array<double, 4 * glow_curve_steps_per_root + 1> const glow_curve{[]{
  std::array<double, 4 * glow_curve_steps_per_root + 1> result{};
  for(unsigned int i{0}; i != result.size(); ++i) {
    double const root{static_cast<double>(i) / glow_curve_steps_per_root};
    double const amount{static_cast<float>(1.0 - std::exp(-root * root))};
    result[i] = amount <= 0.0031308 ? amount * 12.92 : 1.055 * std::pow(amount, 1 / 2.4) - 0.055;
  }
  return result;
}()};

// The first source at or after x and before end, or end if there is none.
int next_source(uint8_t const *const strengths, int x, int const end) noexcept {
  while(x < end) {
    // Most pixels are no source: pass over them eight at a time.
    if(uint64_t eight{0}; x + 8 <= end && (std::memcpy(&eight, strengths + x, sizeof eight), eight == 0)) {
      x += 8;
    } else if(strengths[x] == 0) {
      ++x;
    } else {
      return x;
    }
  }
  return end;
}
// The sky reaches the theatre's colour this far up, as the sine of its elevation.
double constexpr sky_elevation{0.5};

// How a ray's height above the horizon changes from column to column of a view, in sky_and_ground's units.
double horizon_slope(perspective_view const &view, maths::rotation const &rotation) noexcept {
  return -rotation.rows[1].z * view.focal_y;
}

// The height above the horizon of the ray through a view's row y at its first column, as scene_renderer::background
// computes it, so that both split the row at the same pixel.
double row_height(perspective_view const &view, maths::rotation const &rotation, int const y, double const horizontal) noexcept {
  double const direction{view.rear ? -1.0 : 1.0};
  return rotation.rows[0].z * view.focal_x * view.focal_y * direction
    - rotation.rows[2].z * (y - view.centre_y) * view.focal_x
    + horizontal * (view.bounds.left - view.centre_x);
}

colour_target::horizon_split split_at(perspective_view const &view, double const horizontal, double const left_height) noexcept {
  if(horizontal == 0) return {view.bounds.right, left_height >= 0};
  double const crossing{view.bounds.left - left_height / horizontal};
  int const boundary{static_cast<int>(std::clamp(horizontal > 0 ? std::ceil(crossing) : std::floor(crossing) + 1.0, static_cast<double>(view.bounds.left), static_cast<double>(view.bounds.right)))};
  return {boundary, horizontal < 0};
}

render::rgba_pixel mix(render::rgba_pixel const &from, render::rgba_pixel const &to, double const amount) {
  auto channel{[amount](uint8_t const a, uint8_t const b){
    return static_cast<uint8_t>(std::lround(a + (b - a) * std::clamp(amount, 0.0, 1.0)));
  }};
  return {channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue)};
}
render::rgba_pixel blend(render::rgba_pixel const &from, render::rgba_pixel const &to, unsigned int const weight) {
  auto channel{[weight](uint8_t const a, uint8_t const b){
    return static_cast<uint8_t>((a * (256u - weight) + b * weight + 128u) >> 8);
  }};
  return {channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue)};
}
// Haze blend weights out of 256 for each step of distance, in haze distances. Haze grows with the square of
// distance, so that the near scene stays clear and haze gathers towards the horizon.
std::array<uint16_t, colour_target::haze_steps> const haze_weights{[]{
  std::array<uint16_t, colour_target::haze_steps> result{};
  for(unsigned int i{0}; i != result.size(); ++i) {
    double const distance{(i + 0.5) * colour_target::haze_range / result.size()};
    result[i] = static_cast<uint16_t>(std::lround((1.0 - std::exp(-distance * distance)) * 256));
  }
  return result;
}()};

// sRGB levels in linear light, out of 65535, and back.
std::array<uint16_t, 256> const linear_levels{[]{
  std::array<uint16_t, 256> result{};
  for(unsigned int i{0}; i != result.size(); ++i) {
    double const value{i / 255.0};
    result[i] = static_cast<uint16_t>(std::lround((value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4)) * 65535));
  }
  return result;
}()};
std::array<uint8_t, 65536> const srgb_levels{[]{
  std::array<uint8_t, 65536> result{};
  for(unsigned int i{0}; i != result.size(); ++i) {
    double const value{i / 65535.0};
    result[i] = static_cast<uint8_t>(std::lround((value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1 / 2.4) - 0.055) * 255));
  }
  return result;
}()};
render::rgba_pixel blend_linear(render::rgba_pixel const &from, render::rgba_pixel const &to, unsigned int const weight) {
  /// Exact at either end, so that full coverage draws the colour itself
  if(weight >= 256) return to;
  auto channel{[weight](uint8_t const a, uint8_t const b){
    if(a == b) return a;
    return srgb_levels[(linear_levels[a] * (256u - weight) + linear_levels[b] * weight) >> 8];
  }};
  return {channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue)};
}

} // anonymous namespace

haze_profile theatre_haze(world::theatre const &theatre, colour_table const &palette) {
  /// Derive the look from the theatre's own sky, sun and atmosphere, so that every world, Other Worlds among them, has one
  auto const &sky{palette[11]};
  bool const dark{(sky.red >> 2) + (sky.green >> 2) + (sky.blue >> 2) <= 48};
  // scene_renderer places the sun at (0, -sin a, cos a).
  double const sun_elevation{std::asin(std::cos(theatre.sky.sun_angle * 2 * pi / 65536)) * 180 / pi};
  haze_profile result{
    .horizon{},
    .sky{sky},
    .zenith{},
    .distance{},
  };
  double kilometres{0};
  if(dark) {
    // Night: a trace of airglow at the horizon, a deeper sky overhead, and distant things fading into the dark.
    result.horizon = mix(sky, {56, 64, 88}, 0.15);
    result.zenith = mix({0, 0, 0}, sky, 0.6);
    kilometres = 35;
  } else {
    // Day: pale air at the horizon, warmed towards the sun's colour while the sun is low, and a deeper sky overhead.
    double const glow{0.6 * std::clamp(1.0 - sun_elevation / 20.0, 0.0, 1.0)};
    result.horizon = mix(mix(sky, {255, 255, 255}, 0.45), palette[theatre.sky.sun_colour & 15u], glow);
    result.zenith = mix({0, 0, 0}, sky, 0.8);
    kilometres = theatre.sky.stars ? 45 : 60;
  }
  // A deeper atmosphere hazes sooner, a thinner one later.
  double const depth{std::clamp(5957.0 / std::max<double>(theatre.environment.atmosphere_height, 1), 0.5, 3.0)};
  result.distance = kilometres * depth * model_units_per_km;
  return result;
}

sun_light theatre_light(world::theatre const &theatre, colour_table const &palette, vec3<double> const &direction) {
  /// Level faces keep their colour; faces turned towards the light brighten and faces turned away darken
  auto const &sky{palette[11]};
  bool const dark{(sky.red >> 2) + (sky.green >> 2) + (sky.blue >> 2) <= 48};
  // scene_renderer places the sun at (0, -sin a, cos a), so its height above the horizon is cos a.
  double const rise{std::cos(theatre.sky.sun_angle * 2 * pi / 65536)};
  double const sun_elevation{std::asin(rise) * 180 / pi};
  sun_light result{
    .direction{direction / direction.length()},
    .ambient{},
    .diffuse{},
    .brightest{dark ? 1.0 : 2.0},
  };
  // By night a weaker, white moonlight that brightens no face, so that night stays night. By day the light
  // warms towards the sun's colour while the sun is low, so that sunlit faces glow and shaded ones cool.
  double const strength{dark ? 0.3 : 0.6};
  double const glow{dark ? 0.0 : 0.5 * std::clamp(1.0 - sun_elevation / 20.0, 0.0, 1.0)};
  auto const &sun{palette[theatre.sky.sun_colour & 15u]};
  std::array const tint{sun.red, sun.green, sun.blue};
  for(unsigned int channel{0}; channel != 3; ++channel) {
    result.diffuse[channel] = strength * (1.0 + (tint[channel] / 255.0 - 1.0) * glow);
    result.ambient[channel] = 1.0 - result.diffuse[channel] * (1.0 + rise) / 2;
  }
  return result;
}

std::array<uint16_t, 3> face_light(sun_light const &light, vec3<double> const &normal) noexcept {
  double const facing{(normal.x * light.direction.x + normal.y * light.direction.y + normal.z * light.direction.z + 1.0) / 2};
  std::array<uint16_t, 3> result{};
  for(unsigned int channel{0}; channel != 3; ++channel) {
    result[channel] = static_cast<uint16_t>(std::clamp(std::lround((light.ambient[channel] + light.diffuse[channel] * facing) * 256), 0l, std::lround(light.brightest * 256)));
  }
  return result;
}

glow_profile theatre_glow(world::theatre const &theatre, colour_table const &palette) {
  /// Glows show most against a dark sky: subtle by day, growing as the sun sets, and strongest at night
  auto const &sky{palette[11]};
  bool const dark{(sky.red >> 2) + (sky.green >> 2) + (sky.blue >> 2) <= 48};
  double const sun_elevation{std::asin(std::cos(theatre.sky.sun_angle * 2 * pi / 65536)) * 180 / pi};
  if(dark) return {.strength{0.6}};
  return {.strength{0.25 + 0.2 * std::clamp(1.0 - sun_elevation / 20.0, 0.0, 1.0)}};
}

std::vector<float> glow_spread::levels(glow_profile const &profile) {
  std::vector<float> result(glow_curve.size());
  for(size_t i{0}; i != result.size(); ++i) result[i] = static_cast<float>(std::min(255.0, profile.strength * glow_curve[i] * 256));
  return result;
}

channel_tables interpolate_effects(std::array<std::array<uint8_t, 64>, 3> const &levels) {
  /// Palette colours expand six-bit levels as (level << 2) | (level >> 4)
  // The effects change seldom from frame to frame: the tables for the levels last given are kept, on each thread.
  thread_local std::optional<std::pair<std::array<std::array<uint8_t, 64>, 3>, channel_tables>> last;
  if(last && last->first == levels) return last->second;
  auto expanded{[](unsigned int const level){return (level << 2) | (level >> 4);}};
  channel_tables result{};
  for(unsigned int value{0}; value != 256; ++value) {
    unsigned int level{value >> 2};
    if(value < expanded(level)) --level;
    unsigned int const next{std::min(level + 1, 63u)};
    double const span{static_cast<double>(expanded(next)) - expanded(level)};
    double const fraction{span > 0 ? (value - expanded(level)) / span : 0.0};
    for(unsigned int channel{0}; channel != 3; ++channel) {
      double const low{static_cast<double>(levels[channel][level])};
      double const high{static_cast<double>(levels[channel][next])};
      result[channel][value] = static_cast<uint8_t>(std::lround(low + (high - low) * fraction));
    }
  }
  last.emplace(levels, result);
  return result;
}

colour_target::colour_target(render::framebuffer &output, colour_table const &palette, channel_tables const &effects, bool const monochrome,
                             haze_profile const &air, bool const smooth_edges) :
  smooth_edges{smooth_edges},
  output{&output},
  palette{palette},
  effects{effects},
  monochrome{monochrome},
  air{air},
  steps_per_unit{haze_steps / (haze_range * air.distance)} {
  for(unsigned int i{0}; i != shown.size(); ++i) shown[i] = show(palette[i]);
}

render::rgba_pixel colour_target::show(render::rgba_pixel const colour) const noexcept {
  if(monochrome) {
    // A white-phosphor display shows brightness alone; like the indexed path, it ignores palette effects.
    auto const grey{static_cast<uint8_t>((77u * colour.red + 150u * colour.green + 29u * colour.blue + 128u) >> 8)};
    return {grey, grey, grey};
  }
  return {effects[0][colour.red], effects[1][colour.green], effects[2][colour.blue]};
}

unsigned int colour_target::haze_weight(double const distance) const noexcept {
  double const step{distance * steps_per_unit};
  return step < haze_steps ? haze_weights[static_cast<unsigned int>(step)] : 256u;
}

std::span<uint16_t const, colour_target::haze_steps> colour_target::haze_weight_table() noexcept {
  return haze_weights;
}
std::span<uint16_t const, 256> colour_target::linear_level_table() noexcept {return linear_levels;}
std::span<uint8_t const, 65536> colour_target::srgb_level_table() noexcept {return srgb_levels;}

void colour_target::light_face(vec3<double> const &normal) noexcept {
  if(!light) return;
  face = face_light(*light, normal);
}

unsigned int colour_target::haze_at(perspective_view const &view, int const x, int const y, double const reciprocal_depth) const noexcept {
  /// Haze by distance along the pixel's ray, so that turning the view leaves a fixed point's haze unchanged
  if(!haze || !hazed) return 0;
  double const across{(x + 0.5 - view.centre_x) / view.focal_x};
  double const down{(y + 0.5 - view.centre_y) / view.focal_y};
  return haze_weight(std::sqrt(1.0 + across * across + down * down) / reciprocal_depth);
}

render::rgba_pixel colour_target::shade(perspective_view const &view, int const x, int const y, render::rgba_pixel colour, double const reciprocal_depth) const noexcept {
  /// Light the face, then haze it
  auto lit{[](uint8_t const value, uint16_t const scale){return static_cast<uint8_t>(std::min((value * scale + 128u) >> 8, 255u));}};
  colour = {lit(colour.red, face[0]), lit(colour.green, face[1]), lit(colour.blue, face[2])};
  if(haze && hazed) colour = blend(colour, air.horizon, haze_at(view, x, y, reciprocal_depth));
  return show(colour);
}

void colour_target::write(perspective_view const &view, int const x, int const y, render::rgba_pixel const colour, double const reciprocal_depth) noexcept {
  output->pixels[static_cast<size_t>(y) * output->width + static_cast<unsigned int>(x)] = shade(view, x, y, colour, reciprocal_depth);
  if(sources) mark_glow(view, x, y, reciprocal_depth);
}

void colour_target::cover(perspective_view const &view, int const x, int const y, render::rgba_pixel const colour, double const reciprocal_depth,
                          unsigned int const coverage) noexcept {
  auto &pixel{output->pixels[static_cast<size_t>(y) * output->width + static_cast<unsigned int>(x)]};
  pixel = blend_linear(pixel, shade(view, x, y, colour, reciprocal_depth), coverage);
  if(sources) mark_glow(view, x, y, reciprocal_depth, coverage);
}

void colour_target::record_glow(glow_sources &buffer) {
  /// Begin recording a frame's glow, clearing what the last frame marked
  auto &marked{buffer.marked};
  if(buffer.width != output->width || buffer.strengths.size() != output->pixels.size()) {
    buffer.strengths.assign(output->pixels.size(), 0);
    buffer.width = output->width;
  } else {
    for(int y{marked.top}; y < marked.bottom; ++y) {
      std::fill_n(buffer.strengths.begin() + static_cast<ptrdiff_t>(y) * output->width + marked.left, marked.right - marked.left, uint8_t{0});
    }
  }
  marked = {static_cast<int>(output->width), static_cast<int>(output->height), 0, 0};
  sources = &buffer;
  marks = &marked;
}

void colour_target::mark_glow_in(clip_rectangle &band) noexcept {
  band = {static_cast<int>(output->width), static_cast<int>(output->height), 0, 0};
  marks = &band;
}

void colour_target::add_glow_marks(clip_rectangle const &band) noexcept {
  if(!sources || band.left >= band.right) return;
  auto &marked{sources->marked};
  marked = {std::min(marked.left, band.left), std::min(marked.top, band.top), std::max(marked.right, band.right), std::max(marked.bottom, band.bottom)};
}

void colour_target::mark_glow(perspective_view const &view, int const x, int const y, double const reciprocal_depth, unsigned int const coverage) noexcept {
  /// A glow fades with its source into the haze; whatever is drawn over a source hides its glow
  auto &source{sources->strengths[static_cast<size_t>(y) * output->width + static_cast<unsigned int>(x)]};
  // A pixel that doesn't glow leaves one that isn't glowing so.
  if(glow == 0 && source == 0) return;
  auto &marked{*marks};
  unsigned int const light{glow == 0 ? 0u : glow * (256u - haze_at(view, x, y, reciprocal_depth)) >> 8};
  source = static_cast<uint8_t>((source * (256u - coverage) + light * coverage + 128u) >> 8);
  if(source == 0) return;
  marked.left = std::min(marked.left, x);
  marked.top = std::min(marked.top, y);
  marked.right = std::max(marked.right, x + 1);
  marked.bottom = std::max(marked.bottom, y + 1);
}

unsigned int colour_target::shadow_haze(perspective_view const &view, int const x, int const y, double const reciprocal_depth) const noexcept {
  return haze_at(view, x, y, reciprocal_depth);
}

void colour_target::shadow_tones(uint8_t const floor, std::span<render::rgba_pixel, 257> const floors, std::span<render::rgba_pixel, 257> const blacks) const noexcept {
  /// As darken shades towards them under each weight of haze
  for(unsigned int veil{0}; veil != floors.size(); ++veil) {
    floors[veil] = show(blend(palette[floor & 15u], air.horizon, veil));
    blacks[veil] = show(blend({0, 0, 0}, air.horizon, veil));
  }
}

void colour_target::shaded_palette(std::span<render::rgba_pixel, 17> const colours, std::span<render::rgba_pixel, 256> const shaded) const noexcept {
  /// As overlay_shaded shows each colour, whole, under each level of shadow; and black, which it shades towards
  colours[16] = show({0, 0, 0});
  for(unsigned int colour{0}; colour != 16; ++colour) {
    colours[colour] = shown[colour];
    for(unsigned int level{0}; level != 16; ++level) {
      shaded[level * 16 + colour] = shaded_colour(shown[colour], level_strength(level), shown[ground_shadow::shade], show({0, 0, 0}));
    }
  }
}

void colour_target::darken(perspective_view const &view, int const x, int const y, double const reciprocal_depth, unsigned int const strength,
                           uint8_t const floor) noexcept {
  /// Only the surface's own light dims: the haze between the eye and the shadow stays as it was
  unsigned int const veil{haze_at(view, x, y, reciprocal_depth)};
  // Shading the shown pixel towards a hazed, shown black and shade shades the surface beneath the haze alone.
  auto hazed_shown{[&](render::rgba_pixel const &surface){return show(blend(surface, air.horizon, veil));}};
  auto &pixel{output->pixels[static_cast<size_t>(y) * output->width + static_cast<unsigned int>(x)]};
  pixel = shaded_colour(pixel, strength, hazed_shown(palette[floor & 15u]), hazed_shown({0, 0, 0}));
}

void colour_target::overlay_shaded(size_t const index, uint8_t const colour, unsigned int const level, unsigned int const clear) noexcept {
  /// As the indexed frame shows a shaded pixel, through the palette's effects; beneath clouds, the pixel changes by the
  /// share of the ground's change that shows through them
  auto const ground{shown[colour & 15u]};
  auto const shaded{shaded_colour(ground, level_strength(level), shown[ground_shadow::shade], show({0, 0, 0}))};
  auto &pixel{output->pixels[index]};
  if(clear >= 255) {
    // The pixel as drawn, which is its colour's but where the ground texture varies it, so that the texture shows in shade.
    pixel = shaded_colour(pixel, level_strength(level), shown[ground_shadow::shade], show({0, 0, 0}));
  } else {
    auto channel{[clear](uint8_t const now, uint8_t const from, uint8_t const to){
      int const change{(static_cast<int>(to) - static_cast<int>(from)) * static_cast<int>(clear)};
      return static_cast<uint8_t>(std::clamp(now + (change + (change < 0 ? -127 : 127)) / 255, 0, 255));
    }};
    pixel = {channel(pixel.red, ground.red, shaded.red), channel(pixel.green, ground.green, shaded.green),
             channel(pixel.blue, ground.blue, shaded.blue), pixel.alpha};
  }
  if(sources) sources->strengths[index] = 0;
}

std::vector<render::rgba_pixel> colour_target::sky_colours(double const altitude, render::rgba_pixel const ground, bool const shown) const {
  /// Colours by the sine of a ray's elevation, from straight down to straight up; the ground lies at altitude / -sine along the ray
  std::vector<render::rgba_pixel> colours(2 * elevation_steps + 1);
  double const eye_height{std::max(1.0, altitude)};
  auto const effects{[&](render::rgba_pixel const &colour){return shown ? show(colour) : colour;}};
  for(unsigned int i{0}; i != colours.size(); ++i) {
    double const rise{(static_cast<double>(i) - elevation_steps) / elevation_steps};
    if(!haze) {
      colours[i] = effects(rise < 0 ? ground : palette[11]);
    } else if(rise < 0) {
      colours[i] = effects(blend(ground, air.horizon, haze_weight(eye_height / -rise)));
    } else if(rise < sky_elevation) {
      double const rest{1.0 - rise / sky_elevation};
      colours[i] = effects(mix(air.horizon, air.sky, 1.0 - rest * rest));
    } else {
      colours[i] = effects(mix(air.sky, air.zenith, (rise - sky_elevation) / (1.0 - sky_elevation)));
    }
  }
  return colours;
}

void colour_target::sky_and_ground(perspective_view const &view, maths::rotation const &rotation, std::span<render::rgba_pixel const> const colours) {
  /// Each pixel's colour depends only on the sine of its ray's elevation: the sky's gradient above, the ground's haze below
  assert(colours.size() == 2 * elevation_steps + 1);
  double const horizontal{horizon_slope(view, rotation)};
  double const forward{view.focal_x * view.focal_y};
  auto *const pixels{output->pixels.data()};
  std::vector<int32_t> marks;
  marks.reserve(static_cast<size_t>(std::max(0, view.bounds.right - view.bounds.left) / interpolation_span + 2));
  for(int y{view.bounds.top}; y < view.bounds.bottom; ++y) {
    double const left_height{row_height(view, rotation, y, horizontal)};
    // The camera-space ray through (x, y) is (focal_x * focal_y, (centre_x - x) * focal_y, (centre_y - y) * focal_x),
    // and rises by its height over 32768 in world space.
    double const vertical{(y - view.centre_y) * view.focal_x};
    double const row_squared{forward * forward + vertical * vertical};
    auto *const row{pixels + static_cast<size_t>(y) * output->width};
    auto index{[&](double const x){
      double const side{(x - view.centre_x) * view.focal_y};
      double const rise{(left_height + horizontal * (x - view.bounds.left)) / (32768.0 * std::sqrt(row_squared + side * side))};
      return (rise + 1.0) * elevation_steps;
    }};
    // The sine changes smoothly along a row: work it out every few pixels and interpolate between.
    // Positions are in 1/65536 colour steps, so that stepping along the row is an integer addition. Clamping each
    // measured position to the span's side of the horizon clamps every position interpolated between them.
    auto fill{[&](int const left, int const right, int32_t const lowest, int32_t const highest){
      // Measure first, apart from filling, so that the measurements need not wait for each other.
      marks.clear();
      for(int x{left}; x < right; x += interpolation_span) marks.push_back(std::clamp(static_cast<int32_t>((index(x) + 0.5) * 65536), lowest, highest));
      marks.push_back(std::clamp(static_cast<int32_t>((index(right) + 0.5) * 65536), lowest, highest));
      // Byte-sized colour channels may alias anything: keep every input of the inner loop local.
      auto const *const table{colours.data()};
      auto *const target{row};
      for(size_t mark{0}; mark + 1 < marks.size(); ++mark) {
        int const first{left + static_cast<int>(mark) * interpolation_span};
        int const last{std::min(right, first + interpolation_span)};
        int32_t position{marks[mark]};
        int32_t const change{marks[mark + 1] - position};
        int32_t const step{last - first == interpolation_span ? change / interpolation_span : change / (last - first)};
        for(int x{first}; x < last; ++x, position += step) target[x] = table[static_cast<unsigned int>(position) >> 16];
      }
    }};
    int32_t constexpr up{(2 * elevation_steps) << 16};
    int32_t constexpr level{elevation_steps << 16};
    int32_t constexpr below{level - 1};
    auto const side{[&](int const left, int const right, bool const sky){
      if(sky) {
        fill(left, right, level, up);
      } else {
        fill(left, right, 0, below);
      }
    }};
    auto const [boundary, sky_first]{split_at(view, horizontal, left_height)};
    side(view.bounds.left, boundary, sky_first);
    if(boundary < view.bounds.right) side(boundary, view.bounds.right, !sky_first);
  }
}

colour_target::horizon_split colour_target::split_row(perspective_view const &view, maths::rotation const &rotation, int const y) noexcept {
  double const horizontal{horizon_slope(view, rotation)};
  return split_at(view, horizontal, row_height(view, rotation, y, horizontal));
}

void colour_target::bloom(perspective_view const &view, glow_profile const &profile) {
  /// Spread each source's light over a coarse grid, a pixel of the original display to a cell, and brighten the view by it
  // Each multiply-add rounds as glow_spread::multiply_add says, wherever the compiler might otherwise fuse one or not.
#ifdef __clang__
#pragma clang fp contract(off)
#endif // __clang__
  if(!sources) return;
  // The sources still showing: those drawn over since, such as a sun behind scenery, no longer glow.
  auto const &marked{sources->marked};
  int left{view.bounds.right};
  int top{view.bounds.bottom};
  int right{view.bounds.left};
  int bottom{view.bounds.top};
  for(int y{std::max(view.bounds.top, marked.top)}; y < std::min(view.bounds.bottom, marked.bottom); ++y) {
    auto const *const strengths{sources->strengths.data() + static_cast<size_t>(y) * output->width};
    int const end{std::min(view.bounds.right, marked.right)};
    for(int x{next_source(strengths, std::max(view.bounds.left, marked.left), end)}; x < end; x = next_source(strengths, x + 1, end)) {
      left = std::min(left, x);
      right = std::max(right, x + 1);
      top = std::min(top, y);
      bottom = y + 1;
    }
  }
  if(left >= right || top >= bottom) return;
  int const cell{std::max(1, static_cast<int>(std::lround(view.pixel_scale)))};
  // Three box blurs of a radius reach three radii, and the wide glow's coarser grid up to two cells more, so the grid
  // takes in that margin around the sources, beyond which no glow reaches.
  int const margin{(3 * glow_wide_radius + 4) * cell};
  // Its cells, and the wide glow's pairs of them, lie on a lattice fixed to the view, so that a source's glow looks
  // the same wherever other sources are.
  auto lattice{[step = 2 * cell](int const origin, int const at){return at <= origin ? origin : origin + (at - origin) / step * step;}};
  int const grid_left{lattice(view.bounds.left, left - margin)};
  int const grid_top{lattice(view.bounds.top, top - margin)};
  int const grid_right{std::min(view.bounds.right, right + margin)};
  int const grid_bottom{std::min(view.bounds.bottom, bottom + margin)};
  auto const columns{static_cast<size_t>((grid_right - grid_left + cell - 1) / cell)};
  auto const rows{static_cast<size_t>((grid_bottom - grid_top + cell - 1) / cell)};
  size_t const cells{columns * rows};
  // Each cell's mean light from its sources, in linear light, per channel.
  std::array<std::vector<float>, 3> light;
  for(auto &channel : light) channel.assign(cells, 0.0f);
  float const per_pixel{1.0f / (255.0f * 65535.0f * static_cast<float>(cell * cell))};
  for(int y{top}; y < bottom; ++y) {
    auto const *const strengths{sources->strengths.data() + static_cast<size_t>(y) * output->width};
    auto const *const pixels{output->pixels.data() + static_cast<size_t>(y) * output->width};
    size_t const cell_row{static_cast<size_t>((y - grid_top) / cell) * columns};
    for(int x{next_source(strengths, left, right)}; x < right; x = next_source(strengths, x + 1, right)) {
      auto const &pixel{pixels[x]};
      size_t const index{cell_row + static_cast<size_t>((x - grid_left) / cell)};
      float const weight{static_cast<float>(strengths[x]) * per_pixel};
      light[0][index] = glow_spread::multiply_add(static_cast<float>(linear_levels[pixel.red]), weight, light[0][index]);
      light[1][index] = glow_spread::multiply_add(static_cast<float>(linear_levels[pixel.green]), weight, light[1][index]);
      light[2][index] = glow_spread::multiply_add(static_cast<float>(linear_levels[pixel.blue]), weight, light[2][index]);
    }
  }
  // Three box blurs, which approach a Gaussian, each a running sum along the rows and then down the columns.
  std::vector<float> sums((rows + 1) * columns);
  std::vector<float> line(columns + 1);
  auto blur{[&](std::vector<float> &values, size_t const width, size_t const height, int const radius){
    auto const reach{static_cast<size_t>(radius)};
    float const scale{1.0f / static_cast<float>(2 * radius + 1)};
    for(unsigned int repeat{0}; repeat != 3; ++repeat) {
      for(size_t y{0}; y != height; ++y) {
        float *const row{values.data() + y * width};
        for(size_t x{0}; x != width; ++x) line[x + 1] = line[x] + row[x];
        for(size_t x{0}; x != width; ++x) row[x] = (line[std::min(width, x + reach + 1)] - line[x > reach ? x - reach : 0]) * scale;
      }
      for(size_t y{0}; y != height; ++y) {
        for(size_t x{0}; x != width; ++x) sums[(y + 1) * width + x] = sums[y * width + x] + values[y * width + x];
      }
      for(size_t y{0}; y != height; ++y) {
        float const *const high{sums.data() + std::min(height, y + reach + 1) * width};
        float const *const low{sums.data() + (y > reach ? y - reach : 0) * width};
        float *const row{values.data() + y * width};
        for(size_t x{0}; x != width; ++x) row[x] = (high[x] - low[x]) * scale;
      }
    }
  }};
  // The wide glow is smooth, so it is blurred on a grid of half the cells' size each way.
  size_t const half_columns{(columns + 1) / 2};
  size_t const half_rows{(rows + 1) / 2};
  std::vector<float> wide(half_columns * half_rows);
  std::vector<uint32_t> half_before(columns);
  std::vector<float> half_along(columns);
  for(size_t x{0}; x != columns; ++x) {
    double const u{std::clamp((static_cast<double>(x) + 0.5) / 2 - 0.5, 0.0, static_cast<double>(half_columns - 1))};
    half_before[x] = static_cast<uint32_t>(u);
    half_along[x] = static_cast<float>(u - half_before[x]);
  }
  // How far a glow brightens towards white, out of 256, by the steps of glow_curve.
  auto const curve{glow_spread::levels(profile)};
  // A tight glow close to each source and a wide one around it, the light of both saturating smoothly.
  std::array<std::vector<uint32_t>, 3> added;
  float const steps{static_cast<float>(glow_curve_steps_per_root)};
  bool any{false};
  for(unsigned int channel{0}; channel != 3; ++channel) {
    auto &tight{light[channel]};
    std::ranges::fill(wide, 0.0f);
    for(size_t y{0}; y != rows; ++y) {
      for(size_t x{0}; x != columns; ++x) wide[(y / 2) * half_columns + x / 2] += tight[y * columns + x] * 0.25f;
    }
    blur(tight, columns, rows, glow_tight_radius);
    blur(wide, half_columns, half_rows, glow_wide_radius / 2);
    added[channel].resize(cells);
    for(size_t y{0}; y != rows; ++y) {
      double const v{std::clamp((static_cast<double>(y) + 0.5) / 2 - 0.5, 0.0, static_cast<double>(half_rows - 1))};
      auto const above{static_cast<size_t>(v)};
      size_t const below{std::min(above + 1, half_rows - 1)};
      auto const down{static_cast<float>(v - static_cast<double>(above))};
      float const *const upper{wide.data() + above * half_columns};
      float const *const lower{wide.data() + below * half_columns};
      for(size_t x{0}; x != columns; ++x) {
        size_t const h{half_before[x]};
        size_t const next{std::min(h + 1, half_columns - 1)};
        float const top_value{glow_spread::multiply_add(upper[next] - upper[h], half_along[x], upper[h])};
        float const bottom_value{glow_spread::multiply_add(lower[next] - lower[h], half_along[x], lower[h])};
        float const spread{glow_spread::multiply_add(bottom_value - top_value, down, top_value)};
        // The shares are halves, so the products are exact: this rounds alike whether a product is fused into the sum or
        // not, as the GPU's, which never fuses it, does.
        float const amount{static_cast<float>(glow_gain) * (static_cast<float>(glow_tight_share) * tight[y * columns + x] + static_cast<float>(1.0 - glow_tight_share) * spread)};
        float const step{std::sqrt(amount) * steps};
        auto const index{static_cast<size_t>(step)};
        float const encoded{index + 1 < curve.size() ? glow_spread::multiply_add(curve[index + 1] - curve[index], step - static_cast<float>(index), curve[index]) : curve.back()};
        auto const glow{static_cast<uint32_t>(encoded + 0.5f)};
        added[channel][y * columns + x] = glow;
        any = any || glow != 0;
      }
    }
  }
  if(!any) return;
  // Brighten towards white by the glow, so that nothing saturates and darker shapes stay darker: each pixel takes
  // the glow interpolated between the centres of the cells around it.
  // Pixels between the centres of two neighbouring cells, along a row: the first pixel and its fraction of the way, out
  // of 65536, which grows by step from one pixel to the next.
  struct span {
    int first;
    int last;
    uint32_t start;
  };
  uint32_t const step{static_cast<uint32_t>(65536 / cell)};
  std::vector<span> spans;
  for(size_t k{0}; k + 1 < columns; ++k) {
    double const from{grid_left + (static_cast<double>(k) + 0.5) * cell};
    int const first{std::max(grid_left, static_cast<int>(std::ceil(from - 0.5)))};
    int const last{std::min(grid_right, static_cast<int>(std::ceil(from + cell - 0.5)))};
    spans.push_back({first, last, static_cast<uint32_t>(std::lround((first + 0.5 - from) / cell * 65536))});
  }
  std::array<std::vector<uint32_t>, 3> across;
  for(auto &channel : across) channel.resize(columns);
  auto const width{static_cast<size_t>(grid_right - grid_left)};
  std::vector<uint8_t> amounts(width * 4, 0);
  for(int y{grid_top}; y < grid_bottom; ++y) {
    double const v{std::clamp((y + 0.5 - grid_top) / cell - 0.5, 0.0, static_cast<double>(rows - 1))};
    auto const above{static_cast<size_t>(v)};
    size_t const below{std::min(above + 1, rows - 1)};
    auto const down{static_cast<uint32_t>(std::lround((v - static_cast<double>(above)) * 256))};
    uint32_t lit{0};
    for(unsigned int channel{0}; channel != 3; ++channel) {
      auto const *const first{added[channel].data() + above * columns};
      auto const *const second{added[channel].data() + below * columns};
      auto *const target{across[channel].data()};
      for(size_t x{0}; x != columns; ++x) {
        target[x] = (first[x] * (256u - down) + second[x] * down) >> 8;
        lit |= target[x];
      }
    }
    if(lit == 0) continue;
    // Each byte of the row's pixels takes its own glow, alpha none, so that brightening them is one simple loop.
    auto const *const red{across[0].data()};
    auto const *const green{across[1].data()};
    auto const *const blue{across[2].data()};
    auto *const amount{amounts.data()};
    auto flat{[&](int const first, int const last, size_t const k){
      for(int x{first}; x < last; ++x) {
        auto *const target{amount + static_cast<size_t>(x - grid_left) * 4};
        target[0] = static_cast<uint8_t>(red[k]);
        target[1] = static_cast<uint8_t>(green[k]);
        target[2] = static_cast<uint8_t>(blue[k]);
      }
    }};
    if(spans.empty()) {
      flat(grid_left, grid_right, 0);
    } else {
      flat(grid_left, spans.front().first, 0);
      for(size_t k{0}; k != spans.size(); ++k) {
        auto const &[first, last, start]{spans[k]};
        for(unsigned int channel{0}; channel != 3; ++channel) {
          auto const *const glow{across[channel].data()};
          // In 1/65536ths, which the glow, less than 256, times a fraction out of 65536 fits.
          auto const change{static_cast<int32_t>(glow[k + 1]) - static_cast<int32_t>(glow[k])};
          int32_t value{static_cast<int32_t>(glow[k] << 16) + change * static_cast<int32_t>(start)};
          int32_t const stride{change * static_cast<int32_t>(step)};
          for(int x{first}; x < last; ++x, value += stride) amount[static_cast<size_t>(x - grid_left) * 4 + channel] = static_cast<uint8_t>(value >> 16);
        }
      }
      flat(spans.back().last, grid_right, columns - 1);
    }
    // In chunks copied to local arrays, which nothing else can alias, so that the compiler may vectorise the loop.
    auto *const bytes{reinterpret_cast<uint8_t *>(output->pixels.data() + static_cast<size_t>(y) * output->width + static_cast<unsigned int>(grid_left))};
    size_t constexpr chunk{64};
    for(size_t start{0}; start < width * 4; start += chunk) {
      size_t const count{std::min(chunk, width * 4 - start)};
      std::array<uint8_t, chunk> values{};
      std::array<uint8_t, chunk> glows{};
      std::memcpy(values.data(), bytes + start, count);
      std::memcpy(glows.data(), amount + start, count);
      // Sixteen bits hold (255 - value) * glow + 128, so that the compiler may use narrow lanes.
      for(size_t i{0}; i != chunk; ++i) values[i] = static_cast<uint8_t>(values[i] + (static_cast<uint16_t>(static_cast<uint16_t>((255u - values[i]) * glows[i]) + 128u) >> 8));
      std::memcpy(bytes + start, values.data(), count);
    }
  }
}

} // namespace corncob::graphics
