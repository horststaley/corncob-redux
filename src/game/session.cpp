#include "session.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include "maths/continuous.h"
#include "maths/integer.h"
#include "game/frame_clock.h"
#include "game/scenery.h"
#include "game/timing.h"
#include "resources/actor_tables.h"
#include "resources/replacement_models.h"
#include "world/airfields.h"

namespace corncob::game {

namespace {

// Swaps two values eight bytes at a time, as a copy of either whole would push the rest out of the N64's small cache.
void exchange(player_values &a, player_values &b) noexcept {
  static_assert(sizeof(player_values) % sizeof(uint64_t) == 0);
  auto *const left{reinterpret_cast<std::byte *>(&a)};
  auto *const right{reinterpret_cast<std::byte *>(&b)};
  for(size_t i{0}; i != sizeof(player_values); i += sizeof(uint64_t)) {
    uint64_t first;
    uint64_t second;
    std::memcpy(&first, left + i, sizeof first);
    std::memcpy(&second, right + i, sizeof second);
    std::memcpy(left + i, &second, sizeof second);
    std::memcpy(right + i, &first, sizeof first);
  }
}

std::string_view constexpr remote_off_notice{"Remote flight controls off"};
std::string_view constexpr boarded_notice{"Aircraft boarded - +/- throttle, arrows fly, Z/X rudder, F flaps, E exits"};

bool has(resources::object_definition const &definition, world::object_property const property) noexcept {
  /// Keep original type properties distinct from each placed object's changing live flags
  return (definition.properties & std::to_underlying(property)) != 0;
}
int16_t timed_word(int16_t const value, flight::time_step const step) noexcept {
  /// WTADJ truncates a signed product/division, unlike the force routine's rounded dword helper
  if(step.seconds > 0) return maths::word(static_cast<int32_t>(value * step.seconds / timing::seconds_per_step));
  return maths::word(static_cast<int32_t>(value) * step.elapsed / step.normal);
}
maths::world_position outside_models(world::theatre const &theatre, resources::geometry_bank const &geometry, bool const replacements,
  std::span<resources::solid_box const> const solids, std::optional<unsigned int> const subject, maths::world_position const &origin,
  maths::world_position const &camera) {
  /// Draw a chase camera back towards its subject until it is outside every solid model's box, as the renderer places it
  double constexpr clearance{100};                                             // Model units, two world units each.
  vec3<double> const start{origin};
  // A world with scenery takes the line the short way across the world's ends, as the game's arithmetic wraps the chase
  // camera's offset and as its walls are tested against a step, and takes each object into that line's frame; the
  // original worlds keep their line and objects as they were.
  resources::step_path const line{origin, camera};
  auto real{[](resources::step_path::point const &value){
    return vec3<double>{static_cast<double>(value[0]), static_cast<double>(value[1]), static_cast<double>(value[2])};
  }};
  auto framed{[&](maths::world_position const &position){
    if(!theatre.scenery) return vec3<double>{position};
    resources::step_path::point result;
    for(unsigned int axis{0}; axis != 3; ++axis) result[axis] = line.start[axis] + maths::dword(static_cast<int64_t>(position[axis]) - line.start[axis]);
    return real(result);
  }};
  vec3<double> const path{theatre.scenery ? real(line.travel) : vec3<double>{camera} - start};
  double fraction{1};
  // The world's scenery boxes, such as walls, stop the camera where the line from its subject first enters one, so that
  // nothing of them comes between the camera and its subject; a box around the subject is left alone, and a subject
  // closer than the clearance keeps the camera just outside the box.
  auto const margin{static_cast<int64_t>(2 * clearance)};
  for(auto const &box : solids) {
    auto const solid{line.frame(box, 0, 0)};
    if(resources::inside(line.start, solid.low, solid.high)) continue;
    auto const near{line.frame(box, margin, margin)};
    auto const [low, high]{resources::inside(line.start, near.low, near.high) ? solid : near};
    if(auto const met{line.entry(low, high)}; met && met->time < fraction) fraction = std::max(met->time - 1e-6, 0.0);
  }
  // Each pass stops short of every box holding the point. The camera only comes nearer, and a box's
  // stretch of the line is a single interval, so no box stops it twice; passes cannot outnumber the boxes.
  for(size_t pass{0}; pass <= theatre.objects.size(); ++pass) {
    auto const point{start + path * fraction};
    double nearest{fraction};
    for(unsigned int i{0}; i != theatre.objects.size(); ++i) {
      auto const &object{theatre.objects[i]};
      if(i == subject || !object.has(world::object_flag::present) || object.type == world::object_type::crater) continue;
      using enum world::model_pose;
      if(object.pose == yellow_explosion || object.pose == red_explosion || object.pose == blast_crater || object.pose == editor_cursor) continue;
      // Burning shards are short-lived effects; the rescue van, though marked temporary, is a solid vehicle.
      if(object.type == world::object_type::shard || object.type == world::object_type::shard_2) continue;
      auto const &definition{geometry.definition(object.type)};
      if((has(definition, world::object_property::temporary) && object.type != world::object_type::rescue_van) || has(definition, world::object_property::forcefield)
        || has(definition, world::object_property::runway) || has(definition, world::object_property::portal)) continue;
      // The model the renderer draws for the object's state, such as a wreck: the world's own model of it, which both
      // renderers draw, or the GPU's replacement for it.
      auto const drawn{object.type == world::object_type::aircraft && (object.flags & 0x2000u) != 0 ? resources::geometry_bank::experimental_model : geometry.appearance(object).near};
      auto const *replacement{theatre.models ? theatre.models->find(object.type, drawn) : nullptr};
      if(!replacement && replacements) replacement = resources::embedded_replacements().find(object.type, drawn);
      auto const &bounds{replacement ? replacement->bounds : geometry.bounds(drawn)};
      vec3<double> const box_low{bounds.low};
      vec3<double> const box_high{bounds.high};
      vec3<double> const centre{framed(object.position)};
      double const reach{2 * vec3<double>{std::max(-box_low.x, box_high.x) + clearance, std::max(-box_low.y, box_high.y) + clearance, std::max(-box_low.z, box_high.z) + clearance}.length()};
      if(std::abs(point.x - centre.x) > reach || std::abs(point.y - centre.y) > reach || std::abs(point.z - centre.z) > reach) continue;
      // The renderer turns a model's vertices by the inverse of its attitude; its transpose takes world offsets back.
      auto const inverse{maths::make_inverse_rotation(object.attitude)};
      maths::real_rotation const turn{{vec3<double>{inverse.rows[0]}, vec3<double>{inverse.rows[1]}, vec3<double>{inverse.rows[2]}}};
      bool const rotates{definition.rotate_below_tier != 0};
      auto local{[&](vec3<double> const &offset){return rotates ? turn.inverse(offset) / 65'536.0 : offset * 0.5;}};
      auto inside{[&](vec3<double> const &value, double const margin){
        for(unsigned int axis{0}; axis != 3; ++axis) {
          if(value[axis] <= box_low[axis] - margin || value[axis] >= box_high[axis] + margin) return false;
        }
        return true;
      }};
      auto const from{local(start - centre)};
      if(inside(from, 0)) continue;                                             // A model around the subject, such as its hangar, is left alone.
      double const margin{inside(from, clearance) ? 0 : clearance};             // A subject closer than the clearance keeps the camera just outside the model.
      if(!inside(local(point - centre), margin)) continue;
      vec3<double> const low{box_low - vec3<double>{margin, margin, margin}};
      vec3<double> const high{box_high + vec3<double>{margin, margin, margin}};
      auto const along{local(path)};
      double entry{0};
      for(unsigned int axis{0}; axis != 3; ++axis) {
        if(along[axis] != 0) entry = std::max(entry, std::min((low[axis] - from[axis]) / along[axis], (high[axis] - from[axis]) / along[axis]));
      }
      nearest = std::min(nearest, std::max(entry - 1e-6, 0.0));
    }
    if(nearest >= fraction) break;
    fraction = nearest;
  }
  auto const result{start + path * fraction};
  return {maths::dword(std::llround(result.x)), maths::dword(std::llround(result.y)), maths::dword(std::llround(result.z))};
}

} // anonymous namespace

session::session(resources::geometry_bank const &geometry, world::theatre theatre, bool const reserve_aircraft) :
  geometry{geometry},
  theatre{std::move(theatre)},
  weapons{geometry, this->theatre},
  enemies{geometry, this->theatre, weapons},
  random{weapons.random_stream()},
  particles{geometry.initial_particles()} {
  if(this->theatre.scenery) solids = resources::solid_boxes(*this->theatre.scenery);
  if(this->theatre.slalom) course.emplace(this->theatre.start.x);
  /// READUNIV starts the pilot on foot three thousand centimetres south of the stored start
  atmosphere = {
    .gravity{this->theatre.environment.gravity},
    .sea_level_density{this->theatre.environment.sea_level_density},
    .height{this->theatre.environment.atmosphere_height},
    .power_transition{static_cast<uint16_t>(this->theatre.environment.sea_level_density * 2 / 3)},
  };
  person.position = maths::world_position{this->theatre.start};
  person.position.y -= 3000;
  person.attitude = {
    .heading{static_cast<maths::angle>(-8000)},
    .pitch{static_cast<maths::angle>(-1500)},
    .roll{0},
  };
  for(auto &object : this->theatre.objects) {
    auto const &definition{geometry.definition(object.type)};
    object.health = definition.hit_points;
    object.collision_group = definition.collision_group;
    object.motion = definition.motion;
  }
  notice = "On foot - WASD and mouse; Space jumps; F4 shows controls";
  if(this->theatre.training || reserve_aircraft) {
    parking.new_arrival = false;
    if(auto const index{weapons.spawn(world::object_type::aircraft, this->theatre.start)}) {
      if(reserve_aircraft) this->theatre.objects[*index].flags |= 0x1000;
      enter_aircraft(*index);
      if(this->theatre.training) {
        aircraft.position.y -= 8000;
        aircraft.attitude = {};
      }
      aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
      aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
      retain_aircraft();
    }
  }
  if(course) notice = "Slalom: +/- throttle; six markers, alternating sides; weapons disabled";
#ifndef N64
  keep_errand_things();
#endif
}

void session::press(action const command) {
  /// Handle discrete game commands independently of window callbacks for scripted and native checks
  if(command == action::toggle_invulnerability) {
    set_invincible(theatre.expansion ? !invincible : true);
    if(invincible) {
      each_state([](player_state &state){
        state.damage = {};
        state.damage.invincible = true;
        state.angular.wing_damage = state.angular.rudder_damage = state.angular.stability_damage = 0;
        state.damage.maximum_throttle = 200;
      });
    }
    return;
  }
  if(command == action::toggle_messages) {
    if(other) {
      notice = "There is no radio with two players";
      return;
    }
    messages = !messages;
    if(!messages) radio.reset();
    return;
  }
  if(command == action::toggle_map) {
    if(map) {
      map.reset();
    } else if(theatre.training || other) {
      notice = other ? "Map mode is not available with two players" : "Map mode is not available in training missions";
    } else {
      map.emplace(this->observer());
    }
    return;
  }
  if(map) return;
  if(command == action::first_person || command == action::third_person) {
    if(builder) return;
    chase_view = command == action::third_person;
    if(!chase_view) {
      cockpit = true;
      look_mode = looking = false;
      head_angles = {};
    }
    return;
  }
  if(command == action::pause) {
    if(match && match->over()) begin_dogfight(places);
    if(!paused) clock.suspend();
    paused = !paused;
    host_clock.reset();
    return;
  }
  if(command == action::toggle_rear) {
    rear = !rear;
    return;
  }
  if(command == action::toggle_look) {
    look_mode = !look_mode;
    return;
  }
  if(command == action::toggle_ground) {
    ground_detail = !ground_detail;
    return;
  }
  if(command == action::toggle_cockpit) {
    cockpit = !cockpit;
    return;
  }
  if(paused || visiting_tower || finished() || out(*this)) return;
  bool const flying{mode == player_mode::in_aircraft || (remote && controlled_aircraft)};
  bool const armed{!course && may_fire(selected)};
  switch(command) {
  case action::throttle_up:
    if(!flying || landing.crash_landing) break;
    if(aircraft.variant == flight::aircraft_variant::experimental && !experimental_clearance) {
      notice = "Experimental aircraft clearance required";
      break;
    }
    aircraft.throttle = static_cast<uint16_t>(std::min<unsigned int>(aircraft.throttle + 20, damage.maximum_throttle));
    landing.stopped = false;
    notice = "Engine running - arrows fly, Z/X rudder, E ejects";
    break;
  case action::throttle_down:
    if(flying) aircraft.throttle = static_cast<uint16_t>(std::max(20, static_cast<int>(aircraft.throttle) - 20));
    break;
  case action::toggle_autopilot:
    if(flying) {
      angular.autopilot.engaged = !angular.autopilot.engaged;
      notice = angular.autopilot.engaged ? "Autopilot engaged" : "Autopilot off";
    }
    break;
  case action::toggle_flaps:
    if(flying) aircraft.flaps = !aircraft.flaps;
    break;
  case action::rocket:
    if(flying) rocket_requested = true;
    break;
  case action::eject:
    if(mode == player_mode::in_aircraft) leave_aircraft();
    break;
  case action::parachute:
    if(mode == player_mode::on_foot && !person.standing && !person.parachute) {
      person.parachute = true;
      person.swing_frames = 508;
    }
    break;
  case action::drop_bomb:
    if(armed && flying) weapons.drop_bomb(aircraft, fast_ticks, {});
    break;
  case action::plant_charge:
    if(armed && mode == player_mode::on_foot) weapons.plant_charge(person.position);
    break;
  case action::arm_charges:
    if(armed) weapons.arm_charges();
    break;
  case action::call_rescue:
    if(mode == player_mode::on_foot && person.standing && !at_home()
      && std::ranges::none_of(theatre.objects, [](auto const &object){
        return object.type == world::object_type::rescue_van && object.has(world::object_flag::present);
      })) {
      auto position{maths::world_position{theatre.start}};
      for(unsigned int attempt{0}; attempt != 16; ++attempt) {
        auto const delta{vec3<int64_t>{position} - vec3<int64_t>{person.position}};
        if(std::max({std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)}) < 524'288) break;
        position.x = maths::dword(static_cast<int64_t>(position.x) - (delta.x >> 1));
        position.y = maths::dword(static_cast<int64_t>(position.y) - (delta.y >> 1));
      }
      position.z = 50;
      if(auto const van{weapons.spawn(world::object_type::rescue_van, position)}) {
        theatre.objects[*van].flags |= 0x7000u;
        notice = "Rescue van called";
      }
    }
    break;
  case action::toggle_remote:
    if(mode == player_mode::on_foot && remotely_flyable(*this) && !match) {
      remote = !remote;
      notice = remote ? "Remote flight controls on" : remote_off_notice;
    }
    break;
  default:
    break;
  }
}

void session::find_surfaces() {
  /// Original support surfaces use world-aligned collision extents even when their visual models rotate
  landing.surface_height = 0;
  landing.runway = false;
  person.surface_height = 0;
  for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    auto const &object{theatre.objects[i]};
    if(!object.has(world::object_flag::present)) continue;
    auto const &definition{geometry.definition(object.type)};
    auto within_xy{[&](maths::world_position const &point){
      return std::abs(static_cast<int64_t>(point.x) - object.position.x) < object.collision_extents.x
        && std::abs(static_cast<int64_t>(point.y) - object.position.y) < object.collision_extents.y;
    }};
    if(has(definition, world::object_property::runway) && within_xy(aircraft.position)
       && std::abs(static_cast<int64_t>(aircraft.position.z) - object.position.z) < object.collision_extents.z) {
      landing.surface_height = object.position.z;
      landing.runway = true;
    }
    if(mode != player_mode::on_foot || object.type == world::object_type::crater || !within_xy(person.position)) continue;
    if(std::abs(static_cast<int64_t>(person.position.z) - object.position.z) >= object.collision_extents.z) continue;
    if(has(definition, world::object_property::kills_person) && !unharmed_on_foot()) {
      fatal_contact = object.type;
      mode = player_mode::dead;
      notice = "Killed on foot";
    } else if(has(definition, world::object_property::captures_person) && !unharmed_on_foot()) {
      mode = player_mode::captured;
      notice = "Captured";
    } else if(has(definition, world::object_property::walkable)) {
      int32_t height{object.position.z};
      if(has(definition, world::object_property::raised_walking_surface)) height = flight::raised_walking_height(object.position.z, object.collision_extents.z);
      if(person.position.z + flight::landing_state::aircraft_height >= height) person.surface_height = height;
    }
  }
}

void session::enter_portal(world::placed_object &portal, flight::time_step const step) {
  /// XPTIM records a transfer for the following frame; damage/repair and one-time objective credit happen on contact
  if(mode != player_mode::in_aircraft) return;
  auto const &parameters{resources::portal_qualities[portal.quality()]};
  uint8_t const transfer{static_cast<uint8_t>(parameters.action_bits)};
  pending_portal = transfer == 0 ? portal_transfer::none : transfer >= 128 ? portal_transfer::random : portal_transfer::home;
  if((parameters.action_bits & 0x100u) != 0) weapons.complete(portal);
  portal.timer &= 16'383u;
  if(parameters.damage_or_repair < 0) {
    mode = player_mode::dead;
    fatal_contact = portal.type;
    notice = "Fatal portal";
  } else if((parameters.damage_or_repair & 2) != 0) {
    auto const worst{damage.worst};
    damage = {};
    damage.worst = worst;
    damage.invincible = invincible;
  } else if(parameters.damage_or_repair != 0) flight::apply_damage(damage, aircraft, 75, random, step);
}

void session::check_aircraft_collisions(flight::time_step const step) {
  /// QCRASH tests the player's point against unrotated object boxes and treats runways and portals specially
  if(!controlled_aircraft) return;
  std::vector<unsigned int> contacts;
  for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    if(touches_aircraft(*this, i)) meet_object(i, world::placed_object{theatre.objects[i]}, contacts, step);
  }
  aircraft_contacts = std::move(contacts);
}
bool session::touches_aircraft(player_state const &state, unsigned int const index) const {
  /// Whether the point of a player's aircraft is in an object's box
  auto const &object{theatre.objects[index]};
  if(index == *state.controlled_aircraft || !object.has(world::object_flag::present) || !object.has(world::object_flag::player_contact)) return false;
  for(unsigned int axis{0}; axis != 3; ++axis) {
    if(std::abs(static_cast<int64_t>(state.aircraft.position[axis]) - object.position[axis]) >= static_cast<uint16_t>(object.collision_extents[axis])) return false;
  }
  return object.type != world::object_type::crater && !has(geometry.definition(object.type), world::object_property::runway);
}
void session::meet_object(unsigned int const i, world::placed_object const &attacker, std::vector<unsigned int> &contacts, flight::time_step const step) {
  /// What an object the aircraft has touched, as it was then, does to it, and it to the object if that is still there
  auto &object{theatre.objects[i]};
  auto const &definition{geometry.definition(attacker.type)};
  if(step.seconds > 0) {
    contacts.push_back(i);
    bool const projectile{attacker.type == world::object_type::bullets || attacker.type == world::object_type::missile
      || attacker.type == world::object_type::aa_shell || attacker.type == world::object_type::bomb};
    if(!projectile && !step.clock_tick && std::binary_search(aircraft_contacts.begin(), aircraft_contacts.end(), i)) return;
  }
  if(has(definition, world::object_property::portal)) {
    enter_portal(object, step);
    return;
  }
  fatal_contact = attacker.type;
  bool const fatal_orb{attacker.type == world::object_type::generator_orb && attacker.quality() == 4};
  // With two players, what the first has just destroyed still hurts the second, but is destroyed only once.
  if(object.type == attacker.type && object.flags != 0) {
    if(has(definition, world::object_property::collision_callback)) {
      weapons.damage(i, attacker, true);
    } else if(object.has(world::object_flag::collision_callback)) object.timer = 0;
  }
  unsigned int hits{attacker.has(world::object_flag::heavy_attack) ? 75u : attacker.has(world::object_flag::six_hit_attack) ? 6u : 1u};
  if(attacker.has(world::object_flag::heavy_attack)) {
    if(damage.total > hits) return;
    aircraft.velocity.x = static_cast<int16_t>(maths::negate(aircraft.velocity.x) >> 1);
    aircraft.velocity.y = static_cast<int16_t>(maths::negate(aircraft.velocity.y) >> 1);
  }
  if(has(definition, world::object_property::forcefield)) {
    if(fast_ticks - last_wall_damage < 200) return;
    last_wall_damage = fast_ticks;
    hits *= 2;
  }
  flight::apply_damage(damage, aircraft, hits, random, step);
  notice = "Aircraft damaged - E ejects";
  if(fatal_orb && mode == player_mode::in_aircraft && !damage.invincible) {
    airframe_destroyed = true;
    ++aircraft_losses;
    mode = player_mode::dead;
    notice = "Fatal impact - objective complete";
  }
}

void session::keep_aircraft_out_of_solids(maths::world_position const &before, flight::time_step const step) {
  /// A world's solid scenery, such as walls and shelving, stops the aircraft as the original's buildings do: it bounces
  /// back at half speed and takes their 75 hits, at most once in 200 ticks, as a forcefield's. Unlike a building's, the
  /// box stays solid however damaged the aircraft is. As with buildings, that is the controlled aircraft, flown, remote
  /// or left to fly on after an ejection.
  if(solids.empty() || !controlled_aircraft || airframe_destroyed) return;
  int64_t constexpr clearance{2000};                                           // Twenty units, about half the aircraft's length.
  // the step from where it began, as the game's arithmetic wraps it at the ends of the world, each box in its frame
  resources::step_path const path{before, aircraft.position};
  struct contact {
    resources::path_entry entry;
    resources::step_path::bounds near;                                         // the box grown by the clearance
  };
  // the first box the step's own path meets, so that a box beyond it, which the aircraft never reaches, plays no part
  std::optional<contact> hit;
  // whether the step ends in a box it began in, which its path therefore never meets
  bool lodged{false};
  for(auto const &box : solids) {
    if(box.camera_only) continue;
    // a step that ends just on the face of a box's clearance has not gone into it, as a walker's has not
    if(auto const found{path.meets(box, clearance, clearance)}; found && found->time < 1) {
      if(!hit || found->time < hit->entry.time) hit = contact{.entry{*found}, .near{path.frame(box, clearance, clearance)}};
    } else if(auto const solid{path.frame(box, 0, 0)}; resources::inside(path.reached, solid.low, solid.high)) {
      lodged = true;
    }
  }
  // whether a point is in a box
  auto in_box{[&](resources::step_path::point const &at) {
    return std::ranges::any_of(solids, [&](resources::solid_box const &box) {
      auto const solid{path.frame(box, 0, 0)};
      return !box.camera_only && resources::inside(at, solid.low, solid.high);
    });
  }};
  // where the path met the box, so that the rest of the step, which might reach past another, is not flown
  resources::step_path::point to{path.reached};
  if(hit) {
    for(unsigned int axis{0}; axis != 3; ++axis) {
      to[axis] = axis == hit->entry.axis ? (hit->entry.low_side ? hit->near.low[axis] : hit->near.high[axis])
                                         : path.start[axis] + std::llround(hit->entry.time * static_cast<double>(path.travel[axis]));
    }
  }
  // the way out of the boxes from a point in them, along an axis, one way: out of the boxes it is in by the nearest
  // face of their clearance, and on past the far face of the clearance of any it passes through that it was not in,
  // so that it jumps over none, whatever order the boxes are placed in; where it is, if it is in none
  auto leave{[&](resources::step_path::point const &from, unsigned int const axis, bool const low_side) {
    auto const beyond{[low_side](int64_t const face, int64_t const at) { return low_side ? face < at : face > at; }};
    auto at{from};
    for(bool moved{true}; moved;) {
      moved = false;
      for(bool const passing : {false, true}) {
        std::optional<int64_t> next;
        for(auto const &box : solids) {
          if(box.camera_only) continue;
          auto const solid{path.frame(box, 0, 0)};
          bool across{passing ? low_side ? at[axis] < solid.high[axis] && solid.high[axis] <= from[axis]
                                         : from[axis] <= solid.low[axis] && solid.low[axis] < at[axis]
                              : solid.low[axis] < at[axis] && at[axis] < solid.high[axis]};
          for(unsigned int other{0}; across && other != 3; ++other) {
            if(other != axis) across = solid.low[other] < from[other] && from[other] < solid.high[other];
          }
          if(!across) continue;
          // the face of its clearance, the box grown by it in the same frame
          int64_t const face{low_side ? solid.low[axis] - clearance : solid.high[axis] + clearance};
          // the nearest way out of the boxes it is in, the farthest past those it has passed through
          if(beyond(face, at[axis]) && (!next || beyond(face, *next) == passing)) next = face;
        }
        if(next) {
          at[axis] = *next;
          moved = true;
          break;
        }
      }
    }
    return at;
  }};
  // One still in a box it began in, or that the box its step meets would set back into another box, as where boxes
  // overlap, is pushed out of them all instead, from where it is in them: along the axis and the way that clears them
  // soonest. Boxes are solid together, so no box sets it back into another, and no way out passes through one.
  std::optional<resources::path_entry> entry;
  if(hit) entry = hit->entry;
  if(lodged || (hit && in_box(to))) {
    resources::step_path::point const from{in_box(path.reached) ? path.reached : to};
    entry.reset();
    int64_t least{0};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      for(bool const low_side : {true, false}) {
        auto const way{leave(from, axis, low_side)};
        int64_t const distance{std::abs(way[axis] - from[axis])};
        if(distance == 0) continue;
        if(!entry || distance < least) {
          least = distance;
          entry = resources::path_entry{.time{0}, .axis{axis}, .low_side{low_side}};
          to = way;
        }
      }
    }
  }
  if(!entry) return;
  for(unsigned int axis{0}; axis != 3; ++axis) aircraft.position[axis] = maths::dword(to[axis]);
  auto const axis{entry->axis};
  if(entry->low_side ? aircraft.velocity[axis] > 0 : aircraft.velocity[axis] < 0) {
    aircraft.velocity[axis] = static_cast<int16_t>(maths::negate(aircraft.velocity[axis]) >> 1);
    // The original's buildings bounce the aircraft before its flight step, which takes the airflow from the new velocity;
    // a wall bounces it after, so the airflow, which the weapons fired this step read, is taken again here.
    aircraft.body_velocity = maths::transform(aircraft.world_to_body, aircraft.velocity);
    for(unsigned int part{0}; part != 3; ++part) aircraft.scaled_body_velocity[part] = static_cast<int16_t>(aircraft.body_velocity[part] >> 4);
  }
  // an abandoned aircraft is drawn, and boarded, where it was set back to
  retain_aircraft();
  if(last_solid_damage && fast_ticks - *last_solid_damage < 200) return;
  last_solid_damage = fast_ticks;
  flight::apply_damage(damage, aircraft, 75, random, step);
  notice = "Aircraft damaged - E ejects";
}

