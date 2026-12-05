#pragma once

#include <optional>
#include <vector>
#include "maths/fixed.h"
#include "graphics/raster.h"
#include "render/framebuffer.h"
#include "resources/geometry_bank.h"

namespace corncob::graphics {

// A runway model's flat base slab, in model units (half centimetres).
struct runway_slab {
  int x_min;
  int x_max;
  int y_min;
  int y_max;
};

struct runway_stroke {
  maths::fixed_vector from{0, 0, 0};
  maths::fixed_vector to{0, 0, 0};
  int side{0};                                                                 // Widens about the line, or only to its left (1) or right (-1).
};

// Optional presentation-only runway artwork, all in the slab's plane.
struct runway_artwork {
  static colour_index constexpr joint_colour{8};
  static colour_index constexpr stripe_colour{15};
  static int constexpr joint_spacing{1024};                                    // Transverse pavement joints every 20.48 metres.
  static int constexpr lane_width{500};                                        // Longitudinal joints every 10 metres from the centreline.
  static int constexpr stripe_margin{50};                                      // Dark border between each side stripe and the edge.
  static int constexpr stripe_width{75};
  static int constexpr joint_width{16};                                        // Nearby joints are 32 centimetres wide.
  static int constexpr edge_width{25};                                         // Nearby edge lines are half a metre wide.
  std::vector<runway_stroke> transverse_joints;
  std::vector<runway_stroke> longitudinal_joints;
  std::vector<runway_stroke> side_stripes;                                     // Along their outer sides, widening inwards.
  std::vector<runway_stroke> edges;                                            // Along the long edges, widening outwards.
};

std::optional<runway_slab> runway_surface(resources::primitive const &base);
runway_artwork runway_detail(runway_slab const &slab);
colour_index runway_edge_colour(render::rgba_pixel const &ground) noexcept;

} // namespace corncob::graphics
