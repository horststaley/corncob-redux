#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>
#include "game/session.h"
#include "resources/assets.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace world = corncob::world;
using corncob::resources::geometry_bank;
using enum world::object_type;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

// White Sands with both players aboard, facing each other along its runway a hundred metres apart.
struct duel {
  game::session session;
  maths::world_position middle;

  explicit duel(geometry_bank const &geometry) :
    session{geometry, world::decode_theatre(corncob::resources::white_sands_asset())},
    middle{session.world().start.x, session.world().start.y, corncob::flight::landing_state::aircraft_height} {
    session.start_in_aircraft({middle.x - 5000, middle.y, middle.z}, {});
    session.add_second_player({middle.x + 5000, middle.y, middle.z}, {.heading{32'768}});
  }
  template<typename T> auto of(unsigned int const player, T const &use) {
    auto const selected{session.selected_player()};
    session.select(player);
    if constexpr(std::is_void_v<decltype(use(session))>) {
      use(session);
      session.select(selected);
    } else {
      auto result{use(session)};
      session.select(selected);
      return result;
    }
  }
  unsigned int damage(unsigned int const player) {
    return of(player, [](game::session &game){return static_cast<unsigned int>(game.aircraft_damage().total);});
  }
  game::player_mode mode(unsigned int const player) {
    return of(player, [](game::session &game){return game.player();});
  }
  maths::world_position place(unsigned int const player) {
    return of(player, [](game::session &game){return maths::world_position{game.player() == game::player_mode::in_aircraft ? game.craft().position : game.pilot().position};});
  }
  // One step with each player's controls.
  void step(game::input_state const &first, game::input_state const &second) {
    session.set_second_input(session.selected_player() == 0 ? second : first);
    session.advance(session.selected_player() == 0 ? first : second);
  }
  void shoot(unsigned int const player, game::weapon_controls const &weapons, unsigned int const steps) {
    game::input_state const firing{.weapons{weapons}};
    for(unsigned int i{0}; i != steps; ++i) step(player == 0 ? firing : game::input_state{}, player == 1 ? firing : game::input_state{});
  }
  std::vector<world::placed_object> &objects() {
    return const_cast<world::theatre &>(session.world()).objects;
  }
  // The first of a player's rounds in flight, from their own pool: the last there is, or for the first player the one before.
  world::placed_object &round(unsigned int const player) {
    auto const from{objects().end() - static_cast<int>((2 - player) * game::combat::bullet_capacity)};
    auto const found{std::find_if(from, from + game::combat::bullet_capacity, [](auto const &object){return object.flags != 0;})};
    require(found != from + game::combat::bullet_capacity, "a player fired no round");
    return *found;
  }
  void put_round(unsigned int const player, maths::world_position const &position) {
    auto &fired{round(player)};
    fired.position = maths::world_position{position};
    fired.velocity = maths::fixed_vector{0, 0, 0};
  }
  // Has each player fire one round, and puts it, still, on the other.
  void exchange_rounds() {
    game::input_state const firing{.weapons{.gun{true}}};
    step(firing, firing);
    for(unsigned int const player : {0u, 1u}) put_round(player, place(1 - player));
  }
};

void check_shots(geometry_bank const &geometry) {
  /// Each player's guns and missiles hurt the other's aircraft, alike for both, and not their own
  for(unsigned int const player : {0u, 1u}) {
    duel guns{geometry};
    guns.shoot(player, {.gun{true}}, 60);
    require(guns.damage(1 - player) >= 5 && guns.damage(player) == 0, "a player's guns do not hurt the other alone");
    duel missiles{geometry};
    // aloft, as from the runway it falls to the ground before it is there
    for(unsigned int const each : {0u, 1u}) missiles.of(each, [](game::session &game){const_cast<corncob::flight::aircraft_state &>(game.craft()).position.z += 20'000;});
    missiles.shoot(player, {.missile{true}}, 1);
    missiles.shoot(player, {}, 40);
    require(missiles.damage(1 - player) >= 6 && missiles.damage(player) == 0, "a player's missile does not hurt the other alone");
    // Many worlds place their aircraft without the flag for hits, and a player can board one.
    duel plain{geometry};
    for(auto &object : std::span{plain.objects()}.last(game::combat::effect_capacity + 2 * game::combat::bullet_capacity)) {
      if(object.type == aircraft) object.flags = 0x10;
    }
    plain.shoot(player, {.gun{true}}, 1);
    plain.put_round(player, plain.place(1 - player));
    plain.step({}, {});
    require(plain.damage(1 - player) == 1, "an aircraft placed without its kind's flags is not hit");
    // One that stands in White Sands is met as a box, which a fast round that ends past its middle is still in.
    duel boxed{geometry};
    boxed.shoot(player, {.gun{true}}, 1);
    auto const flown{boxed.of(1 - player, [](game::session &game){return maths::world_position{game.craft().position};})};
    for(auto &object : std::span{boxed.objects()}.last(game::combat::effect_capacity + 2 * game::combat::bullet_capacity)) {
      if(object.type == aircraft) object.flags = 0x1f0;
    }
    auto &fast{boxed.round(player)};
    fast.position = {flown.x - 4800, flown.y, flown.z};
    fast.velocity = maths::fixed_vector{6000, 0, 0};
    boxed.step({}, {});
    require(boxed.damage(1 - player) == 1, "an aircraft of the world's lost its box as a player flew it");
    duel struck{geometry};
    struck.shoot(player, {.missile{true}}, 1);
    auto const fired{std::ranges::find_if(struck.objects(), [](auto const &object){return object.type == missile && object.flags != 0;})};
    require(fired != struck.objects().end(), "no missile was fired");
    fired->position = struck.place(1 - player);
    fired->velocity = maths::fixed_vector{0, 0, 0};
    struck.step({}, {});
    require(struck.damage(1 - player) == 6, "a missile that struck did not hurt as six hits do");
  }
}

void check_bombs(geometry_bank const &geometry) {
  /// A bomb hurts whoever is in its blast, the other or its dropper
  for(unsigned int const player : {0u, 1u}) {
    for(unsigned int const under : {0u, 1u}) {
      duel both{geometry};
      both.of(player, [](game::session &game){game.press(game::action::drop_bomb);});
      auto const dropped{std::ranges::find_if(both.objects(), [](auto const &object){return object.type == bomb && object.flags != 0;})};
      require(dropped != both.objects().end(), "no bomb was dropped");
      auto const at{both.place(under)};
      dropped->position = {at.x + (under == 0 ? -4000 : 4000), at.y, 3000};
      dropped->velocity = maths::fixed_vector{0, 0, -500};
      for(unsigned int i{0}; i != 100; ++i) both.step({}, {});
      require(both.damage(under) > 0 && both.damage(1 - under) == 0, "a bomb did not hurt the one player near it");
    }
  }
}

void check_same_step(geometry_bank const &geometry) {
  /// Both hit in one step, both are hurt, whichever player goes first
  auto const parts{[](game::session &game){
    auto const &damage{game.aircraft_damage()};
    return std::array<int, 5>{damage.wing, damage.rudder, damage.stability, damage.engine, damage.maximum_throttle};
  }};
  std::array<std::array<std::array<int, 5>, 2>, 2> broken;
  for(unsigned int const selected : {0u, 1u}) {
    duel aloft{geometry};
    aloft.session.select(selected);
    aloft.exchange_rounds();
    aloft.step({}, {});
    require(aloft.damage(0) == 1 && aloft.damage(1) == 1, "of two aircraft hit at once, one was hurt more");
    broken[selected] = {aloft.of(0, parts), aloft.of(1, parts)};
    aloft.step({}, {});
    require(aloft.damage(0) == 1 && aloft.damage(1) == 1, "a round that had hit hit again");

    duel afoot{geometry};
    for(unsigned int const player : {0u, 1u}) afoot.of(player, [](game::session &game){game.press(game::action::eject);});
    afoot.session.select(selected);
    afoot.exchange_rounds();
    require(afoot.mode(0) == game::player_mode::on_foot && afoot.mode(1) == game::player_mode::on_foot, "a player on foot did not last until hit");
    afoot.step({}, {});
    require(afoot.mode(0) == game::player_mode::dead && afoot.mode(1) == game::player_mode::dead, "of two shot at once, one lived");

    // An orb whose touch is fatal, and which that destroys, is as fatal to the second as to the first.
    duel at_orb{geometry};
    at_orb.session.select(selected);
    auto const orb{std::ranges::find_if(at_orb.objects(), [](auto const &object){return object.flags == 0;})};
    require(orb != at_orb.objects().end(), "no room for an orb");
    auto const flags{geometry.definition(generator_orb).flags};
    *orb = world::placed_object{
      .position{maths::world_position{at_orb.middle}},
      .attitude{},
      .type{generator_orb},
      .flags{static_cast<uint16_t>((flags & ~0x7000u) | (4u << 12))},
      .timer{32'000},
    };
    orb->collision_extents = maths::fixed_vector{6000, 6000, 6000};
    const_cast<world::theatre &>(at_orb.session.world()).mark_slot(static_cast<unsigned int>(orb - at_orb.objects().begin()), false);
    at_orb.step({}, {});
    require(at_orb.mode(0) == game::player_mode::dead && at_orb.mode(1) == game::player_mode::dead, "of two aircraft in one orb, one lived");
  }
  require(broken[0] == broken[1] && broken[0][0] != broken[0][1], "what breaks of an aircraft goes by who is selected, or the test cannot tell");

  // One boards an aircraft of the world's as the other flies into it: it is destroyed first, whoever is who.
  for(unsigned int const selected : {0u, 1u}) {
    for(unsigned int const walking : {0u, 1u}) {
      duel boarding{geometry};
      boarding.session.select(selected);
      auto const parked{std::ranges::find_if(boarding.objects(), [](auto const &object){
        return object.type == aircraft && object.has(world::object_flag::present) && object.position.z == corncob::flight::landing_state::aircraft_height;
      })};
      require(parked != boarding.objects().end(), "White Sands has no aircraft standing on its ground");
      auto const at{maths::world_position{parked->position}};
      boarding.of(walking, [&](game::session &game){
        game.press(game::action::eject);
        const_cast<game::person_state &>(game.pilot()).position = {at.x + 1000, at.y, at.z}; // Farther from it than the other.
      });
      boarding.of(1 - walking, [&](game::session &game){
        const_cast<corncob::flight::aircraft_state &>(game.craft()).position = maths::world_position{at};
      });
      boarding.step({}, {});
      require(parked->type != aircraft && boarding.mode(walking) == game::player_mode::on_foot, "a player boarded an aircraft that the other destroyed in the same step");
    }
  }
}

void check_foot(geometry_bank const &geometry) {
  /// A round kills a player on foot, but not the one who fired it, nor one who is invulnerable
  for(unsigned int const player : {0u, 1u}) {
    for(bool const invincible : {false, true}) {
      duel both{geometry};
      both.of(player, [](game::session &game){game.press(game::action::eject);});
      both.session.set_invincible(invincible);
      both.shoot(1 - player, {.gun{true}}, 1);
      both.put_round(1 - player, both.place(player));
      both.step({}, {});
      require((both.mode(player) == game::player_mode::dead) != invincible, "a round did not kill the one on foot, or did an invulnerable one");
      require(both.mode(1 - player) == game::player_mode::in_aircraft, "the one who fired is out");
    }
  }
  // Whoever is shot fires no more, though the trigger is held.
  for(unsigned int const player : {0u, 1u}) {
    duel both{geometry};
    both.of(player, [](game::session &game){game.press(game::action::eject);});
    both.shoot(1 - player, {.gun{true}}, 1);
    both.put_round(1 - player, {both.middle.x, both.middle.y, 50'000});
    for(unsigned int i{0}; i != 2; ++i) both.step({}, {});                     // The other's guns are ready by then.
    both.put_round(1 - player, both.place(player));
    both.shoot(player, {.gun{true}}, 1);
    auto const from{both.objects().end() - static_cast<int>((2 - player) * game::combat::bullet_capacity)};
    require(both.mode(player) == game::player_mode::dead, "a round did not kill the one on foot");
    require(std::none_of(from, from + game::combat::bullet_capacity, [](auto const &object){return object.flags != 0;}), "one shot on foot fired in the same step");
  }
  duel own{geometry};
  own.session.press(game::action::eject);
  own.exchange_rounds();
  own.put_round(0, own.place(0));
  own.put_round(1, {own.middle.x, own.middle.y, 50'000});
  own.step({}, {});
  require(own.mode(0) == game::player_mode::on_foot, "a player's own round killed them");
}

void check_spent(geometry_bank const &geometry) {
  /// Every round that hits is spent, though the first has killed, or though it has no collision of its own
  duel afoot{geometry};
  afoot.of(1, [](game::session &game){game.press(game::action::eject);});
  auto const pool{std::span{afoot.objects()}.last(2 * game::combat::bullet_capacity).first(game::combat::bullet_capacity)};
  auto const flying{[](auto const &round){return round.flags != 0;}};
  // Those in flight wait at a place, still.
  auto const gather{[&](maths::world_position const &position){
    for(auto &round : pool | std::views::filter(flying)) {
      round.position = maths::world_position{position};
      round.velocity = maths::fixed_vector{0, 0, 0};
    }
  }};
  for(unsigned int i{0}; i != 7; ++i) {
    afoot.shoot(0, {.gun{true}}, 1);
    gather({afoot.middle.x, afoot.middle.y, 50'000});
  }
  require(std::ranges::count_if(pool, flying) > 1 && afoot.mode(1) == game::player_mode::on_foot, "too few rounds were fired, or one has hit");
  auto const eyes{afoot.place(1)};
  gather({eyes.x, eyes.y, 300});                                               // On the body, which stands below the eyes.
  afoot.step({}, {});
  require(afoot.mode(1) == game::player_mode::dead && std::ranges::none_of(pool, flying), "a round that hit is still flying");

  duel remote{geometry};
  remote.shoot(0, {.gun{true}}, 1);
  remote.round(0).flags = 1;                                                   // As one fired by remote control.
  remote.put_round(0, remote.place(1));
  for(unsigned int i{0}; i != 3; ++i) remote.step({}, {});
  require(remote.damage(1) == 1, "one round hit more than once");
  require(remote.of(1, [](game::session &game){return game.results().contacting_type;}) == std::to_underlying(bullets), "a round is not told of as what hit last");
}

void check_ramming(geometry_bank const &geometry) {
  /// Two aircraft flown into each other are hurt alike, once, and turned back
  for(unsigned int const selected : {0u, 1u}) {
    for(bool const invincible : {false, true}) {
      duel both{geometry};
      both.session.set_invincible(invincible);
      for(unsigned int const player : {0u, 1u}) {
        both.of(player, [&](game::session &game){
          game.start_in_aircraft({both.middle.x + 200 * static_cast<int>(player), both.middle.y, both.middle.z}, {.heading{static_cast<maths::angle>(player * 32'768)}});
        });
      }
      both.session.select(selected);
      both.step({}, {});
      unsigned int const once{invincible ? 0u : 75u};
      require(both.damage(0) == once && both.damage(1) == once, "two aircraft that met were not hurt alike");
      both.step({}, {});
      require(both.damage(0) == once && both.damage(1) == once, "two aircraft that met were hurt again at once");
      for(unsigned int i{0}; i != 100 && both.damage(0) == once; ++i) both.step({}, {});
      require(both.damage(0) == 2 * once && both.damage(1) == 2 * once, "two aircraft that stay together are not hurt again");
      if(!invincible) require(both.of(selected, [](game::session &game){return game.results().contacting_type;}) == std::to_underlying(aircraft), "a ramming is not told of as what hit last");
      // one who starts again right there is spared as long as the other
      both.of(selected, [&](game::session &game){game.start_in_aircraft(both.place(1 - selected), {});});
      both.step({}, {});
      require(both.damage(selected) == 0 && both.damage(1 - selected) == 2 * once, "two aircraft that met were hurt apart after one started again");
    }
  }
}

} // anonymous namespace

void check_level_missile(geometry_bank const &geometry) {
  /// A missile fired from the runway goes off on the ground ahead at any frame rate, and hurts its own aircraft alike
  for(double const rate : {25.5, 27.0, 50.0, 59.94, 60.0, 75.0, 144.0}) {
    for(unsigned int const player : {0u, 1u}) {
      duel parked{geometry};
      game::input_state const firing{.weapons{.missile{true}}};
      for(double time{0}; time < 3; time += 1 / rate) {
        auto const &input{parked.session.sounds().missiles == 0 ? firing : game::input_state{}};
        parked.session.set_second_input(player == 1 ? input : game::input_state{});
        parked.session.advance_time(player == 0 ? input : game::input_state{}, 1 / rate);
      }
      require(parked.session.sounds().missiles == 1 && parked.damage(player) == 6, "at " + std::to_string(rate) + " frames a second a missile fired on the runway cost " + std::to_string(parked.damage(player)));
    }
  }
}

int main() {
  geometry_bank const geometry{corncob::resources::engine_data_asset()};
  check_shots(geometry);
  check_bombs(geometry);
  check_same_step(geometry);
  check_foot(geometry);
  check_spent(geometry);
  check_ramming(geometry);
  check_level_missile(geometry);
  std::cout << "Two players hurt each other alike, whichever goes first" << std::endl;
  return EXIT_SUCCESS;
}
