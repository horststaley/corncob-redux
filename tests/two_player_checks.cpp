#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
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

} // anonymous namespace

int main() {
  corncob::resources::geometry_bank const geometry{corncob::resources::engine_data_asset()};
  check_controls(geometry);
  check_pause(geometry);
  check_out_and_again(geometry);
  check_aircraft_kept(geometry);
  check_nearest(geometry);
  std::cout << "Two players fly, pause, end and start again apart, and enemies go for the nearer" << std::endl;
  return EXIT_SUCCESS;
}
