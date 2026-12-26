#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <vector>
#include "game/combat.h"
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/timing.h"
#include "resources/assets.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const condition, char const *const message) {
  if(!condition) throw std::runtime_error{message};
}

unsigned int constexpr steps_per_second{29};                                   // About 29.13 reference steps of forty PIT ticks each second.

struct burst {
  std::vector<uint32_t> shots;                                                 // Rounds fired by the end of each step.
  unsigned int peak_live{0};
};

// Holds the trigger in open sky, high enough that no round reaches the ground, one reference step at a time; held(step) gives each step's controls.
burst hold(resources::geometry_bank const &geometry, std::function<game::weapon_controls(unsigned int)> const &held, unsigned int const steps, bool const on_foot = false) {
  world::theatre sky;
  game::combat combat{geometry, sky};
  if(on_foot) combat.rearm_person();
  maths::world_position const position{0, 0, 200'000};
  maths::angles const attitude{};
  auto const rotation{maths::make_inverse_rotation(attitude)};
  game::weapon_origin const origin{
    .position{position},
    .attitude{attitude},
    .body_to_world{rotation},
    .forward_airflow{0},
    .on_foot{on_foot},
    .remote{false},
    .crashed{false},
  };
  burst result;
  uint32_t tick{0};
  for(unsigned int step{0}; step != steps; ++step) {
    tick += game::timing::pit_ticks_per_step;
    combat.fire(held(step), origin, tick, {});
    combat.advance(position, {});
    result.shots.push_back(combat.sounds().gunshots);
    unsigned int live{0};
    for(auto const &object : sky.objects) live += object.type == world::object_type::bullets && object.flags != 0;
    result.peak_live = std::max(result.peak_live, live);
  }
  return result;
}

// The same controls throughout, but for sustained fire turned off from release_after on.
burst hold(resources::geometry_bank const &geometry, game::weapon_controls const &controls, unsigned int const steps, bool const on_foot = false,
           unsigned int const release_after = ~0u) {
  return hold(geometry, [&controls, release_after](unsigned int const step) {
    auto held{controls};
    if(step >= release_after) held.sustained = false;
    return held;
  }, steps, on_foot);
}

unsigned int between(burst const &b, unsigned int const first, unsigned int const last) {
  return b.shots[last - 1] - (first == 0 ? 0 : b.shots[first - 1]);
}

void rate_checks() {
  /// The original average halves a held gun's rate after about 32 rounds; sustained fire keeps the full rate, within the 32-round pool
  resources::geometry_bank geometry{resources::engine_data_asset()};
  unsigned int constexpr steps{30 * steps_per_second};
  unsigned int constexpr late{20 * steps_per_second};                          // The last ten seconds, long after the average has filled.
  double const late_ticks{(steps - late) * static_cast<double>(game::timing::pit_ticks_per_step)};
  for(bool const cannon : {false, true}) {
    game::weapon_controls const original{.gun{!cannon}, .cannon{cannon}};
    game::weapon_controls sustained{original};
    sustained.sustained = true;
    auto const before{hold(geometry, original, steps)};
    auto const after{hold(geometry, sustained, steps)};
    double const full{late_ticks / (cannon ? 64 : 128)};
    std::cout << (cannon ? "Cannon" : "Gun") << ": the last ten seconds fired " << between(before, late, steps) << " rounds as the original, "
              << between(after, late, steps) << " sustained (one each period would be " << full << "); at most " << after.peak_live << " in the air\n";
    require(between(before, 0, steps_per_second) == between(after, 0, steps_per_second), "sustained fire changed the first second's rate");
    require(std::abs(between(after, late, steps) - full) <= 2, "sustained fire did not keep one round each period");
    require(std::abs(between(before, late, steps) - full / 2) <= 2, "the original gun no longer falls to half rate");
    require(after.peak_live <= game::combat::bullet_capacity && after.peak_live > game::combat::bullet_capacity - 4,
            "a full-rate stream no longer nearly fills the bullet pool");
    // Turned off after a long burst, the gun carries on at half rate at once rather than cooling from a huge average.
    auto const released{hold(geometry, sustained, steps + 2 * steps_per_second, false, steps)};
    require(std::abs(between(released, steps + steps_per_second, steps + 2 * steps_per_second) - full / 20) <= 2,
            "turning sustained fire off left the gun locked out or still at full rate");
  }
  // The pistol keeps its own slower cadence and twenty rounds.
  game::weapon_controls pistol{.gun{true}};
  auto const walking{hold(geometry, pistol, 10 * steps_per_second, true)};
  pistol.sustained = true;
  require(hold(geometry, pistol, 10 * steps_per_second, true).shots == walking.shots, "sustained fire changed the pistol");
  require(walking.shots.back() == 20, "the pistol did not fire its twenty rounds");
}

void mixed_checks() {
  /// Switching from a full-rate gun to the cannon fills the shared pool: some cannon rounds are lost until older rounds expire
  // The pool holds one gun's full-rate stream, not two overlapping ones. After five seconds of the machine gun about 30 of its
  // rounds are still in the air, each lasting 96 steps; cannon rounds arrive twice as often as gun rounds expire, so the 32
  // slots fill within a few steps and a cannon round with no slot is not fired (no bullet, no sound). The original average,
  // shared by both guns, brings the cannon in at half rate and never fills the pool.
  resources::geometry_bank geometry{resources::engine_data_asset()};
  unsigned int constexpr change{5 * steps_per_second};
  unsigned int constexpr seconds{6};
  double const full{steps_per_second * static_cast<double>(game::timing::pit_ticks_per_step) / 64};  // Cannon rounds a second at one each period.
  std::array<std::array<unsigned int, seconds>, 2> rates{};
  for(bool const sustained : {false, true}) {
    auto const fired{hold(geometry, [sustained](unsigned int const step) {
      return game::weapon_controls{.gun{step < change}, .cannon{step >= change}, .sustained{sustained}};
    }, change + seconds * steps_per_second)};
    auto &rate{rates[sustained]};
    std::cout << (sustained ? "Sustained" : "Original") << " gun then cannon: each second after the change fired";
    for(unsigned int second{0}; second != seconds; ++second) {
      rate[second] = between(fired, change + second * steps_per_second, change + (second + 1) * steps_per_second);
      std::cout << ' ' << rate[second];
    }
    std::cout << " (one each period would be " << full << "); at most " << fired.peak_live << " in the air\n";
    if(sustained) {
      require(fired.peak_live == game::combat::bullet_capacity, "gun then cannon no longer fills the bullet pool");
    } else {
      require(fired.peak_live < game::combat::bullet_capacity, "the original gun then cannon filled the bullet pool");
      for(auto const second : rate) require(std::abs(second - full / 2) <= 1.5, "the original cannon no longer comes in at half rate after the gun");
    }
  }
  auto const &sustained{rates[true]};
  require(sustained[0] + sustained[1] + 10 < 2 * full, "the full pool no longer drops cannon rounds for the first seconds after the gun");
  for(unsigned int second{2}; second != seconds; ++second)
    require(std::abs(sustained[second] - full) <= 1.5, "the cannon did not return to full rate once the gun's rounds expired");
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The setting is off by default, older settings files leave it off, and the Options row below Fullscreen turns it on and saves it
  require(!game::preferences{}.sustained_fire, "sustained fire is not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\ninvert_mouse 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").sustained_fire, "an older settings file turned sustained fire on");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 14; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().sustained_fire && game::preferences::load(scratch / "redux.cfg").sustained_fire, "Options did not turn sustained fire on and save it");
  require(front.options().fullscreen == game::preferences{}.fullscreen && !front.options().chosen(game::look_id::building_shadows),
          "the sustained fire option changed the rows around it");
  front.command(game::interface_command::accept);
  require(!front.options().sustained_fire && !game::preferences::load(scratch / "redux.cfg").sustained_fire, "Options did not turn sustained fire off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"usage: sustained_fire_checks <scratch directory>"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  rate_checks();
  mixed_checks();
  preference_checks(scratch);
  std::filesystem::remove_all(scratch);
  std::cout << "Sustained fire checks passed\n";
  return EXIT_SUCCESS;
}