void session::keep_person_out_of_solids(maths::world_position const &before) {
  /// The walking pilot stops at a solid box's side, three units off it, unless already in it, so as to walk out
  int32_t constexpr clearance{300};
  if(!resources::steps_into(solids, before, person.position, clearance)) return;
  person.position.x = before.x;
  person.position.y = before.y;
}

void session::enter_aircraft(unsigned int const index) {
  continuous = {};
  aircraft_contacts.clear();
  /// Entering a parked aircraft adopts its pose and variant and resets the original flight state
  auto &object{theatre.objects.at(index)};
  weapons.hold_slot(index);                                                    // one repaired at the tower has no flags left once boarded, as a free slot has none
  if(controlled_aircraft == index) {
    object.flags &= static_cast<uint16_t>(~std::to_underlying(world::object_flag::present));
    mode = player_mode::in_aircraft;
    remote = false;
    cockpit = true;
    notice = "Aircraft re-entered";
    return;
  }
  if(controlled_aircraft) theatre.objects[*controlled_aircraft].aircraft_parking_flags |= aircraft_parking::keep_pose;
  controlled_aircraft = index;
  weapons.rearm();
  aircraft = flight::aircraft_state{};
  rocket_timer = {
    .previous_tick{static_cast<uint16_t>(fast_ticks >> 6)},
  };
  rocket_requested = false;
  aircraft.position = maths::world_position{object.position};
  aircraft.attitude = object.attitude;
  aircraft.variant = (object.flags & 0x2000u) != 0 ? flight::aircraft_variant::experimental
    : (object.flags & 0x1000u) != 0 ? flight::aircraft_variant::reserve : flight::aircraft_variant::standard;
  aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
  aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
  aircraft.on_ground = true;
  angular = {
    .beginner_flight{beginner_flight},
  };
  landing = {};
  damage = {};
  damage.invincible = invincible;
  vision = {};
  airframe_destroyed = false;
  left_ground = false;
  if((object.flags & 0x104u) != 0) {
    landing.crash_landing = true;
    landing.stopped = true;
    damage.maximum_throttle = 0;
  }
  object.flags &= static_cast<uint16_t>(~std::to_underlying(world::object_flag::present));
  mode = player_mode::in_aircraft;
  remote = false;
  cockpit = true;
  notice = boarded_notice;
}

