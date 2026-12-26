#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include "game/session.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

// A digest, FNV-1a, of whole numbers, the same on every platform.
struct digest {
  uint64_t value{14'695'981'039'346'656'037u};

  void add(int64_t const number) {
    for(unsigned int byte{0}; byte != 8; ++byte) value = (value ^ (static_cast<uint64_t>(number) >> (byte * 8) & 0xffu)) * 1'099'511'628'211u;
  }
  template<typename T> void add_vector(T const &vector) {
    for(unsigned int axis{0}; axis != 3; ++axis) add(vector[axis]);
  }
  void add_angles(corncob::maths::angles const &angles) {
    add(angles.heading);
    add(angles.pitch);
    add(angles.roll);
  }
};

void add_state(digest &result, corncob::game::session &game) {
  /// All the simulation decides, and where it has got to in the random stream; no object may be in a slot marked empty, as
  /// passes over the objects would leave it out
  auto const &world{game.world()};
  for(unsigned int index{0}; index != world.objects.size(); ++index) {
    auto const &object{world.objects[index]};
    if(object.flags == 0) continue;
    if(world.next_object(index) != index) throw std::runtime_error{"An object is in a slot known to be empty"};
    result.add_vector(object.position);
    result.add_angles(object.attitude);
    result.add_vector(object.velocity);
    result.add(std::to_underlying(object.type));
    result.add(object.flags);
    result.add(object.timer);
    result.add(object.health);
  }
  result.add_vector(game.craft().position);
  result.add_angles(game.craft().attitude);
  result.add_vector(game.craft().velocity);
  result.add(game.craft().throttle);
  result.add(game.aircraft_damage().total);
  result.add(game.aircraft_damage().maximum_throttle);
  result.add_vector(game.pilot().position);
  result.add_angles(game.pilot().attitude);
  result.add_vector(game.pilot().velocity);
  result.add(std::to_underlying(game.player()));
  result.add(game.bomb_supply());
  result.add(game.sounds().gunshots);
  result.add(game.sounds().missiles);
  result.add(game.sounds().explosions);
  auto stream{game.random_stream()};
  result.add(stream.next());
}

uint64_t fly(corncob::resources::geometry_bank const &geometry, std::string const &world, uint32_t const seed, bool const eject) {
  /// Turns, shoots, bombs and fires missiles by a fixed script, and halfway may leave the aircraft
  corncob::game::session game{geometry, corncob::world::load_theatre(world)};
  auto const start{game.world().start};
  game.begin_scripted_flight({start.x - 60'000, start.y, 30'000}, {}, 5000, 160, false, seed);
  game.set_invincible(false);
  corncob::maths::random_source script{seed + 1};
  corncob::game::input_state input;
  digest result;
  for(unsigned int step{0}; step != 1500 && !game.finished(); ++step) {
    if(step % 40 == 0) {
      input = {};
      input.stick.roll = static_cast<int16_t>(script.below(512) - 256);
      input.stick.pitch = static_cast<int16_t>(script.below(256) - 128);
      input.weapons.gun = script.below(2) == 0;
      input.weapons.missile = script.below(3) == 0;
      input.walk_forward = script.below(2) == 0;
      if(script.below(4) == 0) game.press(corncob::game::action::drop_bomb);
    }
    if(eject && step == 750) game.press(corncob::game::action::eject);
    if(eject && step == 800) game.press(corncob::game::action::parachute);
    game.advance(input);
    if(step % 25 == 0) add_state(result, game);
  }
  add_state(result, game);
  return result.value;
}

} // anonymous namespace

int main(int const argc, char const *const[]) {
  /// One player's game is as it was before there could be two: these digests are from 89ec5dbe. A change meant to alter
  /// the simulation takes new ones, which any argument prints.
  struct flight {
    char const *world;
    uint32_t seed;
    bool eject;
    uint64_t expected;
  };
  flight constexpr flights[]{
    {"white_sands", 1, false, 0xf1727b82bb0717d6},
    {"white_sands", 2, true, 0x78cd12aacfe5ae05},
    {"white_sands", 3, true, 0x614c60a9b8199026},
    {"wasteland", 4, false, 0xd91789bdb45ddea6},
    {"other_worlds/cobworks", 5, false, 0x146683545eb1e40c},
    {"other_worlds/newatkin", 6, true, 0xb1e3ace735b69407},
  };
  corncob::resources::geometry_bank const geometry{corncob::resources::engine_data_asset()};
  bool same{true};
  for(auto const &flight : flights) {
    auto const result{fly(geometry, flight.world, flight.seed, flight.eject)};
    if(argc > 1) std::cout << flight.world << ' ' << flight.seed << ": 0x" << std::hex << result << std::dec << '\n';
    same = same && result == flight.expected;
  }
  if(argc > 1) return EXIT_SUCCESS;
  if(!same) throw std::runtime_error{"One player's game has changed"};
  std::cout << "One player's flights are as they were" << std::endl;
  return EXIT_SUCCESS;
}
