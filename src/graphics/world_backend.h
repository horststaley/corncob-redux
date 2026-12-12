#pragma once

#include <array>
#include <cstdint>
#include <exception>
#include <span>
#include <string>
#include "graphics/clouds.h"
#include "graphics/depth_raster.h"
#include "graphics/time_of_day.h"
#include "graphics/prop_vapour.h"
#include "graphics/dust_smoke.h"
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
};

// Draws a frame's views from their recording into the output's view rectangles, leaving every other pixel as it was.
class world_backend {
private:
  std::string reason;

protected:
  // Throws std::exception saying why it could not draw.
  virtual void render(world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) = 0;

public:
  virtual ~world_backend() = default;
  // False, having noted why, if it cannot draw this frame; it then draws no more, and the caller draws instead.
  bool draw(world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) noexcept {
    if(!reason.empty()) return false;
    try {
      render(frame, drawing, output);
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