bool session::walks() const noexcept {
  /// Whether the stick turns the pilot on foot, rather than flies an aircraft from inside it or by remote control
  return mode == player_mode::on_foot && !remote;
}
void session::drop_stick(input_state &input) {
  /// What turned the pilot doesn't fly the aircraft they have just climbed into, nor what flew one by remote control turn the
  /// pilot once it is gone
  input.stick.roll = input.stick.pitch = 0;
}

void session::check_aircraft_entry() {
  /// The retained aircraft needs a four-thousand-centimetre departure before a two-thousand-centimetre re-entry
  if(mode != player_mode::on_foot || match) return;                             // Two who fight start again in a new one instead.
  if(controlled_aircraft) {
    if(auto const distance{interaction_range(aircraft.position, person.position)}; distance && *distance > reentry_departure_distance) reentry_allowed = true;
  }
  for(unsigned int i{0}; i != theatre.objects.size(); ++i) {
    auto const &object{theatre.objects[i]};
    if(object.type != world::object_type::aircraft || !object.has(world::object_flag::present)) continue;
    if(controlled_aircraft == i && !reentry_allowed) continue;
    if(other && other->controlled_aircraft == i) continue;
    if(auto const distance{interaction_range(object.position, person.position)}; distance && *distance <= contact_distance) {
      enter_aircraft(i);
      return;
    }
  }
}

void session::retain_aircraft() {
  /// Keep an abandoned aircraft in the same world while its independent flight state continues to advance
  if(!controlled_aircraft) return;
  auto &object{theatre.objects.at(*controlled_aircraft)};
  object.position = maths::world_position{aircraft.position};
  object.attitude = aircraft.attitude;
}

void session::leave_aircraft() {
  /// E steps onto the support surface when grounded and otherwise transfers flight velocity to the falling pilot
  if(!controlled_aircraft) return;
  rocket_requested = false;
  weapons.rearm_person();
  person.walking_remainder = vec2<int32_t>{0, 0};
  person_fraction = {};
  tumble_fraction = vec2<double>{0, 0};
  person.position = maths::world_position{aircraft.position};
  person.attitude = aircraft.attitude;
  person.ejection_attitude = aircraft.attitude;
  person.swing_frames = 0;
  vision.restore();
  person.velocity = maths::fixed_vector{aircraft.velocity};
  person.standing = aircraft.on_ground || landing.crash_landing || landing.stopped;
  person.parachute = false;
  person.jump_charge = 0;
  person.horizontal_damping = 32'000;
  if(person.standing) {
    // step just behind the wing on the left, using heading alone to stay on the support surface
    maths::angles const heading{.heading{aircraft.attitude.heading}};
    int16_t const aft{aircraft.variant == flight::aircraft_variant::experimental ? experimental_exit_aft : aircraft_exit_aft};
    auto const offset{maths::transform(maths::make_inverse_rotation(heading), {static_cast<int16_t>(-aft), aircraft_exit_side, 0})};
    for(unsigned int axis{0}; axis < 2; ++axis) {
      person.position[axis] = maths::dword(static_cast<int64_t>(person.position[axis]) + offset[axis]);
    }
    person.position.z = landing.surface_height + flight::landing_state::aircraft_height;
    person.velocity = maths::fixed_vector{0, 0, 0};
  }
  retain_aircraft();
  theatre.objects.at(*controlled_aircraft).flags |= std::to_underlying(world::object_flag::present);
  theatre.mark_slot(*controlled_aircraft, false);
  weapons.hold_slot(std::nullopt);
  reentry_allowed = false;
  mode = player_mode::on_foot;
  remote = false;
  if(!person.standing) {
    sortie_flags |= std::to_underlying(sortie_status::ejected);
    person.tumble.x = maths::word((random.below(8192) & 0xefffu) | 0x800u);
    person.tumble.y = maths::word((random.below(8192) & 0xefffu) | 0x800u);
  } else {
    person.tumble = vec2<int16_t>{0, 0};
  }
  look_mode = looking = false;
  head_angles = {};
  notice = person.standing ? "On foot - walk over 40m away, then return to board" : "Ejected - open your parachute; F4 shows controls";
}

