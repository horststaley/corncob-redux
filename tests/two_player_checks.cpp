#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include "game/actors.h"
#include "game/session.h"
#include "resources/assets.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace world = corncob::world;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

// White Sands with both players aboard aircraft standing on its runway, the second a hundred metres behind the first.
struct two_player_game {
  game::session session;
  maths::world_position first;
  maths::world_position second;
  maths::angles heading{};

  explicit two_player_game(corncob::resources::geometry_bank const &geometry) :
    session{geometry, world::decode_theatre(corncob::resources::white_sands_asset())},
    first{session.world().start.x, session.world().start.y, corncob::flight::landing_state::aircraft_height},
    second{first.x - 10'000, first.y, first.z} {
    session.start_in_aircraft(first, heading);
    session.add_second_player(second, heading);
  }
  template<typename T> auto of(unsigned int const player, T const &read) {
    session.select(player);
    auto result{read(session)};
    session.select(0);
    return result;
  }
  game::player_mode mode(unsigned int const player) {
    return of(player, [](game::session const &game){return game.player();});
  }
  maths::world_position place(unsigned int const player) {
    return of(player, [](game::session const &game){return maths::world_position{game.craft().position};});
  }
  unsigned int throttle(unsigned int const player) {
    return of(player, [](game::session const &game){return game.craft().throttle;});
  }
  // Ends a player's part as a mishap does: out of the aircraft high up, with no parachute.
  void fall(unsigned int const player) {
    session.select(player);
    session.relocate({.title{}, .position{place_high()}});
    session.press(game::action::eject);
    session.select(0);
    for(unsigned int step{0}; step != 4000 && mode(player) == game::player_mode::on_foot; ++step) session.advance({});
    require(mode(player) == game::player_mode::dead, "a fall without a parachute was survived");
  }
  maths::world_position place_high() const {
    return {first.x, first.y + 200'000, 60'000};
  }
};

void check_controls(corncob::resources::geometry_bank const &geometry) {
  /// Commands go to the player selected, each step's controls to the player they are for, whoever is selected
  two_player_game both{geometry};
  auto &session{both.session};
  require(session.two_players() && both.mode(0) == game::player_mode::in_aircraft && both.mode(1) == game::player_mode::in_aircraft, "two players did not begin aboard");
  require(both.place(0) == both.first && both.place(1) == both.second, "the players did not begin where they were placed");
  session.set_second_input({.throttle_up{true}});
  session.select(1);
  for(unsigned int step{0}; step != 6; ++step) session.advance({});
  require(session.craft().throttle > 100, "the second player's throttle did not open");
  session.set_second_input({});
  session.press(game::action::toggle_flaps);
  bool const flaps{session.craft().flaps};
  session.select(0);
  require(session.craft().throttle < 100, "the second player's throttle opened the first's");
  require(session.craft().flaps != flaps, "the second player's flaps moved the first's");
  for(unsigned int step{0}; step != 200; ++step) session.advance_time({}, 1.0 / 60);
  require(both.place(0) == both.first && both.place(1).x != both.second.x, "only the second player was to move off");
}

void check_pause(corncob::resources::geometry_bank const &geometry) {
  /// Either player's pause holds both
  two_player_game both{geometry};
  auto &session{both.session};
  session.set_second_input({.throttle_up{true}});
  for(unsigned int step{0}; step != 100; ++step) session.advance({.throttle_up{true}});
  for(unsigned int const pausing : {0u, 1u}) {
    session.select(pausing);
    session.press(game::action::pause);
    session.select(0);
    auto const first{both.place(0)};
    auto const second{both.place(1)};
    for(unsigned int step{0}; step != 20; ++step) session.advance({.throttle_up{true}});
    require(session.is_paused() && both.place(0) == first && both.place(1) == second, "a pause did not hold both players");
    session.press(game::action::pause);
    session.advance({});
    require(both.place(0) != first && both.place(1) != second, "both players did not go on after a pause");
  }
}

void check_out_and_again(corncob::resources::geometry_bank const &geometry) {
  /// One player's end leaves the other flying; the game ends with both out, unless one starts again
  two_player_game both{geometry};
  auto &session{both.session};
  session.select(1);
  session.press(game::action::third_person);
  session.press(game::action::toggle_ground);
  session.select(0);
  both.fall(1);
  require(both.mode(0) == game::player_mode::in_aircraft && !session.finished(), "one player's end ended the other's game");
  auto const aircraft{[&]{
    return std::ranges::count_if(session.world().objects, [](auto const &object){return object.type == world::object_type::aircraft && object.flags != 0;});
  }};
  auto const before{aircraft()};
  session.select(1);
  session.start_in_aircraft(both.second, both.heading);
  require(session.player() == game::player_mode::in_aircraft && session.aircraft_damage().total == 0 && session.craft().position == both.second, "a player did not start again whole");
  require(session.chasing() && !session.ground_detail_shown(), "starting again changed the player's view");
  session.select(0);
  require(aircraft() <= before, "starting again left the old aircraft behind");
  both.fall(0);
  both.fall(1);
  require(session.finished(), "a game with both players out went on");
}

