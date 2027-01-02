#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include "vectorstorm/vector/vector2.h"
#include "maths/continuous.h"
#include "maths/fixed.h"

namespace corncob::resources {
struct world_scenery;
class replacement_bank;
} // namespace corncob::resources

namespace corncob::world {

enum class object_type : uint16_t {
  generator_orb,
  mindbender,
  aircraft,
  radar_dish,
  radar_base,
  runway_piece,
  control_tower,
  ground_crew,
  shard_2,
  shard,
  incendiary_fragment,
  kla_site,
  ground_vehicle,
  vehicle_site,
  forcefield_z1,
  forcefield_x,
  forcefield_y,
  forcefield_z,
  puff,
  explosion,
  bomb,
  missile,
  aa_shell,
  aaa_site,
  kla,
  flotsam_1,
  flotsam_2,
  fuel_dump,
  internal_aircraft,
  propeller,
  bullets,
  survey_marker,
  crater,
  destroyed_fuel_dump,
  tower_doorway,
  runway_end,
  runway_end_1,
  fence_1,
  fence_1a,
  fence_1b,
  barrage_balloon,
  bee_swarm,
  mortar,
  destroyed_generator_orb,
  wire_forcefield_z1,
  wire_forcefield_x,
  wire_forcefield_y,
  wire_forcefield_z,
  rescue_van,
  shell,
  saucer,
  saucer_site,
  tet,
  objective_saucer,
  small_wire_forcefield_x,
  small_wire_forcefield_y,
  small_wire_forcefield_z,
  alien,
  portal,
  small_step_forcefield,
  filled_small_step_forcefield,
  count,
};

enum class object_property : uint16_t {
  temporary = 1,
  discard_when_far = 2,
  collision_callback = 4,
  forcefield = 8,
  runway = 16,
  portal = 32,
  walkable = 64,
  kills_person = 128,
  raised_walking_surface = 256,
  captures_person = 512,
};

enum class object_flag : uint16_t {
  present = 0x0001,
  collision_callback = 0x0008,
  updates = 0x0010,
  player_contact = 0x0020,
  six_hit_attack = 0x0040,
  heavy_attack = 0x0080,
  box_collision = 0x0100,
  objective_complete = 0x0200,
  special = 0x0800,
};

enum class model_pose {
  normal,
  damaged,
  gesture,
  shot,
  paved,
  yellow_explosion,
  red_explosion,
  radar_wreck,
  fuel_wreck,
  blast_crater,
  experimental_aircraft,
  revealed_forcefield,
  distant_hidden,
  editor_cursor,
};

struct motion_profile {
  maths::fixed_vector spin{0, 0, 0};
  int16_t dispersion{0};
  int16_t drag_divisor{0};
  int16_t gravity{0};
};

struct placed_object {
  maths::world_position position{0, 0, 0};
  maths::angles attitude;
  maths::fixed_vector velocity{0, 0, 0};
  object_type type{object_type::generator_orb};
  uint16_t flags{0};
  uint16_t timer{0};
  uint8_t health{0};
  uint8_t collision_group{0};
  motion_profile motion{};
  model_pose pose{model_pose::normal};
  std::optional<uint8_t> portal_colour{};
  std::optional<uint8_t> shard_colour{};
  // A KLA's last steering pass found its target within its quality's lock angle, so it flashes its lock colour.
  bool target_locked{false};
  uint8_t aircraft_parking_flags{0};
  maths::fixed_vector collision_extents{0, 0, 0};
  maths::motion_fraction fraction{};

