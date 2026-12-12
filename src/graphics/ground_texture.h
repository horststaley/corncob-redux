#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include "graphics/full_colour.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

// The ground the texture draws, chosen by the colour of a theatre's ground: pale sand, grass, or the rest, earth and
// rock; none on ground too dark to show it, such as night's.
enum class ground_kind : uint8_t {
  none,
  sand,
  grass,
  wasteland,
};
ground_kind ground_kind_of(render::rgba_pixel const &ground) noexcept;
char const *ground_kind_name(ground_kind kind) noexcept;

// The texture a frame's flat ground takes, which a backend draws over the ground of its views, fixed to the world: each
// channel of the ground's colour scaled by broad patches of warmer and cooler colour, mottling, a fine grain and, on
// sand, ripples across the wind, and shaded by a soft undulation lit as level ground keeps its colour. Each part fades
// out as it shrinks under a pixel, and all of it between fade_start and fade_end metres from the eye.
struct ground_frame {
  // The texture's lattices have cells of 2^level units, a unit being 128 world units, 1.28 metres, so that every cell
  // divides the world, whose positions wrap at 2^32 centimetres, and the texture wraps with it without a seam.
  static double constexpr unit{1.28};                                          // Metres.
  static int constexpr block_shift{17};                                        // World units: the eye's block's side is 2^17, 1024 units.
  static double constexpr block_size{1310.72};                                 // Metres: the eye's block's side, a multiple of every lattice's cell.
  ground_kind kind{ground_kind::sand};
  render::rgba_pixel ground{};                                                 // The ground's colour before the frame's palette effects.
  // The frame's palette effects, a fade or colour cycling, which show the textured ground as they show the plain one; by
  // default none.
  channel_tables effects{palette_effect_tables([](colour_table &){})};
  std::array<int32_t, 2> block{};                                              // The eye's block, counted from the world's origin.
  vec3<double> eye{};                                                          // Metres: the eye within its block, and its height above the ground.
  std::array<double, 3> amounts{};                                             // How much mottling, grain and ripples scale the colour.
  std::array<double, 3> warm{1, 1, 1};                                         // Each channel's scale in the warmest and coolest patches.
  std::array<double, 3> cool{1, 1, 1};
  // Along the world's x and y: across the ripples, with the wind; and metres from crest to crest, about 3. Both are
  // nudged so that a whole number of ripples spans the world along each axis, and the ripples too wrap with it.
  std::array<double, 2> ripple_direction{1, 0};
  double ripple_length{3};
  double ripple_phase{0};                                                      // Radians: the ripples' phase at the eye.
  double relief{0};                                                            // How steeply the undulation slopes.
  // The undulation's light, as sun_light: a unit vector towards it along the world's axes, and each channel's light,
  // ambient + diffuse * (n . light + 1) / 2, which is 1 on level ground.
  vec3<double> light{0, 0, 1};
  std::array<double, 3> ambient{1, 1, 1};
  std::array<double, 3> diffuse{0, 0, 0};
  double brightest{2};                                                         // No part of the texture brightens the ground beyond this; 1 by night.
  double fade_start{12'000};                                                   // Metres.
  double fade_end{20'000};
};

// The texture of a frame's ground seen from `eye`, chosen by the colour of the ground in `palette`, the colours before
// the frame's `effects`; none where the ground is too dark for one. With sun lighting on, the undulation takes the
// theatre's sunlight, or moonlight by night, along `sunlight` in the world; without it a soft white light from the same
// direction. By night nothing in it brightens the ground.
std::optional<ground_frame> frame_ground(world::theatre const &theatre, colour_table const &palette, channel_tables const &effects,
                                         maths::world_position const &eye, vec3<double> const &sunlight, bool sun_lighting);

} // namespace corncob::graphics
