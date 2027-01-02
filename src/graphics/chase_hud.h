#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "flight/controls.h"
#include "graphics/instruments.h"
#include "graphics/raster.h"
#include "render/framebuffer.h"

namespace corncob::graphics {

// The third-person view's HUD: what the cockpit's panel tells the pilot, which that view otherwise lacks, as green
// strokes and lettering over the view, drawn at the frame's own resolution. It changes only what is drawn.

// What the HUD reads in a frame, in the units the panel's dials are marked in.
struct hud_readings {
  double airspeed{0};                                                          // Miles an hour: a hundred to each numeral of the airspeed dial.
  double altitude{0};                                                          // Feet: a hundred to each turn of the altimeter's long hand.
};
hud_readings read_hud(flight::aircraft_state const &aircraft) noexcept;

// A line of the HUD with round ends, in frame pixels: x + 0.5 is the middle of pixel x.
struct hud_stroke {
  panel_point from;
  panel_point to;
};

// A frame's HUD, laid out for its view.
struct hud_drawing {
  std::vector<hud_stroke> strokes;
  double half_width{0};                                                        // Half the width of every stroke, in frame pixels.
  double edge{0};                                                              // How far beyond a stroke its dark edge fades out, in frame pixels.
#ifndef N64
  bool guides{false};                                                          // A walker's guide, in its own colour,
  std::optional<hud_stroke> plate{};                                           // which goes over a dark, half-clear plate: one wide stroke
  double plate_half_width{0};                                                  // of this half width.
#endif
};

// The HUD's size: each unit of its layout is this much of one of the original display's pixels, as the view shows them.
double constexpr hud_scale{0.625};

// The HUD's green, and how dark the edge that keeps it legible over sand and sky is beside a stroke, out of 1.
render::rgba_pixel constexpr hud_green{80, 255, 120};
double constexpr hud_edge_shade{0.55};

// The HUD's rear-view mirror: a picture of what is behind the aircraft, as the cockpit's rear view shows it, in a box
// half as wide as the view, in the middle along its bottom edge, a little lower than the cockpit's. These are the
// frame's pixels it fills, columns [left, right) and rows [top, bottom), and the angle it sees across, in degrees: the
// cockpit's rear view's, 304 pixels across at a focal length of 150.
clip_rectangle hud_mirror_bounds(clip_rectangle const &view) noexcept;
double constexpr hud_mirror_fov{90.7446};

// Lays the HUD out for these readings in a view, around its middle and scaled with it as the gunsight is. With a sight,
// a place in the frame, its cross goes on the pixel there in the gunsight's stead, marking where the guns' rounds go,
// at the size the gunsight's setting multiplies. With the mirror, its box is framed, and a sight that would lie over it
// is left out.
hud_drawing lay_out_hud(hud_readings const &readings, clip_rectangle const &view, std::optional<panel_point> const &sight = std::nullopt,
                        double sight_size = 1.0, bool mirror = false);

#ifndef N64
// What the HUD says to someone on an errand on foot: what to do, and the way to where they do it.
struct walking_guide {
  std::string words;
  // None while there is nowhere to go.
  struct way {
    double bearing{0};                                                         // From straight ahead round to the left, in radians.
    unsigned int steps{0};
  };
  std::optional<way> towards;
  double from_top{0};                                                          // How much of the view's height is above it, below what a touch screen has there.
};
double constexpr guide_depth{26};                                              // How deep it is, in the original display's pixels as the view shows them.
// The guide's gold, which shows against snow, sky and shops with the dark edge round it.
render::rgba_pixel constexpr guide_gold{255, 214, 40};
// Its plate, as dark and as clear as the one that a touch screen's hint has.
render::rgba_pixel constexpr guide_plate{26, 26, 26};
double constexpr guide_plate_cover{0.6};

// Lays the guide out in a line across the middle of a view, along its top or as far down as it says: its words, then an arrow
// that turns to point the way, and how many steps off it is, all on one plate.
hud_drawing lay_out_guide(walking_guide const &guide, clip_rectangle const &view);
#endif

// One pixel over another, as the HUD's pixels go over the frame's, here and on the graphics card alike.
constexpr uint8_t hud_blend(uint8_t const under, uint8_t const over, uint8_t const alpha) noexcept {
  return static_cast<uint8_t>((under * (255u - alpha) + over * static_cast<unsigned int>(alpha) + 127u) / 255u);
}

// Draws rows [top, bottom) of the HUD over the target in a colour, at a strength out of 255, as the palette's fades
// have it. Layered, the target is a frame's own layer over views kept on the graphics card: where it shows the views,
// alpha 0, it takes the HUD's pixel and how much of the views it covers, for the card to blend, and elsewhere, as
// when not layered, the HUD is blended over what the target shows.
void draw_hud(render::framebuffer &target, hud_drawing const &drawing, render::rgba_pixel const &colour, uint8_t strength, bool layered,
              int top, int bottom);

} // namespace corncob::graphics
