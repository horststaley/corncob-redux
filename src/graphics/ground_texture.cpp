#include "ground_texture.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include "graphics/clouds.h"

namespace corncob::graphics {

ground_kind ground_kind_of(render::rgba_pixel const &ground) noexcept {
  /// At least as green as red and half again as green as blue is grass, as Atkinsville's and Dusk's; pale, warm and greyish is
  /// sand, as White Sands'
  int const red{ground.red};
  int const green{ground.green};
  int const blue{ground.blue};
  int const brightest{std::max({red, green, blue})};
  int const dimmest{std::min({red, green, blue})};
  if(brightest < 40) return ground_kind::none;
  if(green >= red && 2 * green >= 3 * blue) return ground_kind::grass;
  if(std::min(red, green) > 150 && blue < std::min(red, green) && brightest - dimmest < 80) return ground_kind::sand;
  return ground_kind::wasteland;
}

char const *ground_kind_name(ground_kind const kind) noexcept {
  switch(kind) {
  case ground_kind::none:
    return "none";
  case ground_kind::sand:
    return "sand";
  case ground_kind::grass:
    return "grass";
  case ground_kind::wasteland:
    return "wasteland";
  }
  return "unknown";
}

std::optional<ground_frame> frame_ground(world::theatre const &theatre, colour_table const &palette, channel_tables const &effects,
                                         maths::world_position const &eye, vec3<double> const &sunlight, bool const sun_lighting) {
  /// Positions in metres, a world unit being a centimetre; the eye split into its block and the rest, so that the
  /// shader's single precision is spent only on what lies within a block or so of it, and both wrapping as the world's
  /// positions do
  auto const kind{ground_kind_of(palette[2])};
  if(kind == ground_kind::none) return std::nullopt;
  ground_frame result;
  result.kind = kind;
  result.ground = palette[2];
  result.effects = effects;
  int32_t constexpr within{(1 << ground_frame::block_shift) - 1};
  result.block = {eye.x >> ground_frame::block_shift, eye.y >> ground_frame::block_shift};
  result.eye = {(eye.x & within) / 100.0, (eye.y & within) / 100.0, eye.z / 100.0};
  switch(kind) {
  case ground_kind::sand:
    // White Sands: faint warm and cool drifts, fine grain, ripples and the strongest undulation, of low dunes.
    result.amounts = {0.03, 0.035, 0.03};
    result.warm = {1.035, 1.02, 0.97};
    result.cool = {0.965, 0.98, 1.0};
    result.relief = 10;
    break;
  case ground_kind::grass:
    // Atkinsville, Dusk and the other green theatres: lusher and drier patches, tufts and a gentle roll.
    result.amounts = {0.05, 0.045, 0};
    result.warm = {1.07, 1.05, 1.0};
    result.cool = {0.9, 0.95, 1.0};
    result.relief = 6;
    break;
  default:
    // Wasteland and every other ground: blotchy earth and stones.
    result.amounts = {0.06, 0.045, 0};
    result.warm = {1.05, 1.0, 0.97};
    result.cool = {0.94, 0.95, 1.0};
    result.relief = 8;
    break;
  }
  // Ripples lie across the theatre's wind, which drifts its clouds.
  auto const layer{theatre_clouds(theatre)};
  double const wind{std::hypot(layer.wind_x, layer.wind_y)};
  std::array<double, 2> across{1, 0};
  if(wind > 0) across = {layer.wind_x / wind, layer.wind_y / wind};
  // How many ripples span the world along each axis, whose phase at the eye then counts in whole 2^-32 turns.
  double constexpr world{4'294'967'296.0 / 100.0};
  double constexpr ripple_length{3};
  std::array const ripples{static_cast<int64_t>(std::round(world * across[0] / ripple_length)),
                           static_cast<int64_t>(std::round(world * across[1] / ripple_length))};
  double const count{std::hypot(static_cast<double>(ripples[0]), static_cast<double>(ripples[1]))};
  result.ripple_direction = {ripples[0] / count, ripples[1] / count};
  result.ripple_length = world / count;
  uint32_t const turns{static_cast<uint32_t>(static_cast<uint64_t>(ripples[0]) * static_cast<uint32_t>(eye.x)
                                             + static_cast<uint64_t>(ripples[1]) * static_cast<uint32_t>(eye.y))};
  result.ripple_phase = 2 * std::numbers::pi * (turns / 4'294'967'296.0);
  if(sun_lighting) {
    auto const sun{theatre_light(theatre, palette, sunlight)};
    result.light = sun.direction;
    result.ambient = sun.ambient;
    result.diffuse = sun.diffuse;
    result.brightest = sun.brightest;
  } else {
    // A soft white light from the sun, weaker by night, that keeps level ground's colour as sun lighting does.
    auto const &sky{palette[11]};
    bool const dark{(sky.red >> 2) + (sky.green >> 2) + (sky.blue >> 2) <= 48};
    result.brightest = dark ? 1.0 : 2.0;
    result.light = sunlight / sunlight.length();
    double const strength{dark ? 0.2 : 0.45};
    for(unsigned int channel{0}; channel != 3; ++channel) {
      result.diffuse[channel] = strength;
      result.ambient[channel] = 1.0 - strength * (1.0 + result.light.z) / 2;
    }
  }
  return result;
}

} // namespace corncob::graphics
