#pragma once

#include <array>
#include <cstdint>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include "graphics/clouds.h"
#include "graphics/depth_raster.h"
#include "graphics/time_of_day.h"
#include "graphics/prop_vapour.h"
#include "graphics/dust_smoke.h"
#include "graphics/ground_texture.h"
#include "graphics/view_drawing.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "render/video_mode.h"

namespace corncob::graphics {

using shown_colours = std::array<render::rgba_pixel, 16>;

// One frame's views and how they are shown.
struct world_frame {
  render::video_size size;
  std::span<perspective_view const> views;
  maths::rotation rotation;                                                    // The camera's, which places the horizon.
  shown_colours colours;                                                       // The palette after the frame's fades and cycling.
  unsigned int frame;                                                          // Varies the stipple from frame to frame.
  // The full-colour view's target, when a modern look draws in full colour: its palette, effects and haze, which the
  // recording's haze and lighting commands then change as they change it. None draws the original colours.
  colour_target const *full_colour{nullptr};
  std::span<render::rgba_pixel const> sky{};                                   // Its sky and ground colours, as colour_target::sky_colours gives them.
  // With glow on, the frame's sources, which the backend fills over its views, as colour_target::record_glow left them,
  // for colour_target::bloom to spread.
  glow_sources *glow{nullptr};
  // Where aircraft shadows land, the frame's depth buffer and, in the palette's colours, its indexed frame, a value for
  // each pixel, which the backend fills over its views as the CPU renderer leaves them, for the scene to cast the
  // shadows on: each pixel's reciprocal depth from the last pass to draw it, or 0, and its palette index. Either may be
  // empty, and is then not filled.
  std::span<float> surface_depths{};
  std::span<uint8_t> surface_colours{};
  cloud_frame const *clouds{nullptr};                                         // With clouds on, the clouds to draw over the views.
  // Where shadows land with clouds, dust or smoke on, how much of what lies behind each pixel's clouds, dust and smoke
  // shows through them, out of 255, which the backend fills over its views, 255 where there are none, for the scene to
  // weaken the shadows beneath them by. May be empty, and is then not filled. Propeller discs and vapour veil what is
  // behind them alike.
  std::span<uint8_t> cloud_clearness{};
  // With time-of-day skies on, how they colour the sky, the sun and the stars. The sky's colours are then given before
  // the palette's effects, which the backend applies once it has warmed them.
  sky_frame const *skies{nullptr};
  prop_vapour_frame const *prop_vapour{nullptr};                               // With the look on, the discs and vapour to draw over the views.
  smoke_frame const *dust_smoke{nullptr};                                      // With dust and smoke on, the dust and smoke to draw over the views.
  ground_frame const *ground{nullptr};                                         // With the ground texture on, the texture of the views' ground.
  // Drawn to be finished by the backend itself, what it keeps of the views for that instead of handing it back: the
  // depth and, in the palette's colours, the palette indices the frame's shadows land on, and how much of each pixel
  // shows through its clouds, dust, smoke, propeller discs and vapour.
  bool keep_depths{false};
  bool keep_indices{false};
  bool keep_clearness{false};
};

// A pixel of a shadow, cast on the processor, which the backend finishing a frame itself shows where nothing nearer
// hides it, in the order cast: a pixel takes its veil, in full colour, or its level, in the palette's colours, from the
// first of its shadows it shows.
struct shadow_fragment {
  uint16_t x;
  uint16_t y;
  float nearest;                                                               // It shows where the views' depth is at most this.
  // In full colour, its strength out of 256 before clouds veil it, and above it, from bit 16, haze's weight out of 256 on
  // the surface it lies on; in the palette's colours, its level.
  uint32_t data;
};

// The cockpit, for a backend that draws it itself around and over the views it keeps, in place of the layer: the panel's
// pixels in the palette's indices, as the original's 640x350 cockpit image lays them out, of which rows [200, 350) show;
// where its top-left corner goes on the frame and how many of the frame's pixels each of its own spans; each index as
// shown; and the gunsight's strokes, the frame's pixels lit in index 7, already clipped to the view. Any of the frame's
// pixels outside the views that the panel misses show index 0, as the processor shows them: black, but for the
// palette's fading and cycling.
struct cockpit_finish {
  indexed_framebuffer const *panel{nullptr};                                   // None without the cockpit.
  double left{0};
  double top{0};
  double scale{1};
  std::span<render::rgba_pixel const> colours;
  std::span<clip_rectangle const> gunsight;
  // The panel is this one, made once, but for the blocks of 32 columns marked here, in which this frame's panel drawing
  // (instruments, radar, buttons and the rest) drew over it: what a backend made of the panel for an earlier frame, it
  // need only make again in these blocks and in those marked for that earlier frame.
  std::shared_ptr<indexed_framebuffer const> base;
  drawn_rows const *drawn{nullptr};
};

// What the processor hands a backend that finishes a frame itself, from the views it kept: the shadows to darken them
// by, their glow to spread, and the pixels the processor draws over and around them.
struct frame_finish {
  std::span<shadow_fragment const> shadows;
  bool full_colour{false};                                                     // Whether shadows darken by strength, rather than shading by level.
  // In full colour, for each weight of haze from 0 to 256, the hazed, shown colour that what is nearly black lifts
  // towards, and black, as colour_target::darken shades towards them.
  std::span<render::rgba_pixel const> shadow_floors;
  std::span<render::rgba_pixel const> shadow_blacks;
  // In the palette's colours, each index as shown, and black as shown after them, and each index shaded at each level, 16
  // to a level, as colour_target::overlay_shaded shows them.
  std::span<render::rgba_pixel const> shown;
  std::span<render::rgba_pixel const> shaded;
  // With glow on, how far a glow brightens towards white, out of 256, by steps of the square root of its light, as
  // colour_target::bloom spreads it; empty for none.
  std::span<float const> glow_levels;
  // Every pixel of the frame the processor draws, the cockpit panel, its instruments and the gunsight, over and around
  // the views; alpha 0 where the views show instead. A pixel of the third-person view's HUD has an alpha between, and
  // goes over the views by that much of 255, as hud_blend blends it.
  render::framebuffer const *layer{nullptr};
  // For a backend that draws the cockpit itself, instead of the layer, when the frame shows nothing else of the
  // processor's: no third-person HUD, mirror or sharp instruments.
  cockpit_finish const *cockpit{nullptr};
};

// Draws a frame's views from their recording into the output's view rectangles, leaving every other pixel as it was.
class world_backend {
private:
  std::string reason;
  std::uint64_t tickets{0};