  unsigned int quality() const noexcept {
    /// Qualities occupy three stored flag bits and index eight-row tuning tables
    return (flags >> 12) & 7u;
  }
  bool has(object_flag const flag) const noexcept {
    /// Common flag meanings apply independently of type-specific overloaded state bits
    return (flags & std::to_underlying(flag)) != 0;
  }
};

struct world_tile {
  unsigned int first_object{0};
  unsigned int object_count{0};
  uint8_t storage_flags{0};
  std::array<uint8_t, 5> packed_colours{};
};

struct sky_parameters {
  maths::angle sun_angle{8192};
  uint16_t first_sun_diameter{120};
  uint16_t second_sun_diameter{112};
  uint8_t sun_colour{14};
  bool stars{false};
};

struct environment_parameters {
  int16_t gravity{-48};
  uint16_t sea_level_density{5957};
  uint16_t atmosphere_height{5957};
};

// A mission on foot in a fork world, won by itself and kept in the career.
enum class errand : uint8_t {
  none,
  lost_presents,                                                               // Find the presents and bring them back to the tree.
  parked_saucer,                                                               // Set off a charge by an empty saucer on the ground.
};

struct mission_start {
  std::string title;
  maths::world_position position{0, 0, 0};
  maths::angle heading{0};
  // The errand that starts there, on foot; none for a mission in an aircraft, as every one of the original's is.
#ifdef N64
  static errand constexpr sends_on{errand::none};
#else
  errand sends_on{errand::none};
#endif
};

// What takes a neighbourhood's forcefields down.
enum class forcefield_rule : uint8_t {
  // The original's, for every original world: none of the neighbourhood's orbs stands, and one lies destroyed.
  any_orb,
  // A fork world's own choice: none of the neighbourhood's orbs whose goal is their own destruction (qualities 0 and 4)
  // stands, and one of them lies destroyed. Orbs with other goals, such as clearing vehicles, don't hold the forcefields.
  target_orbs,
};

// What the world's objective saucers do, and what becomes of one shot down.
enum class saucer_posts : uint8_t {
  // The original's, for every original world: each sleeps or flies by its own strength and health, and falls when shot down.
  none,
  // A fork world's own choice: whatever their strength, all stay at their posts until one is hit, and one shot down bursts
  // in the air.
  asleep,
  // One has been hit: all that are left fly, for the rest of the flight.
  awake,
  // Asleep, and nothing hits or wakes them, while the player is on an errand.
  undisturbed,
};

// Where a world's own saucers fly once awake, in hundredths of a world unit, as positions are.
struct saucer_grounds {
  vec2<int32_t> middle{0, 0};                                                  // What they circle.
  vec2<int32_t> low{0, 0};                                                     // The edges past which they turn back, ...
  vec2<int32_t> high{0, 0};
  int32_t spacing{0};                                                          // ... and how near one another they steer apart.
};

// Where a fork world's errands happen, in hundredths of a world unit, as positions are. Each reach is how far off its
// place still counts.
struct errand_places {
  bool set{false};                                                             // Whether the world has errands; no original one does.
  vec2<int32_t> tree{0, 0};                                                    // Where the presents go.
  int32_t tree_reach{0};
  int32_t present_reach{0};                                                    // From the walking pilot's eye to a present they pick up.
  int32_t blast_reach{0};                                                      // From a charge, along the ground, to the saucer it bursts.
};

struct theatre {
  bool expansion{false};
  static unsigned int constexpr columns{8};
  static unsigned int constexpr rows{8};
  static int32_t constexpr tile_size{32 * 65'536};
  static int32_t constexpr origin{-128 * 65'536};
  std::array<world_tile, columns * rows> tiles{};
  std::vector<placed_object> objects;
  // A bit for each object's slot, set while the slot is known to be empty: its flags are 0. Slots past the bits may hold
  // objects. Only what fills and empties the slots of a running game keeps these, so that passes over the objects can leave
  // out the many empty ones, which cost the N64 a wait for memory each.
  std::vector<uint32_t> empty_slots;
  maths::world_position start{0, 0, 0};
  sky_parameters sky{};
  environment_parameters environment{};
  std::string briefing;
  std::vector<mission_start> missions;
  bool training{false};
  bool slalom{false};
  // The world's own buildings and fittings, drawn, and with boxes that stop the player's aircraft, the walking pilot and the
  // chase camera; never in a saved world's file, but taken again from the theatre when one is loaded. None for the
  // original worlds.
  std::shared_ptr<resources::world_scenery const> scenery;
  // The world's own models of original objects, drawn in their place in this world alone by both renderers, for the
  // picture only, as docs/replacement-models.md describes; taken again from the theatre with its scenery. None for the
  // original worlds.
  std::shared_ptr<resources::replacement_bank const> models;
  // Always any_orb for the original worlds.
  forcefield_rule forcefields{forcefield_rule::any_orb};
  // Always none for the original worlds. The N64 flies no other, so it is fixed there, and its program has no code for more.
#ifdef N64
  static saucer_posts constexpr saucers{saucer_posts::none};
  static saucer_grounds constexpr grounds{};
  static void set_saucers(saucer_posts) noexcept {}
  static void set_saucers(saucer_posts, saucer_grounds const&) noexcept {}
  static errand_places constexpr errands{};
  static void set_errands(errand_places const&) noexcept {}
#else
  saucer_posts saucers{saucer_posts::none};
  saucer_grounds grounds;                                                      // Used only by those awake.
  void set_saucers(saucer_posts const value) noexcept {saucers = value;}
  void set_saucers(saucer_posts const value, saucer_grounds const &over) noexcept {
    saucers = value;
    grounds = over;
  }
  errand_places errands;
  void set_errands(errand_places const &places) noexcept {errands = places;}
#endif
  // What flying saucers circle: the airfield, as the original's do, or the middle of their own grounds.
  vec2<int32_t> saucers_circle() const noexcept {
    if(saucers == saucer_posts::awake) return vec2<int32_t>{grounds.middle};
    return {start.x, start.y};
  }
  // Whether a place is past the edges of the grounds that woken saucers keep to; never in a world whose saucers have none.
  bool past_saucers(maths::world_position const &position) const noexcept {
    return saucers == saucer_posts::awake && (position.x < grounds.low.x || position.x > grounds.high.x
      || position.y < grounds.low.y || position.y > grounds.high.y);
  }

  // The first slot from this one on that may hold an object; the number of slots when none does.
  unsigned int next_object(unsigned int index) const noexcept;
  void mark_slot(unsigned int index, bool empty);
};

inline unsigned int theatre::next_object(unsigned int index) const noexcept {
  auto const count{static_cast<unsigned int>(objects.size())};
  while(index < count) {
    unsigned int const word{index / 32};
    if(word >= empty_slots.size()) return index;
    uint32_t const held{~empty_slots[word] >> (index % 32)};
    if((held & 1u) != 0) return index;
    if(held != 0) return std::min(index + static_cast<unsigned int>(std::countr_zero(held)), count);
    index = (word + 1) * 32;
  }
  return count;
}

// Inline, as the simulation asks it of every object for every object it updates, and of the same observer each time.
inline bool in_active_neighbourhood(maths::world_position const &position, maths::world_position const &observer) noexcept {
  /// UPDATECT streams the four tiles surrounding a half-tile-rounded observer centre
  for(unsigned int axis{0}; axis != 2; ++axis) {
    int const centre{((observer[axis] >> 16) - (theatre::origin >> 16) + 16) / 32};
    int const tile{((position[axis] >> 16) - (theatre::origin >> 16)) / 32};
    if(tile < 0 || tile >= 8 || centre - tile < 0 || centre - tile > 1) return false;
  }
  return true;
}
inline bool second_is_nearer(maths::world_position const &position, maths::world_position const &first, maths::world_position const &second) noexcept {
  /// Whether the second place is nearer than the first, each taken the short way across the world's ends
  auto const distance_squared{[&position](maths::world_position const &place) {
    double sum{0};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      double const delta{static_cast<double>(maths::dword(static_cast<int64_t>(place[axis]) - position[axis]))};
      sum += delta * delta;
    }
    return sum;
  }};
  return distance_squared(second) < distance_squared(first);
}

theatre decode_theatre(std::span<uint8_t const> source);
std::vector<uint8_t> encode_theatre(theatre const &source);
void apply_briefing(theatre &theatre, std::span<uint8_t const> source);
#ifndef N64
// The errand a mission start's line gives after its place and heading; none if it gives none. Throws if there is no such errand.
errand read_errand(std::istream &record);
#endif

} // namespace corncob::world
