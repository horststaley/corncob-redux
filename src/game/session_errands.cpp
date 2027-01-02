#include "session.h"
#ifndef N64
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include "world/errands.h"

namespace corncob::game {

namespace {

// What a quick time adds to an errand's score, as a flight's kills are counted: nothing from ten minutes on, and more the
// less it takes. However slow, it is won.
uint16_t quick_points(uint32_t const ticks) noexcept {
  double constexpr longest{600};
  double constexpr seconds_a_point{4};
  return static_cast<uint16_t>(std::max(0.0, longest - ticks / timing::pit_frequency) / seconds_a_point);
}
size_t place_of(world::errand const which) noexcept {
  return static_cast<size_t>(std::to_underlying(which)) - 1;
}
double distance_along_ground(maths::world_position const &a, maths::world_position const &b) noexcept {
  return std::hypot(static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y);
}

} // anonymous namespace

void session::keep_errand_things() {
  /// Their places in the world's own list never change, so each can be put back where it was
  if(!theatre.errands.set) return;
  for(unsigned int i{0}; i != weapons.stored_objects(); ++i) {
    auto const &object{theatre.objects[i]};
    if(object.type == world::object_type::objective_saucer || world::errand_of(theatre, object) != world::errand::none) errands.things.push_back({i, object});
  }
}

void session::begin_errand(world::mission_start const &start) {
  /// The player is put there on foot, whatever they were doing; an aircraft they leave in the air goes back to the airfield
  if(!theatre.errands.set || other || course || recording || builder || finished() || (mode != player_mode::in_aircraft && mode != player_mode::on_foot)) return;
  if(world::errand_done(theatre, start.sends_on)) {
    notice = start.title;
    if(messages) radio = resources::radio_notice::errand_over;
    return;
  }
  map.reset();
  bring_aircraft_home();
  if(mode == player_mode::in_aircraft) leave_aircraft();
  enemies.release(selected);
  remote = false;
  person = {};
  person.position = maths::world_position{start.position};
  person.attitude.heading = start.heading;
  person_fraction = {};
  tumble_fraction = vec2<double>{0, 0};
  capture_fraction = 0;
  vision.restore();
  look_mode = looking = false;
  head_angles = {};
  weapons.rearm_person();
  weapons.carry_charge();
  // What the errand is about is as it was at the start: the presents already found are out there again.
  for(auto const &[index, object] : errands.things) {
    if(world::errand_of(theatre, object) != start.sends_on) continue;
    theatre.objects[index] = object;
    theatre.mark_slot(index, false);
  }
  errands.begun[place_of(start.sends_on)].reset();
  go_on_errand(start.sends_on);
  refresh_enemies();
  notice = start.title;
  if(messages) radio = start.sends_on == world::errand::lost_presents ? resources::radio_notice::lost_presents : resources::radio_notice::parked_saucer;
}
void session::go_on_errand(world::errand const which) {
  /// Nothing attacks on an errand, so saucers that were awake go back to sleep, however it came to begin
  send_saucers_back();
  auto &begun{errands.begun[place_of(which)]};
  if(!begun) begun = fast_ticks;
  errands.on = which;
  if(theatre.saucers == world::saucer_posts::asleep) theatre.set_saucers(world::saucer_posts::undisturbed);
}
void session::meet_errand(world::errand const which) {
  if(errands.on == world::errand::none) go_on_errand(which);
  else if(!errands.begun[place_of(which)]) errands.begun[place_of(which)] = fast_ticks;
}
void session::plan_burst() {
  if(theatre.errands.set && !other && !recording && !builder && world::blast_reaches(theatre, person.position)) meet_errand(world::errand::parked_saucer);
}
void session::leave_errand() noexcept {
  /// What has been found stays found until the flight ends, and its time runs on
  errands.on = world::errand::none;
  if(theatre.saucers == world::saucer_posts::undisturbed) theatre.set_saucers(world::saucer_posts::asleep);
}
void session::win_errand(world::errand const which, resources::radio_notice const news) {
  /// The other, if the player had begun it too, goes on
  auto const begun{errands.begun[place_of(which)].value_or(fast_ticks)};
  weapons.count_errand(quick_points(fast_ticks - begun));
  world::finish_errand(theatre, which);
  errands.won = true;
  leave_errand();
  if(auto const other{which == world::errand::lost_presents ? world::errand::parked_saucer : world::errand::lost_presents};
    errands.begun[place_of(other)] && !world::errand_done(theatre, other)) go_on_errand(other);
  notice = "Mission complete";
  if(messages) radio = news;
}
void session::send_saucers_back() {
  /// Those still flying, back to their posts and to sleep, each as badly hit as it is; and what they have sent after the player
  if(theatre.saucers != world::saucer_posts::awake) return;
  for(auto const &[index, post] : errands.things) {
    auto &saucer{theatre.objects[index]};
    if(post.type != world::object_type::objective_saucer || !saucer.has(world::object_flag::present) || saucer.has(world::object_flag::objective_complete)) continue;
    auto const health{saucer.health};
    saucer = post;
    saucer.health = health;
  }
  for(auto &object : theatre.objects) {
    if(object.type == world::object_type::kla) object.flags = 0;
  }
  theatre.set_saucers(world::saucer_posts::asleep);
}
void session::bring_aircraft_home() {
  /// One that stands, or lies crashed, stays where it is. One that moves is parked past the others at the airfield, with no
  /// landing, loss or damage to its name
  if(!controlled_aircraft || airframe_destroyed || landing.crash_landing) return;
  aircraft.throttle = 20;
  angular.autopilot.engaged = false;
  if(aircraft.on_ground && aircraft.velocity == maths::fixed_vector{0, 0, 0}) return;
  int64_t constexpr parking_spacing{7200};
  auto const *const own{&theatre.objects[*controlled_aircraft]};
  auto parked{[own](world::placed_object const &object){
    return object.type == world::object_type::aircraft && object.has(world::object_flag::present) && &object != own;
  }};
  // The airfield lines the others up from its first place on whenever the player comes back to it.
  maths::world_position place{theatre.start};
  place.x = maths::dword(place.x - std::ranges::count_if(theatre.objects, parked) * parking_spacing);
  place.z = flight::landing_state::aircraft_height;
  while(std::ranges::any_of(theatre.objects, [&](world::placed_object const &object){
    return parked(object) && distance_along_ground(object.position, place) < parking_spacing / 2;
  })) place.x = maths::dword(place.x - parking_spacing);
  continuous = {};
  flight::restore_attack_reading(aircraft);
  aircraft.position = place;
  aircraft.attitude = parking.base_attitude;
  aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
  aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
  aircraft.velocity = aircraft.body_velocity = aircraft.scaled_body_velocity = maths::fixed_vector{0, 0, 0};
  aircraft.rocket = aircraft.flaps = false;
  aircraft.on_ground = true;
  rocket_requested = false;
  landing = {};
  left_ground = false;
  low_altitude = false;
  retain_aircraft();
}

void session::advance_errands() {
  /// Once everything has moved. What there is to do is done on foot, whether or not the briefing's start was taken
  if(!theatre.errands.set || other || recording || builder) return;
  if(mode != player_mode::on_foot) {
    if(errands.on != world::errand::none) leave_errand();
    weapons.take_charge_blast();
    return;
  }
  using enum world::errand;
  if(!remote && world::take_present(theatre, person.position)) {
    bool const first{!errands.begun[place_of(lost_presents)]};
    meet_errand(lost_presents);
    notice = "You have a present";
    if(first && messages && errands.on == lost_presents) radio = resources::radio_notice::lost_presents;
  }
  if(!remote && !world::errand_done(theatre, lost_presents) && world::presents_left(theatre) == 0 && world::at_tree(theatre, person.position)) {
    meet_errand(lost_presents);
    win_errand(lost_presents, resources::radio_notice::presents_home);
  }
  // One that waits by the saucer since before an aircraft was boarded takes the player back to that errand.
  if(auto const planted{weapons.planted_charge()}; planted && world::blast_reaches(theatre, *planted)) meet_errand(parked_saucer);
  if(auto const blast{weapons.take_charge_blast()}; blast && world::blast_reaches(theatre, *blast)) {
    meet_errand(parked_saucer);
    weapons.burst(*world::parked_saucer(theatre));
    win_errand(parked_saucer, resources::radio_notice::saucer_burst);
  }
  // On this errand there is always another charge, once the last has gone off or its time has run out.
  if(errands.on == parked_saucer && !weapons.supply().charge_available && !weapons.charge_out()) weapons.carry_charge();
}

std::optional<graphics::walking_guide> session::errand_guide(maths::angle const heading) const {
  /// What to do next, and the way there. A step is three quarters of a metre, as the mall is measured
  double constexpr step_length{1'200};
  double constexpr clear{25'000};
  if(errands.on == world::errand::none || finished()) return std::nullopt;
  auto towards{[&](std::string words, maths::world_position const &place){
    double const bearing{std::atan2(static_cast<double>(place.y) - person.position.y, static_cast<double>(place.x) - person.position.x)
      - heading * std::numbers::pi / 32768.0};
    return graphics::walking_guide{
      .words{std::move(words)},
      .towards{{.bearing{bearing}, .steps{static_cast<unsigned int>(std::lround(distance_along_ground(person.position, place) / step_length))}}},
    };
  }};
  if(errands.on == world::errand::lost_presents) {
    if(auto const nearest{world::nearest_present(theatre, person.position)}) {
      return towards("PRESENTS LEFT: " + std::to_string(world::presents_left(theatre)), theatre.objects[*nearest].position);
    }
    return towards("TAKE THEM TO THE TREE", {theatre.errands.tree.x, theatre.errands.tree.y, 0});
  }
  if(auto const planted{weapons.planted_charge()}) {
    if(!world::blast_reaches(theatre, *planted)) return graphics::walking_guide{.words{"TOO FAR OFF: SET IT OFF"}, .towards{}};
    return graphics::walking_guide{.words{distance_along_ground(person.position, *planted) < clear ? "GET CLEAR" : "SET IT OFF"}, .towards{}};
  }
  auto const saucer{world::parked_saucer(theatre)};
  if(!saucer) return std::nullopt;
  auto const &place{theatre.objects[*saucer].position};
  if(world::blast_reaches(theatre, person.position)) return graphics::walking_guide{.words{"PLANT YOUR CHARGE"}, .towards{}};
  return towards("FIND THE SAUCER", place);
}

} // namespace corncob::game

#endif // N64
