#include <algorithm>
#include <cstdlib>
#include "session.h"

namespace corncob::game {

namespace {

bool is_round(world::placed_object const &object) noexcept {
  return object.type == world::object_type::bullets || object.type == world::object_type::missile;
}

} // anonymous namespace

std::optional<world::placed_object> session::target(player_state const &state) const {
  /// What of a player a round can hit: the aircraft they fly, or else the person
  if(out(state)) return std::nullopt;
  auto result{body(state, state.mode == player_mode::on_foot)};
  if(result && state.mode == player_mode::on_foot) {
    auto const &definition{geometry.definition(result->type)};
    result->flags = definition.flags;
    result->collision_extents = maths::fixed_vector{definition.collision_extents};
    result->collision_group = 1;                                               // Apart from the players' rounds, as an aircraft is.
  }
  return result;
}
std::array<session::blows, 2> session::find_blows() const {
  /// All that hits either player as they and the world now stand, before any of it moves, hurts or destroys anything
  std::array<blows, 2> found;
  std::array<std::optional<world::placed_object>, 2> const targets{target(state_of(0)), target(state_of(1))};
  for(unsigned int const player : {0u, 1u}) {
    auto const &state{state_of(player)};
    if(out(state)) continue;
    for(unsigned int i{0}; i != theatre.objects.size(); ++i) {
      auto const &object{theatre.objects[i]};
      if(!object.has(world::object_flag::present)) continue;
      if(state.controlled_aircraft && touches_aircraft(state, i)) found[player].contacts.push_back({i, world::placed_object{object}});
      if(targets[player] && is_round(object) && weapons.owner(i) == 1 - player && objects_overlap(object, *targets[player])) found[player].rounds.push_back({i, world::placed_object{object}});
    }
  }
  // Two aircraft flown into each other meet as an aircraft meets one standing.
  if(state_of(0).mode == player_mode::in_aircraft && state_of(1).mode == player_mode::in_aircraft && targets[0] && targets[1]) {
    bool met{true};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      auto const apart{maths::dword(static_cast<int64_t>(targets[0]->position[axis]) - targets[1]->position[axis])};
      met = met && std::abs(static_cast<int64_t>(apart)) < static_cast<uint16_t>(targets[0]->collision_extents[axis]);
    }
    found[0].rammed = found[1].rammed = met;
  }
  return found;
}
void session::suffer(blows const &found, flight::time_step const step) {
  /// What was found to hit the selected player hurts them, whatever has become since of what did it
  std::vector<unsigned int> contacts;
  for(auto const &met : found.contacts) meet_object(met.index, met.object, contacts, step);
  if(controlled_aircraft) aircraft_contacts = std::move(contacts);
  for(auto const &round : found.rounds) {
    bool const flying{mode == player_mode::in_aircraft};
    if(auto const hit{target(*this)}) weapons.damage(round.index, *hit);
    if(damage.invincible || invincible) continue;
    if(flying) {
      flight::apply_damage(damage, aircraft, round.object.has(world::object_flag::six_hit_attack) ? 6 : 1, random, step);
      notice = "Aircraft hit - E ejects";
    } else if(mode == player_mode::on_foot) {
      fatal_contact = round.object.type;
      mode = player_mode::dead;
      notice = "Shot on foot";
    }
  }
  if(found.rammed && mode == player_mode::in_aircraft && (!last_ram || fast_ticks - *last_ram >= 200)) {
    last_ram = fast_ticks;
    for(unsigned int const axis : {0u, 1u}) aircraft.velocity[axis] = static_cast<int16_t>(maths::negate(aircraft.velocity[axis]) >> 1);
    flight::apply_damage(damage, aircraft, 75, random, step);
    notice = "Aircraft rammed - E ejects";
  }
}

} // namespace corncob::game
