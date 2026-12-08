#pragma once

#include <array>
#include <cstdint>
#include <vector>
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

// A theatre's sparse layer of cumulus, from its own sky and air: each cell of a grid that drifts with the wind holds a
// cloud or not by a hash of the cell, so that a theatre has the same clouds in the same places at the same time.
struct cloud_layer {
  static double constexpr cell_size{300'000};                                  // World units, 3 km, a cell's side.
  double cover{0};                                                             // The share of cells holding a cloud.
  double base{0};                                                              // The clouds' flat bases, in world units above the ground.
  double wind_x{0};                                                            // How far the field drifts a second, in world units.
  double wind_y{0};
  uint32_t seed{0};
  bool dark{false};                                                            // Night: few, dark clouds.
  render::rgba_pixel sky{};                                                    // The theatre's sky, averaged over its tiles' own colours.
};
cloud_layer theatre_clouds(world::theatre const &theatre);

// One puff of a cloud: an ellipsoid upright in the world, its height its radius times `squash`.
struct cloud_puff {
  vec3<double> centre;                                                         // World units.
  double radius;
  double squash;
  double base;                                                                 // Its cloud's base and top heights, in world units.
  double top;
  double density;                                                              // How thick it is, 0 to 1.
  double seed;                                                                 // Varies its billows, 0 to 256.
};
// The puffs of the clouds whose centres lie within `range` world units of the eye across the ground, `seconds` into
// the session, cloud by cloud and cell by cell.
std::vector<cloud_puff> cloud_field(cloud_layer const &layer, vec3<double> const &eye, double seconds, double range);

// The clouds a frame shows, which a backend draws over its views: in front of the sky, the sun and the stars, and
// behind anything nearer, thinning to clear over a building, vehicle or aircraft within clear_distance unless the eye
// is inside the puff.
struct cloud_frame {
  static double constexpr range{4'500'000};                                    // World units, 45 km, by which the clouds fade out.
  // World units across the ground: the farthest a puff reaches from its cloud's centre, 1.48 times a cloud's largest
  // size. Clouds are gathered out to range and this, so that one whose centre crosses that edge has faded out whole.
  static double constexpr reach{160'000};
  struct puff {
    view_point offset;                                                         // From the eye, in model units along the world's axes.
    view_point centre;                                                         // The same in camera space.
    double radius;                                                             // Model units.
    double squash;
    double base;                                                               // Its cloud's base and top above the eye, in model units.
    double top;
    double density;
    double seed;
  };
  std::vector<puff> puffs;
  vec3<double> light{0, 0, 1};                                                 // A unit vector towards the light, along the world's axes.
  // The light on a cloud's surface facing `light` at `facing` 1, and away at 0: ambient + diffuse * facing for each
  // channel, at most `brightest`.
  std::array<double, 3> ambient{1, 1, 1};
  std::array<double, 3> diffuse{0, 0, 0};
  double brightest{2};
  render::rgba_pixel colour{255, 255, 255};                                    // Before light, haze and the palette's effects.
  // The frame's palette effects, a fade or colour cycling, which show each cloud's colour last, in the original colours
  // as in full colour; by default none.
  channel_tables effects{palette_effect_tables([](colour_table &){})};
  double opacity{1};
  double clear_distance{250'000};                                              // Model units, 5 km.
  // Model units: distant clouds fade out to the field's edge, or to the draw distance where it is nearer.
  double fade_start{1'600'000};
  double fade_end{2'250'000};
};
// Where a puff falls in drawing order, the greatest drawn first: its bounding sphere's power distance from the eye,
// |offset|² − radius², which, unlike the distance to its centre, orders spheres that do not meet as they hide one
// another along every ray.
inline double draw_order(cloud_frame::puff const &puff) noexcept {
  return puff.offset.x * puff.offset.x + puff.offset.y * puff.offset.y + puff.offset.z * puff.offset.z - puff.radius * puff.radius;
}

// A frame's clouds seen from `eye`, `seconds` into the session, coloured from the theatre's sky and shown through the
// frame's palette `effects`; with sun lighting on they take the theatre's sunlight from `palette`, the colours before
// the frame's effects, along `sunlight` in the world, and without it a soft light from above. A `draw_distance` in
// kilometres, as the scene's settings give it, brings the distance they fade out by nearer; zero leaves it at range.
cloud_frame frame_clouds(world::theatre const &theatre, colour_table const &palette, channel_tables const &effects, maths::world_position const &eye,
                         double seconds, maths::rotation const &rotation, vec3<double> const &sunlight, bool sun_lighting,
                         double draw_distance = 0);

} // namespace corncob::graphics
