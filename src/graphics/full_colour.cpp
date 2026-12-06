#include "full_colour.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "graphics/depth_raster.h"

namespace corncob::graphics {

namespace {

double constexpr pi{3.141592653589793};
// Model units are half world centimetres.
double constexpr model_units_per_km{50'000};
// Sky and ground colours by the sine of a ray's elevation, in steps of 1 / elevation_steps.
unsigned int constexpr elevation_steps{4096};
// Rays are measured exactly every interpolation_span pixels along a row.
int constexpr interpolation_span{16};
// The sky reaches the theatre's colour this far up, as the sine of its elevation.
double constexpr sky_elevation{0.5};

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

channel_tables interpolate_effects(std::array<std::array<uint8_t, 64>, 3> const &levels) {
  /// Palette colours expand six-bit levels as (level << 2) | (level >> 4)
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

void colour_target::light_face(vec3<double> const &normal) noexcept {
  if(!light) return;
  double const facing{(normal.x * light->direction.x + normal.y * light->direction.y + normal.z * light->direction.z + 1.0) / 2};
  for(unsigned int channel{0}; channel != 3; ++channel) {
    face[channel] = static_cast<uint16_t>(std::clamp(std::lround((light->ambient[channel] + light->diffuse[channel] * facing) * 256), 0l, std::lround(light->brightest * 256)));
  }
}

render::rgba_pixel colour_target::shade(perspective_view const &view, int const x, int const y, render::rgba_pixel colour, double const reciprocal_depth) const noexcept {
  /// Light the face, then haze by distance along the pixel's ray, so that turning the view leaves a fixed point's haze unchanged
  auto lit{[](uint8_t const value, uint16_t const scale){return static_cast<uint8_t>(std::min((value * scale + 128u) >> 8, 255u));}};
  colour = {lit(colour.red, face[0]), lit(colour.green, face[1]), lit(colour.blue, face[2])};
  if(haze && hazed) {
    double const across{(x + 0.5 - view.centre_x) / view.focal_x};
    double const down{(y + 0.5 - view.centre_y) / view.focal_y};
    colour = blend(colour, air.horizon, haze_weight(std::sqrt(1.0 + across * across + down * down) / reciprocal_depth));
  }
  return show(colour);
}

void colour_target::write(perspective_view const &view, int const x, int const y, render::rgba_pixel const colour, double const reciprocal_depth) noexcept {
  output->pixels[static_cast<size_t>(y) * output->width + static_cast<unsigned int>(x)] = shade(view, x, y, colour, reciprocal_depth);
}

void colour_target::cover(perspective_view const &view, int const x, int const y, render::rgba_pixel const colour, double const reciprocal_depth,
                          unsigned int const coverage) noexcept {
  auto &pixel{output->pixels[static_cast<size_t>(y) * output->width + static_cast<unsigned int>(x)]};
  pixel = blend_linear(pixel, shade(view, x, y, colour, reciprocal_depth), coverage);
}

void colour_target::sky_and_ground(perspective_view const &view, maths::rotation const &rotation, double const altitude, render::rgba_pixel const ground) {
  /// Each pixel's colour depends only on the sine of its ray's elevation: the sky's gradient above, the ground's haze below
  // Colours by that sine, from straight down to straight up; the ground lies at altitude / -sine along the ray.
  std::vector<render::rgba_pixel> colours(2 * elevation_steps + 1);
  double const eye_height{std::max(1.0, altitude)};
  for(unsigned int i{0}; i != colours.size(); ++i) {
    double const rise{(static_cast<double>(i) - elevation_steps) / elevation_steps};
    if(!haze) {
      colours[i] = show(rise < 0 ? ground : palette[11]);
    } else if(rise < 0) {
      colours[i] = show(blend(ground, air.horizon, haze_weight(eye_height / -rise)));
    } else if(rise < sky_elevation) {
      double const rest{1.0 - rise / sky_elevation};
      colours[i] = show(mix(air.horizon, air.sky, 1.0 - rest * rest));
    } else {
      colours[i] = show(mix(air.sky, air.zenith, (rise - sky_elevation) / (1.0 - sky_elevation)));
    }
  }
  double const direction{view.rear ? -1.0 : 1.0};
  double const horizontal{-rotation.rows[1].z * view.focal_y};
  double const forward{view.focal_x * view.focal_y};
  auto *const pixels{output->pixels.data()};
  std::vector<int32_t> marks;
  marks.reserve(static_cast<size_t>(std::max(0, view.bounds.right - view.bounds.left) / interpolation_span + 2));
  for(int y{view.bounds.top}; y < view.bounds.bottom; ++y) {
    // As scene_renderer::background computes it, so that both split the row at the same pixel.
    double const left_height{rotation.rows[0].z * view.focal_x * view.focal_y * direction
      - rotation.rows[2].z * (y - view.centre_y) * view.focal_x
      + horizontal * (view.bounds.left - view.centre_x)};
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
    if(horizontal == 0) {
      if(left_height >= 0) {
        fill(view.bounds.left, view.bounds.right, level, up);
      } else {
        fill(view.bounds.left, view.bounds.right, 0, below);
      }
      continue;
    }
    double const crossing{view.bounds.left - left_height / horizontal};
    int const boundary{static_cast<int>(std::clamp(horizontal > 0 ? std::ceil(crossing) : std::floor(crossing) + 1.0, static_cast<double>(view.bounds.left), static_cast<double>(view.bounds.right)))};
    if(horizontal > 0) {
      fill(view.bounds.left, boundary, 0, below);
      fill(boundary, view.bounds.right, level, up);
    } else {
      fill(view.bounds.left, boundary, level, up);
      fill(boundary, view.bounds.right, 0, below);
    }
  }
}

} // namespace corncob::graphics
