#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#include "graphics/depth_raster.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "render/video_mode.h"

namespace corncob::graphics {

// What the 3D views would draw, in camera space before it becomes pixels, for a renderer other than depth_raster.
enum class batch_shape : uint8_t {
  polygon,                                                                     // A fan from the first vertex, as depth_raster fills it.
  line,                                                                        // Two vertices; tapered by distance as depth_raster draws it.
  point,                                                                       // A square footprint, `size` times the usual one.
  disc,                                                                        // `size` is its diameter in model units.
  star,                                                                        // One pixel at the vertex's screen x and y in its view, never depth tested.
};

struct batch_item {
  batch_shape shape;
  colour_index colour;                                                         // A palette index, or above 15 for a stippled colour.
  uint8_t views;                                                               // Bit n: drawn in view n.
  uint32_t first;                                                              // Its vertices in world_batch::vertices.
  uint32_t count;
  uint32_t order;                                                              // Paint order within its object: on equal depth, later wins.
  double size{1.0};
  std::optional<double> anchor{};                                              // A billboard's camera-space depth, before rear-view orientation.
};

// Each pass starts with a cleared depth buffer: the sky's (ground dots, stars and the sun), then the objects'.
struct world_batch {
  std::vector<view_point> vertices;
  std::array<std::vector<batch_item>, 2> passes;
  unsigned int pass{0};
  uint32_t order{0};

  void clear() {
    vertices.clear();
    for(auto &items : passes) items.clear();
    pass = 0;
    order = 0;
  }
  // Each object's paint order starts again.
  void begin_object() noexcept {order = 0;}
  void add(batch_shape const shape, colour_index const colour, uint8_t const views, std::span<view_point const> const points,
           double const size = 1.0, std::optional<double> const anchor = std::nullopt) {
    passes[pass].push_back({
      .shape{shape},
      .colour{colour},
      .views{views},
      .first{static_cast<uint32_t>(vertices.size())},
      .count{static_cast<uint32_t>(points.size())},
      .order{order++},
      .size{size},
      .anchor{anchor},
    });
    vertices.insert(vertices.end(), points.begin(), points.end());
  }
};

using shown_colours = std::array<render::rgba_pixel, 16>;

// One frame's views and how they are shown.
struct world_frame {
  render::video_size size;
  std::span<perspective_view const> views;
  maths::rotation rotation;                                                    // The camera's, which places the horizon.
  shown_colours colours;                                                       // The palette after the frame's fades and cycling.
  unsigned int frame;                                                          // Varies the stipple from frame to frame.
};

// Draws a frame's views from its batch into the output's view rectangles, leaving every other pixel as it was.
class world_backend {
private:
  std::string reason;

protected:
  // Throws std::exception saying why it could not draw.
  virtual void render(world_frame const &frame, world_batch const &batch, render::framebuffer &output) = 0;

public:
  virtual ~world_backend() = default;
  // False, having noted why, if it cannot draw this frame; it then draws no more, and the caller draws instead.
  bool draw(world_frame const &frame, world_batch const &batch, render::framebuffer &output) noexcept {
    if(!reason.empty()) return false;
    try {
      render(frame, batch, output);
      return true;
    } catch(std::exception const &error) {
      reason = error.what();
      if(reason.empty()) reason = "unknown failure";
      return false;
    }
  }
  // Why it stopped drawing, or nothing while it works.
  std::string const &failure() const noexcept {return reason;}
};

} // namespace corncob::graphics
