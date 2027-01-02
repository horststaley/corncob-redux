#pragma once

#include <array>
#include <optional>
#include <utility>
#include "maths/random.h"
#include "flight/aircraft.h"
#include "game/statistics.h"
#include "game/vehicle.h"
#include "resources/geometry_bank.h"
#include "world/world.h"

namespace corncob::game {

// A round's flight, as BULSTRT starts it: along the nose at the airflow's speed and its own, each step sinking a little,
// for as many steps of the simulation as it lasts.
struct round_flight {
  static int16_t constexpr gun_speed{4400};
  static int16_t constexpr cannon_speed{700};
  static int16_t constexpr sink{54};
  static unsigned int constexpr gun_steps{96};
  static unsigned int constexpr cannon_steps{48};
};

struct weapon_controls {
  bool gun{false};
  bool cannon{false};
  bool missile{false};
  bool sustained{false};                                                       // Redux option: aircraft guns ignore the firing-rate average.
};
struct weapon_origin {
  maths::world_position const &position;
  maths::angles const &attitude;
  maths::rotation const &body_to_world;
  int16_t forward_airflow;
  bool on_foot;
  bool remote;
  bool crashed;
};
enum class fragment_pattern {
  outward,
  upward,
  mortar,
  incendiary
};
enum class contact_continuation {
  original_partner,
  fragment_partner
};

// One player's weapons: how hot the guns are, and what is left to fire.
struct weapon_supply {
  unsigned int gun_average{0};
  unsigned int missile_average{0};
  uint32_t gun_ready_tick{0};
  uint32_t missile_ready_tick{0};
  uint32_t bomb_replacement_tick{0};
  unsigned int bombs{3};
  unsigned int pistol_rounds{0};
  bool charge_available{false};
  int16_t muzzle_offset{720};
  int16_t missile_offset{240};
};

// Where a player is watching from, for what goes by the players' distance.
struct combat_viewer {
  maths::world_position position{0, 0, 0};
  bool on_foot{false};
  bool playing{false};
};

struct sound_cues {
  uint32_t gunshots{0};
  uint32_t missiles{0};
  uint32_t explosions{0};
};

class combat {
private:
  resources::geometry_bank const &geometry;
  world::theatre &theatre;
  maths::random_source random;
  flight::time_step tick_step;
  std::array<combat_viewer, 2> viewers;
  uint32_t current_tick{0};
  std::array<vehicle_effects, 2> hit_vehicle_effects;
  uint16_t vehicle_site_rest{300};
  uint16_t crater_arm_timer{2900};
  unsigned int scenery_count;
  unsigned int effect_cursor{0};
  std::array<std::optional<unsigned int>, 2> held_slots;                       // one for each player
  // Two players' weapons, their rounds each from a pool of their own once the second has joined, and the one selected.
  std::array<weapon_supply, 2> supplies;
  std::array<unsigned int, 2> bullet_cursors{0, 0};
  unsigned int selected{0};
  bool two_players{false};                                                     // Whether the second has joined.
  std::vector<uint8_t> firers;                                                 // Over the objects: the player who fired each, counted from 1, or 0.
  sortie_statistics statistics;
  sound_cues cues;
  std::vector<uint64_t> contact_pairs;
  // Scratch for collisions, kept so that each step reuses the memory rather than allocating it again.
  struct overlap_candidate {
    int64_t x;
    int64_t y;
    int64_t z;
    int64_t reach;
    uint32_t index;
  };
  std::vector<uint64_t> along_x;                                               // The present objects along x: each x, offset to be unsigned, over its place in candidate_state.
  std::vector<overlap_candidate> candidate_state;                              // The present objects, in the objects' order; along_x indexes it.
  std::vector<uint64_t> candidate_pairs;
  std::vector<uint64_t> contacts_found;

  std::optional<unsigned int> allocate(bool bullet = false);
  bool overlap_candidates();
  std::optional<overlap_candidate> overlap_candidate_of(uint32_t index) const;
  bool overlap_candidates_hold() const;
  void detonate(unsigned int index);
  void mark_fired(unsigned int index) noexcept;
  unsigned int nearest_viewer(maths::world_position const &position) const noexcept;
  void update_projectile(unsigned int index, flight::time_step step);

public:
  static unsigned int constexpr effect_capacity{320};
  static unsigned int constexpr bullet_capacity{32};
  static unsigned int constexpr bomb_capacity{3};

