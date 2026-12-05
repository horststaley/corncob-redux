#include "runway_detail.h"
#include <algorithm>
#include <ranges>
#include <variant>

namespace corncob::graphics {

std::optional<runway_slab> runway_surface(resources::primitive const &base) {
  /// A runway's authored base slab is its first polygon: a flat rectangle at ground level
  auto const *shape{std::get_if<resources::polygon>(&base)};
  if(!shape || shape->vertices.size() < 3) return std::nullopt;
  if(std::ranges::any_of(shape->vertices, [](auto const &vertex){return vertex.z != 0;})) return std::nullopt;
  auto const [x_min, x_max]{std::ranges::minmax(shape->vertices | std::views::transform([](auto const &vertex){return static_cast<int>(vertex.x);}))};
  auto const [y_min, y_max]{std::ranges::minmax(shape->vertices | std::views::transform([](auto const &vertex){return static_cast<int>(vertex.y);}))};
  if(x_min >= x_max || y_min >= y_max) return std::nullopt;
  return runway_slab{
    .x_min{x_min},
    .x_max{x_max},
    .y_min{y_min},
    .y_max{y_max},
  };
}

runway_artwork runway_detail(runway_slab const &slab) {
  /// Pavement joints, side stripes and edge lines, confined to the slab's rectangle and plane
  runway_artwork result;
  if(slab.x_min >= slab.x_max || slab.y_min >= slab.y_max) return result;
  auto point{[](int const x, int const y){
    return maths::fixed_vector{static_cast<int16_t>(x), static_cast<int16_t>(y), 0};
  }};
  for(int x{slab.x_min}; x < slab.x_max; x += runway_artwork::joint_spacing) {
    result.transverse_joints.push_back({point(x, slab.y_min), point(x, slab.y_max)});
  }
  int const centre{slab.y_min + (slab.y_max - slab.y_min) / 2};
  int const half_width{(slab.y_max - slab.y_min) / 2};
  int const stripe_inset{runway_artwork::stripe_margin + runway_artwork::stripe_width};
  // Longitudinal joints stay clear of the centreline markings and the side stripes.
  // Lengthwise strokes come in joint-spacing segments, so distant parts can be omitted separately.
  auto lengthwise{[&](std::vector<runway_stroke> &strokes, int const y, int const side){
    for(int x{slab.x_min}; x < slab.x_max; x += runway_artwork::joint_spacing) {
      strokes.push_back({point(x, y), point(std::min(x + runway_artwork::joint_spacing, slab.x_max), y), side});
    }
  }};
  for(int offset{runway_artwork::lane_width}; offset < half_width - stripe_inset; offset += runway_artwork::lane_width) {
    lengthwise(result.longitudinal_joints, centre - offset, 0);
    lengthwise(result.longitudinal_joints, centre + offset, 0);
  }
  // Strokes run towards +x, so their left is +y: stripes widen towards the centre and edges away from it.
  if(half_width > 2 * stripe_inset) {
    lengthwise(result.side_stripes, slab.y_min + runway_artwork::stripe_margin, 1);
    lengthwise(result.side_stripes, slab.y_max - runway_artwork::stripe_margin, -1);
  }
  result.edges = {
    {point(slab.x_min, slab.y_min), point(slab.x_max, slab.y_min), -1},
    {point(slab.x_min, slab.y_max), point(slab.x_max, slab.y_max), 1},
  };
  return result;
}

colour_index runway_edge_colour(render::rgba_pixel const &ground) noexcept {
  /// Outline the slab in whichever of black or white stands out from the surrounding ground
  unsigned int const luminance{(299u * ground.red + 587u * ground.green + 114u * ground.blue) / 1000u};
  return luminance >= 128 ? colour_index{0} : colour_index{15};
}

} // namespace corncob::graphics
