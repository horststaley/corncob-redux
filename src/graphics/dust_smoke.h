#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "maths/fixed.h"
#include "render/framebuffer.h"
#include "world/world.h"

namespace corncob::graphics {

// The player's aircraft as it raises dust and trails smoke: what the session shows of it each frame, for presentation
// only.
struct aircraft_wake {
  vec3<double> position;                                                       // World units.
  vec3<double> velocity;                                                       // World units a second.
  std::array<vec3<double>, 2> wheels{};                                        // Where its main wheels touch, in world units.
  unsigned int damage{0};                                                      // Hits it has taken, as its damage counts them.
  unsigned int aircraft{0};                                                    // Which aircraft it is: its slot among the theatre's objects.
  double compression{0};                                                       // How hard its wheels press: 0 resting on them, 1 the hardest they bear.
  bool on_ground{false};
  bool runway{false};                                                          // On a runway's paving rather than the ground.
};

// A runway's paving, which vehicles raise no dust from: around its centre out to its extents across, in world units, as its collision
// box has them.
struct paving {
  vec3<double> centre;
  vec3<double> extents;
};

// What the renderer remembers from frame to frame of the dust and smoke it draws, on the game's clock: the player's
// aircraft at each step of a fixed grid, so that its trails follow the path it flew and linger once it is left or
// lost, or its path breaks off, as when another aircraft is boarded; the puffs vehicles and burning fragments have put out, where they were, so that those stay where they were
// raised; the touchdowns and explosions it has shown, whose dust and smoke linger; and when each wreck and bomb crater
// was first seen burning, so that its plume rises from then. It changes nothing but what is drawn.
class smoke_memory {
public:
  static double constexpr step{0.05};                                          // Seconds of the game's clock between samples of the aircraft.
  static double constexpr span{3.2};                                           // Seconds it keeps them for, more than any trail reaches back.
  static double constexpr lasting{30};                                         // Seconds it keeps a touchdown or explosion for.
  static unsigned int constexpr most_events{48};
  static unsigned int constexpr most_paths{16};                                // Paths that broke off it keeps at a time.
  // The aircraft at a step of the grid, between the frames on either side of it.
  struct sample {
    vec3<double> position;
    vec3<double> velocity;
    std::array<vec3<double>, 2> wheels;
    unsigned int damage;
    bool on_ground;
    bool runway;
  };
  struct event {
    double seconds;                                                            // When it was first shown.
    vec3<double> position;                                                     // World units: a touchdown's between its wheels.
    vec3<double> velocity;                                                     // World units a second: a touchdown's, at it.
    vec3<double> across;                                                       // From a touchdown's middle to a wheel.
    double strength;                                                           // 0 to 1.
    uint32_t seed;
    bool touchdown;                                                            // A touchdown's dust, or an explosion's smoke.
    bool runway;                                                               // A touchdown on a runway's paving.
  };
  // A puff of dust a vehicle on sand raised, or of smoke a burning fragment trailed, at a step of its source's grid.
  struct wisp {
    double seconds;                                                            // When it was put out.
    vec3<double> position;                                                     // World units: where its source was then.
    vec3<double> velocity;                                                     // World units a second: its source's then.
    double life;                                                               // Seconds it lasts.
    uint32_t seed;
    std::array<double, 3> colour;                                              // Its own colour: a vehicle's dust takes its ground's.
    bool dust;                                                                 // A vehicle's dust, or a fragment's smoke.
  };
  // Notes what a frame `seconds` into the session shows, with the runways' paving in `runways` and the wrecks that burn
  // at the indices `burning` names. A clock that goes back, as a new session's does, forgets everything; a gap of more
  // than a second, or a jump further than the aircraft or a vehicle could have gone, forgets its path.
  void observe(world::theatre const &theatre, std::span<paving const> runways, std::optional<aircraft_wake> const &wake, double seconds,
               std::span<unsigned int const> burning = {});
  // Notes a frame that does not draw dust and smoke, so is not observed: the next frame that does is not taken to follow
  // on from the last, so it joins nothing across what it did not see, such as a vehicle taking another's slot.
  void lapse() noexcept {lapsed = true;}
  // The aircraft at step `index` of the grid, index * step seconds into the session, if it is remembered.
  sample const *at(int64_t index) const noexcept;
  // The same on the paths that broke off before the present one, such as another aircraft's, each kept as long as its
  // trails last: `path` counts back from the newest, 0, to left_paths() - 1.
  size_t left_paths() const noexcept {return left.size();}
  sample const *left_at(size_t path, int64_t index) const noexcept;
  std::span<event const> events() const noexcept {return remembered;}
  std::span<wisp const> wisps() const noexcept {return trailing;}
  // When the wreck or bomb crater in a slot was first seen burning at rest, or minus infinity if it was already burning
  // when first seen, as by a frame that follows on from none, or its plume whole.
  double kindled(unsigned int slot, bool crater) const noexcept;

private:
  // A vehicle or burning fragment in its slot of the theatre's objects, as the last frame that showed it did.
  struct track {
    unsigned int slot;
    world::object_type type{};
    vec3<double> position{0, 0, 0};
    vec3<double> velocity{0, 0, 0};
    double seen{0};                                                            // When that frame was.
    uint16_t timer{0};                                                         // A fragment's, counting down from its start.
  };
  // A wreck burning at rest or a bomb crater in its slot, and when it was first seen.
  struct fire {
    unsigned int slot;
    bool crater;
    uint16_t timer;                                                            // A crater's, counting down from its lifetime.
    double since;
  };
  // A path of the aircraft: the step of its first sample, and its samples.
  struct path {
    int64_t first{0};
    std::deque<sample> samples;
    int64_t end() const noexcept {return first + static_cast<int64_t>(samples.size());}
    sample const *at(int64_t const index) const noexcept {
      return index < first || index >= end() ? nullptr : &samples[static_cast<size_t>(index - first)];
    }
    // Forgets the samples before step `oldest`.
    void trim(int64_t const oldest) {
      while(!samples.empty() && first < oldest) {
        samples.pop_front();
        ++first;
      }
    }
  };
  path present;
  std::vector<path> left;                                                      // Paths that broke off, the oldest first.
  std::vector<event> remembered;
  std::vector<wisp> trailing;
  std::vector<track> tracks;
  std::vector<fire> fires;
  std::vector<std::pair<unsigned int, uint16_t>> exploding;                    // The explosions the last frame showed: their slots and timers.
  std::optional<double> last;                                                  // The last frame's time and aircraft.
  std::optional<aircraft_wake> last_wake;
  bool lapsed{false};                                                          // Whether frames went unobserved since.
};

// One soft puff of dust or smoke: a ball, flattened upright by `squash`, in world units.
struct smoke_puff {
  vec3<double> centre;
  double radius;
  double squash;                                                               // Its height over its width.
  double density;                                                              // How thick it is, 0 to 1.
  std::array<double, 3> colour;                                                // Its own colour in levels of 255, before light, haze and effects.
  double seed;                                                                 // Varies its billows, 0 to 256.
};

// Whether a ground of this colour is sand, which vehicles raise dust from: pale, or yellow to red, and not dark.
bool sandy(render::rgba_pixel const &ground) noexcept;
// The colour of the theatre's ground at a point, as the scene's palette takes it from the tile there.
render::rgba_pixel ground_colour(world::theatre const &theatre, vec3<double> const &position) noexcept;

// The dust and smoke within `range` world units of the eye across the ground, `seconds` into the session: plumes over
// the wrecks that burn, the objects at the indices `burning` names, thinner smoke over fresh bomb craters, trails behind
// burning fragments and dust behind vehicles on sand, which `memory` keeps, a damaged aircraft's smoke and its wheels'
// dust, and the dust and smoke `memory` keeps of touchdowns and explosions. Every puff comes from its source, its step on the clock and the
// theatre's wind alone, so that the same moment always shows the same dust and smoke; the memory says only which steps
// a source has put out: a plume none before its wreck or crater was first seen burning, and the aircraft, once it is
// left or lost, none after.
std::vector<smoke_puff> dust_smoke_field(world::theatre const &theatre, std::span<unsigned int const> burning, smoke_memory const &memory,
                                         std::optional<aircraft_wake> const &wake, vec3<double> const &eye, double seconds, double range);

// The dust and smoke a frame shows, which a backend draws over its views after the clouds: behind anything nearer, and
// over a building, vehicle or aircraft within four fifths of clear_distance, never veiling more than `see_through` of it,
// a limit that eases to full cover by clear_distance, as the clouds' clearing does.
struct smoke_frame {
  static double constexpr range{1'500'000};                                    // World units, 15 km, by which they fade out.
  // World units: how far they reach with a draw distance in kilometres, zero leaving it at range.
  static double visible(double const draw_distance) noexcept {return draw_distance > 0 ? std::min(range, draw_distance * 100'000) : range;}
  struct puff {
    view_point offset;                                                         // From the eye, in model units along the world's axes.
    view_point centre;                                                         // The same in camera space.
    double radius;                                                             // Model units.
    double squash;
    double density;
    std::array<double, 3> colour;
    double seed;
  };
  std::vector<puff> puffs;
  vec3<double> light{0, 0, 1};                                                 // A unit vector towards the light, along the world's axes.
  // As a cloud's: ambient + diffuse * facing for each channel, at most `brightest`.
  std::array<double, 3> ambient{1, 1, 1};
  std::array<double, 3> diffuse{0, 0, 0};
  double brightest{2};
  channel_tables effects{palette_effect_tables([](colour_table &){})};
  double ground{0};                                                            // The ground's height above the eye, in model units.
  static double constexpr clear_distance{250'000};                             // Model units, 5 km.
  static double constexpr see_through{0.6};
  // Model units: they fade out to the field's edge, or to the draw distance where it is nearer.
  double fade_start{500'000};
  double fade_end{750'000};
};
// Where a puff falls in drawing order, the greatest drawn first, as a cloud's puff does.
inline double draw_order(smoke_frame::puff const &puff) noexcept {
  return puff.offset.length_sq() - puff.radius * puff.radius;
}

// A frame's dust and smoke seen from `eye`, lit as the clouds are: by the theatre's sunlight from `palette` along
// `sunlight` with sun lighting on, and by a soft light from above without it, dark at night; shown through the frame's
// palette `effects`. A `draw_distance` in kilometres brings the distance they fade out by nearer; zero leaves it at range.
smoke_frame frame_dust_smoke(world::theatre const &theatre, colour_table const &palette, channel_tables const &effects, std::span<smoke_puff const> puffs,
                             maths::world_position const &eye, maths::rotation const &rotation, vec3<double> const &sunlight, bool sun_lighting,
                             double draw_distance = 0);

} // namespace corncob::graphics