  bool attempt(auto const &work) noexcept {
    if(!reason.empty()) return false;
    try {
      work();
      return true;
    } catch(std::exception const &error) {
      reason = error.what();
      if(reason.empty()) reason = "unknown failure";
      return false;
    }
  }

protected:
  // Each throws std::exception saying why it could not draw.
  virtual void render(world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) = 0;
  // Draws as render does, but may leave handing the views back to collect, with the same ticket. Draws at once unless
  // overridden.
  virtual void submit(world_frame const &frame, view_drawing const &drawing, render::framebuffer &output, std::uint64_t /*ticket*/) {
    render(frame, drawing, output);
  }
  virtual void collect(std::uint64_t /*ticket*/) {}
  // Forgets a frame begun and never to be finished, without reading its views back.
  virtual void drop(std::uint64_t /*ticket*/) noexcept {}
  // A backend that finishes frames itself, on the graphics card, says so; it then draws views it keeps, finishes them
  // into a frame of its own, and hands that back on request.
  virtual bool finishes() const noexcept {return false;}
  virtual void keep(world_frame const & /*frame*/, view_drawing const & /*drawing*/) {}
  virtual void complete(frame_finish const & /*finish*/) {}
  virtual void hand_back(render::framebuffer & /*output*/) {}
  // A backend that finishes frames itself and draws the cockpit around them, from the panel's own pixels, says so.
  virtual bool draws_cockpit() const noexcept {return false;}

public:
  virtual ~world_backend() = default;
  // False, having noted why, if it cannot draw this frame; it then draws no more, and the caller draws instead.
  bool draw(world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) noexcept {
    return attempt([&]{render(frame, drawing, output);});
  }
  // Draws a frame in two halves, so that the caller need not wait for the graphics card: begin starts drawing it and
  // gives it a ticket, and finish with that ticket hands its views back into the output and the frame's buffers, which
  // must stay as they are, and live, until then. Finished before anything else is drawn, the views are read back then,
  // with the card long since done with them; anything drawn first costs a read back of them before it, unless the frame
  // is abandoned first. Frames begun before it and never finished are forgotten, and their outputs left as they are, so
  // frames are begun and finished for one caller at a time. Either is false, having noted why, as draw is.
  std::optional<std::uint64_t> begin(world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) noexcept {
    std::uint64_t const ticket{++tickets};
    if(!attempt([&]{submit(frame, drawing, output, ticket);})) return std::nullopt;
    return ticket;
  }
  bool finish(std::uint64_t const ticket) noexcept {
    return attempt([&]{collect(ticket);});
  }
  // Says a frame begun will never be finished, so that its views need not be kept.
  void abandon(std::uint64_t const ticket) noexcept {
    drop(ticket);
  }
  // Whether it can finish frames itself, so that nothing need be read back from the graphics card.
  bool finishes_frames() const noexcept {return reason.empty() && finishes();}
  // Whether it draws the cockpit of the frames it finishes, taking frame_finish's cockpit rather than its layer.
  bool draws_cockpit_itself() const noexcept {return finishes_frames() && draws_cockpit();}
  // Draws a frame's views and keeps them on the card, for finish_kept to finish there, with whatever the processor
  // draws: it hands nothing back. Either is false, having noted why, as draw is.
  bool draw_kept(world_frame const &frame, view_drawing const &drawing) noexcept {
    return attempt([&]{keep(frame, drawing);});
  }
  bool finish_kept(frame_finish const &finish) noexcept {
    return attempt([&]{complete(finish);});
  }
  // Reads the frame it finished last back into the output, as the processor would have finished it.
  bool read_finished(render::framebuffer &output) noexcept {
    return attempt([&]{hand_back(output);});
  }
  // Why it stopped drawing, or nothing while it works.
  std::string const &failure() const noexcept {return reason;}
};

} // namespace corncob::graphics
