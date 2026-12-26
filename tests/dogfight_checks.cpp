#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include "game/dogfight.h"
#include "game/session.h"
#include "game/two_players.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace world = corncob::world;
using corncob::resources::geometry_bank;

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

std::array<unsigned int, 2> wins(game::dogfight const &match) {
  return {match.wins(0), match.wins(1)};
}
// A loss for each of those named, then the wait after it.
void lose(game::dogfight &match, bool const first, bool const second) {
  match.advance({first, second}, true);
  for(unsigned int tick{0}; tick != game::dogfight::wait; ++tick) match.advance({}, true);
}

void check_score() {
  /// Each loss is the other's win, both in one step both's, and the first to five has won unless both have as many
  using score = std::array<unsigned int, 2>;
  using players = std::array<bool, 2>;
  game::dogfight match;
  require(match.advance({}, true) == players{} && wins(match) == score{0, 0}, "a match does not start level");
  match.advance({true, false}, false);
  require(wins(match) == score{0, 1}, "a loss is not the other's win");
  // The one lost waits for ticks of the clock alone, is counted once, and then starts again.
  for(unsigned int tick{0}; tick != game::dogfight::wait - 1; ++tick) {
    require(match.advance({true, false}, false) == players{} && match.advance({true, false}, true) == players{}, "a player started again before the wait was over");
  }
  require(match.advance({true, false}, true) == players{true, false} && wins(match) == score{0, 1}, "a player did not start again after the wait, or lost twice");
  match.retry(0);
  require(match.advance({true, false}, true) == players{true, false} && wins(match) == score{0, 1}, "one who could not start again did not try once more");
  // One whose wait ends in the step the match is won stays where they are.
  game::dogfight last;
  for(unsigned int round{0}; round != 4; ++round) lose(last, true, false);
  last.advance({false, true}, true);
  for(unsigned int tick{0}; tick != game::dogfight::wait - 1; ++tick) last.advance({}, true);
  require(last.advance({true, false}, true) == players{} && last.winner() == 1u, "a player started again though the match was won");

  match.advance({true, true}, true);
  require(wins(match) == score{1, 2}, "two losses in one step were not both counted");

  game::dogfight close;
  for(unsigned int round{0}; round != 4; ++round) lose(close, true, true);
  require(wins(close) == score{4, 4} && !close.winner(), "a match was won with four");
  lose(close, true, true);
  require(wins(close) == score{5, 5} && !close.winner() && !close.over(), "a match level at five was won");
  close.advance({false, true}, true);
  require(close.winner() == 0u && !close.over(), "the next win after five all did not decide");
  for(unsigned int tick{0}; tick != game::dogfight::wait; ++tick) {
    require(!close.over(), "a match was over before its last win could be seen");
    require(close.advance({true, true}, true) == players{} && wins(close) == score{6, 5}, "something counted after the last win");
  }
  require(close.over(), "a match that was won went on");

  game::dogfight plain;
  for(unsigned int round{0}; round != 5; ++round) {
    require(!plain.winner(), "a match was won early");
    lose(plain, true, false);
  }
  require(plain.winner() == 1u && plain.over() && wins(plain) == score{0, 5}, "five wins did not win");
}

struct fight {
  game::session session;

