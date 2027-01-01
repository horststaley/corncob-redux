#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "graphics/clouds.h"
#include "graphics/dust_smoke.h"
#include "graphics/prop_vapour.h"
#include "graphics/view_drawing.h"
#include "maths/fixed.h"

// The GPU renderers' geometry: each view's recording gathered into the vertices their shaders draw, in paint order, by
// the CPU renderer's own clipping and pixel rules. The OpenGL and Metal renderers share it.
namespace corncob::gpu {

// Each step of paint order raises depth this much, so that later artwork in the same plane wins, as the CPU
// renderer's depth test lets it, whether it is the same object's or the next one's. A face's depth comes from its
// plane, so faces in one plane agree closely and a small step suffices; strokes, interpolated by the hardware, need
// it too. The raise also stays with the pixel, letting later artwork win up to 0.4% behind earlier, at the cap; the
// scene draws objects far to near, so later artwork is mostly nearer anyway.
inline double constexpr order_step{1e-6};
inline uint32_t constexpr maximum_order{4096};

// While smooth edges are on, a shape's colour carries above its palette index and glow the low 16 bits of its place in
// its pass's paint order, which the order output takes, so that one draw can hold many shapes, and their fringes, each
// left out where something later drew over it. The rest of its place is its run's.
inline unsigned int constexpr order_shift{16};

struct solid_vertex {
  float position[3];
  float plane[3];                                                              // Reciprocal depth across the screen; all 0 for none.
  float anchor;                                                                // Reciprocal depth shared by billboard artwork; 0 for none.
  float bias;
  uint32_t colour;
  uint32_t shading;
};
struct line_vertex {
  float position[3];
  float other[3];
  float corner[2];                                                             // Which end (-1 first, 1 last) and which side.
  float anchor;
  float bias;
  uint32_t colour;
  uint32_t shading;
};
struct point_vertex {
  float position[3];
  float corner[2];                                                             // Which corner of the square, 0 or 1 each way.
  float footprint;
  float bias;
  uint32_t colour;
  uint32_t shading;
};
struct disc_vertex {
  float position[3];
  float corner[2];
  float diameter;
  float anchor;
  float bias;
  uint32_t colour;
  uint32_t shading;
  // A ball's sun lighting, lit as a sphere pixel by pixel: the light's direction and brightest scale, 0 for none.
  float light[4];
  float ambient[3];
  float diffuse[3];
};
struct star_vertex {
  float pixel[2];
  uint32_t colour;
};
// A pixel of a smooth edge's fringe, blended over what is there by its coverage, without writing depth; it passes where
// what is there is no nearer than `nearest`.
struct fringe_vertex {
  float pixel[2];
  float depth;
  float nearest;
  float weight;                                                                // Coverage, out of 1, in 256ths.
  uint32_t colour;
  uint32_t shading;
};
// A cloud's puff, drawn over a rectangle of pixels that holds it.
struct cloud_vertex {
  float rect[4];                                                               // Its pixels' left, top, right and bottom.
  float corner[2];                                                             // Which corner of the rectangle, 0 or 1 each way.
  float offset[3];                                                             // From the eye along the world's axes.
  float shape[4];                                                              // Its radius, squash, density and billows' seed.
  float layer[2];                                                              // Its cloud's base and top above the eye.
};
// A corner of a propeller's disc or of a stretch of wingtip vapour, in camera space.
struct vapour_vertex {
  float position[3];
  float local[2];                                                              // Across the disc from its hub, or across the trail.
  float alpha;
  float colour[3];                                                             // Its levels, and a disc's tips', before haze and effects.
  float rim[3];
  float kind;                                                                  // 0 for a disc, 1 for vapour.
};

// A puff of dust or smoke, drawn over a rectangle of pixels that holds it.
struct smoke_vertex {
  float rect[4];
  float corner[2];
  float offset[3];
  float shape[4];                                                              // Its radius, squash, density and billows' seed.
  float colour[3];                                                             // Its own colour in levels of 255.
};

// What a recorded shape is drawn as, and so by which shader.
enum class drawn_shape : uint8_t {
  polygon,
  line,
  point,
  disc,
  star,
  fringe,
};

// What one view draws, in paint order: each run is a range of one shape's vertices, in one pass of the recording, each
// of which starts with a cleared depth buffer. A pass's fringes, which are drawn over it, come last, but for those that
// its faces surely hide.
struct view_geometry {
  struct run {
    drawn_shape shape;
    unsigned int pass;
    int first;
    int count;
    uint32_t order;                                                            // What its vertices' places in paint order count from.
  };
  std::vector<solid_vertex> polygons;
  std::vector<line_vertex> lines;
  std::vector<point_vertex> points;
  std::vector<disc_vertex> discs;
  std::vector<star_vertex> stars;
  std::vector<fringe_vertex> fringes;
  std::vector<run> runs;
  unsigned int passes{1};
  bool glows{false};                                                           // Whether anything drawn glows.

  void clear() noexcept {
    polygons.clear();
    lines.clear();
    points.clear();
    discs.clear();
    stars.clear();
    fringes.clear();
    runs.clear();
    passes = 1;
    glows = false;
  }
  std::size_t size(drawn_shape const shape) const noexcept {
    switch(shape) {
    case drawn_shape::polygon:
      return polygons.size();
    case drawn_shape::line:
      return lines.size();
    case drawn_shape::point:
      return points.size();
    case drawn_shape::disc:
      return discs.size();
    case drawn_shape::fringe:
      return fringes.size();
    default:
      return stars.size();
    }
  }
  void extend(drawn_shape const shape, unsigned int const pass, std::size_t const before, uint32_t const place) {
    auto const added{static_cast<int>(size(shape) - before)};
    if(added == 0) return;
    uint32_t const order{place & ~0xffffu};
    if(!runs.empty() && runs.back().shape == shape && runs.back().pass == pass && runs.back().order == order) {
      runs.back().count += added;
    } else {
      runs.push_back({shape, pass, static_cast<int>(before), added, order});
    }
  }
};

// How a view is drawn: with smooth edges' fringes, and with each shape's glow, from the recording, packed above its colour;
// the frame's number varies the stipple, which a stroke's fringe leaves where it leaves out the stroke.
struct gather_options {
  bool smooth;
  bool glowing;
  uint32_t frame;
  std::array<uint16_t, 3> const *sun_disc{nullptr};                           // With time-of-day skies, how they colour the sun's disc.
};

// Gathers what view `view_index` of the recording draws.
void gather(graphics::view_drawing const &drawing, unsigned int view_index, graphics::perspective_view const &view, gather_options options,
            view_geometry &result);
// The propeller discs' and vapour's corners, which serve every view.
void gather_vapour(graphics::prop_vapour_frame const &details, std::vector<vapour_vertex> &result);
// The puffs of the clouds, or of the dust and smoke, that may reach the view, farthest first.
void gather_clouds(graphics::cloud_frame const &clouds, graphics::perspective_view const &view, maths::rotation const &rotation,
                   std::vector<cloud_vertex> &result);
void gather_smoke(graphics::smoke_frame const &smoke, graphics::perspective_view const &view, maths::rotation const &rotation,
                  std::vector<smoke_vertex> &result);

} // namespace corncob::gpu