void check_aircraft_kept(corncob::resources::geometry_bank const &geometry) {
  /// An aircraft lasts as long as it is flown, though a placed object's time runs out, and nobody boards the other's
  two_player_game both{geometry};
  auto &session{both.session};
  for(unsigned int step{0}; step != 33'000; ++step) session.advance({});
  auto const body{both.of(1, [](game::session const &game){return game.camera().body;})};
  require(both.mode(1) == game::player_mode::in_aircraft && body && body->type == world::object_type::aircraft && body->flags != 1, "a flown aircraft's time ran out");
  session.select(1);
  session.press(game::action::eject);
  session.start_in_aircraft({both.first.x, both.first.y + 1800, both.first.z}, both.heading);
  session.press(game::action::eject);
  session.select(0);
  session.press(game::action::eject);
  // The first pilot steps out beside the second's aircraft, near enough to board one that was free.
  for(unsigned int step{0}; step != 50; ++step) session.advance({});
  require(both.mode(0) == game::player_mode::on_foot && both.mode(1) == game::player_mode::on_foot, "a player boarded the other's aircraft");
  // One left to itself, far from both, has the time any placed aircraft has.
  two_player_game apart{geometry};
  apart.session.select(1);
  apart.session.relocate({.title{}, .position{apart.place_high()}});
  apart.session.press(game::action::eject);
  apart.session.press(game::action::parachute);
  apart.session.select(0);
  for(unsigned int step{0}; step != 1000; ++step) apart.session.advance({});
  require(apart.mode(1) == game::player_mode::on_foot, "the second player did not come down by parachute");
  auto const &objects{apart.session.world().objects};
  auto const left{std::ranges::find_if(objects, [at = apart.place(1)](auto const &object){return object.type == world::object_type::aircraft && object.position == at;})};
  require(left != objects.end() && left->timer < 31'900, "an aircraft left behind lasts for ever");
}

void check_nearest(corncob::resources::geometry_bank const &geometry) {
  /// A KLA between two players turns to the nearer, whichever is first
  for(bool const swapped : {false, true}) {
    world::theatre theatre;
    theatre.objects.push_back({
      .position{0, 0, 3000},
      .attitude{},
      .type{world::object_type::kla},
      .flags{geometry.definition(world::object_type::kla).flags},
      .timer{20'000},
    });
    game::combat weapons{geometry, theatre};
    game::actors actors{geometry, theatre, weapons};
    maths::world_position const near{0, swapped ? -100'000 : 100'000, 3000};
    maths::world_position const far{0, swapped ? 200'000 : -200'000, 3000};
    maths::fixed_vector const still{0, 0, 0};
    std::array<game::actor_context, 2> const players{
      game::actor_context{near, near, still, false, 0, 0},
      game::actor_context{far, far, still, false, 0, 1},
    };
    std::array<game::actor_context, 2> const reversed{
      game::actor_context{far, far, still, false, 0, 0},
      game::actor_context{near, near, still, false, 0, 1},
    };
    for(unsigned int step{0}; step != 100; ++step) actors.advance(swapped ? reversed : players, {5, 5});
    require((theatre.objects[0].position.y > 1000) != swapped && (theatre.objects[0].position.y < -1000) == swapped, "an enemy went for the farther player");
  }
}

void check_step(corncob::resources::geometry_bank const &geometry) {
  /// Within a step both players move after the picture is drawn, not one before it, and it is the selected player's
  two_player_game both{geometry};
  auto &session{both.session};
  session.set_second_input({.throttle_up{true}});
  for(unsigned int step{0}; step != 100; ++step) session.advance({.throttle_up{true}});
  for(unsigned int const chosen : {0u, 1u}) {
    auto const first{both.place(0)};
    auto const second{both.place(1)};
    session.select(chosen);
    unsigned int pictures{0};
    session.advance({.throttle_up{true}}, [&]{
      ++pictures;
      require(session.selected_player() == chosen && session.craft().position == (chosen == 0 ? first : second), "the picture was not the selected player's");
      session.select(1 - chosen);
      require(session.craft().position == (chosen == 0 ? second : first), "one player moved before the picture and the other after it");
      session.select(chosen);
    });
    require(pictures == 1 && session.selected_player() == chosen, "a step did not leave the selection as it was");
    require(both.place(0) != first && both.place(1) != second, "a step did not move both players");
  }
}

void check_whole_game(corncob::resources::geometry_bank const &geometry) {
  /// What holds for the whole game holds for both players: invulnerability, no radio, both aircraft saved
  two_player_game both{geometry};
  auto &session{both.session};
  auto invincible{[](game::session const &game){return game.aircraft_damage().invincible;}};
  session.press(game::action::toggle_invulnerability);
  require(both.of(0, invincible) && both.of(1, invincible), "one player was left vulnerable");
  session.set_invincible(false);
  require(!both.of(0, invincible) && !both.of(1, invincible), "one player was left invulnerable");
  session.press(game::action::toggle_messages);
  for(unsigned int step{0}; step != 50; ++step) session.advance({.throttle_up{step < 6}});
  require(!session.messages_enabled() && !session.take_radio(), "two players heard the radio");
  auto const saved{session.snapshot()};
  for(auto const &place : {both.place(0), both.place(1)}) {
    require(std::ranges::count_if(saved.objects, [&](auto const &object){return object.type == world::object_type::aircraft && object.position == place;}) == 1, "a player's aircraft was not saved");
  }
}

void check_airfield_kept(corncob::resources::geometry_bank const &geometry) {
  /// A tower one player nears does not move the other's airfield
  auto theatre{world::decode_theatre(corncob::resources::white_sands_asset())};
  auto const tower{std::ranges::find(theatre.objects, world::object_type::control_tower, &world::placed_object::type)};
  require(tower != theatre.objects.end(), "White Sands has no tower");
  theatre.start.y -= 1'000'000;
  maths::world_position const start{theatre.start};
  maths::world_position const near{tower->position.x, tower->position.y - 20'000, corncob::flight::landing_state::aircraft_height};
  for(bool const joined : {false, true}) {
    game::session session{geometry, theatre};
    session.start_in_aircraft(near, {});
    if(joined) session.add_second_player({start.x, start.y, near.z}, {});
    session.advance({});
    require((session.world().start == start) == joined, joined ? "a tower moved both players' airfield" : "a tower did not become the only player's airfield");
  }
}

void check_no_room(corncob::resources::geometry_bank const &geometry) {
  /// With no slot left for an aircraft nobody joins and the game goes on, and starting again takes the slot of one's own
  auto theatre{world::decode_theatre(corncob::resources::white_sands_asset())};
  auto const placed{theatre.objects.size()};
  game::session session{geometry, std::move(theatre)};
  maths::world_position const place{session.world().start.x, session.world().start.y, corncob::flight::landing_state::aircraft_height};
  session.start_in_aircraft(place, {});
  // Every free slot is taken by a shard.
  auto &objects{const_cast<world::theatre &>(session.world()).objects};
  for(auto i{placed}; i != placed + game::combat::effect_capacity; ++i) {
    if(objects[i].flags != 0 || objects[i].type == world::object_type::aircraft) continue;
    objects[i].type = world::object_type::shard;
    objects[i].flags = 1;
    objects[i].timer = 6000;
  }
  bool refused{false};
  try {
    session.add_second_player(place, {});
  } catch(std::runtime_error const &) {
    refused = true;
  }
  require(refused && !session.two_players() && session.selected_player() == 0 && session.player() == game::player_mode::in_aircraft && session.messages_enabled(), "a player who could not join left the game changed");
  session.start_in_aircraft(place, {});
  require(session.player() == game::player_mode::in_aircraft, "a player could not start again in their own aircraft's slot");
}

void check_capture(corncob::resources::geometry_bank const &geometry) {
  /// What a contact did to the only player left reaches them, whichever they are
  for(unsigned int const player : {0u, 1u}) {
    world::theatre theatre;
    theatre.objects.push_back({
      .position{300, 0, 0},
      .attitude{},
      .type{world::object_type::rescue_van},
      .flags{static_cast<uint16_t>(geometry.definition(world::object_type::rescue_van).flags | std::to_underlying(world::object_flag::special))},
      .timer{20'000},
    });
    game::combat weapons{geometry, theatre};
    game::actors actors{geometry, theatre, weapons};
    maths::world_position const place{0, 0, 0};
    maths::fixed_vector const still{0, 0, 0};
    std::array<game::actor_context, 1> const players{game::actor_context{place, place, still, true, 0, player}};
    weapons.move(place, {5, 5}, true);
    world::placed_object attacker{};
    attacker.type = world::object_type::flotsam_1;                             // Which such a van turns from, unharmed.
    attacker.flags = 9;
    weapons.damage(0, attacker);
    actors.advance(players, {5, 5});
    auto const &felt{actors.felt(player)};
    auto const &spared{actors.felt(1 - player)};
    require((felt.capture_pending || felt.rescued) && !spared.capture_pending && !spared.rescued, "a contact's effect went to the wrong player");
  }
}

} // anonymous namespace

int main() {
  corncob::resources::geometry_bank const geometry{corncob::resources::engine_data_asset()};
  check_controls(geometry);
  check_pause(geometry);
  check_out_and_again(geometry);
  check_aircraft_kept(geometry);
  check_nearest(geometry);
  check_step(geometry);
  check_whole_game(geometry);
  check_airfield_kept(geometry);
  check_no_room(geometry);
  check_capture(geometry);
  std::cout << "Two players fly, pause, end and start again apart, and enemies go for the nearer" << std::endl;
  return EXIT_SUCCESS;
}
