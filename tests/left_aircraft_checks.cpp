#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include "game/key_input.h"
#include "game/session.h"
#include "resources/assets.h"
#include "world/training.h"

namespace {

namespace game = corncob::game;
namespace maths = corncob::maths;
namespace world = corncob::world;
using corncob::resources::geometry_bank;

unsigned int constexpr lifetime{32'000};                                       // the steps a placed aircraft lasts

void require(bool const condition, std::string const &message) {
  if(!condition) throw std::runtime_error{message};
}

world::theatre training(geometry_bank const &geometry) {
  /// The practice field without its defences, whose fire would decide what is left standing
  return world::generate_training(geometry, {.kla{.count{0}}, .vehicles{.count{0}}, .aaa{.count{0}}}, 1);
}

// one player who begins aboard a placed aircraft, and its place among the world's objects
struct sortie {
  game::session session;
  unsigned int slot;

  sortie(geometry_bank const &geometry, world::theatre theatre, bool const reserve = false) :
    session{geometry, std::move(theatre), reserve},
    slot{static_cast<unsigned int>(std::ranges::find_if(session.world().objects, [this](auto const &object){
      return object.type == world::object_type::aircraft && object.flags != 0 && object.position == session.craft().position;
    }) - session.world().objects.begin())} {
    require(session.player() == game::player_mode::in_aircraft && slot != session.world().objects.size(), "the player did not begin aboard");
    session.press(game::action::toggle_messages);
  }
  world::placed_object &aircraft() {
    return const_cast<world::theatre &>(session.world()).objects[slot];
  }
  void wait(unsigned int const steps, game::input_state const &input = {}) {
    for(unsigned int step{0}; step != steps; ++step) session.advance(input);
  }
  void leave() {
    session.press(game::action::eject);
    require(session.player() == game::player_mode::on_foot, "the pilot did not step out");
  }
  void leave_high() {
    // by parachute, the aircraft diving into the ground on its side without them
    session.relocate({.title{}, .position{session.world().start.x, session.world().start.y + 200'000, 20'000}});
    const_cast<corncob::flight::aircraft_state &>(session.craft()).attitude = {.heading{0}, .pitch{2000}, .roll{16'000}};
    leave();
    session.press(game::action::parachute);
  }
  void expire() {
    require(aircraft().flags != 0, "the aircraft left was gone before its time");
    aircraft().timer = 1;
    wait(3);
    require(aircraft().flags == 0, "an aircraft left behind outlasted its time");
  }
  // the pilot sees from where they are, and walks and turns
  void require_pilots_own(std::string const &when) {
    auto own{[&]{
      auto const camera{session.camera()};
      auto const drawn{session.render_camera()};
      return session.viewing_on_foot() && camera.position == session.pilot().position && drawn.position == camera.position
        && camera.attitude.heading == session.pilot().attitude.heading && !camera.cockpit && !camera.rear_view && camera.player->on_foot;
    }};
    require(session.player() == game::player_mode::on_foot && own(), "the pilot lost their own view " + when);
    auto const before{session.camera()};
    wait(20, {.stick{.roll{-400}}, .walk_forward{true}});
    auto const after{session.camera()};
    require(own() && after.position != before.position && after.attitude.heading != before.attitude.heading, "the pilot could not walk and turn " + when);
  }
};

void check_left(geometry_bank const &geometry) {
  /// Left at once, the aircraft's time runs out with the pilot on foot; from then on it is no longer theirs
  sortie one{geometry, training(geometry)};
  auto &session{one.session};
  require(!session.walked_freely(), "a pilot aboard is said to walk");
  one.leave();
  one.require_pilots_own("on stepping out");
  require(session.walked_freely(), "a pilot on foot is not said to walk");
  one.wait(lifetime + 10);
  require(one.aircraft().flags == 0, "an aircraft left behind outlasted its time");
  one.require_pilots_own("once the aircraft ran out of time");
  auto const old{session.craft().position};
  session.press(game::action::toggle_remote);
  session.press(game::action::throttle_up);
  one.wait(20, {.throttle_up{true}});
  require(!session.remote_control() && session.craft().position == old, "an aircraft that is gone was flown by remote control");
  // away from where it stood and back, nobody boards it
  const_cast<game::person_state &>(session.pilot()).position.y += 10'000;
  one.wait(5);
  const_cast<game::person_state &>(session.pilot()).position = maths::world_position{old};
  one.wait(5);
  one.require_pilots_own("where the aircraft was");
}

void check_fast_forward(geometry_bank const &geometry) {
  /// The owner's own steps: out, S for 4 seconds, then T held down
  sortie one{geometry, training(geometry)};
  auto &session{one.session};
  one.leave();
  double now{0};
  for(unsigned int frame{0}; frame != 4 * 60; ++frame) session.update_frame(now += 1.0 / 60, {.walk_backward{true}});
  for(unsigned int frame{0}; frame != 115 * 60; ++frame) session.update_frame(now += 1.0 / 60, {}, true);
  require(one.aircraft().flags == 0, "115 seconds of fast forward were not the aircraft's time");
  one.require_pilots_own("in fast forward");
}

void check_flown(geometry_bank const &geometry) {
  /// An aircraft lasts as long as it is flown, and long enough after for its pilot to come back to it
  sortie one{geometry, training(geometry)};
  auto &session{one.session};
  one.wait(lifetime + 1000);
  require(session.player() == game::player_mode::in_aircraft && one.aircraft().flags != 0 && one.aircraft().type == world::object_type::aircraft, "an aircraft ran out of time under its pilot");
  one.leave();
  one.require_pilots_own("on stepping out late");
  require(one.aircraft().has(world::object_flag::present), "the aircraft was not there on stepping out late");
  one.wait(lifetime / 4);
  require(one.aircraft().has(world::object_flag::present), "an aircraft flown for long was gone soon after it was left");
  const_cast<game::person_state &>(session.pilot()).position.y += 10'000;
  one.wait(5);
  const_cast<game::person_state &>(session.pilot()).position = maths::world_position{session.craft().position};
  one.wait(5);
  require(session.player() == game::player_mode::in_aircraft, "the pilot could not board their aircraft again");
  require(!session.walked_freely(), "a pilot who boarded again is still said to walk");
}

void check_time_left(geometry_bank const &geometry) {
  /// An aircraft flown keeps at least half its time, so that however long it was flown it doesn't go as soon as it is left
  for(auto const &[before, after] : {std::pair{0u, lifetime}, std::pair{1u, lifetime}, std::pair{lifetime / 2 - 1, lifetime}, std::pair{lifetime / 2, lifetime / 2}, std::pair{lifetime, lifetime}}) {
    sortie one{geometry, training(geometry)};
    one.aircraft().timer = static_cast<uint16_t>(before);
    one.wait(1);
    require(one.aircraft().timer == after - 1, "an aircraft flown has the wrong time left");
    one.leave();
    one.wait(1000);
    require(one.aircraft().has(world::object_flag::present), "an aircraft was gone as soon as it was left");
    one.require_pilots_own("after leaving an aircraft flown for long");
  }
}

void check_remote(geometry_bank const &geometry) {
  /// Flown from the ground the aircraft does not run out of time either, and the view stays with the pilot
  sortie one{geometry, training(geometry)};
  auto &session{one.session};
  one.leave();
  session.press(game::action::toggle_remote);
  one.aircraft().timer = 1;
  one.wait(100);
  require(session.remote_control() && one.aircraft().has(world::object_flag::present), "an aircraft flown by remote control ran out of time");
  require(session.viewing_on_foot() && session.camera().position == session.pilot().position, "remote control took the pilot's view");
  auto const throttle{session.craft().throttle};
  one.wait(5, {.throttle_up{true}});
  require(session.craft().throttle > throttle, "remote control stopped working");
  session.press(game::action::toggle_remote);
  one.expire();
  one.require_pilots_own("once an aircraft flown by remote control ran out of time");
}

void check_destroyed(geometry_bank const &geometry) {
  /// Crashed after its pilot left it, or blown up where it stood, the aircraft takes nothing of the pilot's with it
  for(bool const remote : {false, true}) {
    sortie one{geometry, training(geometry)};
    auto &session{one.session};
    one.leave_high();
    if(remote) session.press(game::action::toggle_remote);
    for(unsigned int step{0}; step != 20'000 && session.results().aircraft_lost == 0; ++step) session.advance({});
    require(session.results().aircraft_lost == 1, "the aircraft left in the air did not crash");
    for(unsigned int step{0}; step != 20'000 && !session.pilot().standing; ++step) session.advance({});
    one.require_pilots_own("once the aircraft crashed");
    session.press(game::action::toggle_remote);
    one.require_pilots_own("with nothing left to fly by remote control");
    one.expire();
    one.require_pilots_own("once the wreck was gone");
  }
  for(bool const remote : {false, true}) {
    sortie one{geometry, training(geometry)};
    auto &session{one.session};
    one.leave();
    if(remote) session.press(game::action::toggle_remote);
    const_cast<game::person_state &>(session.pilot()).position = maths::world_position{session.craft().position};
    session.press(game::action::plant_charge);
    const_cast<game::person_state &>(session.pilot()).position.y += 30'000;
    session.press(game::action::arm_charges);
    one.wait(20);
    require(one.aircraft().type != world::object_type::aircraft, "the charge did not destroy the aircraft");
    one.require_pilots_own("once the aircraft was blown up");
    session.press(game::action::toggle_remote);
    one.require_pilots_own("with a wreck to fly by remote control");
    one.aircraft().flags = 0;                                                  // as anything else that takes it away
    one.require_pilots_own("once nothing was left of the aircraft");
  }
}

void check_keys(geometry_bank const &geometry) {
  /// The keys and a finger's drag turn the pilot, and their view, as fast with the aircraft gone as beside it, in fast forward too
  auto degrees{[](maths::angle const angle){return maths::word(angle) * 360.0 / 65'536.0;}};
  for(bool const gone : {false, true}) {
    for(bool const fast : {false, true}) {
      sortie one{geometry, training(geometry)};
      auto &session{one.session};
      one.leave();
      if(gone) one.expire();
      double now{0};
      session.update_frame(now, {});
      // A second of each: right and up by key, then a drag to the left and down, a degree and half a degree a frame.
      for(bool const dragging : {false, true}) {
        auto const before{session.camera().attitude};
        for(unsigned int frame{0}; frame != 60; ++frame) {
          game::input_state input;
          if(dragging) {
            input.look_yaw = 182;
            input.look_pitch = 91;
          } else {
            game::walk_by_keys(input, {.right{true}, .up{true}});
          }
          session.update_frame(now += 1.0 / 60, input, fast);
        }
        auto const after{session.camera().attitude};
        double const turned{degrees(static_cast<maths::angle>(after.heading - before.heading))};
        double const looked{degrees(static_cast<maths::angle>(before.pitch - after.pitch))};
        require(std::abs(turned - (dragging ? 60 : -game::key_turn_rate)) < 1.5 && std::abs(looked - (dragging ? -30 : game::key_look_rate)) < 1.5,
                std::format("{} turned the view {:+.1f} and {:+.1f} degrees{}{}", dragging ? "a drag" : "keys", turned, looked, gone ? " with the aircraft gone" : "", fast ? " in fast forward" : ""));
        require(session.viewing_on_foot() && session.camera().attitude.heading == session.pilot().attitude.heading && session.walked_freely(), "the view isn't the pilot's own");
      }
    }
  }
}

void check_stick(geometry_bank const &geometry) {
  /// The stick that flew the aircraft by remote control doesn't turn the pilot in the frame it is destroyed in, but does after
  for(double const seconds : {1.0 / 60, 0.2}) {
    sortie one{geometry, training(geometry)};
    auto &session{one.session};
    one.leave();
    session.press(game::action::toggle_remote);
    one.wait(3);
    require(session.remote_control() && !session.walked_freely(), "the aircraft is not flown by remote control, or its pilot is said to walk");
    auto const before{session.pilot().attitude};
    one.aircraft().type = world::object_type::destroyed_fuel_dump;
    game::input_state const input{.stick{.roll{512}, .pitch{512}}};
    session.advance_time(input, seconds);
    require(!session.remote_control() && session.pilot().attitude.heading == before.heading && session.pilot().attitude.pitch == before.pitch, "the stick that flew the aircraft turned the pilot as it was destroyed");
    session.advance_time(input, seconds);
    require(session.pilot().attitude.heading != before.heading && session.walked_freely(), "the stick doesn't turn the pilot once the aircraft is gone");
  }
}

void check_glance(geometry_bank const &geometry) {
  /// A glance by Ctrl goes as far in fast forward in the frame the aircraft flown by remote control is destroyed in
  auto glance{[&](bool const fast){
    sortie one{geometry, training(geometry)};
    auto &session{one.session};
    one.leave();
    session.press(game::action::toggle_remote);
    one.wait(3);
    require(session.remote_control(), "the aircraft is not flown by remote control");
    session.update_frame(0, {});
    one.aircraft().type = world::object_type::destroyed_fuel_dump;
    session.update_frame(1.0 / 60, {.view{.left{true}, .modifier{true}}}, fast);
    require(!session.remote_control(), "a destroyed aircraft is still flown");
    return maths::word(session.camera().attitude.heading - session.pilot().attitude.heading) * 360.0 / 65'536.0;
  }};
  require(glance(false) > 20 && glance(false) < 35 && std::abs(glance(true) - glance(false)) < 1, std::format("a glance went {:.1f} degrees, and {:.1f} in fast forward", glance(false), glance(true)));
}

void check_slot(geometry_bank const &geometry) {
  /// What takes the slot of an aircraft that is gone is not the player's to move, fly, board or save
  sortie one{geometry, training(geometry)};
  auto &session{one.session};
  one.leave();
  one.expire();
  auto &taken{one.aircraft()};
  taken = {
    .position{session.pilot().position.x + 30'000, session.pilot().position.y, 720},
    .attitude{},
    .type{world::object_type::aircraft},
    .flags{geometry.definition(world::object_type::aircraft).flags},
    .timer{20'000},
    .aircraft_parking_flags{game::aircraft_parking::keep_pose},                // not to be put in its row at the airfield
  };
  const_cast<world::theatre &>(session.world()).mark_slot(one.slot, false);
  auto const place{taken.position};
  session.press(game::action::toggle_remote);
  one.wait(50, {.throttle_up{true}});
  require(!session.remote_control() && taken.position == place, "another aircraft in the slot was taken for the one left");
  one.require_pilots_own("once the slot was another's");
  // another aircraft it is, so that boarding it begins afresh
  const_cast<game::person_state &>(session.pilot()).position = maths::world_position{place};
  one.wait(3);
  require(session.player() == game::player_mode::in_aircraft && session.craft().position == place && session.craft().throttle == 20, "boarding the aircraft in the slot did not begin afresh");
}

void visit_tower(sortie &one) {
  /// Out of the aircraft, into the tower and out again, to stand where nothing is boarded
  auto &session{one.session};
  one.leave();
  auto &person{const_cast<game::person_state &>(session.pilot())};
  person.position = {30'000, 0, 720};
  one.wait(2);
  require(session.take_tower(), "the pilot did not reach the tower");
  session.resume_from_tower();
  person.position = {20'000, 0, 720};
  one.wait(2);
}
void board(sortie &one) {
  auto &session{one.session};
  const_cast<game::person_state &>(session.pilot()).position = maths::world_position{session.craft().position};
  one.wait(3);
  require(session.player() == game::player_mode::in_aircraft && one.aircraft().flags == 0, "the pilot did not board again after the tower");
}
world::theatre tower_base(geometry_bank const &geometry) {
  world::theatre result;
  result.start = maths::world_position{0, 0, 720};
  result.objects.push_back({
    .position{30'000, 0, 0},
    .attitude{},
    .type{world::object_type::tower_doorway},
    .flags{geometry.definition(world::object_type::tower_doorway).flags},
    .timer{32'000},
  });
  return result;
}

void check_tower(geometry_bank const &geometry) {
  /// A visit to the tower leaves the aircraft few flags, and boarded again none, but its slot is still taken
  sortie one{geometry, tower_base(geometry), true};
  auto &session{one.session};
  visit_tower(one);
  board(one);
  // more shots than there are slots, whose blasts and bits go round all of them
  for(unsigned int step{0}; step != 6000; ++step) {
    session.advance({.weapons{.missile{true}}});
    require(one.aircraft().type == world::object_type::aircraft && !one.aircraft().has(world::object_flag::present), "something took the slot of an aircraft being flown");
  }
  one.leave();
  one.wait(100);
  require(one.aircraft().has(world::object_flag::present), "the aircraft was not there after the tower");
  one.require_pilots_own("after the tower");
  one.expire();
  one.require_pilots_own("once the aircraft ran out of time after the tower");
}

void check_tower_again(geometry_bank const &geometry) {
  /// The player who has such an aircraft starts again, or a scripted flight, in its slot if that is the only one,
  /// and keeps it from a second player
  auto fill{[](sortie &one){
    auto &world{const_cast<world::theatre &>(one.session.world())};
    for(unsigned int slot{static_cast<unsigned int>(world.objects.size()) - game::combat::bullet_capacity - game::combat::effect_capacity}; slot != world.objects.size() - game::combat::bullet_capacity; ++slot) {
      if(slot == one.slot || world.objects[slot].flags != 0) continue;
      world.objects[slot] = {.position{0, 200'000, 0}, .attitude{}, .type{world::object_type::shard}, .flags{1}, .timer{20'000}};
      world.mark_slot(slot, false);
    }
  }};
  for(bool const scripted : {false, true}) {
    sortie alone{geometry, tower_base(geometry), true};
    visit_tower(alone);
    board(alone);
    fill(alone);
    if(scripted) {
      alone.session.begin_scripted_flight({0, 10'000, 720}, {}, 5000, 200, false, 1, false);
    } else {
      alone.session.start_in_aircraft({0, 10'000, 720}, {});
    }
    require(alone.session.craft().position.y == 10'000 && alone.aircraft().type == world::object_type::aircraft && alone.aircraft().flags != 0, "a player could not start again in their own aircraft's slot");
  }
  sortie both{geometry, tower_base(geometry), true};
  auto &session{both.session};
  visit_tower(both);
  session.add_second_player({0, 100'000, 720}, {});
  board(both);
  session.select(1);
  session.press(game::action::eject);
  session.start_in_aircraft({0, 110'000, 720}, {});
  for(unsigned int tries{0}; tries != 2 * game::combat::effect_capacity; ++tries) session.start_in_aircraft({0, 100'000, 720}, {});
  session.select(0);
  require(both.aircraft().flags == 0 && session.snapshot().objects.size() == 3, "the second player's aircraft took the slot of the first's");
}

void check_worlds_own(geometry_bank const &geometry) {
  /// An aircraft of the world's own does not run out of time, though one saved when it still could in flight has none left
  world::theatre saved;
  saved.objects.push_back({
    .position{0, 0, 720},
    .attitude{},
    .type{world::object_type::aircraft},
    .flags{std::to_underlying(world::object_flag::present)},
    .timer{0},
  });
  saved.start = {0, 0, 720};
  game::session session{geometry, world::decode_theatre(world::encode_theatre(saved))};
  auto &person{const_cast<game::person_state &>(session.pilot())};
  auto &aircraft{const_cast<world::theatre &>(session.world()).objects.front()};
  person.position = {0, 0, 720};
  for(unsigned int step{0}; step != 3; ++step) session.advance({});
  require(session.player() == game::player_mode::in_aircraft, "the pilot did not board the saved aircraft");
  aircraft.timer = 0;
  for(unsigned int step{0}; step != 10; ++step) session.advance({});
  require(aircraft.timer == 0, "flying an aircraft of the world's own changed its time");
  session.press(game::action::eject);
  for(unsigned int step{0}; step != 10; ++step) session.advance({});
  session.press(game::action::toggle_remote);
  require(session.remote_control() && aircraft.has(world::object_flag::present), "an aircraft of the world's own stopped being the player's");
}

void check_ends(geometry_bank const &geometry) {
  /// Whoever dies on foot looks on from there, with the aircraft they left or without it, and whoever dies aboard from it
  for(bool const gone : {false, true}) {
    sortie one{geometry, training(geometry)};
    auto &session{one.session};
    one.leave_high();
    if(gone) one.expire();
    auto &person{const_cast<game::person_state &>(session.pilot())};
    person.parachute = false;
    person.position.z = 60'000;
    for(unsigned int step{0}; step != 4000 && !session.finished(); ++step) session.advance({});
    require(session.player() == game::player_mode::dead && session.viewing_on_foot() && session.camera().position == session.pilot().position, "the view left a pilot who died on foot");
  }
  sortie one{geometry, training(geometry)};
  auto &session{one.session};
  session.relocate({.title{}, .position{session.world().start.x, session.world().start.y + 200'000, 100}});
  one.aircraft().timer = 1;
  one.wait(2);
  require(session.player() == game::player_mode::dead && !session.viewing_on_foot() && session.camera().position == session.craft().position, "the view left the aircraft its pilot died in");
}

void check_saved(geometry_bank const &geometry) {
  /// A sortie's end saves the aircraft flown, however long that was, or left standing, and not one that is gone
  auto aircraft{[](game::session const &session){
    auto const saved{world::decode_theatre(world::encode_theatre(session.snapshot()))};
    return std::ranges::count_if(saved.objects, [&](auto const &object){
      return object.type == world::object_type::aircraft && object.has(world::object_flag::present) && object.has(world::object_flag::player_contact) && object.timer != 0;
    });
  }};
  sortie one{geometry, training(geometry)};
  auto const others{std::ranges::count_if(one.session.snapshot().objects, [](auto const &object){return object.type == world::object_type::aircraft;}) - 1};
  require(aircraft(one.session) == others + 1, "the aircraft flown was not saved");
  one.aircraft().timer = 1;
  one.wait(10);
  require(aircraft(one.session) == others + 1, "an aircraft flown past its time was not saved");
  one.leave();
  one.wait(10);
  require(aircraft(one.session) == others + 1, "the aircraft left standing was not saved");
  one.expire();
  require(std::ranges::count_if(one.session.snapshot().objects, [](auto const &object){return object.type == world::object_type::aircraft;}) == others, "an aircraft that is gone was saved");
}

} // anonymous namespace

int main() {
  /// The pilot who leaves an aircraft keeps their own view, place and controls, whatever becomes of it
  geometry_bank const geometry{corncob::resources::engine_data_asset()};
  std::pair<char const *, void(*)(geometry_bank const &)> constexpr checks[]{
    {"left", check_left},
    {"fast forward", check_fast_forward},
    {"flown", check_flown},
    {"time left", check_time_left},
    {"remote", check_remote},
    {"destroyed", check_destroyed},
    {"keys", check_keys},
    {"stick", check_stick},
    {"glance", check_glance},
    {"slot", check_slot},
    {"tower", check_tower},
    {"tower again", check_tower_again},
    {"world's own", check_worlds_own},
    {"ends", check_ends},
    {"saved", check_saved},
  };
  bool passed{true};
  for(auto const &[name, check] : checks) {
    try {
      check(geometry);
    } catch(std::exception const &error) {
      std::cerr << name << ": " << error.what() << std::endl;
      passed = false;
    }
  }
  if(!passed) return EXIT_FAILURE;
  std::cout << "Pilots keep their own view, place and controls" << std::endl;
  return EXIT_SUCCESS;
}
