// What takes forcefields down: the original's rule for the original worlds, and the rule a fork world may choose instead.
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include "game/actors.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}

void destroy(world::placed_object &orb) {
  // as combat::damage leaves a destroyed orb: its quality kept, present and updating
  orb.type = world::object_type::destroyed_generator_orb;
  orb.flags = static_cast<uint16_t>((orb.flags & 0xff00u) | 0x11u);
}

bool standing(world::placed_object const &forcefield) {
  return forcefield.flags != 0;
}

void advance(resources::geometry_bank const &geometry, world::theatre &theatre, maths::world_position const &observer) {
  game::combat weapons{geometry, theatre};
  game::actors actors{geometry, theatre, weapons};
  maths::fixed_vector const velocity{0, 0, 0};
  for(uint32_t step{0}; step != 4; ++step) actors.advance({observer, observer, velocity, false, step * 40}, {5, 5});
}

// A forcefield roof with two orbs under it: one whose goal is its own destruction, and one whose goal is the vehicles.
world::theatre enclosure(resources::geometry_bank const &geometry, world::forcefield_rule const rule) {
  world::theatre theatre;
  theatre.forcefields = rule;
  auto add{[&](world::object_type const type, int32_t const x, uint16_t const flags){
    theatre.objects.push_back({.position{x, 4'000'000, 11'200}, .attitude{}, .type{type}, .flags{flags}, .timer{32'000}});
  }};
  add(world::object_type::forcefield_z, 4'000'000, geometry.definition(world::object_type::forcefield_z).flags);
  add(world::object_type::generator_orb, 4'010'000, 0x00b9);
  add(world::object_type::generator_orb, 4'020'000, 0x30b9);
  return theatre;
}

void rule_checks(resources::geometry_bank const &geometry) {
  maths::world_position const observer{4'000'000, 3'900'000, 20'000};
  auto const after{[&](world::forcefield_rule const rule, bool const target, bool const other){
    auto theatre{enclosure(geometry, rule)};
    require(standing(theatre.objects[0]), "the forcefield's flags leave it down from the start");
    if(target) destroy(theatre.objects[1]);
    if(other) destroy(theatre.objects[2]);
    advance(geometry, theatre, observer);
    return standing(theatre.objects[0]);
  }};
  using enum world::forcefield_rule;
  // The original's: down once every orb in the neighbourhood is, whatever its goal.
  require(after(any_orb, false, false), "the original rule took the forcefield down with no orb destroyed");
  require(after(any_orb, true, false), "the original rule took the forcefield down while an orb stands");
  require(after(any_orb, false, true), "the original rule took the forcefield down while an orb stands");
  require(!after(any_orb, true, true), "the original rule left the forcefield up with every orb destroyed");
  // The fork's choice: down once every orb whose goal is its own destruction is, whatever the others do.
  require(after(target_orbs, false, false), "the fork's rule took the forcefield down with no orb destroyed");
  require(!after(target_orbs, true, false), "the fork's rule left the forcefield up with its target orb destroyed");
  require(after(target_orbs, false, true), "the fork's rule took the forcefield down for an orb with another goal");
  require(!after(target_orbs, true, true), "the fork's rule left the forcefield up with every orb destroyed");
}

void catalog_checks() {
  // Every original world keeps the original's rule; the fork's worlds choose theirs.
  unsigned int fork_rules{0};
  for(auto const group : {world::theatre_group::earth, world::theatre_group::other_worlds, world::theatre_group::practice}) {
    for(auto const &definition : world::theatres(group)) {
      bool const forks_own{std::ranges::contains(world::fork_worlds_catalog, definition.name, &world::theatre_definition::name)};
      auto const rule{world::load_theatre(definition.name).forcefields};
      if(forks_own) {
        fork_rules += rule == world::forcefield_rule::target_orbs;
      } else {
        require(rule == world::forcefield_rule::any_orb, std::string{"an original world doesn't keep the original forcefield rule: "} + std::string{definition.name});
      }
    }
  }
  require(fork_rules == world::fork_worlds_catalog.size(), "COBWORKS doesn't choose its own forcefield rule");
}

void store_checks(resources::geometry_bank const &geometry) {
  // COBWORKS: the roof stands while tool rental's orb does, and falls with it, whichever of the other orbs stand.
  auto const store{world::load_theatre("other_worlds/cobworks")};
  // present ones only: combat adds spare slots, of the orb's type but not present
  auto const is{[](world::object_type const type){return [type](world::placed_object const &object){
    return object.type == type && object.has(world::object_flag::present);
  };}};
  auto const roof{std::ranges::count_if(store.objects, is(world::object_type::forcefield_z))};
  require(roof > 0, "the store has no roof");
  auto const orbs{std::ranges::count_if(store.objects, is(world::object_type::generator_orb))};
  auto const target{std::ranges::find_if(store.objects, [](world::placed_object const &object){
    return object.type == world::object_type::generator_orb && object.quality() == 0;
  })};
  require(target != store.objects.end(), "tool rental's orb isn't the one whose goal is its own destruction");
  auto const tool_rental{static_cast<size_t>(target - store.objects.begin())};
  maths::world_position const observer{target->position.x, target->position.y - 50'000, 20'000};
  auto const roof_up{[&](world::theatre const &theatre){
    return std::ranges::count_if(theatre.objects, is(world::object_type::forcefield_z));
  }};

  auto others_down{store};
  for(auto &object : others_down.objects) {
    if(object.type == world::object_type::generator_orb && object.quality() != 0) destroy(object);
  }
  advance(geometry, others_down, observer);
  require(roof_up(others_down) == roof, "the roof fell with the missions' other orbs while tool rental's stands");

  auto rental_down{store};
  destroy(rental_down.objects[tool_rental]);
  advance(geometry, rental_down, observer);
  require(roof_up(rental_down) == 0, "the roof stands with tool rental's orb destroyed");
  require(std::ranges::count_if(rental_down.objects, is(world::object_type::generator_orb)) == orbs - 1,
    "destroying tool rental's orb took another orb with it");

  // Under the original's rule the same world would keep its roof while any mission's orb stands.
  if(orbs > 1) {
    auto original_rule{store};
    original_rule.forcefields = world::forcefield_rule::any_orb;
    destroy(original_rule.objects[tool_rental]);
    advance(geometry, original_rule, observer);
    require(roof_up(original_rule) == roof, "the original rule took the store's roof down while its missions' orbs stand");
  }
}

} // namespace

int main() {
  resources::geometry_bank const geometry{resources::engine_data_asset()};
  rule_checks(geometry);
  catalog_checks();
  store_checks(geometry);
  std::cout << "Forcefields keep the original's rule in the original worlds, and COBWORKS's roof falls with tool rental's orb\n";
}