  combat(resources::geometry_bank const &geometry, world::theatre &theatre, uint32_t seed = 2'949'243u);
  maths::random_source &random_stream() noexcept;
  // The player who fires, arms, rearms and is asked about from now on, 0 or 1; any other number changes nothing.
  void select_player(unsigned int player) noexcept;
  unsigned int selected_player() const noexcept;
  // The player who fired the round, missile or bomb, or planted the charge, that is now at this index; none for the rest.
  std::optional<unsigned int> owner(unsigned int index) const noexcept;
  // Takes away all that isn't one of the world's own objects: aircraft placed since, what was fired, blasts and wreckage.
  void clear_effects() noexcept;
  // Adds a pool of rounds for the second player after every other object, or takes it away again.
  void second_pool(bool wanted);
  void impact_sound() noexcept;
  // What a vehicle met since last asked does to the player, 0 or 1; any other number has nothing, and changes nothing.
  vehicle_effects take_vehicle_effects(unsigned int player = 0);
  void observe_vehicle_site(uint16_t rest) noexcept;
  unsigned int scatter(world::placed_object const &source, unsigned int count, fragment_pattern pattern, flight::time_step step, uint8_t collision_group = 0);
  void shatter(world::placed_object const &source, unsigned int count, bool outward);
  void rearm_person() noexcept;
  std::optional<unsigned int> spawn(world::object_type type, maths::world_position const &position);
  // keeps a slot from being given to another object though its flags are 0: one for the selected player, or none;
  // gives the one it kept before
  std::optional<unsigned int> hold_slot(std::optional<unsigned int> index) noexcept;
  void explosion(maths::world_position const &position, uint16_t damaging_flags = 0);
  bool shoot(weapon_origin const &origin, bool cannon, flight::time_step step);
  bool launch_missile(weapon_origin const &origin, flight::time_step step);
  bool drop_bomb(flight::aircraft_state &aircraft, uint32_t tick, flight::time_step step);
  bool plant_charge(maths::world_position const &position);
  void arm_charges();
  void detonate_object(unsigned int index);
  void fire(weapon_controls const &controls, weapon_origin const &origin, uint32_t tick, flight::time_step step);
  void move(maths::world_position const &observer, flight::time_step step, bool on_foot = false, uint32_t fast_ticks = 0, unsigned int player = 0);
  // The same with each player's own view: a bomb arms far enough from who dropped it, or from the nearest player.
  void move(std::array<combat_viewer, 2> const &players, flight::time_step step, uint32_t fast_ticks);
  void collide(unsigned int a, unsigned int b);
  void collisions(maths::world_position const &observer);
  void advance(maths::world_position const &observer, flight::time_step step);
  contact_continuation damage(unsigned int index, world::placed_object const &attacker, bool aircraft_impact = false);
  void complete(world::placed_object &object);
  void rearm() noexcept;
  sortie_statistics const &stats() const noexcept;
  sound_cues const &sounds() const noexcept;
  unsigned int bomb_supply() const noexcept;
  unsigned int ammunition() const noexcept;
  unsigned int stored_objects() const noexcept;
  void observe_defences(quality_counts const &aaa, quality_counts const &kla);
  weapon_supply const &supply() const noexcept {
    return supplies[selected];
  }
#ifndef N64
private:
  std::optional<maths::world_position> charge_blast;
  // One rule says which wreckage and craters are saved with the world: all, as ever, but for what was fired, planted or broken
  // while the player was on an errand, and whatever comes of that. So each object made since the flight began is marked as it
  // is made: like the shot, charge or blast that brings it about, or, if nothing does, by whether the player is on an errand.
  // No mark is ever changed, and session::snapshot leaves out the marked pieces and craters.
  std::vector<uint8_t> from_errands;                                           // Over the objects: each one's mark.
  std::optional<bool> cause_from_errand;                                       // The mark of what brings about the things made now; none if nothing does.

  // Keeps where a charge planted on an errand goes off, as it does.
  void note_blast(unsigned int index) noexcept;

  // While it lasts, this object is what brings about the things made. One of the world's own brings nothing about.
  class caused_by {
    combat &owner;
    std::optional<bool> before;

  public:
    caused_by(combat &owner, unsigned int index) noexcept;
    ~caused_by();
    caused_by(caused_by const &) = delete;
    caused_by &operator=(caused_by const &) = delete;
  };

public:
  // Where the planted charge that waits to be set off is; none if none does.
  std::optional<maths::world_position> planted_charge() const noexcept;
  // Whether a planted charge, waiting or set off, has yet to go off.
  bool charge_out() const noexcept;
  // Where a charge planted on an errand has gone off since last asked.
  std::optional<maths::world_position> take_charge_blast() noexcept {
    return std::exchange(charge_blast, std::nullopt);
  }
  // Whether what is now at this index was fired, planted or broken on an errand, or comes of something that was.
  bool from_errand(unsigned int index) const noexcept;
  // Takes back what is planted, and has the walking pilot carry a charge.
  void carry_charge() noexcept;
  // Blows up one of the world's own objects that stands for an errand, for good.
  void burst(unsigned int index);
  // Counts an errand as one of the sortie's objectives, with what its quick time adds to the score.
  void count_errand(uint16_t quick_points) noexcept;
#endif
};

bool objects_overlap(world::placed_object const &a, world::placed_object const &b) noexcept;

} // namespace corncob::game
