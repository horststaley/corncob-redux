#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>
#include "graphics/depth_raster.h"
#ifdef N64
#include <array>
#include "maths/fixed.h"
#endif
#include "graphics/full_colour.h"
#include "graphics/raster.h"

namespace corncob::graphics {

// The 3D views' drawing for one frame, recorded in order, so that bands of rows can each draw all of it, at once.
// Drawing it band by band leaves every pixel exactly as drawing it whole would.
class view_drawing {
public:
  struct polygon {
    unsigned int view;
    size_t first;                                                              // Its vertices in `vertices`.
    size_t count;
    colour_index colour;
    std::optional<double> surface_depth;
  };
  struct line {
    unsigned int view;
    view_point from;
    view_point to;
    colour_index colour;
    std::optional<double> surface_depth;
  };
  struct point {
    unsigned int view;
    view_point position;
    colour_index colour;
    double footprint_scale;
  };
  struct disc {
    unsigned int view;
    view_point centre;
    double diameter;
    colour_index colour;
    std::optional<double> surface_depth;
  };
  // A disc lit as a sphere; nothing draws one since living people's heads became the original's flat discs.
  struct ball {
    unsigned int view;
    view_point centre;
    double diameter;
    colour_index colour;
  };
  // A flat overlay pixel, such as a star.
  struct flat_point {
    unsigned int view;
    screen_point position;
    colour_index colour;
  };
  struct haze {
    bool on;
  };
  struct lighting {
    std::optional<sun_light> light;
  };
  struct glow_level {
    uint8_t value;
  };
  struct clear_depth {};
#ifdef N64
  // On the N64 a model's polygons are recorded as the model has them, for the RSP to turn and project
  // (rdp_backend.cpp): the turn and place of the model's points in the camera's space, as scene_renderer gives them,
  // and then each polygon's corners in the model.
  struct model_transform {
    maths::rotation matrix;
    view_point origin;
    std::array<int32_t, 3> reach{};                                            // Its polygons' farthest corner or anchor along each axis.
  };
  struct model_polygon {
    unsigned int view;
    size_t transform;                                                          // Its model_transform's place in the recording.
    maths::fixed_vector const *corners;
    size_t count;
    colour_index colour;
    maths::fixed_vector const *anchor;                                         // Where its depth is taken, if anywhere.
  };
  using command = std::variant<polygon, line, point, disc, ball, flat_point, haze, lighting, glow_level, clear_depth, model_transform, model_polygon>;
#else
  using command = std::variant<polygon, line, point, disc, ball, flat_point, haze, lighting, glow_level, clear_depth>;
#endif

  // Records depth_raster's calls for one view.
  class recorder {
  private:
    view_drawing &list;
    unsigned int view;

  public:
    recorder(view_drawing &list, unsigned int view) : list{list}, view{view} {}
    void polygon(std::span<view_point const> vertices, colour_index colour, std::optional<double> surface_depth = std::nullopt);
    void line(view_point a, view_point b, colour_index colour, std::optional<double> surface_depth = std::nullopt);
    void point(view_point const &position, colour_index colour, double footprint_scale = 1.0);
    void disc(view_point centre, double diameter, colour_index colour, std::optional<double> surface_depth = std::nullopt);
    void ball(view_point centre, double diameter, colour_index colour);
#ifdef N64
    // A polygon of the model last given to transform(), with its depth taken at the anchor, if any.
    void model_polygon(std::span<maths::fixed_vector const> corners, colour_index colour, maths::fixed_vector const *anchor);
#endif
  };

  // Starts a frame drawn in these views, which must stay in place until it has been drawn.
  void begin(std::span<perspective_view const> views);
  // `view` is one of the frame's views.
  recorder in(perspective_view const &view);
  void star(perspective_view const &view, screen_point const &position, colour_index colour);
  void set_haze(bool on);
  void set_light(std::optional<sun_light> const &light);
  // How strongly what is drawn next glows, out of 255; recorded only when it changes, starting from none each frame.
  void set_glow(uint8_t value);
  void clear_depth_buffer();
#ifdef N64
  // The turn and place of the model whose polygons come next; each polygon's corners and anchor, once, for how far
  // they reach; and the model's end.
  void transform(maths::rotation const &matrix, view_point const &origin);
  void reach(std::span<maths::fixed_vector const> corners, maths::fixed_vector const *anchor) noexcept;
  void end_model() noexcept;
  // A model's point in the camera's space, as scene_renderer turns it.
  static view_point model_point(maths::rotation const &matrix, maths::fixed_vector const &point, view_point const &origin) noexcept;
  // A model polygon's corners in the camera's space, and its anchor's depth, if it has one.
  void outline(model_polygon const &shape, std::vector<view_point> &corners, std::optional<double> &surface_depth) const;
#endif

  size_t size() const noexcept {return commands.size();}
  // The recording, in order, for a renderer other than depth_raster, and a polygon's vertices in it.
  std::span<command const> recorded() const noexcept {return commands;}
  std::span<view_point const> outline(polygon const &shape) const noexcept {return {vertices.data() + shape.first, shape.count};}
  // Whether drawing the command takes numbers from the random stream: only stippled colours do, a pixel at a time.
  bool stippled(size_t index) const noexcept;
  // Whether the command changes how later ones draw in full colour (haze, lighting or glow), rather than drawing.
  bool setting(size_t index) const noexcept;
  // Rows of the frame, [first, second), outside which the command draws nothing; all of them for a command that changes how
  // later ones draw.
  std::pair<int, int> rows(size_t index, indexed_framebuffer &target, std::vector<float> &depth, random_source &random) const;
  // Draws commands [first, last) in each band. Given each command's rows(), it skips the bands a command cannot reach rather than
  // clip the command to them. Haze, lighting and glow commands set each band's colour target.
  void draw(size_t first, size_t last, indexed_framebuffer &target, std::vector<float> &depth, std::span<row_band const> bands,
            random_source &random, std::span<std::pair<int, int> const> reach = {}) const;

private:
  std::span<perspective_view const> shown;
  std::vector<command> commands;
  std::vector<view_point> vertices;
  uint8_t glow{0};                                                             // The glow last recorded.
#ifdef N64
  size_t last_transform{0};
  std::array<int32_t, 3> model_reach{};
  mutable std::vector<view_point> model_corners;                               // A model polygon's, as depth_raster draws it.
#endif

  unsigned int index(perspective_view const &view) const noexcept;
  static unsigned int constexpr no_view{~0u};
  // The view of a polygon, line, point, disc, ball or (on the N64) model polygon, which depth_raster draws; no_view
  // for any other command.
  unsigned int shape_view(size_t index) const noexcept;
  void draw_shape(size_t index, depth_raster &raster) const;
};

} // namespace corncob::graphics
