#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "resources/geometry_bank.h"
#include "world/world.h"

namespace corncob::graphics {

// The aircraft the player flies, as its propeller disc and wingtip vapour see it.
struct flown_aircraft {
  maths::world_position position{0, 0, 0};
  maths::angles attitude;
  uint16_t throttle{0};                                                        // 0 to 200; the propeller turns above 10.
  bool experimental{false};                                                    // The swept-wing jet, which has no propeller.
  double gravity{0};                                                           // World units a second squared that gravity pulls it down by.
  unsigned int object{0};                                                      // Which of the theatre's objects it is.
};

// How fast the propeller turns, 0 to 1, at a throttle setting: from standing still at 10, as the cockpit's own
// propeller turns, to flat out at 200.
double engine_speed(uint16_t throttle) noexcept;
// The load an aircraft pulls, in multiples of its gravity, along its own `up`: from the acceleration of three positions
// on its path at times t0 < t1 < t2, gravity being `gravity` downwards; world units and seconds.
double load_factor(std::array<vec3<double>, 3> const &positions, std::array<double, 3> const &times, vec3<double> const &up, double gravity) noexcept;
// How strongly the wingtips trail vapour, 0 to 1, at a load: from none below 3.5 times gravity to whole at 6.
double vapour_strength(double load) noexcept;

// The flown aircraft's path as the frames drawn saw it, by the session's game clock, from which its wingtips trail
// vapour in hard turns. It holds nothing but what those frames were given, so the same frames draw the same trails.
class wingtip_vapour {
public:
  static double constexpr lifetime{1.5};                                       // Seconds a trail lasts behind the wingtip.
  static double constexpr baseline{0.1};                                       // Seconds apart of the positions the load is measured over.
  struct sample {
    double time;                                                               // Seconds of the game clock.
    vec3<double> position;                                                     // World units.
    std::array<vec3<double>, 2> tips;                                          // The wingtips, left then right, in world units.
    vec3<double> up;                                                           // The aircraft's own up axis, in the world.
    double load;                                                               // Multiples of gravity; 1 in level flight.
    double strength;                                                           // How strongly vapour formed there, 0 to 1.
  };
  // Adds the aircraft as a frame shows it `seconds` into the session. A frame at the same time, place and attitude adds
  // nothing; one of another aircraft, earlier, more than half a second later, or far from the last or turned from it,
  // even at the same time, starts the path again.
  void advance(flown_aircraft const &aircraft, double seconds);
  void reset() noexcept {samples.clear();}
  // Oldest first, the last the latest frame's.
  std::span<sample const> path() const noexcept {return samples;}

private:
  std::vector<sample> samples;
  unsigned int object{0};                                                      // The aircraft the path is of.
  bool experimental{false};
};

// The propeller discs and wingtip vapour a frame shows, which a backend draws over each finished view, after its
// clouds: translucent triangles in camera space, behind anything nearer, as each view sees them.
struct prop_vapour_frame {
  enum class part : uint8_t {
    disc,
    vapour,
  };
  struct vertex {
    view_point position;                                                       // Camera space, in model units, as the recording's shapes.
    double across;                                                             // A disc's own axes from its hub, -1 to 1, or across a trail, -1 to 1, and 0.
    double up;
    double alpha;                                                              // Its opacity there, before a disc's or a trail's own shape.
    part kind;
  };
  std::vector<vertex> triangles;                                               // Three by three, trails first.
  // Before haze and the palette's effects.
  render::rgba_pixel disc{52, 52, 56};
  render::rgba_pixel tips{226, 186, 52};                                       // The blade tips' paint, ringing the disc.
  render::rgba_pixel vapour{244, 246, 250};
  double opacity{1};                                                           // 1 by day; less by night.
  // The frame's palette effects, a fade or colour cycling, which show them last, in the original colours as in full colour.
  channel_tables effects{palette_effect_tables([](colour_table &){})};
  static double constexpr fade_start{150'000};                                 // Model units, 3 km, from which they fade out.
  static double constexpr fade_end{250'000};                                   // 5 km, nearer than clouds thin to clear for aircraft.

  // A theatre's colours for them: by night dimmer and fainter, as the night stays dark.
  void colour(world::theatre const &theatre, channel_tables const &frame_effects);
  // The disc of a propeller turning at `speed`, 0 to 1, on a model drawn by `matrix` at `origin`, as the scene draws it.
  void add_disc(maths::rotation const &matrix, view_point const &origin, double speed);
  // Trails behind the wingtips along a path, from the eye, `seconds` into the session.
  void add_trails(wingtip_vapour const &vapour, maths::world_position const &eye, maths::rotation const &rotation, double seconds);
};

// The propeller aircraft's model, whose propeller turns in front of its cowling.
inline resources::model_address constexpr propeller_model{0x4aa9};

} // namespace corncob::graphics
