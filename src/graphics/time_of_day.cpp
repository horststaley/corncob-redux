#include "time_of_day.h"
#include <algorithm>
#include <cmath>

namespace corncob::graphics {

namespace {

double constexpr pi{3.141592653589793};

render::rgba_pixel mix(render::rgba_pixel const &from, render::rgba_pixel const &to, double const amount) {
  auto channel{[amount](uint8_t const a, uint8_t const b){
    return static_cast<uint8_t>(std::lround(a + (b - a) * std::clamp(amount, 0.0, 1.0)));
  }};
  return {channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue)};
}

// The fork's own sunrise and sunset colours, which the theatre's sun colour is warmed towards: a golden orange for the
// glow around the sun and a deeper red-orange for the band along the horizon.
render::rgba_pixel constexpr warm_glow{255, 168, 72};
render::rgba_pixel constexpr warm_band{240, 96, 48};

} // anonymous namespace

sky_tones theatre_sky_tones(world::theatre const &theatre, colour_table const &palette) {
  /// From the theatre's own sky and sun, as haze derives its air, so that every world, Other Worlds among them, has its own
  auto const &sky{palette[11]};
  sky_tones result;
  result.night = (sky.red >> 2) + (sky.green >> 2) + (sky.blue >> 2) <= 48;
  if(result.night) return result;
  // scene_renderer places the sun at (0, -sin a, cos a), so its height above the horizon is cos a.
  double const sun_elevation{std::asin(std::cos(theatre.sky.sun_angle * 2 * pi / 65536)) * 180 / pi};
  result.low = std::clamp((30.0 - sun_elevation) / 20.0, 0.0, 1.0);
  auto const &sun{palette[theatre.sky.sun_colour & 15u]};
  result.glow = mix(sun, warm_glow, 0.5);
  result.band = mix(sun, warm_band, 0.6);
  // A sun already redder than a sunset's glow, as Dusk's red sun, keeps its own colour, the original's.
  if(sun.green * warm_glow.red < warm_glow.green * sun.red) return result;
  // Another disc takes a paler glow, the more the lower the sun; a channel the sun's colour lacks stays dark.
  auto const disc{mix(sun, mix(result.glow, {255, 255, 255}, 0.3), result.low)};
  std::array const from{sun.red, sun.green, sun.blue};
  std::array const to{disc.red, disc.green, disc.blue};
  for(unsigned int channel{0}; channel != 3; ++channel) {
    result.sun_disc[channel] = static_cast<uint16_t>(from[channel] == 0 ? 256l : std::clamp(std::lround(to[channel] * 256.0 / from[channel]), 0l, 1023l));
  }
  return result;
}

sky_frame frame_sky(world::theatre const &theatre, colour_table const &palette, vec3<double> const &sun, double const eye_height) {
  return {
    .tones{theatre_sky_tones(theatre, palette)},
    .sun{sun / sun.length()},
    .eye_height{std::max(1.0, eye_height)},
  };
}

colour_index star_colour(size_t const index) noexcept {
  /// A hash of the star's place in the bank picks its colour: one in eight white, five in sixteen light grey, the rest dark grey
  auto hash{static_cast<uint32_t>(index + 1) * 0x9e37'79b9u};
  hash ^= hash >> 15;
  hash *= 0x2c1b'3c6du;
  hash ^= hash >> 12;
  unsigned int const share{hash >> 28};
  return static_cast<colour_index>(share < 2 ? 15 : share < 7 ? 7 : 8);
}

} // namespace corncob::graphics
