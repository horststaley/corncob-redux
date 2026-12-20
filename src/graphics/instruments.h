#pragma once

#include <cstdint>
#include <vector>
#include "flight/controls.h"
#include "flight/damage.h"
#include "graphics/raster.h"

namespace corncob::graphics {

enum class cockpit_button : uint8_t {
  autopilot,
  hold,
  flaps,
  stall,
  eject,
  complete,
  first_bomb,
  second_bomb,
  third_bomb,
  low_altitude,
  ten_thousand_feet,
  twenty_thousand_feet,
  help,
  damage,
};

void recolour_button(indexed_framebuffer &target, cockpit_button button, colour_index source, colour_index destination);

// The colour the altimeter's 1 and 2 turn at ten and twenty thousand feet.
colour_index constexpr lit_lettering{5};

// The white of a bomb still carried and of the throttle's knob, as the original shows them against the panel's grey.
colour_index constexpr lit_indicator{15};

struct instrument_telemetry {
  flight::aircraft_state const &aircraft;
  flight::control_input controls;
  bool paused{false};
  bool completed{false};
  bool autopilot{false};
  bool low_altitude{false};
  uint16_t timer{0};
  unsigned int bombs{3};
  uint8_t rocket_colour{13};
  flight::damage_state const *damage{nullptr};
  bool slalom{false};
  unsigned int slalom_progress{0};
  // Captures only: false leaves the carried bombs unlit and the throttle's knob undrawn, so that captures can be compared
  // across a change to how they are drawn.
  bool indicators{true};
};

void draw_gunsight(indexed_framebuffer &target, random_source &random, clip_rectangle const &bounds, screen_point const &centre, double scale = 1.0);
// The pixels draw_gunsight lights, as rectangles of columns [left, right) and rows [top, bottom), all in its colour 7;
// those it leaves out of the bounds altogether are left out.
std::vector<clip_rectangle> gunsight_strokes(clip_rectangle const &bounds, screen_point const &centre, double scale = 1.0);

// What the panel's needles and control marks show in a frame, read from the aircraft and the controls.
struct instrument_readings {
  maths::angle altitude{0};                                                    // The long hand; the shorter ones turn a tenth and a hundredth as fast.
  maths::angle altitude_tenths{0};
  maths::angle altitude_hundredths{0};
  maths::angle airspeed{0};
  maths::angle climb{0};
  maths::angle temperature{0};
  maths::angle compass{0};
  maths::angle roll{0};
  maths::angle pitch{0};
  maths::angle oil_pressure{0};
  colour_index oil_colour{13};
  int throttle{0};                                                             // 0 to 200.
  flight::control_input controls;
  bool ten_thousand_feet{false};                                               // The altimeter's 1 and 2 light up at these heights.
  bool twenty_thousand_feet{false};
  bool throttle_knob{true};                                                    // False when the panel leaves its indicators out.
};

// A point on the 640x350 panel, in its pixels: x + 0.5 is the middle of pixel x.
struct panel_point {
  double x;
  double y;
};

// A needle, line or control mark the panel draws from a reading, in the order the panel draws them.
struct instrument_mark {
  enum class form : uint8_t {
    line,
    knob,                                                                      // The throttle's disc, five pixels wide and four high, at start.
  };
  char const *name;
  form shape;
  panel_point start;
  panel_point end;
  pixel_operation operation;
  colour_index colour;
};

// The marks for these readings: on the panel's whole pixels as it draws them, or exactly where the readings fall.
std::vector<instrument_mark> instrument_marks(instrument_readings const &readings, bool exact);

class instrument_panel {
private:
  maths::angle airspeed{0};
  maths::angle temperature{0};
  maths::angle compass{0};
  maths::angle pitch{0};

public:
  // Draws the panel's instruments, without the marks if marks is false, and returns what they read.
  instrument_readings draw(indexed_framebuffer &target, random_source &random, instrument_telemetry const &telemetry, unsigned int frame,
                           bool marks = true);
};

} // namespace corncob::graphics
