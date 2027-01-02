#include "combat.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include "maths/integer.h"
#include "game/timing.h"
#include "resources/actor_tables.h"
#include "world/motion.h"

namespace corncob::game {

namespace {

uint16_t flag(world::object_flag const value) noexcept {
  /// Keep common live flags separate from overloaded type-specific bits
  return std::to_underlying(value);
}
bool is_projectile(world::placed_object const &object) noexcept {
  /// Rounds whose contact test looks along their flight
  return object.type == world::object_type::bullets || object.type == world::object_type::missile;
}
std::optional<maths::fixed_vector> separation(maths::world_position const &a, maths::world_position const &b) noexcept {
  /// GETX1 accepts only relative components strictly inside the signed word range
  maths::fixed_vector result{0, 0, 0};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    auto const difference{maths::dword(static_cast<int64_t>(a[axis]) - b[axis])};
    if(std::abs(static_cast<int64_t>(difference)) >= 32'768) return std::nullopt;
    result[axis] = static_cast<int16_t>(difference);
  }
  return result;
}
void offset(world::placed_object &object, maths::rotation const &rotation, maths::fixed_vector const &local) {
  /// Launch positions are transformed in the aircraft's or person's local axes
  auto const delta{maths::transform(rotation, local)};
  for(unsigned int axis{0}; axis != 3; ++axis) object.position[axis] = maths::dword(static_cast<int64_t>(object.position[axis]) + delta[axis]);
}
uint16_t lifetime(unsigned int const frames, flight::time_step const step) noexcept {
  /// UWTADJ compensates initial frame lifetimes for the current physical time step
  return static_cast<uint16_t>(frames * static_cast<unsigned int>(step.normal) / static_cast<unsigned int>(step.elapsed));
}

} // anonymous namespace

bool objects_overlap(world::placed_object const &a, world::placed_object const &b) noexcept {
  /// Retain box contacts and the original asymmetric spherical and fast-projectile predicates
  if((a.type == world::object_type::crater && b.type == world::object_type::aircraft) || (b.type == world::object_type::crater && a.type == world::object_type::aircraft)) return false;
  if(a.collision_group == b.collision_group || !a.has(world::object_flag::present) || !b.has(world::object_flag::present)) return false;
  if(((a.flags | b.flags) & flag(world::object_flag::box_collision)) != 0) {
    return world::boxes_overlap(a.position, a.collision_extents, b.position, b.collision_extents);
  }
  if(((a.flags | b.flags) & flag(world::object_flag::collision_callback)) == 0) return false;
  auto const delta{separation(a.position, b.position)};
  if(!delta) return false;
  uint32_t const distance{maths::magnitude(*delta)};
  uint32_t const ar{static_cast<uint16_t>(a.collision_extents.x)};
  uint32_t const br{static_cast<uint16_t>(b.collision_extents.x)};
  if(!is_projectile(a)) {
    return ar != 0 && br != 0 && distance < (br >= ar ? br : br + ar);
  }
  if(!b.has(world::object_flag::collision_callback)) return false;
  if(std::max(ar, br) >= distance) return true;
  uint32_t const speed{maths::magnitude(a.velocity)};
  int32_t dot{0};
  for(unsigned int axis{0}; axis != 3; ++axis) dot = maths::dword(static_cast<int64_t>(dot) + static_cast<int32_t>((*delta)[axis]) * a.velocity[axis]);
  if(dot >= 0) return false;
  int64_t const cosine{(-static_cast<int64_t>(dot) << 16) / (distance * speed)};
  return cosine >= 45'000 && (distance >> 1) <= speed;
}

combat::combat(resources::geometry_bank const &geometry, world::theatre &theatre, uint32_t const seed) :
  geometry{geometry},
  theatre{theatre},
  random{seed},
  scenery_count{static_cast<unsigned int>(theatre.objects.size())} {
  /// Reserve the original independent effect and bullet pools without ever moving live object indices
  theatre.objects.resize(scenery_count + effect_capacity + bullet_capacity);
  firers.resize(theatre.objects.size());
#ifndef N64
  from_errands.resize(theatre.objects.size());
#endif
  theatre.empty_slots.clear();
  for(unsigned int i{scenery_count}; i != theatre.objects.size(); ++i) theatre.mark_slot(i, true);
  for(unsigned int i{0}; i != scenery_count; ++i) {
    auto &object{theatre.objects[i]};
    auto const &definition{geometry.definition(object.type)};
    object.health = definition.hit_points;
    object.collision_group = definition.collision_group;
    object.motion = definition.motion;
    object.collision_extents = maths::fixed_vector{definition.collision_extents};
  }
}
std::optional<unsigned int> combat::allocate(bool const bullet) {
  /// FINDExp and FINDBUL wrap independent fixed-capacity cursors and fail cleanly when full
  // the second player's rounds come from the first's pool until they have their own
  unsigned int const pool{selected != 0 && theatre.objects.size() > scenery_count + effect_capacity + bullet_capacity ? 1u : 0u};
  auto &cursor{bullet ? bullet_cursors[pool] : effect_cursor};
  unsigned int const count{bullet ? bullet_capacity : effect_capacity};
  unsigned int const begin{scenery_count + (bullet ? effect_capacity + pool * bullet_capacity : 0)};
  for(unsigned int n{0}; n != count; ++n) {
    unsigned int const index{begin + cursor};
    cursor = (cursor + 1) % count;
    if(theatre.objects[index].flags == 0 && index != held_slots[0] && index != held_slots[1]) {
      std::erase_if(contact_pairs, [index](uint64_t pair){return static_cast<uint32_t>(pair >> 32) == index || static_cast<uint32_t>(pair) == index;});
      firers[index] = 0;
#ifndef N64
      from_errands[index] = cause_from_errand.value_or(theatre.saucers == world::saucer_posts::undisturbed);
#endif
      theatre.mark_slot(index, false);
      return index;
    }
  }
  return std::nullopt;
}
void combat::select_player(unsigned int const player) noexcept {
  /// Whose weapons the calls that follow fire, load and count
  if(player < supplies.size()) selected = player;
}
unsigned int combat::selected_player() const noexcept {
  return selected;
}
void combat::mark_fired(unsigned int const index) noexcept {
  /// Only what a player fires is marked, until its slot is taken again
  firers[index] = static_cast<uint8_t>(selected + 1);
}
std::optional<unsigned int> combat::owner(unsigned int const index) const noexcept {
  /// An empty slot is nobody's, whoever last fired from it
  if(index >= firers.size() || firers[index] == 0 || theatre.objects[index].flags == 0) return std::nullopt;
  return firers[index] - 1u;
}
void combat::clear_effects() noexcept {
  for(unsigned int i{scenery_count}; i != theatre.objects.size(); ++i) theatre.objects[i].flags = 0;
}
void combat::second_pool(bool const wanted) {
  /// The pool goes after every other object, so that none changes its place
  unsigned int const first{scenery_count + effect_capacity + bullet_capacity};
  unsigned int const count{first + (wanted ? bullet_capacity : 0)};
  bool const had{theatre.objects.size() > first};
  // room for every list first, so that none grows without the others
  theatre.objects.reserve(count);
  firers.reserve(count);
#ifndef N64
  from_errands.reserve(count);
#endif
  theatre.empty_slots.reserve((count + 31) / 32);
  theatre.objects.resize(count);
  firers.resize(count);
#ifndef N64
  from_errands.resize(count);
#endif
  if(wanted != had) {
    for(unsigned int i{first}; i != first + bullet_capacity; ++i) theatre.mark_slot(i, wanted);
  }
  two_players = wanted;
}
unsigned int combat::nearest_viewer(maths::world_position const &position) const noexcept {
  if(!viewers[1].playing) return 0;
  return !viewers[0].playing || world::second_is_nearer(position, viewers[0].position, viewers[1].position) ? 1 : 0;
}
std::optional<unsigned int> combat::spawn(world::object_type const type, maths::world_position const &position) {
  /// Expand a template into an owned effect slot; CCT scenery remains outside the expiring pool
  auto const index{allocate()};
  if(!index) return std::nullopt;
  auto const &definition{geometry.definition(type)};
  theatre.objects[*index] = {
    .position{maths::world_position{position}},
    .attitude{definition.initial_attitude},
    .velocity{maths::fixed_vector{definition.initial_velocity}},
    .type{type},
    .flags{definition.flags},
    .timer{definition.initial_timer},
    .health{definition.hit_points},
    .collision_group{definition.collision_group},
    .motion{definition.motion},
    .collision_extents{maths::fixed_vector{definition.collision_extents}},
  };
  return index;
}
std::optional<unsigned int> combat::hold_slot(std::optional<unsigned int> const index) noexcept {
  return std::exchange(held_slots[selected], index);
}
void combat::explosion(maths::world_position const &position, uint16_t const damaging_flags) {
  /// STRTBOOM uses a five-frame white/yellow/red model sequence with cause-specific attack flags
  if(auto const index{spawn(world::object_type::explosion, position)}) {
    auto &object{theatre.objects[*index]};
    ++cues.explosions;
    object.velocity.x = maths::word(object.velocity.x + random.below(100) - 50);
    object.velocity.y = maths::word(object.velocity.y + random.below(100) - 50);
    object.velocity.z = maths::word(object.velocity.z + random.below(450));
    object.timer = 5;
    object.flags |= static_cast<uint16_t>(0x8000u | damaging_flags);
  }
}
bool combat::shoot(weapon_origin const &origin, bool const cannon, flight::time_step const step) {
  /// BULSTRT alternates wing muzzles; the finite pistol shares the pool and uses the person's orientation
  auto &supply{supplies[selected]};
  if(origin.on_foot && !origin.remote) {
    supply.muzzle_offset = 0;
    supply.gun_average = 33;
    if(supply.pistol_rounds == 0) return false;
    --supply.pistol_rounds;
  } else if(supply.muzzle_offset == 0) supply.muzzle_offset = 720;
  auto const index{allocate(true)};
  if(!index) return false;
  auto const &definition{geometry.definition(world::object_type::bullets)};
  auto &object{theatre.objects[*index]};
  object = {
    .position{maths::world_position{origin.position}},
    .attitude{origin.attitude},
    .velocity{maths::transform(origin.body_to_world, {maths::word(origin.forward_airflow + (cannon ? round_flight::cannon_speed : round_flight::gun_speed)), 0, 0})},
    .type{world::object_type::bullets},
    .flags{static_cast<uint16_t>(origin.on_foot && origin.remote ? 1 : 9)},
    .timer{lifetime(cannon ? round_flight::cannon_steps : round_flight::gun_steps, step)},
    .collision_group{definition.collision_group},
    .collision_extents{maths::fixed_vector{definition.collision_extents}},
  };
  mark_fired(*index);
  offset(object, origin.body_to_world, {0, supply.muzzle_offset, 0});
  supply.muzzle_offset = maths::negate(supply.muzzle_offset);
  ++cues.gunshots;
  supply.gun_average += 2;
  return true;
}
bool combat::launch_missile(weapon_origin const &origin, flight::time_step const /*step*/) {
  /// STRTMIS launches unguided along the current forward airflow, then its early burn accelerates that velocity
  auto &supply{supplies[selected]};
  if(origin.crashed || (origin.on_foot && !origin.remote)) return false;
  auto const index{spawn(world::object_type::missile, origin.position)};
  if(!index) return false;
  auto &object{theatre.objects[*index]};
  object.attitude = origin.attitude;
  object.velocity = maths::transform(origin.body_to_world, {maths::word(origin.forward_airflow + 125), 0, 0});
  object.timer = 100;
  mark_fired(*index);
  offset(object, origin.body_to_world, {0, supply.missile_offset, 0});
  supply.missile_offset = maths::negate(supply.missile_offset);
  ++cues.missiles;
  supply.missile_average += 5;
  return true;
}
bool combat::drop_bomb(flight::aircraft_state &aircraft, uint32_t const tick, flight::time_step const /*step*/) {
  /// STRTBOMB copies the aircraft pose and preserves the original word-by-word recoil writes
  auto &supply{supplies[selected]};
  if(supply.bombs == 0) return false;
  auto const index{spawn(world::object_type::bomb, aircraft.position)};
  if(!index) return false;
  auto &object{theatre.objects[*index]};
  object.attitude = aircraft.attitude;
  object.flags &= static_cast<uint16_t>(~0xe8u);
  object.timer = 3200;
  std::array<int16_t *, 6> const values{&aircraft.velocity.x, &aircraft.velocity.y, &aircraft.velocity.z,
    &aircraft.body_velocity.x, &aircraft.body_velocity.y, &aircraft.body_velocity.z};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    object.velocity[axis] = static_cast<int16_t>(*values[axis] >> 4);
    unsigned int const recoil{axis * 2};
    bool const borrow{static_cast<uint16_t>(*values[recoil]) < static_cast<uint16_t>(object.velocity[axis])};
    *values[recoil] = maths::word(*values[recoil] - object.velocity[axis]);
    *values[recoil + 1] = maths::word(*values[recoil + 1] - borrow);
  }
  mark_fired(*index);
  offset(object, aircraft.body_to_world, {-500, 0, -500});
  --supply.bombs;
  supply.bomb_replacement_tick = tick;
  return true;
}
bool combat::plant_charge(maths::world_position const &position) {
  /// The one carried assassin charge is stationary and harmless until D releases it
  auto &supply{supplies[selected]};
  if(!supply.charge_available) return false;
  auto const index{spawn(world::object_type::bomb, position)};
  if(!index) return false;
  auto &object{theatre.objects[*index]};
  object.flags = static_cast<uint16_t>((object.flags & ~8u) | 0x804u);
  object.attitude.pitch = static_cast<maths::angle>(-16'384);
  object.velocity = maths::fixed_vector{0, 0, 0};
  mark_fired(*index);
  object.collision_extents.x = 0;
  object.collision_group = 0;
  object.timer = 3200;
  supply.charge_available = false;
  return true;
}
void combat::arm_charges() {
  /// D enlarges the planted charge's collision radius and allows it to fall into a target
  for(unsigned int i{0}; i != theatre.objects.size(); ++i) {
    auto &object{theatre.objects[i]};
    // the other player's charge waits for them
    if(object.type == world::object_type::bomb && object.has(world::object_flag::present) && (object.flags & 4u) != 0 && owner(i).value_or(selected) == selected) {
      object.flags = static_cast<uint16_t>((object.flags | 0xe8u) & ~4u);
      object.collision_extents.x = 6000;
    }
  }
}
void combat::fire(weapon_controls const &controls, weapon_origin const &origin, uint32_t const tick, flight::time_step const step) {
  /// Recovery and fire delays follow the original BIOS-rate counters independently of frame count
  auto &supply{supplies[selected]};
  if(tick >= supply.gun_ready_tick) {
    supply.gun_ready_tick = (tick / 64 + (controls.cannon ? 1 : 2)) * 64;
    if(supply.gun_average != 0) --supply.gun_average;
    if(supply.missile_average != 0) --supply.missile_average;
    // Each shot adds two to the average and each period takes one away, so after about 32 shots the guns fall to half rate.
    // Sustained fire keeps the full rate for aircraft guns (never the pistol). The 32-bullet pool holds a single gun's
    // full-rate stream, since its rounds expire before the 32nd after them is fired, but not two overlapping streams:
    // switching from the machine gun to the cannon mid-burst fills it, and shoot() drops cannon rounds (silently) for
    // about two seconds until older rounds expire. The shared average prevents that in the original by bringing the
    // cannon in at half rate.
    bool const sustained{controls.sustained && !(origin.on_foot && !origin.remote)};
    if((controls.gun || controls.cannon) && (sustained || supply.gun_average <= 32)) shoot(origin, controls.cannon, step);
    // Hold the average at the limit so turning the option off mid-sortie resumes as a hot gun would, not locked out.
    if(sustained) supply.gun_average = std::min(supply.gun_average, 32u);
  }
  if(tick >= supply.missile_ready_tick) {
    supply.missile_ready_tick = (tick / 64 + 2) * 64;
    if(controls.missile && supply.missile_average <= 16) launch_missile(origin, step);
  }
  if(supply.bombs < bomb_capacity && tick - supply.bomb_replacement_tick >= 540u * 64u * static_cast<unsigned int>(step.normal) / static_cast<unsigned int>(step.elapsed)) {
    ++supply.bombs;
    supply.bomb_replacement_tick = tick;
  }
}

maths::random_source &combat::random_stream() noexcept {
  /// Flight damage, active actors and effect constructors consume the same original gameplay stream
  return random;
}
void combat::observe_vehicle_site(uint16_t const rest) noexcept {
  /// VESTTIM leaves the last visited quality's rest interval for its subsequent collision reset
  vehicle_site_rest = rest;
}
vehicle_effects combat::take_vehicle_effects(unsigned int const player) {
  /// Contacts discovered during collision processing feed the next retained actor pass
  return player < hit_vehicle_effects.size() ? std::exchange(hit_vehicle_effects[player], {}) : vehicle_effects{};
}
void combat::impact_sound() noexcept {
  /// BIGBOOM requests impact audio without creating an additional geometric explosion
  ++cues.explosions;
}
unsigned int combat::scatter(world::placed_object const &source, unsigned int const requested, fragment_pattern const pattern, flight::time_step const step, uint8_t const collision_group) {
  /// Emit original fragments and report template-selection attempts, retaining the scratch-pointer side effect needed by paired contacts
  bool const incendiary{pattern == fragment_pattern::incendiary};
  bool const mortar{pattern == fragment_pattern::mortar || collision_group == 3};
  bool const outward{pattern == fragment_pattern::outward};
  unsigned int const count{incendiary || mortar ? requested : random.below(static_cast<uint16_t>(requested / 2)) + requested / 2 + 1};
  unsigned int const present{static_cast<unsigned int>(std::ranges::count_if(theatre.objects, [](auto const &object){
    return object.has(world::object_flag::present) && (object.type == world::object_type::flotsam_1 || object.type == world::object_type::flotsam_2);
  }))};
  if(!incendiary && present + count >= 25) return 0;
  unsigned int attempted{0};
  for(unsigned int n{0}; n != count; ++n) {
    world::object_type type{world::object_type::incendiary_fragment};
    if(!incendiary) {
      // the native routine randomizes a template velocity before overwriting it; consume that draw too
      static_cast<void>(random.below(4000));
      type = mortar || (random.next() & 0x8000u) == 0 ? world::object_type::flotsam_2 : world::object_type::flotsam_1;
    }
    ++attempted;
    auto const index{spawn(type, source.position)};
    if(!index) return attempted;
    auto &object{theatre.objects[*index]};
    // ADD touches only the altitude's low word; it deliberately does not propagate a carry
    object.position.z = maths::dword((static_cast<uint32_t>(source.position.z) & 0xffff0000u) | static_cast<uint16_t>(source.position.z + 750));
    object.flags |= 0x8000u;
    if(incendiary) {
      object.velocity = maths::fixed_vector{maths::word(random.below(300) - 150), maths::word(random.below(300) - 150),
        static_cast<int16_t>(random.below(1200))};
      object.timer = lifetime(150, step);
      object.motion.spin = maths::fixed_vector{static_cast<int16_t>(random.below(4000)), static_cast<int16_t>(random.below(4000)),
        static_cast<int16_t>(random.below(4000))};
    } else {
      object.velocity = maths::fixed_vector{source.velocity};
      object.velocity.x = maths::word(object.velocity.x + random.below(1500) - 750);
      object.velocity.y = maths::word(object.velocity.y + random.below(1500) - 750);
      object.velocity.z = maths::word(object.velocity.z + random.below(outward ? 1500 : 5000) - (outward ? 750 : 0));
      auto const maximum{lifetime(outward ? 18 : 180, step)};
      object.timer = static_cast<uint16_t>(random.below(maximum) + maximum / 4);
      object.collision_group = mortar ? 3 : collision_group;
      if(mortar) {
        object.flags |= 0x30u;
        object.motion.gravity = maths::word(static_cast<uint16_t>(object.motion.gravity) | 0x100u);
      }
    }
  }
  return attempted;
}

void combat::shatter(world::placed_object const &source, unsigned int const requested, bool const outward) {
  /// STRTSHARD leaves spinning fragments on the ground for 6,200 frames, independently of the short-lived flotsam cap
  unsigned int const count{random.below(static_cast<uint16_t>(requested / 2)) + requested / 2 + 1};
  for(unsigned int n{0}; n != count; ++n) {
    auto const type{(random.next() & 0x8000u) == 0 ? world::object_type::shard_2 : world::object_type::shard};
    auto const index{spawn(type, source.position)};
    if(!index) return;
    auto &object{theatre.objects[*index]};
    object.position.z = maths::dword((static_cast<uint32_t>(source.position.z) & 0xffff0000u) | static_cast<uint16_t>(source.position.z + 750));
    object.velocity = maths::fixed_vector{source.velocity};
    object.velocity.x = maths::word(object.velocity.x + random.below(375) - 187);
    object.velocity.y = maths::word(object.velocity.y + random.below(375) - 187);
    object.velocity.z = maths::word(object.velocity.z + random.below(1500) - (outward ? 750 : 0));
    object.timer = 6200;
    object.flags |= 0x8000u;
    object.motion.spin = maths::fixed_vector{static_cast<int16_t>(random.below(4000)), static_cast<int16_t>(random.below(4000)), static_cast<int16_t>(random.below(4000))};
  }
}

void combat::detonate(unsigned int const index) {
  /// Bombs leave low-altitude craters and incendiaries; missiles produce a visual blast and three debris pieces
  auto &object{theatre.objects[index]};
  auto const source{object};
#ifndef N64
  caused_by const cause{*this, index};
#endif
  if(source.type == world::object_type::bomb) {
#ifndef N64
    if(source.has(world::object_flag::special)) charge_blast = maths::world_position{source.position};
#endif
    explosion(source.position, 0x60);
    scatter(source, (source.flags & 2u) != 0 ? 5 : 15, fragment_pattern::incendiary, tick_step);
    object.flags = 0;
    if(source.position.z >= 0 && source.position.z <= 10'000) {
      object = source;
      firers[index] = 0;
      object.type = world::object_type::crater;
      object.position.z = 10;
      object.attitude = {};
      uint16_t const full_lifetime{lifetime(3000, tick_step)};
      crater_arm_timer = static_cast<uint16_t>(full_lifetime - 100u);
      object.timer = (source.flags & 2u) != 0 ? static_cast<uint16_t>(full_lifetime >> 4) : full_lifetime;
      object.flags = source.flags & 0x911u;
#ifndef N64
      // A planted charge's crater stays for good, but for that of one planted on an errand, which snows over as a bomb's does.
      if(from_errand(index)) object.flags &= static_cast<uint16_t>(~flag(world::object_flag::special));
#endif
      object.pose = world::model_pose::blast_crater;
    }
  } else {
    explosion(source.position, 0x20);
    scatter(source, source.type == world::object_type::aa_shell ? 9 : 3, fragment_pattern::outward, tick_step);
    object.flags = 0;
  }
}
void combat::detonate_object(unsigned int const index) {
  /// Timed actor handlers share the same detonation path as direct collision callbacks
  detonate(index);
}
void combat::complete(world::placed_object &object) {
  /// INCONDEST awards an objective once, leaving already-complete anchors untouched
  if(object.has(world::object_flag::objective_complete)) return;
  object.flags |= flag(world::object_flag::objective_complete);
  ++statistics.objectives_completed;
  if(object.type == world::object_type::destroyed_generator_orb && object.quality() == 4) statistics.mark(sortie_status::suicide_objective);
}
contact_continuation combat::damage(unsigned int const index, world::placed_object const &attacker, bool const aircraft_impact) {
  /// Type handlers retain their weapon restrictions and wreck states before applying common hit-point damage
  using enum contact_continuation;
  auto &object{theatre.objects.at(index)};
  if((geometry.definition(object.type).properties & std::to_underlying(world::object_property::forcefield)) != 0) {
    if(object.type == world::object_type::forcefield_x || object.type == world::object_type::forcefield_y
      || object.type == world::object_type::forcefield_z || object.type == world::object_type::forcefield_z1) {
      object.timer = 32'000;
      object.pose = world::model_pose::revealed_forcefield;
    }
    return original_partner;
  }
  if(object.type == world::object_type::barrage_balloon || object.type == world::object_type::bee_swarm) {
    object.timer = 32'000;
    return original_partner;
  }
  if(!object.has(world::object_flag::collision_callback)) return original_partner;
  using enum world::object_type;
#ifndef N64
  // Nothing touches them while the player is on an errand.
  if(object.type == objective_saucer && theatre.saucers == world::saucer_posts::undisturbed) return original_partner;
#endif
  // One hit wakes every saucer at its post.
  if(object.type == objective_saucer && theatre.saucers == world::saucer_posts::asleep) theatre.set_saucers(world::saucer_posts::awake);
  // Slalom changes these collision handlers as well as their geometry: trees are inert; BMRTIM calls GMDEST for the farm.
  if(theatre.slalom && (object.type == shell || object.type == mortar)) return original_partner;
  world::object_type const damage_handler{theatre.slalom && object.type == saucer ? fuel_dump : object.type};
  if(object.type == radar_dish) object.attitude.heading = static_cast<maths::angle>(current_tick * 4u);
  if(object.type == bomb || object.type == missile || object.type == aa_shell) {
    detonate(index);
    return original_partner;
  }
  if(object.type == bullets) {
    scatter(object, 2, fragment_pattern::outward, tick_step, attacker.collision_group & 3u);
    object.flags = 0;
    return original_partner;
  }
  if(object.type == tower_doorway) return original_partner;
  if(object.type == flotsam_1 || object.type == flotsam_2) {
    if(object.collision_group == 3) {
      this->explosion(object.position, 0x20);
      object.flags = 0;
    }
    return original_partner;
  }
  if(object.type == shell) {
    auto const source{object};
    auto const type{static_cast<world::object_type>(resources::shell_contents_qualities[object.quality()].spawn_type)};
    if(auto const spawned{spawn(type, source.position)}) {
      auto &replacement{theatre.objects[*spawned]};
      replacement.flags |= 0xf000u;
      replacement.attitude = source.attitude;
      replacement.position.z = maths::dword((static_cast<uint32_t>(source.position.z) & 0xffff0000u) | static_cast<uint16_t>(geometry.definition(type).initial_altitude));
    }
    object.flags = 0;
    return original_partner;
  }
  if(object.type == mindbender && ((attacker.type != bomb && attacker.type != crater)
    || (object.has(world::object_flag::special) && !attacker.has(world::object_flag::special)))) return original_partner;
  if(object.type == ground_crew && (object.flags & 0x1000u) != 0) return original_partner;
  if(object.type == aircraft && !aircraft_impact && (geometry.definition(attacker.type).properties & std::to_underlying(world::object_property::runway)) != 0) return original_partner;
  bool const vehicle{object.type == ground_vehicle || object.type == rescue_van};
  if(vehicle) object.position.z = 0;
  auto const react_vehicle{[&]{
    auto const nearest{nearest_viewer(object.position)};
    auto const &viewer{viewers[nearest]};
    reset_vehicle(object, viewer.position, vehicle_tier(object, viewer.position), viewer.on_foot, random, hit_vehicle_effects[nearest]);
  }};
  if(object.type == ground_crew && (geometry.definition(attacker.type).properties & std::to_underlying(world::object_property::forcefield)) != 0) return original_partner;
  if(object.type == alien && attacker.type != bullets) return original_partner;
  if(object.type == generator_orb && object.quality() == 4 && !aircraft_impact) return original_partner;
  if(vehicle && object.has(world::object_flag::special)
    && attacker.type != bullets && attacker.type != missile && attacker.type != explosion) {
    react_vehicle();
    return original_partner;
  }
  if(object.type == kla) {
    this->explosion(object.position);
    scatter(object, 9, fragment_pattern::outward, tick_step);
    ++statistics.kla_kills[object.quality()];
    object.flags = 0;
    return original_partner;
  }
  unsigned int const hits{aircraft_impact ? 255u : attacker.has(world::object_flag::heavy_attack) ? 25u
    : attacker.has(world::object_flag::six_hit_attack) ? 6u : 1u};
  uint8_t const remaining{static_cast<uint8_t>(object.health - hits)};
  if(!aircraft_impact && remaining != 0 && (remaining & 0x80u) == 0) {
    object.health = remaining;
    if(object.type == kla_site) object.timer = resources::kla_site_qualities[object.quality()].launch_reset;
    if(object.type == saucer_site && !theatre.slalom) object.timer = resources::saucer_site_qualities[object.quality()].launch_reset;
    if(object.type == vehicle_site) object.timer = static_cast<uint16_t>(vehicle_site_rest * 3u);
    if(vehicle) react_vehicle();
    if(object.type == generator_orb && hits >= 6) shatter(object, 2, false);
    if(object.type == tet) {
      // TETTIM leaves DI pointing at a harmless fragment; SLAM consequently skips the original projectile's callback
      return scatter(object, 2, fragment_pattern::outward, tick_step) != 0 ? fragment_partner : original_partner;
    }
    if(damage_handler == saucer || damage_handler == objective_saucer) object.attitude.roll += static_cast<maths::angle>(hits * 400);
    return original_partner;
  }
  uint8_t const old_health{object.health};
  object.health = 0;
  unsigned int const quality{object.quality()};
  bool const friendly_credit{aircraft_impact || (attacker.collision_group == 0 && (attacker.type == bullets || attacker.type == missile
    || (attacker.type == bomb && (attacker.flags & 2u) == 0)))};
  switch(object.type) {
  case generator_orb:
    ++statistics.orb_kills[quality];
    break;
  case kla:
    ++statistics.kla_kills[quality];
    break;
  case ground_vehicle:
  case rescue_van:
    ++statistics.vehicle_kills[quality];
    break;
  case aaa_site:
    ++statistics.aaa_kills[quality];
    break;
  case kla_site:
  case mortar:
    ++statistics.site_kills[0];
    break;
  case vehicle_site:
  case saucer_site:
    ++statistics.site_kills[quality];
    break;
  case fuel_dump:
  case tet:
  case saucer:
  case objective_saucer:
  case alien:
    ++statistics.resource_kills;
    break;
  default:
    break;
  }
  switch(damage_handler) {
  case generator_orb:
    object.type = destroyed_generator_orb;
    object.flags = static_cast<uint16_t>((object.flags & 0xff00u) | 0x11u);
    scatter(object, 12, fragment_pattern::upward, tick_step);
    shatter(object, 10, false);
    impact_sound();
    break;
  case ground_crew:
    object.flags = static_cast<uint16_t>((object.flags | 0x1000u) & ~8u);
    object.health = old_health;
    if(friendly_credit) ++statistics.friendly_destroyed;
    return original_partner;
  case aircraft:
  case radar_dish:
  case control_tower:
    object.pose = world::model_pose::radar_wreck;
    object.type = destroyed_fuel_dump;
    object.position.z = 3100;
    object.attitude.heading = random.next();
    object.flags = 0x11;
    if(friendly_credit) ++statistics.friendly_destroyed;
    scatter(object, 12, fragment_pattern::upward, tick_step);
    shatter(object, 5, false);
    break;
  case internal_aircraft:
    object.pose = world::model_pose::damaged;
    object.position.z = 0;
    object.velocity = maths::fixed_vector{0, 0, 0};
    object.flags = 1;
    if(friendly_credit) ++statistics.friendly_destroyed;
    scatter(object, 15, fragment_pattern::upward, tick_step);
    shatter(object, 15, false);
    break;
  case fuel_dump:
    object.pose = world::model_pose::fuel_wreck;
    object.type = destroyed_fuel_dump;
    object.flags = 0x11;
    scatter(object, 12, fragment_pattern::upward, tick_step);
    impact_sound();
    break;
  case ground_vehicle:
  case rescue_van:
    {
    int32_t constexpr wreck_height{428};
    object.health = 255;
    this->explosion(object.position);
    scatter(object, 9, fragment_pattern::outward, tick_step);
    object.position.z = wreck_height;
    object.attitude.pitch = 2400;
    object.attitude.roll = 20'000;
    object.flags = static_cast<uint16_t>((object.flags & 0xff00u) | 0x71u);
    object.velocity = maths::fixed_vector{0, 0, 0};
    object.timer = static_cast<uint16_t>(lifetime(800, tick_step) / 4 + 300);
    object.collision_extents = maths::fixed_vector{0, 0, 0};
  }
    break;
  case objective_saucer:
    complete(object);
    [[fallthrough]];
  case saucer:
    object.flags &= static_cast<uint16_t>(~8u);
    this->explosion(object.position);
    scatter(object, 9, fragment_pattern::outward, tick_step);
    if(object.type == objective_saucer && theatre.saucers != world::saucer_posts::none) {
      // One with a post is gone at once, rather than fall on whatever is below.
      object.flags = 0;
      break;
    }
    object.motion.spin = maths::fixed_vector{static_cast<int16_t>(random.below(4000)), static_cast<int16_t>(random.below(4000)),
      static_cast<int16_t>(random.below(4000))};
    break;
  case alien:
    object.position.z = 0;
    object.attitude.pitch = 16'384;
    object.flags &= static_cast<uint16_t>(~0xcu);
    object.motion.gravity = maths::word(static_cast<uint16_t>(object.motion.gravity) & 0xff00u);
    object.velocity.z = 100;
    break;
  case mindbender:
  case tet:
    this->explosion(object.position, 0x20);
    shatter(object, 3, true);
    object.flags = 0;
    if(object.type == tet) return scatter(object, 2, fragment_pattern::outward, tick_step) != 0 ? fragment_partner : original_partner;
    break;
  case kla_site:
  case vehicle_site:
  case aaa_site:
  case saucer_site:
  case mortar:
    this->explosion(object.position);
    scatter(object, object.type == aaa_site ? 4 : 9, object.type == aaa_site ? fragment_pattern::upward : fragment_pattern::outward, tick_step);
    object.flags = 0;
    break;
  default:
    return original_partner;
  }
  return original_partner;
}

void combat::collide(unsigned int const a, unsigned int const b) {
  /// SLAM calls both type handlers in order, even when the first contact changes the first object's flags
  if(!objects_overlap(theatre.objects[a], theatre.objects[b])) return;
  auto const hit{[&](unsigned int const index, unsigned int const attacker){
#ifndef N64
    caused_by const cause{*this, attacker};
#endif
    return damage(index, theatre.objects[attacker]);
  }};
  if(hit(a, b) == contact_continuation::original_partner) hit(b, a);
}
void combat::update_projectile(unsigned int const index, flight::time_step const step) {
  /// Timed handlers alter live velocity and model state before the next generic movement pass
  auto &object{theatre.objects[index]};
  using enum world::object_type;
  double const ratio{step.seconds > 0 ? step.seconds / timing::seconds_per_step : 1.0};
  switch(object.type) {
  case explosion:
    if(object.timer <= 3) object.pose = object.timer <= 2 ? world::model_pose::red_explosion : world::model_pose::yellow_explosion;
    break;
  case missile:
    // One fired level sinks at a constant rate, and stops at the ground only if a step ends exactly there, which goes by the
    // frame rate. With two players it always goes off there; one player's game keeps to how it was.
    if(two_players && object.position.z < 0) object.position.z = 0;
    if(object.position.z == 0) {
      detonate(index);
      return;
    }
    if(object.timer >= 89 && maths::magnitude(object.velocity) <= 3000) {
      if(step.seconds > 0) {
        auto const velocity{vec3<double>{object.velocity} + object.fraction.velocity};
        maths::accelerate(object.velocity, velocity * (std::pow(1000.0 / 890.0, ratio) - 1), object.fraction.velocity);
      } else {
        for(unsigned int axis{0}; axis != 3; ++axis) object.velocity[axis] = maths::word(static_cast<int32_t>(object.velocity[axis]) * 1000 / 890);
      }
    }
    break;
  case bomb:
    if((object.flags & 4u) != 0) return;
    if(object.position.z <= 0) {
      detonate(index);
      return;
    }
    {
    auto const dropper{owner(index)};
    auto const delta{vec3<int64_t>{object.position} - vec3<int64_t>{viewers[dropper ? *dropper : nearest_viewer(object.position)].position}};
    if(delta.length_sq() >= 12'800ll * 12'800) object.flags |= 0xe8u;
    auto const speed{maths::magnitude(object.velocity)};
    if(step.seconds > 0) {
      auto const velocity{vec3<double>{object.velocity} + object.fraction.velocity};
      auto change{velocity * (1 / (1 + speed * ratio / 4630.0) - 1)};
      change.z -= 54 * ratio;
      maths::accelerate(object.velocity, change, object.fraction.velocity);
    } else {
      for(unsigned int axis{0}; axis != 3; ++axis) {
        object.velocity[axis] = maths::word(object.velocity[axis]
            - static_cast<int32_t>(object.velocity[axis]) * speed / 4630 - (axis == 2 ? 54 : 0));
      }
    }
  }
    break;
  case crater:
    if(object.has(world::object_flag::special)) {
      if(step.clock_tick) ++object.timer;
      object.flags |= 0xe0u;
    } else if(object.timer <= crater_arm_timer) object.flags |= 0xe0u;
    break;
  case incendiary_fragment:
    if(static_cast<uint16_t>(object.position.z) == 0) {
      auto const source{object};
      this->explosion(source.position, 0x20);
      scatter(source, 3, fragment_pattern::upward, step);
      object.flags = 0;
    }
    break;
  case flotsam_1:
  case flotsam_2:
    if(object.position.z == 0) object.flags = 0;
    break;
  default:
    break;
  }
  static_cast<void>(step);
}
void combat::move(maths::world_position const &observer, flight::time_step const step, bool const on_foot, uint32_t const fast_ticks, unsigned int const player) {
  /// One player's view, for everything, what the other fired too
  move({combat_viewer{maths::world_position{observer}, on_foot, player == 0}, combat_viewer{maths::world_position{observer}, on_foot, player == 1}}, step, fast_ticks);
}
void combat::move(std::array<combat_viewer, 2> const &players, flight::time_step const step, uint32_t const fast_ticks) {
  /// Advance independent effect/bullet lifetimes and retain fixed pool indices for collisions and later saves
  tick_step = step;
  viewers = players;
  current_tick = fast_ticks;
  // Slots emptied since the last step are found so here, and left out of every pass until they are taken again.
  for(unsigned int i{theatre.next_object(scenery_count)}; i < scenery_count + effect_capacity; i = theatre.next_object(i + 1)) {
    auto &object{theatre.objects[i]};
    if(object.flags == 0) {
      theatre.mark_slot(i, true);
      continue;
    }
#ifndef N64
    caused_by const cause{*this, i};
#endif
    object.flags &= 0x7fffu;
    if(object.timer == 0 || (object.timer & 0x8000u) != 0) {
      if((static_cast<uint16_t>(object.motion.gravity) & 0xff00u) != 0) explosion(object.position, 0x20);
      object.flags = 0;
      continue;
    }
    if(step.clock_tick) --object.timer;
    if(object.type != world::object_type::bomb || (object.flags & 4u) == 0) {
      world::advance_motion(object, geometry.definition(object.type).rotate_below_tier != 0, random, step);
    }
    update_projectile(i, step);
  }
  for(unsigned int i{theatre.next_object(scenery_count + effect_capacity)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    auto &object{theatre.objects[i]};
    if(object.flags == 0) {
      theatre.mark_slot(i, true);
      continue;
    }
    if(object.timer == 0 || (object.timer & 0x8000u) != 0) {
      object.flags = 0;
      continue;
    }
    if(step.clock_tick) --object.timer;
    for(unsigned int axis{0}; axis != 3; ++axis) {
      if(step.clock_tick) object.velocity[axis] = maths::word(object.velocity[axis] + random.below(40) - 20);
      int16_t const displacement{maths::word(object.velocity[axis] - (axis == 2 ? round_flight::sink : 0))};
      if(step.seconds > 0) {
        object.position[axis] = maths::dword(static_cast<int64_t>(object.position[axis])
          + maths::accumulate((displacement + object.fraction.velocity[axis]) * step.seconds / timing::seconds_per_step, object.fraction.position[axis]));
      } else {
        object.position[axis] = maths::dword(static_cast<int64_t>(object.position[axis])
          + maths::rounded_divide(static_cast<int32_t>(displacement) * step.elapsed, step.normal));
      }
    }
    if(object.position.z < 0) {
      object.position.z = 0;
      object.velocity = maths::fixed_vector{0, 0, 0};
      object.timer = 0;
      if(auto const puff{spawn(world::object_type::puff, object.position)}) theatre.objects[*puff].timer = 7;
    }
  }
}
// The pairs of present objects, a before b, that objects_overlap could find touching, in the order the pairs come: those
// whose positions differ on no axis by more than both their reaches and 2. Each reach is the most of the object's box
// extents and radius, and for bullets and missiles twice their speed and 1, which a fast round's test allows; magnitude's
// square root is never more than 2 below the true root's whole part, except that it gives 32767 for squares of 2^30 and
// more, and then each axis differs by under 32768, as separation requires, while touching needs reaches whose sum and 2
// make at least 32769. Empty, and false, when a position comes near the edge of the 32 bits whose differences
// objects_overlap wraps.
bool combat::overlap_candidates() {
  auto const &objects{theatre.objects};
  auto &pairs{candidate_pairs};
  candidate_state.clear();
  along_x.clear();
  pairs.clear();
  int64_t widest{0};
  // The objects stay where they are while the lists grow, so their count and place are read once.
  auto const *const placed{objects.data()};
  uint32_t const count{static_cast<uint32_t>(objects.size())};
  for(uint32_t index{theatre.next_object(0)}; index != count; index = theatre.next_object(index + 1)) {
    if(!placed[index].has(world::object_flag::present)) continue;
    auto const candidate{overlap_candidate_of(index)};
    if(!candidate) return false;
    // Within 2^30 of the origin, each x is a 32-bit number.
    along_x.push_back(uint64_t{static_cast<uint32_t>(candidate->x) ^ 0x8000'0000u} << 32 | candidate_state.size());
    candidate_state.push_back(*candidate);
    widest = std::max(widest, candidate->reach);
  }
  // In any order along x the scan finds the same pairs, which are put in order after it.
  std::ranges::sort(along_x);
  auto const x_of{[](uint64_t const key){return static_cast<int64_t>(static_cast<int32_t>(static_cast<uint32_t>(key >> 32) ^ 0x8000'0000u));}};
  for(size_t i{0}; i != along_x.size(); ++i) {
    auto const &a{candidate_state[static_cast<uint32_t>(along_x[i])]};
    for(size_t j{i + 1}; j != along_x.size() && x_of(along_x[j]) - a.x <= a.reach + widest + 2; ++j) {
      auto const &b{candidate_state[static_cast<uint32_t>(along_x[j])]};
      int64_t const limit{a.reach + b.reach + 2};
      if(b.x - a.x > limit || std::abs(b.y - a.y) > limit || std::abs(b.z - a.z) > limit) continue;
      pairs.push_back(static_cast<uint64_t>(std::min(a.index, b.index)) << 32 | std::max(a.index, b.index));
    }
  }
  std::ranges::sort(pairs);
  return true;
}
// The present object's position and reach for the pairs' search; none near the edge of the positions' range.
std::optional<combat::overlap_candidate> combat::overlap_candidate_of(uint32_t const index) const {
  auto const &object{theatre.objects[index]};
  int64_t constexpr edge{int64_t{1} << 30};
  for(unsigned int axis{0}; axis != 3; ++axis) {
    if(std::abs(static_cast<int64_t>(object.position[axis])) >= edge) return std::nullopt;
  }
  int64_t reach{std::max({static_cast<int64_t>(static_cast<uint16_t>(object.collision_extents.x)), static_cast<int64_t>(static_cast<uint16_t>(object.collision_extents.y)),
                          static_cast<int64_t>(static_cast<uint16_t>(object.collision_extents.z))})};
  if(is_projectile(object)) reach = std::max(reach, 2 * static_cast<int64_t>(maths::magnitude(object.velocity)) + 1);
  return overlap_candidate{object.position.x, object.position.y, object.position.z, reach, index};
}
// Whether the pairs overlap_candidates last found still hold every pair that could touch: no object present now that
// wasn't then, and none moved or reaching further. Objects gone since leave only pairs that are passed over.
bool combat::overlap_candidates_hold() const {
  auto const &objects{theatre.objects};
  size_t then{0};
  auto const *const placed{objects.data()};
  uint32_t const count{static_cast<uint32_t>(objects.size())};
  for(uint32_t index{theatre.next_object(0)}; index != count; index = theatre.next_object(index + 1)) {
    if(!placed[index].has(world::object_flag::present)) continue;
    while(then != candidate_state.size() && candidate_state[then].index < index) ++then;
    if(then == candidate_state.size() || candidate_state[then].index != index) return false;
    auto const &before{candidate_state[then]};
    auto const &position{placed[index].position};
    if(position.x != before.x || position.y != before.y || position.z != before.z) return false;
    auto const now{overlap_candidate_of(index)};
    if(!now || now->reach > before.reach) return false;
  }
  return true;
}

void combat::collisions(maths::world_position const &/*observer*/) {
  /// Detect new contacts every substep; persistent overlap damage retains its game-time cadence.
  auto &contacts{contacts_found};
  contacts.clear();
  bool collided{false};
  // The pair of objects a and b, a before b: whether a stays present to meet the objects after b.
  auto meet{[&](unsigned int const a, unsigned int const b) {
    if(tick_step.seconds > 0) {
      if(!objects_overlap(theatre.objects[a], theatre.objects[b])) return true;
      uint64_t const pair{static_cast<uint64_t>(a) << 32 | b};
      contacts.push_back(pair);
      if(!tick_step.clock_tick && std::binary_search(contact_pairs.begin(), contact_pairs.end(), pair)) return true;
    }
    bool const projectile{is_projectile(theatre.objects[b])};
    unsigned int const first{projectile ? b : a};
    unsigned int const second{projectile ? a : b};
    // collide does nothing to a pair it doesn't find touching, so such a pair needn't have the pairs found again; a pair in
    // the order already tested touching needn't be tested again.
    if((projectile || tick_step.seconds <= 0) && !objects_overlap(theatre.objects[first], theatre.objects[second])) return true;
    collided = true;
    collide(first, second);
    return theatre.objects[a].has(world::object_flag::present);
  }};
  // Every pair of present objects after a and b, as the original meets them.
  auto meet_after{[&](unsigned int const a, unsigned int const b) {
    for(unsigned int first{a}; first < theatre.objects.size(); ++first) {
      if(!theatre.objects[first].has(world::object_flag::present)) continue;
      for(unsigned int second{first == a ? b + 1 : first + 1}; second < theatre.objects.size(); ++second) {
        if(!theatre.objects[second].has(world::object_flag::present)) continue;
        if(!meet(first, second)) break;
      }
    }
  }};
  // Only pairs that could overlap need meeting, as collide does nothing to the others. Each meeting that reaches collide
  // may move or add objects, and then the pairs after it are found again, at most most_rebuilds times in one step: a
  // meeting that would need more sends the rest of the step through every pair, as the original meets them, so that a
  // step of many contacts costs little more than it did.
  unsigned int constexpr most_rebuilds{8};
  unsigned int rebuilds{0};
  auto const &pairs{candidate_pairs};
  if(overlap_candidates()) {
    for(size_t next{0}; next != pairs.size();) {
      auto const a{static_cast<unsigned int>(pairs[next] >> 32)};
      auto const b{static_cast<unsigned int>(pairs[next] & 0xffff'ffffu)};
      ++next;
      if(!theatre.objects[a].has(world::object_flag::present) || !theatre.objects[b].has(world::object_flag::present)) continue;
      collided = false;
      meet(a, b);
      if(collided && !overlap_candidates_hold()) {
        uint64_t const met{pairs[next - 1]};
        if(++rebuilds > most_rebuilds || !overlap_candidates()) {
          // After many contacts, or near the edge of the positions' range.
          meet_after(a, b);
          break;
        }
        next = static_cast<size_t>(std::ranges::upper_bound(pairs, met) - pairs.begin());
      }
    }
  } else {
    meet_after(0, 0);
  }
  contact_pairs.swap(contacts);
}
void combat::advance(maths::world_position const &observer, flight::time_step const step) {
  /// Standalone weapon checks use the same movement/contact stages as the live session
  move(observer, step);
  collisions(observer);
}
void combat::rearm_person() noexcept {
  /// Every ejection supplies the native twenty pistol rounds and one assassin charge
  supplies[selected].pistol_rounds = 20;
  supplies[selected].charge_available = true;
}
void combat::rearm() noexcept {
  /// Boarding resets the aircraft's three-bomb supply, leaving carried pistol ammunition separate
  supplies[selected].bombs = bomb_capacity;
}
sortie_statistics const &combat::stats() const noexcept {
  /// Present shared destruction and objective totals to the campaign/scoring owner
  return statistics;
}
sound_cues const &combat::sounds() const noexcept {
  /// Monotonic event counters let audio consume actual successful launches and blasts without owning simulation state
  return cues;
}
unsigned int combat::bomb_supply() const noexcept {
  /// Report remaining aircraft bombs for cockpit indicators
  return supplies[selected].bombs;
}
unsigned int combat::ammunition() const noexcept {
  /// The on-foot pistol has twenty shots rather than the aircraft's replenishing gun counter
  return supplies[selected].pistol_rounds;
}

void combat::observe_defences(quality_counts const &aaa, quality_counts const &kla) {
  /// INITNUMBERS records the distribution at each new weighted local-defence maximum
  auto weighted{[](quality_counts const &counts){
    uint16_t sum{0};
    for(unsigned int q{0}; q != counts.size(); ++q) sum = static_cast<uint16_t>(sum + (q + 1) * counts[q]);
    return sum;
  }};
  if(weighted(aaa) > weighted(statistics.peak_aaa)) statistics.peak_aaa = aaa;
  if(weighted(kla) > weighted(statistics.peak_kla)) statistics.peak_kla = kla;
}
unsigned int combat::stored_objects() const noexcept {
  /// Distinguish persistent theatre records from the fixed transient pools
  return scenery_count;
}

#ifndef N64
namespace {

// A charge somebody planted, which has yet to go off.
bool is_charge(world::placed_object const &object) noexcept {
  return object.type == world::object_type::bomb && object.has(world::object_flag::present) && object.has(world::object_flag::special);
}

} // anonymous namespace

combat::caused_by::caused_by(combat &owner, unsigned int const index) noexcept : owner{owner}, before{owner.cause_from_errand} {
  owner.cause_from_errand = index < owner.scenery_count ? std::nullopt : std::optional{owner.from_errand(index)};
}
combat::caused_by::~caused_by() {
  owner.cause_from_errand = before;
}
std::optional<maths::world_position> combat::planted_charge() const noexcept {
  for(auto const &object : theatre.objects) {
    if(is_charge(object) && (object.flags & 4u) != 0) return maths::world_position{object.position};
  }
  return std::nullopt;
}
bool combat::charge_out() const noexcept {
  return std::ranges::any_of(theatre.objects, is_charge);
}
bool combat::from_errand(unsigned int const index) const noexcept {
  return index < from_errands.size() && from_errands[index] != 0;
}
void combat::carry_charge() noexcept {
  for(auto &object : theatre.objects) {
    if(is_charge(object)) object.flags = 0;
  }
  supplies[selected].charge_available = true;
}
void combat::burst(unsigned int const index, maths::world_position const &blast) {
  /// Several blasts across its width, its debris and its pieces; all of them harmless to whoever watches
  auto &object{theatre.objects.at(index)};
  auto const source{object};
  object.flags = 0;
  theatre.mark_slot(index, true);
  for(vec2<int32_t> const &off : {vec2<int32_t>{0, 0}, vec2<int32_t>{4500, 1500}, vec2<int32_t>{-3500, 3500}, vec2<int32_t>{-1000, -5000}}) {
    explosion({maths::dword(static_cast<int64_t>(source.position.x) + off.x), maths::dword(static_cast<int64_t>(source.position.y) + off.y), source.position.z}, 0x20);
  }
  scatter(source, 12, fragment_pattern::upward, tick_step);
  shatter(source, 12, false);
  impact_sound();
  // The charge's crater snows over like any other left on an errand, though it may have been planted before there was one.
  for(unsigned int i{scenery_count}; i != theatre.objects.size(); ++i) {
    auto &crater{theatre.objects[i]};
    if(crater.type != world::object_type::crater || crater.position.x != blast.x || crater.position.y != blast.y) continue;
    crater.flags &= static_cast<uint16_t>(~flag(world::object_flag::special));
    from_errands[i] = true;
  }
}
void combat::count_errand(uint16_t const quick_points) noexcept {
  ++statistics.objectives_completed;
  statistics.quick_points = static_cast<uint16_t>(statistics.quick_points + quick_points);
}
#endif

} // namespace corncob::game
