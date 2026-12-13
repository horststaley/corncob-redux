#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include "graphics/full_colour.h"
#include "graphics/raster.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

// How a theatre's time of day colours its sky, from its own sky and sun: around a low sun, a warm glow, a warm band
// along the horizon beneath it and the sun's disc in a matching colour, unless it is already red; by night, nothing but
// faint stars.
struct sky_tones {
  double low{0};                                                               // How low the sun stands: 1 at 10 degrees up or lower, 0 at 30 or higher, and by night.
  bool night{false};
  render::rgba_pixel glow{};                                                   // Around the sun, before the palette's effects.
  render::rgba_pixel band{};                                                   // Along the horizon beneath it.
  std::array<uint16_t, 3> sun_disc{256, 256, 256};                            // How much the sun's disc colour scales each channel, out of 256.
};
sky_tones theatre_sky_tones(world::theatre const &theatre, colour_table const &palette);

// One frame's time-of-day sky, which a backend draws over haze's sky gradient and the stars.
struct sky_frame {
  sky_tones tones;
  vec3<double> sun{0, 0, 1};                                                   // Unit vector towards the sun, in camera space.
  double eye_height{1};                                                        // Model units above the ground, which hazes the ground below the band.
};
sky_frame frame_sky(world::theatre const &theatre, colour_table const &palette, vec3<double> const &sun, double eye_height);

// The palette colour of the star bank's star `index` under time-of-day skies: the space sequence's three star colours,
// most of them dark grey, some light grey and a few white, the same for each star every frame.
colour_index star_colour(size_t index) noexcept;

} // namespace corncob::graphics
