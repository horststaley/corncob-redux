#pragma once

#include <array>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>
#include "graphics/world_backend.h"
#include "gpu/frame_finisher.h"
#include "gpu/gl_api.h"
#include "gpu/view_geometry.h"

namespace corncob::gpu {

// Draws the 3D views with OpenGL 3.3 core, or OpenGL ES 3.0, into an offscreen target, then reads them back into the frame.
// Depth is the CPU renderer's reciprocal depth, so nothing has a far plane, and later coplanar artwork wins.
class world_renderer : public graphics::world_backend {
private:
  gl_context &context;
  gl_api api;
  gl_dialect dialect;
  std::string description;                                                     // The context's renderer and version, for reports.
  GLuint framebuffer{0};
  GLuint colour{0};                                                            // A texture, which finishing a frame on the GPU reads.
  GLuint depth{0};
  render::video_size target{0, 0};
  // More of each pixel, beside its colour, in the outputs after it, each a texture made when first needed and sized with
  // the target: while glow is on, its glow out of 255; while smooth edges or aircraft shadows are on, its reciprocal
  // depth as the CPU renderer's depth buffer keeps it, which fringes are tested against and the shadows the scene casts
  // on the CPU read from the last pass; and while shadows are on in the palette's colours, its palette index as the
  // indexed frame keeps it; and while smooth edges are on, in the blending target alone, the shape that last drew the
  // pixel in the pass, which the pass's fringes, drawn after it, are tested against. Smooth edges are drawn in full
  // colour alone, so the last two never go together, and share a place: some OpenGL ES has no more than four outputs.
  std::array<GLuint, output_count> outputs{};
  // While smooth edges are on, the views are drawn first into a target that blends in linear light, as colour_target
  // does: each pixel's linear levels out of 65535, or, where only smaller numbers can be blended, their shares of that,
  // with the same glow and depth; then each view is brought back into sRGB levels in the target above.
  // Fringes are drawn into the blending target's colour and glow alone, through the fringe target, since they read the
  // depth and order outputs. They are drawn at the end of each pass, all together, rather than each where it comes:
  // switching targets is costly on some GPUs, as on Apple's, where each switch stores and reloads every target. A
  // fringe leaves out each pixel a later shape drew over, by the order output, so that it shows as if drawn where it came.
  GLuint work_framebuffer{0};
  GLuint fringe_framebuffer{0};
  GLuint work_colour{0};
  render::video_size work_size{0, 0};
  // While clouds are on, they are drawn over each finished view through the cloud target: the target's colour, and glow
  // beside it, which they veil, but not the depth output, which they read. So are propeller discs and vapour after them.
  GLuint cloud_framebuffer{0};
  // While dust and smoke are on, their puffs are drawn into the smoke layer, each view's own, and then laid over the view
  // through the cloud target.
  GLuint smoke_framebuffer{0};
  GLuint smoke_layer{0};
  render::video_size smoke_size{0, 0};
  // On OpenGL ES an output beside the colour is read through a framebuffer that holds it alone, as its first: Android's
  // emulator refuses to hand back another, for it takes the first one's kind of number for its own.
  GLuint reading_framebuffer{0};
  struct program {
    GLuint id{0};
    GLint frame_size{-1};
    GLint lens{-1};
    GLint rear{-1};
    GLint pixel_scale{-1};
    GLint palette{-1};
    GLint frame{-1};
    GLint horizon{-1};
    GLint full_colour{-1};
    GLint base{-1};
    GLint haze{-1};
    GLint haze_colour{-1};
    GLint haze_scale{-1};
    GLint extent{-1};
    GLint linear_light{-1};
    GLint order{-1};
    // The clouds': the world's axes in camera space, their light, colour and opacity, how near what stays clear is,
    // and over what distances they fade out.
    GLint axes{-1};
    GLint light{-1};
    GLint ambient{-1};
    GLint diffuse{-1};
    GLint brightest{-1};
    GLint cloud_colour{-1};
    GLint opacity{-1};
    GLint clear_distance{-1};
    GLint fade{-1};
    // Time-of-day skies': whether they are on, the sun's direction and how low it stands, its glow and the band beneath
    // it, and the eye's height.
    GLint skies{-1};
    GLint sun{-1};
    GLint sun_low{-1};
    GLint sun_glow{-1};
    GLint sun_band{-1};
    GLint eye_height{-1};
    // Dust and smoke's: the ground's height below the eye, and the most they veil a building, vehicle or aircraft.
    GLint ground{-1};
    GLint see_through{-1};
    // The ground texture's, as graphics::ground_frame gives them.
    GLint ground_texture{-1};
    GLint ground_block{-1};
    GLint ground_eye{-1};
    GLint ground_amounts{-1};
    GLint ground_warm{-1};
    GLint ground_cool{-1};
    GLint ground_ripples{-1};
    GLint ground_relief{-1};
    GLint ground_light{-1};
    GLint ground_ambient{-1};
    GLint ground_diffuse{-1};
    GLint ground_brightest{-1};
    GLint ground_fade{-1};
    GLint ground_colour{-1};
  };
  enum shader_kind : unsigned int {
    background_shader,
    polygon_shader,
    line_shader,
    point_shader,
    disc_shader,
    star_shader,
    fringe_shader,
    cloud_shader,
    vapour_shader,
    smoke_shader,
    veil_shader,
    resolve_shader,
    shader_count,
  };
  std::array<program, shader_count> programs{};
  std::array<GLuint, shader_count> arrays{};
  std::array<GLuint, shader_count> buffers{};
  // What the view being drawn draws, uploaded before the next is gathered: kept only for its room, until the size changes.
  view_geometry geometry;
  // The full-colour look's tables: the palette effects', haze's weights, the sky's colours, where the horizon splits
  // each of the view's rows, and each sRGB level in linear light and back. The blending target's colours are read from
  // the unit after them, the depth output from the one after that, the order output from the next, and the smoke layer
  // from the one after that while it is laid.
  enum table_kind : unsigned int {
    effects_table,
    haze_table,
    sky_table,
    split_table,
    linear_table,
    srgb_table,
    table_count,
  };
  std::array<GLuint, table_count> tables{};
  static unsigned int constexpr work_unit{table_count};
  static unsigned int constexpr depth_unit{table_count + 1};
  static unsigned int constexpr order_unit{table_count + 2};
  static unsigned int constexpr smoke_unit{table_count + 3};

