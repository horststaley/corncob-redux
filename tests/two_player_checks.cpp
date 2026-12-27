#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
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
  void fall(unsigned int const player, bool const remote = false) {
    session.select(player);
    session.relocate({.title{}, .position{place_high()}});
    session.press(game::action::eject);
    if(remote) session.press(game::action::toggle_remote);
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
  apart.session.select(1);
  apart.session.press(game::action::toggle_remote);
  apart.session.select(0);
  for(unsigned int step{0}; step != 100; ++step) apart.session.advance({});
  require(left->timer > 31'900, "an aircraft flown by remote control ran out of time");
  apart.session.select(1);
  apart.session.press(game::action::toggle_remote);
  apart.session.press(game::action::toggle_cockpit);
  apart.session.select(0);
  // Once its time is up its slot is free, and what takes it isn't the second player's to save or to clear away.
  auto const slot{static_cast<std::size_t>(left - objects.begin())};
  auto &taken{const_cast<world::placed_object &>(*left)};
  taken.timer = 1;
  for(unsigned int step{0}; step != 3; ++step) apart.session.advance({});
  require(taken.flags == 0, "an aircraft left behind outlasted its time");
  require(apart.of(1, [](game::session const &game){return game.player() == game::player_mode::on_foot && game.camera().position == game.pilot().position;}), "a pilot whose old aircraft is gone lost their own view");
  for(unsigned int tries{0}; tries != 2 * game::combat::effect_capacity && taken.flags == 0; ++tries) {
    // The first player starts again and again until the slot is theirs.
    apart.session.start_in_aircraft(apart.first, apart.heading);
  }
  require(taken.flags != 0 && taken.type == world::object_type::aircraft && &taken == &objects[slot], "no aircraft took the free slot");
  auto const flags{taken.flags};
  apart.session.select(1);
  auto const cockpit{apart.session.cockpit_shown()};
  apart.session.start_in_aircraft(apart.second, apart.heading);
  require(!cockpit && !apart.session.cockpit_shown(), "a player starting again found their cockpit back");
  apart.session.select(0);
  require(taken.flags == flags && apart.mode(0) == game::player_mode::in_aircraft, "a player starting again took the other's aircraft away");
}

void check_wrecks(corncob::resources::geometry_bank const &geometry) {
  /// The aircraft of a player who died on foot runs out of time too; one they died in stays, as they look on from it
  for(auto const &[aboard, remote] : {std::pair{false, false}, std::pair{false, true}, std::pair{true, false}}) {
    two_player_game both{geometry};
    auto &session{both.session};
    if(aboard) {
      session.select(1);
      session.relocate({.title{}, .position{both.first.x, both.first.y + 200'000, 100}});
      session.select(0);
      session.advance({});
      require(both.mode(1) == game::player_mode::dead, "an aircraft in the ground did not crash");
    } else {
      both.fall(1, remote);
    }
    auto view{[](game::session const &game){
      auto const seen{game.render_camera(false)};
      return std::tuple{maths::world_position{seen.position}, seen.attitude.heading, seen.attitude.pitch, seen.attitude.roll, seen.cockpit, seen.body.has_value()};
    }};
    auto const seen{both.of(1, view)};
    auto const at{both.place(1)};
    auto &objects{const_cast<world::theatre &>(session.world()).objects};
    auto const left{std::ranges::find_if(objects, [&](auto const &object){return object.type == world::object_type::aircraft && object.flags != 0 && object.position == at;})};
    require(left != objects.end(), "a player who is out has no aircraft left behind");
    for(unsigned int step{0}; step != 200; ++step) session.advance({});
    require((left->timer < 31'900) != aboard, "the aircraft left by a player who is out lasts for ever, or the one they died in doesn't last");
    left->timer = 1;
    for(unsigned int step{0}; step != 3; ++step) session.advance({});
    require((left->flags == 0) != aboard, "an aircraft was not gone once its time was up, or was while looked on from");
    require(both.of(1, view) == seen, "a player's view changed after their end");
    require(both.mode(0) == game::player_mode::in_aircraft, "one player's end was the other's too");
  }
}

void check_rescue(corncob::resources::geometry_bank const &geometry) {
  /// A rescue ends one life alone: starting again within the same step, the player isn't rescued again
  world::theatre theatre;
  theatre.start = {0, -3000, 0};
  theatre.objects.push_back({
    .position{0, 0, 0},
    .attitude{},
    .type{world::object_type::rescue_van},
    .flags{static_cast<uint16_t>(geometry.definition(world::object_type::rescue_van).flags | std::to_underlying(world::object_flag::special))},
    .timer{20'000},
  });
  game::session session{geometry, std::move(theatre)};
  session.start_in_aircraft({1'000'000, 0, 50}, {});
  session.add_second_player({0, 0, 50}, {});
  session.select(1);
  session.press(game::action::eject);
  const_cast<world::theatre &>(session.world()).objects.front().position = maths::world_position{session.pilot().position};
  session.advance({});
  require(session.player() == game::player_mode::rescued, "the van did not rescue the player beside it");
  session.start_in_aircraft({100'000, 0, 50}, {});
  session.advance_time({}, 0.001);
  require(session.player() == game::player_mode::in_aircraft, "a player who started again was rescued from their last life");

  // the same of a van that turns from something it met at the step's end, which the player feels only in the next step
  enum class then {nothing, starts_again, scripted};
  auto met{[&](uint32_t const seed, then const next) -> std::optional<game::player_mode> {
    world::theatre meeting;
    meeting.start = {0, 3000, 0};
    for(auto const type : {world::object_type::rescue_van, world::object_type::flotsam_1}) {
      auto const special{type == world::object_type::rescue_van ? std::to_underlying(world::object_flag::special) : 0};
      meeting.objects.push_back({.position{0, 0, 0}, .attitude{}, .type{type}, .flags{static_cast<uint16_t>(geometry.definition(type).flags | special)}, .timer{20'000}});
    }
    game::session one{geometry, std::move(meeting)};
    one.add_second_player({1'000'000, 0, 50}, {});
    one.random_stream() = maths::random_source{seed};
    one.advance({});
    if(one.player() != game::player_mode::on_foot) return std::nullopt;
    for(auto &object : std::span{const_cast<world::theatre &>(one.world()).objects}.first(2)) object.flags = 0;
    if(next == then::starts_again) one.start_in_aircraft({100'000, 0, 50}, {});
    if(next == then::scripted) one.begin_scripted_flight({100'000, 0, 30'000}, {}, 5000, 100, false, seed, false);
    one.advance({});
    return one.player();
  }};
  uint32_t seed{0};
  while(seed != 100 && met(seed, then::nothing) != game::player_mode::rescued) ++seed;
  require(seed != 100, "no van turned from what it met");
  for(auto const next : {then::starts_again, then::scripted}) {
    require(met(seed, next) == game::player_mode::in_aircraft, "a player who started again was rescued by a van their last life met");
  }
}

void check_scripted(corncob::resources::geometry_bank const &geometry) {
  /// One of two players begins a scripted flight as they start again: nothing of the last life goes on in it
  for(unsigned int const player : {0u, 1u}) {
    world::theatre theatre;
    theatre.start = {0, 3000, 0};
    theatre.objects.push_back({
      .position{0, 0, 100'000},
      .attitude{},
      .type{world::object_type::portal},
      .flags{static_cast<uint16_t>(geometry.definition(world::object_type::portal).flags | (4u << 12))}, // One that takes whoever meets it home.
      .timer{20'000},
    });
    game::session session{geometry, std::move(theatre)};
    maths::world_position const at_portal{0, 0, 100'000};
    maths::world_position const away{1'000'000, 0, 100'000};
    session.start_in_aircraft(player == 0 ? at_portal : away, {});
    session.add_second_player(player == 1 ? at_portal : away, {});
    session.select(player);
    session.press(game::action::toggle_look);
    session.press(game::action::toggle_cockpit);
    require(session.look_mode_on() && !session.cockpit_shown(), "the player is not looking around without the panel");
    session.advance({});
    require(session.statistics().objectives_completed == 1, "the player did not meet the portal");
    session.begin_scripted_flight({200'000, 0, 30'000}, {}, 5000, 100, false, 1);
    require(!session.look_mode_on() && !session.cockpit_shown(), "looking around outlasted the life it began in, or the panel came back");
    require(std::ranges::count_if(session.world().objects, [](auto const &object){return object.type == world::object_type::aircraft && object.flags != 0;}) == 2, "the aircraft of the last life is still there");
    session.advance({});
    require(std::abs(session.craft().position.x - 200'000) < 10'000, "a portal met in the last life took the scripted flight away");
  }
}

void check_walking(corncob::resources::geometry_bank const &geometry) {
  /// Time does not run fast for two players, so neither walks any faster for asking
  auto walked{[&](bool const fast, bool const framed){
    world::theatre theatre;
    theatre.start = {0, 3000, 0};
    game::session session{geometry, std::move(theatre)};
    session.start_in_aircraft({0, 0, 50}, {});
    session.add_second_player({1'000'000, 0, 50}, {});
    std::array<maths::world_position, 2> places{};
    for(unsigned int const player : {1u, 0u}) {
      session.select(player);
      session.press(game::action::eject);
      places[player] = maths::world_position{session.pilot().position};
    }
    game::input_state input{.walk_forward{true}};
    input.accelerated_walking = fast;
    session.set_second_input(input);
    for(unsigned int frame{0}; frame != 40; ++frame) {
      if(framed) session.update_frame(frame / 30.0, input, fast);
      else session.advance(input);
    }
    std::array<int32_t, 2> result{};
    for(unsigned int const player : {1u, 0u}) {
      session.select(player);
      result[player] = std::abs(session.pilot().position.x - places[player].x) + std::abs(session.pilot().position.y - places[player].y);
    }
    return result;
  }};
  for(bool const framed : {true, false}) {
    auto const plain{walked(false, framed)};
    require(plain[0] > 0 && plain[1] == plain[0], "two players do not walk alike");
    require(walked(true, framed) == plain, "a player walks faster than time runs");
  }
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

void check_census(corncob::resources::geometry_bank const &geometry) {
  /// The enemies already about are counted around both players from the first step, so a saucer launches as many by either
  auto launched{[&](uint32_t const seed, bool const swapped){
    world::theatre theatre;
    theatre.start = {10'000'000, 0, 0};
    auto place{[&](world::object_type const type, int32_t const x, unsigned int const quality, uint16_t const timer){
      theatre.objects.push_back({
        .position{x, 0, 30'000},
        .attitude{},
        .type{type},
        .flags{static_cast<uint16_t>((geometry.definition(type).flags & ~0x7000u) | (quality << 12))},
        .timer{timer},
      });
    }};
    place(world::object_type::saucer, 0, 2, 32'000);
    for(int32_t i{0}; i != 4; ++i) place(world::object_type::kla, i * 1000, 0, 20'000);
    game::combat weapons{geometry, theatre};
    weapons.random_stream() = maths::random_source{seed};
    game::actors actors{geometry, theatre, weapons};
    maths::world_position const near{0, 0, 30'000};
    maths::world_position const far{8'000'000, 0, 30'000};
    maths::fixed_vector const still{0, 0, 0};
    auto const &first{swapped ? far : near};
    auto const &second{swapped ? near : far};
    std::array<game::actor_context, 2> const players{
      game::actor_context{first, first, still, false, 0, 0},
      game::actor_context{second, second, still, false, 0, 1},
    };
    actors.advance(players, {5, 5});
    return std::ranges::count(theatre.objects, world::object_type::kla, &world::placed_object::type);
  }};
  for(uint32_t seed{0}; seed != 20; ++seed) {
    require(launched(seed, false) == 4 && launched(seed, true) == 4, "the enemies near one player were not counted");
  }
}

void check_census_moved(corncob::resources::geometry_bank const &geometry) {
  /// They are counted again as a player joins, starts again or is moved, around those still in the game alone
  auto launched{[&](uint32_t const seed, bool const again, bool const other_out, bool const scripted = false){
    world::theatre theatre;
    theatre.start = {other_out ? 0 : 10'000'000, 0, 0};
    auto place{[&](world::object_type const type, maths::world_position const &position, unsigned int const quality, uint16_t const timer){
      theatre.objects.push_back({
        .position{maths::world_position{position}},
        .attitude{},
        .type{type},
        .flags{static_cast<uint16_t>((geometry.definition(type).flags & ~0x7000u) | (quality << 12))},
        .timer{timer},
      });
    }};
    int32_t constexpr away{4'000'000};
    place(world::object_type::saucer, {0, 0, 30'000}, 2, 32'000);
    for(int32_t i{0}; i != 4; ++i) place(world::object_type::kla, {(other_out ? away : 0) + i * 1000, 0, 30'000}, 0, 24'000);
    place(world::object_type::rescue_van, {away, 0, 0}, 0, 20'000);
    game::session session{geometry, std::move(theatre)};
    maths::world_position const far{8'000'000, 0, 30'000};
    session.start_in_aircraft(far, {});
    if(other_out) {
      session.add_second_player({away, 0, 50}, {});
      session.select(1);
      session.press(game::action::eject);
      auto &objects{const_cast<world::theatre &>(session.world()).objects};
      auto &van{*std::ranges::find(objects, world::object_type::rescue_van, &world::placed_object::type)};
      van.flags |= std::to_underlying(world::object_flag::special);
      for(unsigned int step{0}; step != 100 && session.player() == game::player_mode::on_foot; ++step) {
        van.position = maths::world_position{session.pilot().position};
        session.advance({});
      }
      require(session.player() == game::player_mode::rescued, "a player was not rescued");
      session.select(0);
      const_cast<world::theatre &>(session.world()).start.x = 10'000'000;
    } else if(again) {
      session.add_second_player({far.x + 10'000, 0, 30'000}, {});
    }
    session.relocate({.title{}, .position{other_out ? 0 : far.x, 0, 30'000}});
    session.random_stream() = maths::random_source{seed};
    if(again) {
      session.select(1);
      session.start_in_aircraft({0, 0, 30'000}, {});
      session.select(0);
    } else if(!other_out) {
      session.add_second_player({0, 0, 30'000}, {});
    }
    if(scripted) session.begin_scripted_flight(far, {}, 0, 0, false, seed, false);
    session.advance({});
    return std::ranges::count(session.world().objects, world::object_type::kla, &world::placed_object::type);
  }};
  bool one_launched{false};
  for(uint32_t seed{0}; seed != 20; ++seed) {
    require(launched(seed, false, false) == 4 && launched(seed, true, false) == 4, "the enemies near a player who had just begun were not counted");
    require(launched(seed, false, false, true) == 4, "the enemies near the other player were not counted as a scripted flight began");
    one_launched = one_launched || launched(seed, false, true) > 4;
  }
  require(one_launched, "the enemies near a player who is out were counted");
}

void check_arrival(corncob::resources::geometry_bank const &geometry) {
  /// Whoever begins aboard and leaves boards another aircraft only beside it, not from afar as one who arrives on foot
  auto place{[&](world::theatre &theatre, world::object_type const type, maths::world_position const &position){
    theatre.objects.push_back({
      .position{maths::world_position{position}},
      .attitude{},
      .type{type},
      .flags{geometry.definition(type).flags},
      .timer{20'000},
    });
  }};
  auto near_tower{[&]{
    world::theatre theatre;
    theatre.start = {3001 - 2 * 65'536, -16'000, 0};
    place(theatre, world::object_type::control_tower, {0, 0, 0});
    place(theatre, world::object_type::aircraft, theatre.start);
    theatre.objects.back().aircraft_parking_flags = game::aircraft_parking::positioned;
    return theatre;
  }};
  int32_t constexpr height{corncob::flight::landing_state::aircraft_height};
  for(unsigned int const player : {0u, 1u}) {
    game::session session{geometry, near_tower()};
    auto const &start{session.world().start};
    // Beyond the reach of one beside it, and for the second, nearer than the first, who stands 3000 away.
    maths::world_position const near{start.x + (player == 0 ? 5000 : 2500), start.y, height};
    if(player == 0) session.start_in_aircraft(near, {});
    else session.add_second_player(near, {});
    session.advance({});
    session.select(player);
    session.press(game::action::eject);
    session.advance({});
    session.advance({});
    require(session.player() == game::player_mode::on_foot, "a player who left their aircraft was put aboard another from afar");
    if(player == 0) continue;
    session.start_in_aircraft({start.x + 100'000, start.y, height}, {});
    session.select(0);
    require(session.player() == game::player_mode::on_foot, "the first player did not wait to board");
    session.advance({});
    require(session.player() == game::player_mode::in_aircraft, "the second player's part ended the first's arrival");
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

void check_selection(corncob::resources::geometry_bank const &geometry) {
  /// Who is selected decides whose picture and commands they are, and nothing about what happens
  auto played{[&](unsigned int const chosen){
    two_player_game both{geometry};
    auto &session{both.session};
    game::input_state const input{.throttle_up{true}, .weapons{.gun{true}, .missile{true}}};
    session.set_second_input(input);
    session.select(chosen);
    for(unsigned int step{0}; step != 100; ++step) {
      if(step % 2 == 0) session.advance(input);
      else session.advance(input, []{});
    }
    std::vector<std::tuple<world::object_type, uint16_t, uint16_t, std::array<int32_t, 3>>> result;
    for(auto const &object : session.world().objects) {
      result.emplace_back(object.type, object.flags, object.timer, std::array{object.position.x, object.position.y, object.position.z});
    }
    for(unsigned int const player : {0u, 1u}) {
      auto const place{both.place(player)};
      result.emplace_back(world::object_type::aircraft, both.throttle(player), 0, std::array{place.x, place.y, place.z});
    }
    return result;
  }};
  require(played(0) == played(1), "selecting the other player changed the game");

  // nor does drawing a picture within the step in which the scenery puts the second player aboard an aircraft
  auto shots{[&](bool const drawn){
    world::theatre theatre;
    theatre.start = {0, 3000, 0};
    theatre.objects.push_back({
      .position{0, 0, 50},
      .attitude{},
      .type{world::object_type::aircraft},
      .flags{geometry.definition(world::object_type::aircraft).flags},
      .timer{20'000},
    });
    game::session session{geometry, std::move(theatre)};
    session.start_in_aircraft({500'000, 0, 50}, {});
    session.add_second_player({0, 0, 50}, {});
    session.select(1);
    session.press(game::action::eject);
    const_cast<world::theatre &>(session.world()).objects.front().position = maths::world_position{session.pilot().position};
    session.select(0);
    game::input_state const input{.weapons{.gun{true}}};
    session.set_second_input(input);
    std::vector<int32_t> result;
    bool boarded{false};
    for(unsigned int step{0}; step != 20; ++step) {
      if(drawn) session.advance(input, []{});
      else session.advance(input);
      session.select(1);
      boarded = boarded || session.player() == game::player_mode::in_aircraft;
      session.select(0);
      for(auto const &object : session.world().objects) {
        if(object.type == world::object_type::bullets && object.flags != 0) result.push_back(object.position.x);
      }
    }
    require(boarded && !result.empty(), "the second player did not board the aircraft beside them, or nobody fired");
    return result;
  }};
  require(shots(true) == shots(false), "drawing a picture changed who fired");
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
  for(auto const &begin : {+[](game::session &game){game.begin_builder();}, +[](game::session &game){game.begin_recording({});}}) {
    bool refused{false};
    try {
      begin(session);
    } catch(std::logic_error const &refusal) {
      refused = std::string_view{refusal.what()}.starts_with("Two players");
    }
    require(refused && !session.in_builder() && !session.in_recording(), "two players began what only one can");
  }
  world::theatre doorway;
  doorway.start = {0, 3000, 0};
  doorway.objects.push_back({.position{0, 0, 0}, .attitude{}, .type{world::object_type::tower_doorway}, .flags{geometry.definition(world::object_type::tower_doorway).flags}, .timer{20'000}});
  game::session visiting{geometry, std::move(doorway)};
  visiting.advance({});
  bool kept_out{false};
  try {
    visiting.add_second_player({100'000, 0, 720}, {});
  } catch(std::logic_error const &) {
    kept_out = true;
  }
  require(kept_out && !visiting.two_players() && visiting.take_tower(), "a player joined while the tower had stopped the game");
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
  // Nor does it for the enemies updated after it: a saucer makes for the same airfield whichever comes first.
  std::array<maths::fixed_vector, 2> velocities;
  for(unsigned int const saucer : {0u, 1u}) {
    world::theatre field;
    field.start = maths::world_position{0, -1'000'000, 0};
    for(unsigned int i{0}; i != 2; ++i) {
      auto const type{i == saucer ? world::object_type::saucer : world::object_type::control_tower};
      field.objects.push_back({
        .position{i == saucer ? -300'000 : 0, 0, i == saucer ? 30'000 : 0},
        .attitude{},
        .type{type},
        .flags{geometry.definition(type).flags},
        .timer{20'000},
      });
    }
    game::combat weapons{geometry, field};
    game::actors actors{geometry, field, weapons};
    maths::world_position const place{0, -20'000, 0};
    maths::fixed_vector const still{0, 0, 0};
    std::array<game::actor_context, 2> const players{game::actor_context{place, place, still, false, 0, 0}, game::actor_context{place, place, still, false, 0, 1}};
    for(unsigned int step{0}; step != 5; ++step) actors.advance(players, {5, 5}, true);
    require(field.start == maths::world_position{0, -1'000'000, 0} && actors.felt(0).parking == game::parking_reset::unchanged, "a tower's airfield took the kept one's place");
    velocities[saucer] = field.objects[saucer].velocity;
  }
  require(velocities[0] == velocities[1], "a saucer made for an airfield that is nobody's");
}

void check_no_room(corncob::resources::geometry_bank const &geometry) {
  /// With no slot left for an aircraft nobody joins and the game goes on, and starting again takes the slot of one's own
  auto theatre{world::decode_theatre(corncob::resources::white_sands_asset())};
  auto const placed{theatre.objects.size()};
  game::session session{geometry, std::move(theatre)};
  maths::world_position const place{session.world().start.x, session.world().start.y, corncob::flight::landing_state::aircraft_height};
  session.start_in_aircraft(place, {});
  // Every free slot is taken by a shard.
  auto fill{[](game::session &filled, std::size_t const first){
    auto &theatre{const_cast<world::theatre &>(filled.world())};
    auto &objects{theatre.objects};
    theatre.empty_slots.clear();
    for(auto i{first}; i != first + game::combat::effect_capacity; ++i) {
      if(objects[i].flags != 0 || objects[i].type == world::object_type::aircraft) continue;
      objects[i].type = world::object_type::shard;
      objects[i].flags = 1;
      objects[i].timer = 6000;
    }
  }};
  fill(session, placed);
  bool refused{false};
  try {
    session.add_second_player(place, {});
  } catch(std::runtime_error const &) {
    refused = true;
  }
  require(refused && !session.two_players() && session.selected_player() == 0 && session.player() == game::player_mode::in_aircraft && session.messages_enabled(), "a player who could not join left the game changed");
  session.start_in_aircraft(place, {});
  require(session.player() == game::player_mode::in_aircraft, "a player could not start again in their own aircraft's slot");
  // Aboard one of the world's own, which has no such slot, a player who can't start again keeps what they had.
  auto parked{world::decode_theatre(corncob::resources::white_sands_asset())};
  parked.objects.push_back({
    .position{place.x, place.y - 3000, place.z},
    .attitude{},
    .type{world::object_type::aircraft},
    .flags{geometry.definition(world::object_type::aircraft).flags},
    .timer{20'000},
  });
  game::session full{geometry, std::move(parked)};
  for(unsigned int step{0}; step != 200 && full.player() == game::player_mode::on_foot; ++step) full.advance({});
  require(full.player() == game::player_mode::in_aircraft, "a pilot did not board the aircraft beside them");
  full.add_second_player({place.x + 10'000, place.y, place.z}, {});
  fill(full, placed + 1);
  auto const &own{full.world().objects[placed]};
  auto const flags{own.flags};
  maths::world_position const stood{full.craft().position};
  refused = false;
  try {
    full.start_in_aircraft({place.x + 5000, place.y, place.z}, {});
  } catch(std::runtime_error const &) {
    refused = true;
  }
  require(refused && full.player() == game::player_mode::in_aircraft && full.craft().position == stood && flags != 0 && own.flags == flags, "a player who could not start again lost their aircraft");
  auto stream{full.random_stream()};
  refused = false;
  try {
    full.begin_scripted_flight({place.x + 5000, place.y, 30'000}, {}, 5000, 100, false, 1);
  } catch(std::runtime_error const &) {
    refused = true;
  }
  require(refused && full.craft().position == stood && !full.aircraft_damage().invincible && full.random_stream().next() == stream.next(), "a scripted flight that could not begin changed the game");
}

void check_late(corncob::resources::geometry_bank const &geometry) {
  /// Somebody can join however long the first player has flown, or since they lost the aircraft they left, but not once it
  /// was blown up and something else stands in its slot
  for(bool const walking : {false, true}) {
    game::session session{geometry, world::theatre{}};
    session.start_in_aircraft({0, 0, 50}, {});
    if(walking) session.press(game::action::eject);
    auto &objects{const_cast<world::theatre &>(session.world()).objects};
    auto const own{std::ranges::find_if(objects, [](auto const &object){return object.type == world::object_type::aircraft && object.flags != 0;})};
    require(own != objects.end(), "the first player has no aircraft");
    own->timer = 1;
    for(unsigned int step{0}; step != 3; ++step) session.advance({});
    require((own->flags == 0) == walking, "one player's aircraft ran out of time in flight, or did not once left");
    session.add_second_player({100'000, 0, 50}, {});
    require(session.two_players() && session.player() == (walking ? game::player_mode::on_foot : game::player_mode::in_aircraft), "a player joining changed the first");
  }
  {
    game::session session{geometry, world::theatre{}};
    session.start_in_aircraft({0, 0, 50}, {});
    session.press(game::action::eject);
    auto &objects{const_cast<world::theatre &>(session.world()).objects};
    std::ranges::find_if(objects, [](auto const &object){return object.type == world::object_type::aircraft && object.flags != 0;})->type = world::object_type::destroyed_fuel_dump;
    bool refused{false};
    try {
      session.add_second_player({100'000, 0, 50}, {});
    } catch(std::logic_error const &) {
      refused = true;
    }
    require(refused && !session.two_players(), "a player joined one whose aircraft was blown up");
    session.start_in_aircraft({0, 0, 50}, {});
    session.add_second_player({100'000, 0, 50}, {});
  }
  // The second player can be placed by the first's own position.
  game::session beside{geometry, world::decode_theatre(corncob::resources::white_sands_asset())};
  beside.start_in_aircraft({100'000, 0, 175}, {});
  beside.add_second_player(beside.craft().position, {});
  beside.select(1);
  require(beside.craft().position == maths::world_position{100'000, 0, 175}, "a player placed by the other's position began elsewhere");
}

void check_capture(corncob::resources::geometry_bank const &geometry) {
  /// What a contact did to the only player left reaches them, whichever they are, and not the other who starts again; nor
  /// does it reach their own next life
  enum class next {none, other_starts, starts_again};
  for(auto const &[player, then] : {std::pair{0u, next::none}, std::pair{1u, next::none}, std::pair{1u, next::other_starts}, std::pair{0u, next::starts_again}, std::pair{1u, next::starts_again}}) {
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
    maths::world_position const away{1'000'000, 0, 0};                         // Out of the van's own reach by the next pass.
    auto context{[&](unsigned int const each){return game::actor_context{away, away, still, true, 0, each};}};
    std::array<game::actor_context, 2> const players{context(then == next::other_starts ? 1 - player : player), context(player)};
    weapons.move(place, {5, 5}, true, 0, player);
    world::placed_object attacker{};
    attacker.type = world::object_type::flotsam_1;                             // Which such a van turns from, unharmed.
    attacker.flags = 9;
    weapons.damage(0, attacker);
    if(then == next::other_starts) actors.release(1 - player);
    if(then == next::starts_again) actors.release(player);
    actors.advance(std::span{players}.first(then == next::other_starts ? 2 : 1), {5, 5});
    auto const &felt{actors.felt(player)};
    auto const &spared{actors.felt(1 - player)};
    require((felt.capture_pending || felt.rescued) == (then != next::starts_again) && !spared.capture_pending && !spared.rescued, "a contact's effect went to the wrong player");
  }
}

} // anonymous namespace

int main() {
  corncob::resources::geometry_bank const geometry{corncob::resources::engine_data_asset()};
  check_controls(geometry);
  check_pause(geometry);
  check_out_and_again(geometry);
  check_aircraft_kept(geometry);
  check_wrecks(geometry);
  check_rescue(geometry);
  check_scripted(geometry);
  check_walking(geometry);
  check_nearest(geometry);
  check_census(geometry);
  check_census_moved(geometry);
  check_arrival(geometry);
  check_step(geometry);
  check_selection(geometry);
  check_whole_game(geometry);
  check_airfield_kept(geometry);
  check_no_room(geometry);
  check_late(geometry);
  check_capture(geometry);
  std::cout << "Two players fly, pause, end and start again apart, and enemies go for the nearer" << std::endl;
  return EXIT_SUCCESS;
}