  explicit fight(geometry_bank const &geometry) : session{geometry, world::load_theatre(game::two_player_world)} {
    game::begin_two_players(session);
  }
  template<typename T> auto of(unsigned int const player, T const &use) {
    auto const selected{session.selected_player()};
    session.select(player);
    auto result{use(session)};
    session.select(selected);
    return result;
  }
  game::player_mode mode(unsigned int const player) {
    return of(player, [](game::session &game){return game.player();});
  }
  int32_t place(unsigned int const player) {
    return of(player, [](game::session &game){return game.craft().position.x;});
  }
  void crash(unsigned int const player) {
    of(player, [](game::session &game){
      game.relocate({.title{}, .position{game.world().start.x, game.world().start.y + 200'000, 100}});
      return true;
    });
  }
  // Steps through a wait, the players standing.
  void wait() {
    for(unsigned int step{0}; step <= game::dogfight::wait; ++step) session.advance({});
  }
  std::array<unsigned int, 2> score() const {
    return wins(*session.contest());
  }
};

void check_losses(geometry_bank const &geometry) {
  /// A crash, a shooting down and leaving the aircraft each lose it, and the player starts again whole, away from the other
  using enum game::player_mode;
  using score = std::array<unsigned int, 2>;
  for(unsigned int const player : {0u, 1u}) {
    fight both{geometry};
    auto const other{1 - player};
    auto const start{both.place(player)};
    score const lost{player == 0 ? 0u : 1u, player == 0 ? 1u : 0u};
    both.of(player, [](game::session &game){game.press(game::action::drop_bomb); return true;});
    both.crash(player);
    both.session.advance({});
    require(both.mode(player) == dead && both.score() == lost, "a crash is not the other's win");
    require(!both.session.finished(), "a crash ended the game");
    both.wait();
    require(both.mode(player) == in_aircraft && both.place(player) == start && both.score() == lost, "a player did not start again on the runway");
    require(both.of(player, [](game::session &game){return game.bomb_supply() == 3 && game.aircraft_damage().total == 0;}), "a player did not start again whole");

    // A landing that breaks the aircraft is a loss too, though its pilot is still aboard.
    fight broken{geometry};
    broken.of(player, [](game::session &game){
      game.relocate({.title{}, .position{game.world().start.x, game.world().start.y + 200'000, 400}});
      return true;
    });
    for(unsigned int step{0}; step != 400 && broken.score() == score{0, 0}; ++step) broken.session.advance({});
    require(broken.mode(player) == in_aircraft && broken.score() == lost, "a crash landing is not the other's win");
    require(broken.of(player, [](game::session &game){return game::flight_line(game).ends_with("  AIRCRAFT LOST");}), "a player still aboard a broken aircraft is not told it is lost");

    both.of(player, [](game::session &game){game.press(game::action::eject); return true;});
    both.session.advance({});
    require(both.score() == score{2 * lost[0], 2 * lost[1]}, "leaving the aircraft is not the other's win");
    both.wait();
    require(both.mode(player) == in_aircraft, "a player who left their aircraft did not start again");

    // Another aircraft boarded in that very step doesn't make up for it.
    fight changing{geometry};
    changing.of(player, [](game::session &game){
      auto const parked{std::ranges::find_if(game.world().objects, [](auto const &object){
        return object.type == world::object_type::aircraft && object.has(world::object_flag::present) && object.position.z == corncob::flight::landing_state::aircraft_height;
      })};
      require(parked != game.world().objects.end(), "White Sands has no aircraft standing on its ground");
      game.start_in_aircraft({parked->position.x + 1200, parked->position.y - 1800, parked->position.z}, {}); // The pilot steps out right beside it.
      game.press(game::action::eject);
      return true;
    });
    changing.session.advance({});
    require(changing.mode(player) == in_aircraft && changing.score() == lost, "a player who changed aircraft in one step lost none");
    changing.wait();
    require(changing.score() == lost, "a player who changed aircraft lost more than one");

    // The other is where this one would start: they start at the other end.
    both.of(other, [&](game::session &game){game.start_in_aircraft({start, game.world().start.y, 175}, {}); return true;});
    auto const away{both.place(player)};
    both.crash(player);
    both.wait();
    both.wait();
    require(both.mode(player) == in_aircraft && std::abs(both.place(player) - away) > 300'000, "a player started again beside the other");

    // The other has left their aircraft at one end and stands at the other: it is the pilot who counts.
    fight walking{geometry};
    std::array const ends{walking.place(player), walking.place(other)};
    walking.crash(player);
    walking.session.advance({});
    for(unsigned int step{1}; step != game::dogfight::wait; ++step) walking.session.advance({});
    walking.of(other, [&](game::session &game){
      const_cast<corncob::flight::aircraft_state &>(game.craft()).position.y += 50'000; // Off the runway, clear of who starts there.
      game.press(game::action::eject);
      const_cast<game::person_state &>(game.pilot()).position.x = ends[0];
      return true;
    });
    for(unsigned int step{0}; step != 3; ++step) walking.session.advance({});
    require(walking.mode(player) == in_aircraft && walking.mode(other) == on_foot && std::abs(walking.place(player) - ends[1]) < 1000, "a player started again beside the other's pilot");
  }

  // Both at once, whoever goes first.
  for(unsigned int const selected : {0u, 1u}) {
    fight both{geometry};
    std::array const starts{both.place(0), both.place(1)};
    both.session.select(selected);
    both.crash(0);
    both.crash(1);
    both.session.advance({});
    require(both.score() == score{1, 1}, "two crashes in one step were not both counted");
    both.wait();
    require(both.mode(0) == in_aircraft && both.mode(1) == in_aircraft && both.place(0) == starts[0] && both.place(1) == starts[1], "both did not start again, each at their own place");
  }
}

void check_shooting(geometry_bank const &geometry) {
  /// An aircraft breaks up once its damage is fatal, and not before
  fight both{geometry};
  auto damage{[&]{return static_cast<unsigned int>(both.of(1, [](game::session &game){return game.aircraft_damage().total;}));}};
  auto const place{both.session.craft().position.x};
  both.of(1, [&](game::session &game){game.start_in_aircraft({place + 10'000, game.craft().position.y + 4000, 175}, {.heading{32'768}}); return true;});
  unsigned int most{0};
  for(unsigned int step{0}; step != 4000 && both.score()[0] == 0; ++step) {
    both.session.advance({.weapons{.gun{true}}});
    if(both.mode(1) == game::player_mode::in_aircraft) most = std::max(most, damage());
  }
  require(both.score() == std::array{1u, 0u} && both.mode(1) == game::player_mode::dead && damage() >= game::dogfight::fatal_damage, "an aircraft could not be shot down");
  require(most > 0 && most < game::dogfight::fatal_damage, "an aircraft flew on with fatal damage");
}

void check_match(geometry_bank const &geometry) {
  /// A whole match: five wins end it, the game waits, and Start begins another or Back leaves
  fight both{geometry};
  auto &session{both.session};
  std::array<game::pad_history, 2> history{};
  auto hold{[&](game::pad_sample const &pad){
    std::array<std::optional<game::pad_sample>, 2> const pads{std::nullopt, pad};
    std::array<game::input_state, 2> inputs{};
    return game::fly_with_pads(session, pads, history, inputs);
  }};
  for(unsigned int round{1}; round <= 5; ++round) {
    require(!session.is_paused() && !hold({.back{true}}) && !hold({}), "a match ended early");
    both.crash(0);
    both.wait();
    require(both.score() == std::array{0u, round}, "a win was not counted");
  }
  require(session.is_paused() && session.contest()->over() && session.contest()->winner() == 1u && !session.finished(), "five wins did not end the match");
  require(game::flight_line(session).starts_with("YOU LOSE 0-5") && both.of(1, [](game::session &game){return game::flight_line(game);}).starts_with("YOU WIN 5-0"), "the players are not told who won");
  require(hold({.back{true}}) && session.is_paused(), "Back does not leave once a match is over");
  hold({});
  require(!hold({.start{true}}) && !session.is_paused(), "Start does not begin another match");
  require(both.score() == std::array{0u, 0u} && both.mode(0) == game::player_mode::in_aircraft && both.mode(1) == game::player_mode::in_aircraft, "another match did not start level");
  require(game::flight_line(session).starts_with("WINS 0-0  ") && game::flight_line(session).ends_with("DAMAGE 0/20"), "a player's wins, or how near they are to being lost, are not shown");
  hold({});
  hold({.start{true}});
  require(session.is_paused() && game::flight_line(session).ends_with("PAUSED"), "Start does not pause a match");
  hold({});
  hold({.start{true}});
  require(!session.is_paused() && both.score() == std::array{0u, 0u}, "Start does not go on");
}

void check_no_room(geometry_bank const &geometry) {
  /// Another match begins though there is no room for an aircraft: whoever has none starts as soon as there is
  fight both{geometry};
  auto &session{both.session};
  auto &objects{const_cast<corncob::world::theatre &>(session.world()).objects};
  auto const slots{std::span{objects}.last(2 * game::combat::bullet_capacity + game::combat::effect_capacity).first(game::combat::effect_capacity)};
  for(unsigned int round{0}; round != game::dogfight::wins_needed; ++round) {
    session.press(game::action::eject);
    // The time of the aircraft left runs out, so that its slot is no longer the player's to start again in.
    for(auto &slot : slots) {
      if(slot.type == corncob::world::object_type::aircraft) slot.timer = 1;
    }
    both.wait();
  }
  for(auto &slot : slots) {
    if(slot.flags != 0) continue;
    slot.type = corncob::world::object_type::shard;
    slot.flags = 1;
    slot.timer = 6000;
  }
  session.press(game::action::pause);
  require(both.score() == std::array{0u, 0u} && both.mode(0) != game::player_mode::in_aircraft, "a match without room for an aircraft did not begin, or there was room");
  for(unsigned int step{0}; step != 10; ++step) session.advance({});
  require(both.mode(0) != game::player_mode::in_aircraft && both.score() == std::array{0u, 0u}, "waiting for room counts as a loss");
  for(auto &slot : slots) {
    if(slot.type == corncob::world::object_type::shard) slot.flags = 0;
  }
  for(unsigned int step{0}; step != 10; ++step) session.advance({});
  require(both.mode(0) == game::player_mode::in_aircraft && both.mode(1) == game::player_mode::in_aircraft && both.score() == std::array{0u, 0u}, "a player did not start once there was room");
}

} // anonymous namespace

int main() {
  geometry_bank const geometry{corncob::resources::engine_data_asset()};
  check_score();
  check_losses(geometry);
  check_shooting(geometry);
  check_match(geometry);
  check_no_room(geometry);
  std::cout << "Two players fight to five wins, start again after each loss, and play again" << std::endl;
  return EXIT_SUCCESS;
}