void session::update_aircraft(input_state const &input, flight::time_step const step) {
  /// Preserve the original ordering: old axes feed control/forces, then landing precedes position integration
  if(!controlled_aircraft || airframe_destroyed) return;
  if(recording && mode == player_mode::in_aircraft) return;
  unsigned int const pressure_target{static_cast<unsigned int>(aircraft.throttle) * 32'768 / 200 * aircraft.power_factor >> 16};
  double const ratio{step.seconds > 0 ? step.seconds / timing::seconds_per_step : 1.0};
  if(step.seconds > 0) {
    aircraft.oil_pressure = static_cast<uint16_t>(aircraft.oil_pressure + maths::accumulate((static_cast<int>(pressure_target) - aircraft.oil_pressure) * (1 - maths::decay(39.0 / 40.0, ratio)), continuous.pressure_fraction));
  } else {
    aircraft.oil_pressure = static_cast<uint16_t>(aircraft.oil_pressure + (static_cast<int>(pressure_target) - aircraft.oil_pressure) / 40);
  }
  if(landing.stopped) return;
  unsigned int const temperature_target{static_cast<unsigned int>(aircraft.throttle) * 32'768 / 200};
  if(step.seconds > 0) {
    aircraft.engine_temperature = static_cast<uint16_t>(aircraft.engine_temperature + maths::accumulate((static_cast<int>(temperature_target) - aircraft.engine_temperature) * (1 - maths::decay(179.0 / 180.0, ratio)), continuous.temperature_fraction));
  } else {
    aircraft.engine_temperature = static_cast<uint16_t>(aircraft.engine_temperature + (static_cast<int>(temperature_target) - aircraft.engine_temperature) / 180);
  }
  aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
  aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
  flight::control_input const neutral;
  auto const &stick{mode == player_mode::in_aircraft || remote ? input.stick : neutral};
  if(step.seconds > 0) {
    if(!landing.crash_landing) flight::controls_elapsed(aircraft, angular, continuous, stick, atmosphere, step.seconds, step.clock_tick ? &random : nullptr);
    aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
    aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
    flight::forces_elapsed(aircraft, continuous, atmosphere, step.seconds);
  } else {
    if(!landing.crash_landing) flight::advance_controls(aircraft, angular, stick, atmosphere, step, &random);
    flight::advance_forces(aircraft, atmosphere, step);
  }
  int32_t const altitude{aircraft.position.z - landing.surface_height};
  bool fatal{altitude < 0};
  if(!fatal && altitude < flight::landing_state::aircraft_height + flight::landing_state::half_wheel_span) fatal = !flight::find_wheel_height(aircraft, landing);
  auto contact{fatal ? flight::landing_result::fatal : step.seconds > 0
    ? flight::landing_elapsed(aircraft, angular, landing, continuous, stick, step.seconds)
    : flight::advance_landing(aircraft, angular, landing, stick, step)};
  if(invincible && (contact == flight::landing_result::fatal || contact == flight::landing_result::crash_landing)) {
    flight::recover_invulnerable_aircraft(aircraft, landing);
    continuous = {};
    contact = flight::landing_result::airborne;
  }
  if(contact == flight::landing_result::fatal) {
    if(!airframe_destroyed) ++aircraft_losses;
    airframe_destroyed = true;
    landing.crash_landing = true;
    landing.stopped = true;
    aircraft.throttle = 20;
    if(mode == player_mode::in_aircraft) {
      mode = player_mode::dead;
      notice = "Fatal crash";
    }
  } else if(contact == flight::landing_result::crash_landing) {
    aircraft.throttle = 20;
    aircraft.attitude.pitch = 0;
    aircraft.attitude.roll = 0;
    aircraft.velocity.z = 0;
    if(step.seconds > 0) {
      auto const velocity{vec3<double>{aircraft.velocity} + continuous.motion.velocity};
      maths::accelerate(aircraft.velocity, velocity * (maths::decay(30000.0 / 32768.0, ratio) - 1), continuous.motion.velocity);
      maths::turn(aircraft.attitude.heading, (std::abs(velocity.x) + std::abs(velocity.y)) * ratio, continuous.motion.angles.x);
    } else {
      aircraft.velocity.x = maths::word((static_cast<int32_t>(aircraft.velocity.x) * 30'000 >> 16) * 2);
      aircraft.velocity.y = maths::word((static_cast<int32_t>(aircraft.velocity.y) * 30'000 >> 16) * 2);
      aircraft.attitude.heading += static_cast<maths::angle>(std::abs(static_cast<int>(aircraft.velocity.x)) + std::abs(static_cast<int>(aircraft.velocity.y)));
    }
    aircraft.position.z = landing.surface_height + flight::landing_state::aircraft_height;
    if(std::abs(static_cast<int>(aircraft.velocity.x)) + std::abs(static_cast<int>(aircraft.velocity.y)) <= 200) landing.stopped = true;
    notice = "Crash landed - E to leave the aircraft";
  }
  if(!aircraft.on_ground) left_ground = true;
  if(left_ground && aircraft.on_ground && landing.stopped) {
    sortie_flags |= std::to_underlying(landing.crash_landing ? at_home() ? sortie_status::crashed_home : sortie_status::crashed_away : sortie_status::landed);
  }
  if(!landing.stopped) {
    if(step.seconds > 0) {
      flight::position_elapsed(aircraft, continuous, step.seconds);
    } else {
      flight::advance_position(aircraft, step);
    }
  }
  retain_aircraft();
}

void session::update_scenery() {
  /// Apply nearby permanent handlers while the session owns tower handoffs and one-time objective credit
  // Two players keep the airfield they began at.
  if(theatre.expansion && !other && at_home()) world::select_airfield(theatre, world::nearest_airfield(theatre, this->observer()));
  for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    auto &object{theatre.objects[i]};
    if(!object.has(world::object_flag::present) || !object.has(world::object_flag::updates)) continue;
    auto const player{nearer_player(object.position)};
    auto const &visitor{state_of(player)};
    auto const observer{other ? observer_of(visitor) : this->observer()};
    bool const boarding{visitor.mode == player_mode::on_foot && !match};
    if(object.type == world::object_type::aircraft && !world::in_active_neighbourhood(object.position, observer)) continue;
    if(object.type == world::object_type::aircraft && !flown_by(i)) {
      // Only the first player can have arrived on foot, to be put aboard from farther off.
      bool const arriving{player != 0 && std::exchange(parking.new_arrival, false)};
      bool const boarded{advance_parked_aircraft(object, theatre.start, observer, parking, boarding)};
      if(arriving) parking.new_arrival = true;
      if(boarded) {
        select(player);
        enter_aircraft(i);
      }
    }
    switch(advance_scenery(object, observer, state_of(player).mode == player_mode::on_foot, fast_ticks)) {
    case scenery_event::contact:
      select(player);
      weapons.complete(object);
      notice = "Contact established - objective complete";
      break;
    case scenery_event::tower:
      if(other) break;                                                          // One player's visit would stop the other's flight.
      clock.suspend();
      tower_request = visiting_tower = true;
      notice = "Airbase intelligence";
      break;
    case scenery_event::none:
      break;
    }
  }
}

void session::update_person(input_state const &input, flight::time_step const step) {
  /// Walking and free fall retain their own movement state while the abandoned aircraft still simulates
  if(!remote) {
    person.tumble.x = maths::word(static_cast<int32_t>(person.tumble.x) * 9500 / 10'100);
    person.tumble.y = maths::word(static_cast<int32_t>(person.tumble.y) * 9500 / 10'100);
    // the original adds tumble.x to AX after copying yaw into CX; only the second component actually changes the view
    auto turned{[&](int const by){
      return timed_word(static_cast<int16_t>(maths::word(by) >> 1), step) * 2;
    }};
    if(input.accelerated_walking) {
      // fast forward's steps come ten times as often, but turn the pilot and look up and down no faster than without it
      double constexpr each{1.0 / timing::fast_forward_multiplier};
      maths::turn(person.attitude.heading, turned(-input.stick.roll) * each, person_fraction.angles.x);
      maths::turn(person.attitude.pitch, turned(-input.stick.pitch) * each, person_fraction.angles.y);
      person.attitude.pitch += static_cast<maths::angle>(turned(person.tumble.y));
    } else {
      person.attitude.heading += static_cast<maths::angle>(turned(-input.stick.roll));
      person.attitude.pitch += static_cast<maths::angle>(turned(-input.stick.pitch + person.tumble.y));
    }
    int16_t const roll{std::bit_cast<int16_t>(person.attitude.roll)};
    person.attitude.roll += static_cast<maths::angle>(timed_word(static_cast<int16_t>(maths::negate(roll) >> 6), step));
    swing_parachute(person, input.stick);
  }
  if(!remote) {
    person.attitude.heading += static_cast<maths::angle>(input.look_yaw);
    int const pitch{std::clamp(static_cast<int>(maths::word(person.attitude.pitch)) + input.look_pitch, -16000, 16000)};
    person.attitude.pitch = static_cast<maths::angle>(pitch);
  }
  int const forward{static_cast<int>(input.walk_forward) - static_cast<int>(input.walk_backward)};
  int const sideways{input.strafe};
  if(forward != 0 || sideways != 0) {
    double const normalise{forward != 0 && sideways != 0 ? 0.7071067811865475 : 1.0};
    // spread the original ten-unit recording gait over fixed updates instead of tying speed to render cadence
    int32_t constexpr gait_units{10};
    int32_t constexpr clock_rate{timing::fast_forward_multiplier};
    int32_t constexpr cadence{gait_units * clock_rate};
    flight::time_step const reference{static_cast<int16_t>(input.accelerated_walking ? 50 : gait_units), 5};
    auto const motion{walking_displacement(person.attitude.heading, {static_cast<int16_t>(forward * 800 * normalise), static_cast<int16_t>(sideways * 800 * normalise), 0}, reference)};
    for(unsigned int axis{0}; axis < 2; ++axis) {
      // the clock already accelerates tenfold; distribute the original T stride without counting that twice again
      int32_t const total{motion[axis] * step.elapsed * (input.accelerated_walking ? 1 : clock_rate) + person.walking_remainder[axis]};
      person.position[axis] += total / cadence;
      person.walking_remainder[axis] = total % cadence;
    }
  }
  if(input.jump && person.standing && !person.charging_jump) {
    person.charging_jump = true;
    person.velocity.z = 4000;
    person.standing = false;
    person.parachute = false;
    person.horizontal_damping = 31000;
  }
  if(!input.jump) person.charging_jump = false;
  if(input.drop_through) person.surface_height = 0;
  int32_t const floor{person.surface_height + flight::landing_state::aircraft_height};
  if(person.position.z <= floor && person.velocity.z <= 0) {
    person.position.z = floor;
    person.velocity.z = 0;
    person.swing_frames = 0;
    person.standing = true;
    return;
  }
  person.standing = false;
  for(unsigned int axis{0}; axis != 3; ++axis) person.position[axis] += maths::rounded_divide(maths::scale(person.velocity[axis] >> 4, step.elapsed), step.normal);
  person.velocity.z = maths::word(person.velocity.z - timed_word(50, step));
  if(person.parachute) person.horizontal_damping = 30'000;
  damp_fall_velocity(person.velocity, person.horizontal_damping, person.parachute ? 900 : 4800, step);
  if(person.position.z < floor) {
    int const descent{-static_cast<int>(person.velocity.z)};
    if(descent >= 1800 && (person.parachute || descent >= 3200) && !unharmed_on_foot()) {
      mode = player_mode::dead;
      notice = "Fatal fall";
    } else {
      person.position.z = floor;
      person.velocity.z = 0;
      person.standing = true;
    }
  }
}

void session::advance(input_state const &input, std::optional<std::function_ref<void()>> const draw_frame) {
  free_on_foot = false;
  advance_step(input, {}, draw_frame);
}
void session::advance_step(input_state const &requested, flight::time_step const step, std::optional<std::function_ref<void()>> const draw_frame) {
  std::array<input_state, 2> inputs{requested, second_input};
  if(other) {
    for(auto &each : inputs) each.accelerated_walking = false;                 // Two players' time never runs fast, so neither walks fast.
  }
  auto &input{inputs.front()};
  if(course) input.weapons = {};
  if(recording && !paused && !visiting_tower) {
    auto const frames{recording->frames()};
    if(recorded_index >= frames.size()) {
      recording_complete = true;
      return;
    }
    auto const &record{frames[recorded_index]};
    input = {};
    input.weapons.gun = (record.buttons & 1u) == 0;
    input.weapons.missile = (record.buttons & 2u) == 0;
    aircraft.flaps = (record.buttons & 16u) != 0;
    if(step.clock_tick && recorded_ticks == 0) {
      if((record.buttons & 4u) != 0) press(action::drop_bomb);
      if((record.buttons & 32u) != 0 && mode == player_mode::in_aircraft) press(action::eject);
    }
    if(step.clock_tick && mode == player_mode::in_aircraft && (record.buttons & 32u) == 0) {
      aircraft.position = maths::world_position{record.position};
      aircraft.attitude = record.attitude;
      aircraft.world_to_body = maths::make_rotation(record.attitude);
      aircraft.body_to_world = maths::make_inverse_rotation(record.attitude);
      for(unsigned int axis{0}; axis != 3; ++axis) aircraft.velocity[axis] = maths::word(static_cast<int32_t>(maths::word(record.velocity[axis])) / 2 * 16);
      aircraft.body_velocity = maths::transform(aircraft.world_to_body, aircraft.velocity);
      for(unsigned int axis{0}; axis != 3; ++axis) aircraft.scaled_body_velocity[axis] = static_cast<int16_t>(aircraft.body_velocity[axis] / 16);
      aircraft.throttle = 199;
    }
    // Original playback uses ten-unit frames; native flight advances in five-unit steps.
    if(step.clock_tick && ++recorded_ticks == 2) {
      recorded_ticks = 0;
      ++recorded_index;
    }
  }
  if(builder) {
    if(step.clock_tick) frame = advance_frame(frame);
    builder->advance(input.stick, input.map, input.walk_forward, input.walk_backward, step.seconds > 0 ? step.seconds / timing::seconds_per_step : 1.0);
    notice = builder->status();
    if(draw_frame) (*draw_frame)();
    return;
  }
  // The PIT counter is an elapsed-game-time representation, independent of host frame count.
  auto advance_clock{[&]{
    uint32_t ticks{timing::pit_ticks_per_step};
    if(step.seconds > 0) {
      double const exact{pit_fraction + step.seconds * timing::pit_frequency};
      ticks = static_cast<uint32_t>(std::floor(exact + 1e-10));
      pit_fraction = exact - ticks;
    }
    fast_ticks += ticks;
    clock.advance(ticks);
  }};
  if(map) {
    if(step.seconds == 0) advance_clock();
    map->advance(input.stick, input.map, step.seconds > 0 ? step.seconds / timing::seconds_per_step : 1.0);
    if(draw_frame) (*draw_frame)();
    return;
  }
  if(paused || visiting_tower || finished()) return;
  // Each stage of the step is done for both players before the next, so that neither gains by being the first. One who is
  // out takes no part from the step after.
  std::array<bool, 2> const playing{!out(state_of(0)), other && !out(state_of(1))};
  unsigned int const chosen{selected};
  // The step begins with the first player, whoever is chosen, and each later stage with the player the last ended with, as
  // changing player costs the N64 more than some stages do. A stage's order is the same every step.
  select(0);
  bool const walked{walks()};
  // Fast forward holds for whoever walks at each stage: they walk faster, but turn and look about no faster.
  bool const fast{input.accelerated_walking};
  auto each_player{[&](auto &&stage){
    for(unsigned int const player : {selected, selected ^ 1u}) {
      if(!playing[player]) continue;
      select(player);
      if(!other && walks() != walked) drop_stick(inputs[player]);
      inputs[player].accelerated_walking = fast && walks();
      stage(inputs[player]);
    }
  }};
  advance_clock();
  if(step.clock_tick) frame = advance_frame(frame);
  each_state([&](player_state &state){
    keep_or_lose_aircraft(state);
  });
  each_player([&](input_state const &input){
    walking = input.walk_forward || input.walk_backward || input.strafe != 0;
    if(!step.clock_tick) return;
    if(input.throttle_up) press(action::throttle_up);
    if(input.throttle_down) press(action::throttle_down);
    vision.advance(aircraft.body_force.z, mode != player_mode::in_aircraft, frame, {
      .elapsed{timing::physics_units_per_step},
      .normal{timing::physics_units_per_step},
    });
  });
  for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    auto &object{theatre.objects[i]};
    switch(object.type) {
    case world::object_type::wire_forcefield_x:
    case world::object_type::wire_forcefield_y:
    case world::object_type::wire_forcefield_z:
    case world::object_type::wire_forcefield_z1:
      object.collision_extents = geometry.collision_extents(object.type, frame);
      break;
    default:
      break;
    }
  }
  std::array<maths::world_position, 2> observers;
  auto context{[&](unsigned int const player) -> actor_context {
    auto const &state{state_of(player)};
    observers[player] = observer_of(state);
    return {
      .observer{observers[player]},
      .target{state.controlled_aircraft ? state.aircraft.position : state.person.position},
      .target_velocity{state.aircraft.velocity},
      .on_foot{state.mode == player_mode::on_foot},
      .timer{fast_ticks},
      .player{player},
    };
  }};
  // One who is out is nobody's target.
  std::array<actor_context, 2> const contexts{context(playing[0] ? 0 : 1), context(playing[1] ? 1 : 0)};
  auto const &observer{contexts.front().observer};
  auto const previous_objectives{weapons.stats().objectives_completed};
  bool const saucers_slept{theatre.saucers == world::saucer_posts::asleep};
  // the original proximity channels consume the previous object pass before rebuilding their distances
  audible_proximity = enemies.proximity();
  if(other) {
    auto viewer{[&](unsigned int const player){
      return combat_viewer{observer_of(state_of(player)), state_of(player).mode == player_mode::on_foot, playing[player]};
    }};
    weapons.move({viewer(0), viewer(1)}, step, fast_ticks);
  } else {
    weapons.move(observer, step, contexts.front().on_foot, fast_ticks);
  }
  // Two players keep the airfield they began at, whichever tower one of them nears.
  enemies.advance(std::span{contexts}.first(playing[0] && playing[1] ? 2 : 1), step, other.has_value());
  if(auto const reset{enemies.felt(0).parking}; step.clock_tick && reset != parking_reset::unchanged) {
    parking.resetting = reset == parking_reset::enable;
    if(parking.resetting) parking.placed_count = 0;
  }
  each_player([&](input_state const &){
    feel_enemies(enemies.felt(selected), step);
  });
  weapons.collisions(observer);
  update_scenery();
  if(draw_frame) {
    select(chosen);
    (*draw_frame)();
  }
  select(0);                                                                   // Whoever the picture or the scenery's handlers left selected.
  each_player([&](input_state const &){
    meet_world();
  });
  // What hits two players is found for both before it hurts either, and has hurt both before either moves on, so that
  // neither gains by being the first, nor by being selected.
  if(other) {
    auto const hits{find_blows()};
    select(0);
    each_player([&](input_state const &){
      suffer(hits[selected], step);
    });
  }
  each_player([&](input_state const &input){
    if(!other) check_aircraft_collisions(step);
    move_player(input, enemies.felt(selected), step);
  });
  each_player([&](input_state const &input){
    if(other && out(*this)) return;                                            // Killed on foot, they would fire the aircraft they left.
    if(!may_fire(selected)) inputs[selected].weapons = {};                     // Lost in this very step, too.
    fire_weapons(input, step);
  });
  if(step.clock_tick) particles.advance(random);
  each_player([&](input_state const &input){
    // The news that the saucers fly now stays until it is shown, whatever else there is to tell in this step or the next.
    bool const woken{theatre.saucers == world::saucer_posts::awake && (saucers_slept || radio == resources::radio_notice::saucers_awake)};
    report(input, previous_objectives, step);
    if(woken && messages && !finished()) radio = resources::radio_notice::saucers_awake;
  });
#ifndef N64
  advance_errands();
#endif
  judge(step);
  select(chosen);
}
void session::feel_enemies(actor_effects const &effects, flight::time_step const step) {
  /// What the actors' pass did to the player's view, course and freedom
  orb_distortion = effects.orb_distortion;
  if(mode == player_mode::on_foot && effects.capture_closing) {
    if(step.seconds > 0) {
      vision.brightness = static_cast<uint16_t>(vision.brightness - maths::accumulate(60 * step.seconds / timing::seconds_per_step, capture_fraction));
    } else {
      vision.close_capture(step);
    }
  }
  for(unsigned int axis{0}; axis != 3; ++axis) {
    if(step.seconds > 0) {
      aircraft.velocity[axis] = maths::word(maths::dword(static_cast<int64_t>(aircraft.velocity[axis])
        + maths::accumulate(effects.attraction[axis] * step.seconds / timing::seconds_per_step, continuous.motion.velocity[axis])));
    } else {
      aircraft.velocity[axis] = maths::word(aircraft.velocity[axis] + effects.attraction[axis]);
    }
    std::array<int16_t, 3> constexpr rates{310, 186, 242};
    palette_phase[axis] += static_cast<uint16_t>(maths::multiply(timed_word(rates[axis], step), maths::word(effects.hallucination)));
  }
  if(palette_phase != vec3<uint16_t>{0, 0, 0} && std::ranges::none_of(theatre.objects, [](auto const &object){
    return object.type == world::object_type::mindbender && object.has(world::object_flag::present);
  })) {
    palette_phase = vec3<uint16_t>{0, 0, 0};
  }
  if(effects.rescued) {
    mode = player_mode::rescued;
    notice = "Rescued";
  }
}
void session::meet_world() {
  /// Portals and orbit, then what the player stands on
  auto const transfer{std::exchange(pending_portal, portal_transfer::none)};
  if(transfer != portal_transfer::none) {
    transfer_portal(aircraft.position, theatre.start, transfer, random);
    continuous = {};
    flight::restore_attack_reading(aircraft);
    orb_distortion = 0;
    refresh_enemies();
    retain_aircraft();
  }
  if(controlled_aircraft && (theatre.expansion || (experimental_clearance && aircraft.variant == flight::aircraft_variant::experimental))
    && (aircraft.position.z >> 8) >= (theatre.expansion ? atmosphere.height / 2 : atmosphere.height * 3 / 5)) {
    mode = player_mode::earth_saved;
    notice = theatre.expansion ? "You have gone into orbit!" : "You have saved Earth from alien attack!";
  }
  find_surfaces();
}
void session::move_player(input_state const &input, actor_effects const &effects, flight::time_step const step) {
  /// The player's head, aircraft and person, in the original's order
  angular.wing_damage = damage.wing;
  angular.rudder_damage = damage.rudder;
  angular.stability_damage = damage.stability;
  looking = look_mode || input.view.modifier;
  auto flight_input{input};
  auto const person_before{person.position};                                   // before a capture's approach moves the pilot too
  free_on_foot = free_on_foot || (walks() && !effects.capture_pending);
  if(mode == player_mode::on_foot && effects.capture_pending) {
    remote = false;
    auto const delta{effects.approach_target - person.position};
    auto const desired{maths::arctangent(maths::word(delta.x >> 6), maths::word(delta.y >> 6))};
    if(step.seconds > 0) {
      double const ratio{step.seconds / timing::seconds_per_step};
      maths::turn(person.attitude.heading, maths::word(desired - person.attitude.heading) * (1 - maths::decay(127.0 / 128.0, ratio)), person_fraction.angles.x);
      auto const direction{maths::rotation_real({person.attitude.heading + person_fraction.angles.x, 0, 0})};
      maths::move(person.position, direction.apply({500 * ratio / 16, 0, 0}), person_fraction.position);
    } else {
      person.attitude.heading += static_cast<maths::angle>(timed_word(static_cast<int16_t>(maths::word(desired - person.attitude.heading) >> 7), step));
      maths::angles const direction{.heading{person.attitude.heading}};
      auto const stride{maths::transform(maths::make_inverse_rotation(direction), {timed_word(500, step), 0, 0})};
      person.position.x += maths::rounded_divide(maths::scale(stride.x >> 4, step.elapsed), step.normal);
      person.position.y += maths::rounded_divide(maths::scale(stride.y >> 4, step.elapsed), step.normal);
    }
    flight_input.stick.roll = flight_input.stick.pitch = 0;
    flight_input.walk_forward = flight_input.walk_backward = false;
  }
  if(looking) {
    maths::angles desired;
    if(input.view.left) desired.heading = 16'380;
    if(input.view.right) desired.heading = static_cast<maths::angle>(-16'380);
    if(input.view.up) desired.pitch = static_cast<maths::angle>(-8192);
    if(input.view.down) {
      if(mode == player_mode::in_aircraft) {
        desired.pitch = 8192;
      } else {
        desired.heading = 32'767;
      }
    }
    if(input.view.below && mode == player_mode::in_aircraft) desired.pitch = 16'383;
    // fast forward on foot looks around no faster than without it: ten of its steps go about as far as one of its usual ones
    int const divisor{input.accelerated_walking ? 15 : std::max(2, 2 * step.normal / step.elapsed)};
    if(step.seconds > 0) {
      double const seconds{input.accelerated_walking ? step.seconds / timing::fast_forward_multiplier : step.seconds};
      double const gain{1 - maths::decay(0.5, seconds / timing::seconds_per_step)};
      maths::turn(head_angles.heading, maths::word(desired.heading - head_angles.heading) * gain, head_fraction.x);
      maths::turn(head_angles.pitch, maths::word(desired.pitch - head_angles.pitch) * gain, head_fraction.y);
    } else {
      head_angles.heading += static_cast<maths::angle>(maths::word(desired.heading - head_angles.heading) / divisor);
      head_angles.pitch += static_cast<maths::angle>(maths::word(desired.pitch - head_angles.pitch) / divisor);
    }
    if(!input.joystick_controlled) flight_input.stick.roll = flight_input.stick.pitch = 0;
  } else {
    head_angles = {};
  }
  auto const aircraft_before{aircraft.position};
  // Presentation only: the aircraft's control surfaces show the stick and pedals it takes, which is none left parked.
  surface_stick = mode == player_mode::in_aircraft || remote ? flight_input.stick : flight::control_input{};
  update_aircraft(flight_input, step);
  keep_aircraft_out_of_solids(aircraft_before, step);
  if(mode == player_mode::on_foot) {
    if(step.seconds > 0) {
      update_person_elapsed(flight_input, step);
    } else {
      update_person(flight_input, step);
    }
    keep_person_out_of_solids(person_before);
    check_aircraft_entry();
  }
}
void session::fire_weapons(input_state const &input, flight::time_step const step) {
  /// The rocket and the guns, once everyone has moved
  bool const rocket_ready{rocket_timer.advance(aircraft, static_cast<uint16_t>(fast_ticks >> 6), static_cast<uint16_t>(step.elapsed), static_cast<uint16_t>(step.normal))};
  if(rocket_ready && rocket_requested && !airframe_destroyed && (mode == player_mode::in_aircraft || remote)) {
    aircraft.rocket = true;
    rocket_requested = false;
  }
  bool const use_person{mode == player_mode::on_foot && !remote};
  auto const orientation{use_person ? maths::make_inverse_rotation(person.attitude) : aircraft.body_to_world};
  weapons.fire(input.weapons, {
    .position{use_person ? person.position : aircraft.position},
    .attitude{use_person ? person.attitude : aircraft.attitude},
    .body_to_world{orientation},
    .forward_airflow{aircraft.scaled_body_velocity.x},
    .on_foot{mode == player_mode::on_foot},
    .remote{remote},
    .crashed{landing.crash_landing},
  }, fast_ticks, step);
}
void session::report(input_state const &input, unsigned int const previous_objectives, flight::time_step const step) {
  /// The warnings, the slalom's progress and the radio, from where the step left the player
  bool const was_low{low_altitude};
  low_altitude = mode == player_mode::in_aircraft && !aircraft.on_ground && aircraft.position.z >= 0 && aircraft.position.z < (was_low ? 5000 : 4500);
  if(course && course->advance(this->observer(), mode == player_mode::in_aircraft ? aircraft.on_ground : person.standing, at_home())) {
    // Keep the objective anchor explicit when replacing the assembly routine's implicit SI input.
    auto marker{std::ranges::find_if(theatre.objects, [](world::placed_object const &object){return object.type == world::object_type::tet;})};
    if(marker != theatre.objects.end()) weapons.complete(*marker);
    notice = "Slalom course complete!";
  }
  if(messages && !finished()) {
    if(step.clock_tick && !course && frame == 7 && aircraft.throttle == 20) radio = theatre.training ? resources::radio_notice::training : resources::radio_notice::choose_mission;
    if(weapons.stats().objectives_completed > previous_objectives) radio = damage.total >= 16 ? resources::radio_notice::objective_damaged : resources::radio_notice::objective_complete;
    if(low_altitude && !was_low && aircraft.position.z >= 2000 && !at_home()) radio = resources::radio_notice::low_altitude;
    if(!steering_warned && mode == player_mode::in_aircraft && aircraft.on_ground && input.stick.roll != 0 && input.stick.rudder == 0) {
      radio = resources::radio_notice::ground_steering;
      steering_warned = true;
    }
  }
}

maths::random_source &session::random_stream() noexcept {
  /// Rendering and gameplay consume the same original RAND_W stream, once per simulation pass
  return random;
}

bool session::viewing_on_foot() const {
  return on_foot_view(*this);
}
bool session::on_foot_view(player_state const &state) const {
  /// The camera follows the pilot rather than the aircraft: always on foot, and once out if they weren't aboard, when the
  /// aircraft is still there to be seen
  if(state.mode == player_mode::on_foot) return true;
  return state.mode != player_mode::in_aircraft && (!state.controlled_aircraft || theatre.objects[*state.controlled_aircraft].has(world::object_flag::present));
}
void session::keep_or_lose_aircraft(player_state &state) {
  /// A placed aircraft's time runs out in the end, though not the world's own aircraft's. One lasts as long as it is flown,
  /// or looked on from by the one who died in it; left on foot, it is its pilot's no more once its time is up: its slot may
  /// be another's next.
  if(!state.controlled_aircraft) return;
  if(state.remote && state.mode == player_mode::on_foot && !remotely_flyable(state)) {
    state.remote = false;
    state.notice = remote_off_notice;
  }
  if(*state.controlled_aircraft < weapons.stored_objects()) return;
  uint16_t constexpr full_time{32'000};
  auto &timer{theatre.objects[*state.controlled_aircraft].timer};
  if((state.remote && !out(state)) || !on_foot_view(state)) {
    // one player's is left alone until half is gone, so that it counts down as it always has in all but the longest flights
    if(other || timer < full_time / 2) timer = full_time;
  } else if(timer == 0) {
    state.controlled_aircraft.reset();
    state.aircraft.velocity = maths::fixed_vector{0, 0, 0};                    // the enemies, who now aim at the pilot, lead their aim by it
  }
}
bool session::remotely_flyable(player_state const &state) const {
  /// Whether a player has an aircraft that remote control can fly: not destroyed, by a crash or
  /// by others, though a crash-landed one will do
  return state.controlled_aircraft && !state.airframe_destroyed && theatre.objects[*state.controlled_aircraft].type == world::object_type::aircraft;
}
std::optional<unsigned int> session::place_aircraft(maths::world_position const &position) {
  /// A new aircraft for the player, whose own slot will do if it is free but for being kept for the one they have
  auto const held{weapons.hold_slot(std::nullopt)};
  auto const index{weapons.spawn(world::object_type::aircraft, position)};
  if(!index) weapons.hold_slot(held);
  return index;
}
maths::world_position session::observer_of(player_state const &state) const {
  return maths::world_position{on_foot_view(state) ? state.person.position : state.aircraft.position};
}
player_state const &session::state_of(unsigned int const player) const noexcept {
  return other && player != selected ? *other : *this;
}
bool session::out(player_state const &state) noexcept {
  /// Neither walking nor flying any more: killed, captured, rescued or home
  return state.mode != player_mode::on_foot && state.mode != player_mode::in_aircraft;
}
unsigned int session::nearer_player(maths::world_position const &position) const {
  /// The player nearer to a place, of those still in the game
  if(!other || out(state_of(1))) return 0;
  return out(state_of(0)) || world::second_is_nearer(position, observer_of(state_of(0)), observer_of(state_of(1))) ? 1 : 0;
}
void session::select(unsigned int const player) noexcept {
  if(!other || player > 1 || player == selected) return;
  exchange(static_cast<player_values &>(*this), static_cast<player_values &>(*other));
  aircraft_contacts.swap(other->aircraft_contacts);
  notice.swap(other->notice);
  selected = player;
  weapons.select_player(player);
}
void session::each_state(std::function_ref<void(player_state &)> const change) {
  change(*this);
  if(other) change(*other);
}
void session::add_second_player(maths::world_position const &position, maths::angles const attitude) {
  /// The first player keeps their own state; the second begins aboard, and neither hears the radio, whose notices stop the game
  // one player's aircraft can have been blown up, or have no flags left after the tower: then it is too late to join
  bool const kept{!controlled_aircraft || (theatre.objects[*controlled_aircraft].type == world::object_type::aircraft && theatre.objects[*controlled_aircraft].flags != 0)};
  if(other || course || recording || builder || map || visiting_tower || !kept) throw std::logic_error{"A second player cannot join this game"};
  maths::world_position const start{position};                                  // The place may be one of the objects', which the pool moves, or the first player's own, which choosing the second puts away.
  weapons.second_pool(true);
  other.emplace();
  select(1);
  try {
    start_in_aircraft(start, attitude);
  } catch(...) {
    if(controlled_aircraft) theatre.objects[*controlled_aircraft].flags = 0;
    select(0);
    weapons.second_pool(false);
    other.reset();
    throw;
  }
  select(0);
  messages = false;
  radio.reset();
}
void session::start_in_aircraft(maths::world_position const &position, maths::angles const attitude) {
  /// All the player had is new but how they like their view; the aircraft they had is gone, its slot free for the new one
  /// Looking around ends too, as on leaving an aircraft: it takes the stick from the aircraft
  // What can run out of memory comes first; boarding then tells them the same in the room this has taken.
  player_state fresh;
  fresh.notice = boarded_notice;
  // In another match the other's new aircraft can have it already.
  bool const theirs{controlled_aircraft && !(other && other->controlled_aircraft == controlled_aircraft)};
  auto const flags{theirs ? std::exchange(theatre.objects[*controlled_aircraft].flags, uint16_t{0}) : uint16_t{0}};
  auto const index{place_aircraft(position)};
  if(!index) {
    if(theirs) theatre.objects[*controlled_aircraft].flags = flags;
    throw std::runtime_error{"No free aircraft slot"};
  }
  fresh.rear = rear;
  fresh.chase_view = chase_view;
  fresh.ground_detail = ground_detail;
  fresh.person.position = maths::world_position{position};
  enemies.release(selected);                                                   // A rescue or a capture was the last life's.
  bool const cockpit_kept{cockpit};
  static_cast<player_state &>(*this) = std::move(fresh);
  theatre.objects[*index].attitude = attitude;
  enter_aircraft(*index);
  cockpit = cockpit_kept;
  if(selected == 0) parking.new_arrival = false;
  refresh_enemies();
}
maths::world_position session::observer() const {
  /// The camera's position alone: the simulation reads it for every object it updates, each step
  if(builder) return builder->camera().position;
  if(map) return map->camera().position;
  return observer_of(*this);
}
graphics::camera session::camera() const {
  if(builder) return builder->camera();
  /// Walking, cockpit and remote flight share one renderer but retain separate player and aircraft viewpoints
  if(map) {
    auto observer{map->camera()};
    observer.particles = &particles;
    return observer;
  }
  bool const on_foot{viewing_on_foot()};
  auto attitude{on_foot ? person.attitude : aircraft.attitude};
  if(looking) attitude = maths::extract_angles(maths::rotate_local(maths::make_inverse_rotation(attitude), head_angles));
  return {
    .position{this->observer()},
    .attitude{attitude},
    .cockpit{!on_foot && cockpit},
    .rear_view{!on_foot && rear},
    .ground_detail{ground_detail},
    .gunsight{mode == player_mode::in_aircraft || (mode == player_mode::on_foot && !walking)},
    .orb_distortion{orb_distortion},
    .palette_phase{vec3<uint16_t>{palette_phase}},
    .palette_brightness{vision.intensity()},
    .particles{&particles},
    .player{presence(*this, on_foot)},
    .body{body(*this, on_foot)},
    .elapsed{fast_ticks / timing::pit_frequency},
    // Flown by remote control from the ground, it is still the player's aircraft.
    .flown{flown(on_foot && !remote)},
  };
}
graphics::player_presence session::presence(player_state const &state, bool const on_foot) const {
  /// What a player's pilot is doing, for the figure drawn of them and the crew who see them
  return {
    .position{observer_of(state)},
    .on_foot{on_foot},
    .walking{on_foot && state.walking},
    .standing{state.person.standing},
    .parachute{state.person.parachute},
    .climb{state.person.velocity.z},
    // While the parachute swings, the pilot's pitch is that swing.
    .swing{state.person.swing_frames != 0 ? std::bit_cast<int16_t>(state.person.attitude.pitch) : int16_t{0}},
  };
}
std::optional<graphics::flown_aircraft> session::flown(bool const on_foot) const {
  /// What the propeller disc and wingtip vapour see of the aircraft the player flies, aboard or by remote control unless
  /// `on_foot` says neither: gravity moves it by one unit of velocity
  /// per native step, halved by the attitude's scale, which moves it 1/16 cm, or 1/4 cm in the experimental aircraft
  if(on_foot || !controlled_aircraft || airframe_destroyed) return std::nullopt;
  bool const experimental{aircraft.variant == flight::aircraft_variant::experimental};
  return graphics::flown_aircraft{
    .position{maths::world_position{aircraft.position}},
    .attitude{aircraft.attitude},
    .throttle{aircraft.throttle},
    .experimental{experimental},
    .gravity{-theatre.environment.gravity * 0.5 / (experimental ? 4.0 : 16.0) / (timing::seconds_per_step * timing::seconds_per_step)},
    .object{*controlled_aircraft},
  };
}
std::optional<graphics::aircraft_wake> session::wake() const {
  /// The aircraft flown, in person or remotely, as its dust and smoke are drawn: read here, never written
  if(!controlled_aircraft || airframe_destroyed || (mode != player_mode::in_aircraft && !remote)) return std::nullopt;
  double const divisor{aircraft.variant == flight::aircraft_variant::experimental ? 4.0 : 16.0};
  vec3<double> const position{aircraft.position};
  graphics::aircraft_wake result{
    .position{vec3<double>{position}},
    .velocity{vec3<double>{aircraft.velocity} / divisor / timing::seconds_per_step},
    .damage{damage.total},
    .aircraft{*controlled_aircraft},
    .compression{std::clamp(landing.spring_compression / 540.0, 0.0, 1.0)},
    .on_ground{aircraft.on_ground},
    .runway{landing.runway},
  };
  for(unsigned int wheel{0}; wheel != 2; ++wheel) {
    maths::fixed_vector const contact{0, static_cast<int16_t>(wheel == 0 ? flight::landing_state::half_wheel_span : -flight::landing_state::half_wheel_span),
                                      static_cast<int16_t>(-flight::landing_state::aircraft_height)};
    result.wheels[wheel] = position + vec3<double>{maths::transform(aircraft.body_to_world, contact)};
  }
  return result;
}
std::optional<graphics::surface_demand> session::surfaces() const {
  /// The controls of the aircraft flown, in person or remotely, or left with its flaps as they were: read here, never written
  if(!controlled_aircraft || airframe_destroyed) return std::nullopt;
  return graphics::surface_demand{
    .controls{graphics::held_controls(surface_stick.roll, surface_stick.pitch, surface_stick.rudder, aircraft.flaps)},
    .object{*controlled_aircraft},
  };
}
std::optional<world::placed_object> session::body(player_state const &state, bool const on_foot) const {
  /// A presentation-only copy of the walker or the occupied aircraft, never inserted into the simulation or saved world
  if(on_foot) {
    return world::placed_object{
      .position{state.person.position.x, state.person.position.y, state.person.position.z - flight::landing_state::aircraft_height},
      .attitude{.heading{state.person.attitude.heading}},
      .type{world::object_type::ground_crew},
      .flags{1},
    };
  }
  if(!state.controlled_aircraft || state.airframe_destroyed) return std::nullopt;
  auto result{theatre.objects[*state.controlled_aircraft]};
  result.position = state.aircraft.position;
  result.attitude = state.aircraft.attitude;
  result.flags |= std::to_underlying(world::object_flag::present);
  return result;
}
graphics::camera session::render_camera(bool const replacement_models) const {
  auto observer{camera()};
#ifndef N64
  if(!builder && !map) observer.guide = errand_guide(observer.attitude.heading);
#endif
  // Only a drawn view carries the aircraft's dust and smoke: the simulation reads the camera for every object it
  // updates each step, and turning the wheels for each of those reads slowed it.
  if(!builder && !map) {
    observer.wake = wake();
    observer.surfaces = surfaces();
    // One who died or was taken on foot stands there no more.
    if(bool const on_foot{other && on_foot_view(*other)}; other && !(on_foot && out(*other))) {
      observer.rival = body(*other, on_foot);
      observer.rival_player = presence(*other, on_foot);
    }
  }
  if(!chase_view || map || builder) return observer;
  bool const on_foot{viewing_on_foot()};
  auto const origin{observer.position};
  // Keep the chase position and its up direction attached to the aircraft's
  // full attitude. Walking stays upright; existing look controls still work.
  auto attitude{observer.attitude};
  if(on_foot) attitude.roll = 0;
  auto const axes{maths::make_inverse_rotation(attitude)};
  auto const offset{maths::transform(axes, on_foot ? maths::fixed_vector{-1800, 0, 260} : maths::fixed_vector{-11000, 0, 2600})};
  auto const ahead{maths::transform(axes, on_foot ? maths::fixed_vector{600, 0, 0} : maths::fixed_vector{1800, 0, 0})};
  auto add{[](maths::world_position const &position, maths::fixed_vector const &delta){
    maths::world_position result;
    for(unsigned int axis{0}; axis != 3; ++axis) {
      result[axis] = maths::dword(static_cast<int64_t>(position[axis]) + delta[axis]);
    }
    return result;
  }};
  observer.position = add(origin, offset);
  int32_t const surface{on_foot ? person.surface_height : landing.surface_height};
  int32_t const floor{on_foot ? (person.standing ? surface : 0) : (aircraft.on_ground ? surface : 0)};
  observer.position.z = std::max(observer.position.z, floor + 200);
  // Keep out of solid models nearby, such as parked aircraft; the occupied aircraft is the one followed.
  // Drawing back towards a subject raised to that floor keeps the camera above it.
  auto lifted{origin};
  lifted.z = std::max(lifted.z, floor + 200);
  observer.position = outside_models(theatre, geometry, replacement_models, solids, on_foot ? std::nullopt : controlled_aircraft, lifted, observer.position);
  auto const target{add(origin, ahead)};
  auto const direction{vec3<double>{target} - vec3<double>{observer.position}};
  auto angle{[](double const radians){
    return static_cast<maths::angle>(static_cast<int32_t>(std::lround(radians * 32768.0 / std::numbers::pi)));
  }};
  observer.attitude = {
    .heading{angle(std::atan2(direction.y, direction.x))},
    .pitch{angle(std::atan2(-direction.z, std::hypot(direction.x, direction.y)))},
  };
  if(!on_foot) {
    // Project the aircraft's up axis onto the camera's viewing plane. Copying
    // its Euler roll alone would misalign the view during combined turns and
    // loops, since the chase camera also tilts towards a point ahead of it.
    vec3<double> const up{maths::fixed_vector{axes.rows[0].z, axes.rows[1].z, axes.rows[2].z}};
    auto const level{maths::make_rotation(observer.attitude)};
    observer.attitude.roll = angle(std::atan2(-up.dot(vec3<double>{level.rows[1]}), up.dot(vec3<double>{level.rows[2]})));
  }
  observer.external = true;
  observer.cockpit = observer.rear_view = false;
  // The cockpit's rear view, with its key, is the third-person view's mirror, which that view's HUD shows.
  observer.mirror = !on_foot && rear;
  observer.subject = observer.body;
  // Show where the weapon's rounds go, rather than the elevated camera's centre: the camera looks down on the aircraft's
  // line of fire from above it, so a point near along that line shows below the ones farther along it, which the
  // aircraft's guns reach.
  bool const pistol{on_foot && !remote};
  observer.aim_point = pistol ? add(person.position, maths::transform(maths::make_inverse_rotation(person.attitude), {30000, 0, 0})) : gun_aim();
  return observer;
}
maths::world_position session::gun_aim() const {
  /// Where the aircraft's machine guns' rounds meet the ground, or else are when they expire, were they fired now:
  /// each step carries a round as far as combat::shoot starts it, less its sink, as combat::move moves it
  vec3<double> step{maths::transform(aircraft.body_to_world, {maths::word(aircraft.scaled_body_velocity.x + round_flight::gun_speed), 0, 0})};
  step.z -= round_flight::sink;
  double steps{round_flight::gun_steps};
  if(step.z < 0) steps = std::min(steps, std::max(aircraft.position.z, 0) / -step.z);
  maths::world_position result;
  for(unsigned int axis{0}; axis != 3; ++axis) result[axis] = maths::dword(static_cast<int64_t>(aircraft.position[axis]) + std::llround(step[axis] * steps));
  return result;
}
world::theatre const &session::world() const noexcept {
  /// Expose the current live placements without transferring ownership
  return theatre;
}
player_mode session::player() const noexcept {
  /// Allow presentation and scripted checks to inspect locomotion without modifying simulation state
  return mode;
}
flight::aircraft_state const &session::craft() const noexcept {
  /// Report actual flight telemetry for the cockpit and scripted inspection
  return aircraft;
}
flight::angular_response const &session::flight_response() const noexcept {
  /// Report the angular rates and the stall protection's state for inspection
  return angular;
}
person_state const &session::pilot() const noexcept {
  /// Report the on-foot body independently of the remotely controlled aircraft
  return person;
}
std::string const &session::message() const noexcept {
  /// Keep transient game notices out of the console
  return notice;
}
void session::suspend_clock() noexcept {
  /// Front-end text/help/score screens replace the original external-program handoff and restart its elapsed-time segment
  clock.suspend();
  host_clock.reset();
}
uint32_t session::timer() const noexcept {
  /// Preserve the fast original timer used by flash colours and weapon delays
  return fast_ticks;
}
unsigned int session::frame_number() const noexcept {
  /// Retain the frame clock used by authored colour alternation and local-object timers
  return frame;
}
bool session::is_paused() const noexcept {
  /// Paused frames neither consume simulation time nor advance objective/weapon counters
  return paused;
}
bool session::messages_enabled() const noexcept {
  /// O toggles the original explanatory message boxes without changing simulation rules
  return messages;
}
std::optional<resources::radio_notice> session::take_radio() {
  /// Presentation consumes one original queued message while the core keeps no window or font state
  return std::exchange(radio, std::nullopt);
}
bool session::in_recording() const noexcept {
  return recording.has_value();
}
bool session::in_builder() const noexcept {
  return builder.has_value();
}
void session::begin_recording(std::span<uint8_t const> const data) {
  if(other) throw std::logic_error{"Two players cannot watch a recording"};
  recording.emplace(data);
  recorded_index = recorded_ticks = 0;
  recording_complete = false;
  messages = false;
  if(!controlled_aircraft) {
    auto const found{std::ranges::find_if(theatre.objects, [](auto const &object){
      return object.type == world::object_type::aircraft && object.has(world::object_flag::present);
    })};
    if(found != theatre.objects.end()) {
      enter_aircraft(static_cast<unsigned int>(found - theatre.objects.begin()));
    } else if(auto const index{weapons.spawn(world::object_type::aircraft, theatre.start)}) enter_aircraft(*index);
  }
  if(!recording->frames().empty()) {
    auto const &first{recording->frames().front()};
    aircraft.position = maths::world_position{first.position};
    aircraft.attitude = first.attitude;
    aircraft.world_to_body = maths::make_rotation(first.attitude);
    aircraft.body_to_world = maths::make_inverse_rotation(first.attitude);
    retain_aircraft();
  }
}
void session::begin_builder() {
  /// A builder copy remains frozen until saved; its original embedded definition is never modified.
  if(other) throw std::logic_error{"Two players cannot build a mission"};
  builder.emplace(theatre, geometry);
  invincible = true;
}
void session::edit(builder_command const command) {
  if(builder) builder->command(command);
}
void session::builder_speed(unsigned int const setting) {
  if(builder) builder->speed_setting(setting);
}
bool session::in_map() const noexcept {
  /// Map inspection freezes the sortie but continues the original independent input and blink clock
  return map.has_value();
}
bool session::looking_around() const noexcept {
  /// Num Lock or held Control directs the keypad at the pilot's view instead of the aircraft's control surfaces
  return looking;
}
bool session::walked_freely() const noexcept {
  /// Whether the pilot was on foot in any of the last frame's steps without a vehicle drawing them to it, which leaves them no
  /// turn, look or step of their own
  return free_on_foot;
}
bool session::chasing() const noexcept {
  /// Whether the view is from outside, behind the aircraft or the pilot, rather than the cockpit or the pilot's eyes
  return chase_view;
}
bool session::autopilot_engaged() const noexcept {
  /// The indicator follows actual engagement, including the native low-speed disengagement
  return angular.autopilot.engaged;
}
flight::damage_state const &session::aircraft_damage() const noexcept {
  /// Report individual native damage channels for the instrument panel
  return damage;
}
sortie_statistics const &session::statistics() const noexcept {
  /// Expose earned totals without permitting the presentation layer to edit gameplay state
  return weapons.stats();
}
sound_cues const &session::sounds() const noexcept {
  /// Audio observes successful gameplay events without consuming or mutating them
  return weapons.sounds();
}
proximity_sound const &session::proximity_sounds() const noexcept {
  /// Audio uses the preceding actor pass, as in the original pre-DRAWNEAR sound block
  return audible_proximity;
}

uint8_t session::rocket_indicator_colour() const noexcept {
  /// Native recharge makes the oil-pressure needle blue while charging, green when ready and red during ignition
  return rocket_timer.colour;
}
bool session::low_altitude_warning() const noexcept {
  /// The panel warning retains hysteresis independently of whether explanatory radio boxes are enabled
  return low_altitude;
}
unsigned int session::bomb_supply() const noexcept {
  /// Cockpit annunciators follow the same finite supply and recharge timer as actual bomb releases
  return weapons.bomb_supply();
}
bool session::remote_control() const noexcept {
  /// Remote operation retains engine sound and control while the pilot remains on foot
  return remote;
}
bool session::at_home(uint16_t const maximum_distance) const {
  /// HOMEDETECT uses the nearby control tower's three-dimensional range at the original one-sixty-fourth scale
  auto const &position{(mode == player_mode::in_aircraft || (mode == player_mode::dead && airframe_destroyed)) ? aircraft.position : person.position};
  for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
    auto const &object{theatre.objects[i]};
    if(object.type != world::object_type::control_tower || !object.has(world::object_flag::present)) continue;
    maths::fixed_vector relative{0, 0, 0};
    bool nearby{true};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      auto const delta{static_cast<int64_t>(object.position[axis]) - position[axis]};
      if(std::abs(delta) >= 1'048'576) nearby = false;
      relative[axis] = maths::word(static_cast<int32_t>(delta >> 6));
    }
    if(nearby && maths::magnitude(relative) <= maximum_distance) return true;
  }
  return false;
}
sortie_statistics session::results(bool const aborted) const {
  /// Combine combat credit with the pilot's actual present and historical sortie state
  sortie_statistics result{weapons.stats()};
  result.status |= sortie_flags;
  result.maximum_damage = damage.worst;
  result.aircraft_lost = aircraft_losses;
  result.contacting_type = std::to_underlying(fatal_contact);
  result.elapsed_seconds = clock.elapsed();
  if(at_home() || mode == player_mode::returned) result.mark(sortie_status::home);
#ifndef N64
  // whoever has won an errand and is still on foot is among friends, as safe as at home, unless they have woken the saucers since
  if(errands.won && mode == player_mode::on_foot && theatre.saucers != world::saucer_posts::awake) result.mark(sortie_status::home);
#endif
  if(mode == player_mode::dead) {
    result.mark(sortie_status::killed);
  }
  if(mode == player_mode::captured) result.mark(sortie_status::captured);
  if(mode == player_mode::rescued) result.mark(sortie_status::rescued);
  if(mode == player_mode::earth_saved) result.mark(sortie_status::earth_saved);
  if(invincible) result.mark(sortie_status::invincible);
  if(aborted) result.mark(sortie_status::aborted);
  return result;
}
player_state const *session::flown_by(unsigned int const index) const noexcept {
  /// The player whose aircraft a placed object is, or none
  if(controlled_aircraft == index) return this;
  return other && other->controlled_aircraft == index ? &*other : nullptr;
}
world::theatre session::snapshot() const {
  /// Preserve permanent live placements and return the retained aircraft to the saved world, excluding ephemeral particles and bullets
  world::theatre result;
  result.tiles = theatre.tiles;
  result.start = maths::world_position{theatre.start};
  if(theatre.expansion && at_home()) world::select_airfield(result, world::nearest_airfield(theatre, this->observer()));
  result.sky = theatre.sky;
  result.environment = theatre.environment;
  result.briefing = theatre.briefing;
  result.missions = theatre.missions;
  result.training = theatre.training;
  result.scenery = theatre.scenery;
  result.models = theatre.models;
  result.forcefields = theatre.forcefields;
  result.set_saucers(theatre.saucers, theatre.grounds);
  result.set_errands(theatre.errands);
#ifndef N64
  bool const on_errands{std::ranges::any_of(errands.begun, [](auto const &begun){return begun.has_value();})};
#endif
  for(unsigned int i{0}; i != theatre.objects.size(); ++i) {
    auto const &object{theatre.objects[i]};
    auto const &definition{geometry.definition(object.type)};
#ifndef N64
    // what an errand's blasts leave is gone by the next flight, as nothing would clear it from a saved world
    if(on_errands && i >= weapons.stored_objects() && (object.type == world::object_type::shard || object.type == world::object_type::shard_2
      || (object.type == world::object_type::crater && !object.has(world::object_flag::special)))) continue;
#endif
    if(i >= weapons.stored_objects() && (definition.properties & std::to_underlying(world::object_property::temporary)) != 0) continue;
    if(auto const *const owner{flown_by(i)}) {
      auto retained{object};
      retained.flags |= std::to_underlying(world::object_flag::present);
      retained.position = maths::world_position{owner->aircraft.position};
      retained.attitude = owner->aircraft.attitude;
      if(owner->landing.crash_landing || owner->airframe_destroyed) retained.flags = static_cast<uint16_t>((retained.flags | 0x104u) & ~8u);
      result.objects.push_back(std::move(retained));
    } else if(object.has(world::object_flag::present)) result.objects.push_back(object);
  }
  return result;
}
bool session::finished() const noexcept {
  if(recording_complete) return true;
  /// Terminal sortie states leave flight input and simulation to the result/front-end flow; of two players, once both are out,
  /// but in a dogfight they start again
  return !match && out(*this) && (!other || out(*other));
}
void session::relocate(world::mission_start const &start) {
#ifndef N64
  if(start.sends_on != world::errand::none) {
    begin_errand(start);
    return;
  }
#endif
  continuous = {};
  /// DONEWMISS retains pitch/roll, assigns the intelligence start and launches with 5000 forward airflow
  if(mode != player_mode::in_aircraft) {
    notice = "You must be in an aircraft to start in the air";
    return;
  }
  if(damage.total >= 16) {
    notice = "Aircraft too damaged for a mission jump";
    if(messages) radio = resources::radio_notice::jump_damaged;
    return;
  }
  aircraft.position = maths::world_position{start.position};
  aircraft.attitude.heading = start.heading;
  aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
  aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
  aircraft.body_velocity = maths::fixed_vector{5000, 0, 0};
  aircraft.scaled_body_velocity = maths::fixed_vector{312, 0, 0};
  aircraft.velocity = maths::transform(aircraft.body_to_world, aircraft.body_velocity);
  aircraft.throttle = damage.maximum_throttle;
  aircraft.on_ground = false;
  flight::restore_attack_reading(aircraft);
  landing = {
    .stopped{false},
  };
  left_ground = true;
  retain_aircraft();
  refresh_enemies();
  notice = start.title;
}
bool session::request_exit() {
  /// The first Escape away from base queues the original warning; a later Escape ends the sortie
  uint16_t constexpr warning_home_range{5200};
  if(messages && !at_home(warning_home_range) && !exit_warned) {
    exit_warned = true;
    radio = mode == player_mode::in_aircraft ? resources::radio_notice::leave_aircraft : resources::radio_notice::leave_on_foot;
    return false;
  }
  return true;
}
bool session::take_tower() {
  /// HUTTIM asks the unified front end for intelligence without ending or recording the current sortie
  return std::exchange(tower_request, false);
}
void session::resume_from_tower() {
  /// DOTOWER returns a walking pilot outside the doorway and repairs the retained aircraft before flight resumes
  if(!visiting_tower || tower_request) return;
  visiting_tower = false;
  person.position.y = maths::dword(static_cast<int64_t>(person.position.y) - 2000);
  person.attitude.heading = static_cast<maths::angle>(-16'384);
  person.velocity = maths::fixed_vector{0, 0, 0};
  person.tumble = vec2<int16_t>{0, 0};
  head_angles = {};
  if(controlled_aircraft && !airframe_destroyed) {
    auto &object{theatre.objects[*controlled_aircraft]};
    object.flags = 1;
    theatre.mark_slot(*controlled_aircraft, false);
    object.pose = world::model_pose::normal;
    aircraft.attitude.pitch = static_cast<maths::angle>(-1500);
    aircraft.position.z = flight::landing_state::aircraft_height;
    aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
    aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
    aircraft.rocket_ticks = rocket_charge::capacity;
    rocket_timer = {
      .previous_tick{static_cast<uint16_t>(fast_ticks >> 6)},
    };
    rocket_requested = false;
    landing.crash_landing = false;
    landing.stopped = true;
    retain_aircraft();
  }
  auto const worst{damage.worst};
  damage = {};
  damage.worst = worst;
  damage.invincible = invincible;
  angular.wing_damage = angular.rudder_damage = angular.stability_damage = 0;
  vision.restore();
  notice = "Returned from airbase intelligence";
}
void session::set_invincible(bool const value) noexcept {
  /// Training's invulnerability setting is the original damage immunity flag
  invincible = value;
  each_state([value](player_state &state){state.damage.invincible = value;});
}
void session::set_beginner_flight(bool const enabled) noexcept {
  /// The original beginner aerodynamics adds gentle pitch-to-level feedback without changing the force model
  beginner_flight = enabled;
  each_state([enabled](player_state &state){state.angular.beginner_flight = enabled;});
}
void session::set_experimental_clearance(bool const permitted) noexcept {
  /// Campaign rank grants access to the black experimental aircraft's throttle
  experimental_clearance = permitted;
}
void session::begin_scripted_flight(maths::world_position const &position, maths::angles const attitude, int16_t const speed,
                                    uint16_t const throttle, bool const flaps, uint32_t const seed, bool const experimental) {
  /// A new aircraft flying from here for a scripted flight: seeded, invulnerable and without radio messages
  // One of two players starts again for it, first, as that changes nothing if there is no room.
  if(other) start_in_aircraft(position, attitude);
  random = maths::random_source{seed};
  messages = false;
  set_invincible(true);
  set_experimental_clearance(true);
  if(!other) {
    auto const index{place_aircraft(position)};
    if(!index) throw std::runtime_error{"No free aircraft slot"};
    auto &object{theatre.objects[*index]};
    object.flags &= static_cast<uint16_t>(~0x104u);
    if(experimental) object.flags |= 0x2000;
    enter_aircraft(*index);
  } else if(experimental) {
    theatre.objects[*controlled_aircraft].flags |= 0x2000;
    aircraft.variant = flight::aircraft_variant::experimental;
  }
  aircraft.position = position;
  aircraft.attitude = attitude;
  aircraft.world_to_body = maths::make_rotation(attitude);
  aircraft.body_to_world = maths::make_inverse_rotation(attitude);
  aircraft.body_velocity = {speed, 0, 0};
  aircraft.scaled_body_velocity = {static_cast<int16_t>(speed / 16), 0, 0};
  aircraft.velocity = maths::transform(aircraft.body_to_world, aircraft.body_velocity);
  aircraft.throttle = throttle;
  aircraft.flaps = flaps;
  aircraft.on_ground = position.z <= flight::landing_state::aircraft_height;
  landing.stopped = false;
  left_ground = !aircraft.on_ground;
  retain_aircraft();
  refresh_enemies();
}
void session::refresh_enemies() {
  /// The enemies about the players still in the game are counted afresh, the selected one having come from elsewhere
  if(!other || out(*other)) return enemies.refresh_census(aircraft.position);
  auto const second{observer_of(*other)};
  enemies.refresh_census(aircraft.position, &second);
}

} // namespace corncob::game