  // One rectangle of an output read back: a view's, from its attachment, into the frame's layout, at the same place in
  // the destination and in a frame-sized copy kept for it.
  struct pixel_read {
    unsigned int buffer;                                                       // The output's, or 0 for the colour.
    GLenum attachment;
    GLenum format;
    GLenum type;
    unsigned int bytes;                                                        // Each pixel's.
    graphics::clip_rectangle bounds;
    std::byte *destination;                                                    // The frame's first pixel.
    std::size_t offset;                                                        // The rectangle's first pixel, in bytes.
  };
  // Where a frame's views go when they are read back, and what then follows from them.
  struct frame_reads {
    render::video_size size{0, 0};
    std::vector<pixel_read> reads;
    render::framebuffer *output{nullptr};
    std::vector<graphics::clip_rectangle> views;
    std::span<uint8_t> clearness;
    bool veiled{false};
    graphics::glow_sources *glow{nullptr};
    std::vector<graphics::clip_rectangle> glowing;
  };
  // A frame begun and not yet finished: where its views go, and, should anything have been drawn over them before it
  // was finished, a copy of each output read back before then.
  struct readback {
    std::uint64_t ticket{0};                                                   // 0 while free.
    frame_reads reads;
    bool kept{false};
    std::array<std::vector<std::byte>, output_count> copies;
  };
  // Two: one waiting to be finished, while the next is begun.
  std::array<readback, 2> readbacks{};
  // The frame begun whose views the targets still hold, unread, if any.
  std::uint64_t unread{0};
  // Finishing frames on the GPU, where the context can, or why it can't; and the views of the frame kept for it.
  std::unique_ptr<frame_finisher> finisher;
  std::string finishing_problem;
  frame_finisher::kept_views kept;

  void resize(render::video_size size);
  void prepare_output(output_kind kind);
  void attach_output(output_kind kind);
  void prepare_work();
  void prepare_clouds();
  void prepare_smoke();
  // Sets the background shader's ground texture for the frame: its own, or none.
  void set_ground(program const &uniforms, graphics::world_frame const &frame);
  void release() noexcept;
  void forget(readback &slot) noexcept;
  // Draws the frame's views into the target, returning which of them glow.
  std::vector<bool> draw_views(graphics::world_frame const &frame, graphics::view_drawing const &drawing);
  // What reading the views back will read, and where it goes; throws if the frame's buffers don't match its size.
  frame_reads plan_reads(graphics::world_frame const &frame, render::framebuffer &output, std::vector<bool> const &glowing) const;
  // Reads them, straight into the frame, or into a readback's copies.
  void read_pixels(frame_reads const &reads, readback *slot);
  // Before anything is drawn over the views of a frame begun and not yet finished, keeps a copy of them.
  void keep_unread();
  // How much of each pixel shows through its clouds, from the views' alpha, and where glow was read.
  static void settle(frame_reads const &reads);
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override;
  void submit(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output, std::uint64_t ticket) override;
  void collect(std::uint64_t ticket) override;
  void drop(std::uint64_t ticket) noexcept override;
  bool finishes() const noexcept override;
  void keep(graphics::world_frame const &frame, graphics::view_drawing const &drawing) override;
  void complete(graphics::frame_finish const &finish) override;
  void hand_back(render::framebuffer &output) override;

public:
  // Compiles its shaders in the context; throws std::runtime_error saying why it cannot draw.
  explicit world_renderer(gl_context &context);
  ~world_renderer() override;
  world_renderer(world_renderer const &) = delete;
  world_renderer &operator=(world_renderer const &) = delete;
  // The context's renderer and version, for reports.
  std::string const &device() const noexcept {return description;}
  // Why frames can't be finished on the card, so that they are read back for the processor to finish; nothing if they can.
  std::string const &finishing_failure() const noexcept {return finishing_problem;}
  // The last frame finished on the GPU, as a texture in its context whose first row is the frame's top, and its size;
  // none before the first.
  GLuint finished_texture() const noexcept {return finisher ? finisher->texture() : 0;}
  render::video_size finished_size() const noexcept {return finisher ? finisher->size() : render::video_size{0, 0};}
};

} // namespace corncob::gpu
