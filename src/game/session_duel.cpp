#include <algorithm>
#include <cstdlib>
#include <stdexcept>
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
  if(result) {
    // With all its kind has besides its own: the worlds place some aircraft without what a round needs to hit them.
    auto const &definition{geometry.definition(result->type)};
    result->flags |= definition.flags;
    result->collision_extents = maths::fixed_vector{definition.collision_extents};
    result->collision_group = 1;                                               // Apart from the players' rounds, as an aircraft is.
  }
  return result;
}
std::array<session::blows, 2> session::find_blows() {
  /// All that hits either player as they and the world now stand, before any of it moves, hurts or destroys anything
  std::array<blows, 2> found;
  for(unsigned int const player : {0u, 1u}) found[player].target = target(state_of(player));
  for(unsigned int const player : {0u, 1u}) {
    auto const &state{state_of(player)};
    auto const &hit{found[player].target};
    if(out(state)) continue;
    for(unsigned int i{theatre.next_object(0)}; i != theatre.objects.size(); i = theatre.next_object(i + 1)) {
      auto const &object{theatre.objects[i]};
      if(!object.has(world::object_flag::present)) continue;
      if(state.controlled_aircraft && touches_aircraft(state, i)) found[player].contacts.push_back({i, world::placed_object{object}});
      if(hit && is_round(object) && weapons.owner(i) == 1 - player && objects_overlap(object, *hit)) found[player].rounds.push_back({i, world::placed_object{object}});
    }
  }
  // Two aircraft flown into each other meet where an aircraft would meet one standing, and then not again for a while.
  auto const &first{found[0].target};
  auto const &second{found[1].target};
  if(first && second && state_of(0).mode == player_mode::in_aircraft && state_of(1).mode == player_mode::in_aircraft && (!last_ram || fast_ticks - *last_ram >= 200)) {
    bool met{true};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      auto const apart{maths::dword(static_cast<int64_t>(first->position[axis]) - second->position[axis])};
      met = met && std::abs(static_cast<int64_t>(apart)) < static_cast<uint16_t>(first->collision_extents[axis]);
    }
    found[0].rammed = found[1].rammed = met;
    if(met) last_ram = fast_ticks;
  }
  return found;
}
void session::suffer(blows const &found, flight::time_step const step) {
  /// What was found to hit the selected player hurts them, whatever has become since of what did it
  std::vector<unsigned int> contacts;
  for(auto const &met : found.contacts) meet_object(met.index, met.object, contacts, step);
  if(controlled_aircraft) aircraft_contacts = std::move(contacts);
  for(auto const &round : found.rounds) {
    // the round is spent, whatever is left of the player to hurt; one fired by remote control has no collision of its own
    auto &spent{theatre.objects[round.index]};
    if(spent.type == round.object.type && spent.has(world::object_flag::collision_callback)) {
      weapons.damage(round.index, *found.target);
    } else if(spent.type == round.object.type) spent.flags = 0;
    if(damage.invincible || invincible) continue;
    if(mode == player_mode::in_aircraft) {
      fatal_contact = round.object.type;
      flight::apply_damage(damage, aircraft, round.object.has(world::object_flag::six_hit_attack) ? 6 : 1, random, step);
      notice = "Aircraft hit - E ejects";
    } else if(mode == player_mode::on_foot) {
      fatal_contact = round.object.type;
      mode = player_mode::dead;
      notice = "Shot on foot";
    }
  }
  if(found.rammed && mode == player_mode::in_aircraft) {
    fatal_contact = world::object_type::aircraft;
    for(unsigned int const axis : {0u, 1u}) aircraft.velocity[axis] = static_cast<int16_t>(maths::negate(aircraft.velocity[axis]) >> 1);
    flight::apply_damage(damage, aircraft, 75, random, step);
    notice = "Aircraft rammed - E ejects";
  }
}

void session::begin_dogfight(std::array<start_place, 2> const &starts) {
  if(!other) throw std::logic_error{"A dogfight needs two players"};
  places = starts;
  match = dogfight{};
  weapons.clear_effects();                                                     // Nothing left flying decides the next match.
  for(unsigned int const player : {0u, 1u}) start_again(player, places[player]);
}
void session::start_again(unsigned int const player, start_place const &place) {
  unsigned int const chosen{selected};
  select(player);
  try {
    start_in_aircraft(place.position, place.attitude);
  } catch(std::runtime_error const &) {
    match->retry(player);                                                      // No room for an aircraft just now.
  }
  select(chosen);
}
bool session::lost(player_state const &state) noexcept {
  /// Whether a player has no aircraft fit to fight in: left, crashed, or broken up
  return state.mode != player_mode::in_aircraft || state.landing.crash_landing || state.damage.total >= dogfight::fatal_damage;
}
bool session::may_fire(unsigned int const player) const noexcept {
  /// Who has lost their aircraft fights again in the next, from the moment they lose it
  return !match || !lost(state_of(player));
}
bool session::lost_aircraft() const noexcept {
  return match && lost(*this);
}
dogfight const *session::contest() const noexcept {
  return match ? &*match : nullptr;
}
void session::judge(flight::time_step const step) {
  /// Who has lost their aircraft in this step, once all that happened in it has, and who starts again
  if(!match) return;
  std::array<bool, 2> losses{};
  for(unsigned int const player : {0u, 1u}) {
    player_state &state{player == selected ? *this : *other};
    if(state.mode == player_mode::in_aircraft && state.damage.total >= dogfight::fatal_damage) {
      auto wreck{theatre.objects[*state.controlled_aircraft]};
      wreck.position = state.aircraft.position;
      wreck.velocity = state.aircraft.velocity;
      weapons.explosion(wreck.position);
      weapons.shatter(wreck, 10, true);
      state.airframe_destroyed = true;
      ++state.aircraft_losses;
      state.mode = player_mode::dead;
      state.notice = "Shot down";
    }
    losses[player] = lost(state);
  }
  auto const again{match->advance(losses, step.clock_tick)};
  for(unsigned int const player : {0u, 1u}) {
    if(!again[player]) continue;
    // Of both starting again the first has their own end. Anyone else goes where the other isn't: the pilot, once they have
    // left their aircraft.
    auto const opponent{observer_of(state_of(1 - player))};
    bool const first{(player == 0 && again[1]) || world::second_is_nearer(opponent, places[0].position, places[1].position)};
    start_again(player, places[first ? 0 : 1]);
  }
  if(match->over()) paused = true;
}

} // namespace corncob::game
