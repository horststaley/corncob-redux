#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include "game/combat.h"
#include "game/session.h"
#include "game/timing.h"
#include "resources/assets.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace world = corncob::world;
using corncob::resources::geometry_bank;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

// Open sky, high enough that nothing dropped or fired reaches the ground soon, with both players' weapons in it.
struct sky {
  world::theatre theatre;
  game::combat weapons;
  maths::world_position position{0, 0, 200'000};
  maths::angles attitude{};
  maths::rotation body_to_world{maths::make_inverse_rotation(attitude)};
  uint32_t tick{0};

  explicit sky(geometry_bank const &geometry) : weapons{geometry, theatre} {
    weapons.second_pool(true);
  }
  game::weapon_origin origin(bool const on_foot = false) const {
    return {position, attitude, body_to_world, 0, on_foot, false, false};
  }
  // One step of each player's trigger.
  void step(game::weapon_controls const &first, game::weapon_controls const &second) {
    tick += game::timing::pit_ticks_per_step;
    for(unsigned int const player : {0u, 1u}) {
      weapons.select_player(player);
      weapons.fire(player == 0 ? first : second, origin(), tick, {});
    }
    weapons.select_player(0);
    weapons.advance(position, {});
  }
  unsigned int drop(unsigned int const player) {
    weapons.select_player(player);
    corncob::flight::aircraft_state aircraft;
    aircraft.position = maths::world_position{position};
    aircraft.body_to_world = body_to_world;
    require(weapons.drop_bomb(aircraft, tick, {}), "no bomb was dropped");
    weapons.select_player(0);
    return latest(world::object_type::bomb);
  }
  unsigned int latest(world::object_type const type) const {
    auto const &objects{theatre.objects};
    for(auto i{objects.size()}; i-- != 0;) {
      if(objects[i].type == type && objects[i].flags != 0) return static_cast<unsigned int>(i);
    }
    throw std::runtime_error{"nothing of that type was fired"};
  }
  unsigned int count(world::object_type const type, std::optional<unsigned int> const owner) const {
    unsigned int found{0};
    for(unsigned int i{0}; i != theatre.objects.size(); ++i) found += theatre.objects[i].flags != 0 && theatre.objects[i].type == type && weapons.owner(i) == owner;
    return found;
  }
};

void check_supplies(geometry_bank const &geometry) {
  /// Each player fires, drops and rearms from their own supply alone
  sky both{geometry};
  auto &weapons{both.weapons};
  weapons.select_player(7);
  require(weapons.selected_player() == 0, "a player who isn't there was selected");
  for(unsigned int bomb{0}; bomb != game::combat::bomb_capacity; ++bomb) both.drop(1);
  require(weapons.bomb_supply() == game::combat::bomb_capacity, "one player's bombs came from the other's supply");
  weapons.select_player(1);
  require(weapons.selected_player() == 1 && weapons.bomb_supply() == 0, "a player's bombs are not counted");
  corncob::flight::aircraft_state aircraft;
  require(!weapons.drop_bomb(aircraft, both.tick, {}), "a player dropped the other's bomb");
  weapons.rearm_person();
  require(weapons.ammunition() == 20, "a pistol was not loaded");
  require(weapons.plant_charge(both.position) && !weapons.plant_charge(both.position), "a player had not one charge");
  weapons.rearm();
  require(weapons.bomb_supply() == game::combat::bomb_capacity, "a player was not rearmed");
  weapons.select_player(0);
  require(weapons.ammunition() == 0 && !weapons.plant_charge(both.position), "one player's pistol and charge were the other's too");
}

void check_guns(geometry_bank const &geometry) {
  /// Neither player's guns heat the other's, nor take the rounds the other needs, whoever fires first
  auto shots{[&](game::weapon_controls const &first, game::weapon_controls const &second){
    sky both{geometry};
    std::array<unsigned int, 2> most{};
    for(unsigned int step{0}; step != 200; ++step) {
      both.step(first, second);
      for(unsigned int const player : {0u, 1u}) most[player] = std::max(most[player], both.count(world::object_type::bullets, player));
    }
    return std::pair{both.weapons.sounds().gunshots, most};
  }};
  game::weapon_controls const firing{.gun{true}, .sustained{true}};
  auto const [alone, first_only]{shots(firing, {})};
  auto const [other_alone, second_only]{shots({}, firing)};
  auto const [together, each]{shots(firing, firing)};
  require(alone > 40 && other_alone == alone && first_only[1] == 0 && second_only[0] == 0, "a player's guns do not fire alone");
  require(together == 2 * alone && each[0] == first_only[0] && each[1] == second_only[1], "one player's rounds took the other's");
}

void check_limits(geometry_bank const &geometry) {
  /// Full pools take no bomb or charge, a full pool or an empty pistol fires nothing, and a long wait gives back one bomb
  sky both{geometry};
  auto &weapons{both.weapons};
  auto fill{[&](unsigned int const from, unsigned int const count){
    for(unsigned int i{from}; i != from + count; ++i) both.theatre.objects[weapons.stored_objects() + i].flags = 1;
  }};
  unsigned int constexpr effects{game::combat::effect_capacity}, rounds{game::combat::bullet_capacity};
  both.drop(1);
  auto wait{[&]{
    weapons.fire({}, both.origin(), 1u << 30, {});
    return weapons.bomb_supply();
  }};
  both.drop(1);
  weapons.select_player(1);
  require(wait() == 2 && wait() == 2, "a long wait gave back more than one bomb");
  weapons.rearm_person();
  fill(0, effects);
  corncob::flight::aircraft_state aircraft;
  require(!weapons.drop_bomb(aircraft, 0, {}) && weapons.bomb_supply() == 2 && !weapons.plant_charge(both.position), "something was put in a full pool");
  both.theatre.objects[weapons.stored_objects()].flags = 0;
  require(weapons.plant_charge(both.position), "a full pool took the charge");

  for(unsigned int const player : {0u, 1u}) {
    weapons.select_player(player);
    weapons.rearm_person();
    fill(effects + player * rounds, rounds);
    require(!weapons.shoot(both.origin(), false, {}) && weapons.ammunition() == 20, "an aircraft fired into a full pool");
    for(unsigned int left{20}; left-- != 0;) require(!weapons.shoot(both.origin(true), false, {}) && weapons.ammunition() == left, "a pistol lost no round to a full pool");
    for(unsigned int i{0}; i != rounds; ++i) both.theatre.objects[weapons.stored_objects() + effects + player * rounds + i].flags = 0;
    require(!weapons.shoot(both.origin(true), false, {}) && weapons.ammunition() == 0 && both.count(world::object_type::bullets, player) == 0 && weapons.sounds().gunshots == 0,
            "an empty pistol fired");
  }
}

void check_owners(geometry_bank const &geometry) {
  /// What a player fires is theirs until it is gone; what comes of it is nobody's
  using enum world::object_type;
  sky both{geometry};
  auto &weapons{both.weapons};
  require(!weapons.owner(0) && !weapons.owner(100'000), "an empty slot has an owner");
  both.step({.gun{true}}, {.gun{true}, .missile{true}});
  require(both.count(bullets, 0u) == 1 && both.count(bullets, 1u) == 1 && both.count(missile, 1u) == 1 && both.count(missile, 0u) == 0 && both.count(bullets, std::nullopt) == 0,
          "a shot is not its firer's");
  weapons.select_player(1);
  weapons.rearm_person();
  require(weapons.plant_charge(both.position), "no charge was planted");
  auto const charge{both.latest(bomb)};
  require(weapons.owner(charge) == 1u, "a charge is not the player's who planted it");
  weapons.select_player(0);

  // A missile's end leaves an explosion and fragments, and its slot to whatever is next.
  auto const fired{both.latest(missile)};
  weapons.detonate_object(fired);
  require(!weapons.owner(fired), "a missile that is gone still has an owner");
  require(both.count(explosion, std::nullopt) == 1 && both.count(explosion, 0u) == 0 && both.count(explosion, 1u) == 0, "an explosion is a player's");
  for(unsigned int spawned{0}; spawned != game::combat::effect_capacity - 1; ++spawned) {
    if(auto const index{weapons.spawn(shard, both.position)}) require(!weapons.owner(*index), "a slot kept the owner of what was in it");
  }
  // A bomb low down becomes a crater in its own slot.
  sky low{geometry};
  low.position.z = 5000;
  auto const dropped{low.drop(1)};
  require(low.weapons.owner(dropped) == 1u, "a bomb is not its dropper's");
  low.weapons.detonate_object(dropped);
  require(low.theatre.objects[dropped].type == crater && low.theatre.objects[dropped].flags != 0 && !low.weapons.owner(dropped), "a crater is a player's");
}

void check_charges(geometry_bank const &geometry) {
  /// D arms the player's own charge, and one that is nobody's, but not the other player's
  sky both{geometry};
  auto &weapons{both.weapons};
  std::array<unsigned int, 3> charges{};
  for(unsigned int const player : {0u, 1u}) {
    weapons.select_player(player);
    weapons.rearm_person();
    require(weapons.plant_charge({both.position.x + 50'000 * static_cast<int>(player), 0, both.position.z}), "no charge was planted");
    for(unsigned int i{0}; i != both.theatre.objects.size(); ++i) {
      if(weapons.owner(i) == player) charges[player] = i;
    }
  }
  charges[2] = *weapons.spawn(world::object_type::bomb, {0, 90'000, both.position.z});
  both.theatre.objects[charges[2]].flags = both.theatre.objects[charges[0]].flags;
  weapons.select_player(1);
  weapons.arm_charges();
  auto armed{[&](unsigned int const which){return both.theatre.objects[charges[which]].has(world::object_flag::heavy_attack);}};
  require(!armed(0) && armed(1) && armed(2), "a player did not arm their own charge alone");
}

void check_bombs(geometry_bank const &geometry) {
  /// A bomb arms once it is far enough from who dropped it, wherever the other is; an enemy's, from the nearest player
  auto armed{[&](std::optional<unsigned int> const dropper, bool const second_far){
    sky both{geometry};
    unsigned int bomb;
    if(dropper) {
      bomb = both.drop(*dropper);
    } else {
      bomb = *both.weapons.spawn(world::object_type::bomb, both.position);
      both.theatre.objects[bomb].flags &= static_cast<uint16_t>(~0xe8u);
    }
    maths::world_position const far{both.position.x + 100'000, both.position.y, both.position.z};
    std::array<game::combat_viewer, 2> const players{
      game::combat_viewer{maths::world_position{second_far ? both.position : far}, false, true},
      game::combat_viewer{maths::world_position{second_far ? far : both.position}, false, true},
    };
    both.weapons.move(players, {}, 0);
    return both.theatre.objects[bomb].has(world::object_flag::heavy_attack);
  }};
  for(bool const second_far : {false, true}) {
    require(armed(0u, second_far) != second_far && armed(1u, second_far) == second_far, "a bomb did not arm by its distance from who dropped it");
    require(!armed(std::nullopt, second_far), "an enemy's bomb armed beside a player");
  }

  // with one player's view alone, either's bomb goes by it
  for(unsigned int const dropper : {0u, 1u}) {
    for(unsigned int const viewer : {0u, 1u}) {
      sky both{geometry};
      auto const bomb{both.drop(dropper)};
      both.weapons.move(both.position, {}, false, 0, viewer);
      require(!both.theatre.objects[bomb].has(world::object_flag::heavy_attack), "a bomb armed beside the one player watching");
    }
  }
}

void check_vehicles(geometry_bank const &geometry) {
  /// A vehicle that is hit turns on the player nearest to it
  for(unsigned int const near : {0u, 1u}) {
    world::theatre theatre;
    theatre.objects.push_back({
      .position{0, 0, 0},
      .attitude{},
      .type{world::object_type::rescue_van},
      .flags{static_cast<uint16_t>(geometry.definition(world::object_type::rescue_van).flags | std::to_underlying(world::object_flag::special))},
      .timer{20'000},
    });
    game::combat weapons{geometry, theatre};
    std::array<game::combat_viewer, 2> players{game::combat_viewer{{90'000, 0, 0}, true, true}, game::combat_viewer{{90'000, 0, 0}, true, true}};
    players[near].position = maths::world_position{300, 0, 0};
    weapons.move(players, {}, 0);
    world::placed_object attacker{};
    attacker.type = world::object_type::flotsam_1;                             // Which such a van turns from, unharmed.
    attacker.flags = 9;
    weapons.damage(0, attacker);
    for(unsigned int const nobody : {2u, 3u, ~0u}) {
      auto const none{weapons.take_vehicle_effects(nobody)};
      require(!none.capture_pending && !none.rescued, "a vehicle went for a player there isn't");
    }
    auto const felt{weapons.take_vehicle_effects(near)};
    auto const spared{weapons.take_vehicle_effects(1 - near)};
    require((felt.capture_pending || felt.rescued) && !spared.capture_pending && !spared.rescued, "a vehicle did not go for the nearest player");
  }
}

void check_session(geometry_bank const &geometry) {
  /// In a game for two each player's weapons are theirs, and every object keeps its place when the second joins
  game::session session{geometry, world::decode_theatre(corncob::resources::white_sands_asset())};
  maths::world_position const start{session.world().start.x, session.world().start.y, corncob::flight::landing_state::aircraft_height};
  session.start_in_aircraft(start, {});
  auto const objects{session.world().objects.size()};
  session.add_second_player({start.x - 20'000, start.y, start.z}, {});
  require(session.world().objects.size() == objects + game::combat::bullet_capacity, "the second player has no rounds of their own");
  session.select(1);
  session.press(game::action::drop_bomb);
  require(session.bomb_supply() == 2, "the second player did not drop a bomb");
  session.select(0);
  require(session.bomb_supply() == 3, "the second player dropped the first's bomb");
  session.set_second_input({.weapons{.gun{true}}});
  for(unsigned int step{0}; step != 20; ++step) session.advance({});
  auto const &placed{session.world().objects};
  require(std::none_of(placed.end() - 2 * game::combat::bullet_capacity, placed.end() - game::combat::bullet_capacity, [](auto const &round){return round.flags != 0;})
          && std::any_of(placed.end() - game::combat::bullet_capacity, placed.end(), [](auto const &round){return round.flags != 0;}), "the second player's rounds are not in their own pool");

  // the second may join where one of the objects is, though the objects move in memory as they do
  game::session beside{geometry, world::decode_theatre(corncob::resources::white_sands_asset())};
  beside.start_in_aircraft(start, {});
  auto const &marker{beside.world().objects.front().position};
  maths::world_position const place{marker};
  beside.add_second_player(marker, {});
  beside.select(1);
  require(beside.craft().position == place, "the second player did not start where they were put");
}

} // anonymous namespace

int main() {
  geometry_bank const geometry{corncob::resources::engine_data_asset()};
  check_supplies(geometry);
  check_guns(geometry);
  check_limits(geometry);
  check_owners(geometry);
  check_charges(geometry);
  check_bombs(geometry);
  check_vehicles(geometry);
  check_session(geometry);
  std::cout << "Each player fires their own weapons, and what they fire is theirs until it is gone" << std::endl;
  return EXIT_SUCCESS;
}
