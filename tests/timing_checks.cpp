#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include "flight/continuous.h"
#include "game/session.h"
#include "game/timing.h"
#include "resources/assets.h"
#include "world/motion.h"
#include "world/training.h"

namespace {
void require(bool value, char const *message) {
  if(!value) throw std::runtime_error{message};
}
namespace flight = corncob::flight;
namespace game = corncob::game;
namespace maths = corncob::maths;
namespace resources = corncob::resources;
namespace world = corncob::world;
using cadence = std::array<double, 4>;
std::array<cadence, 5> const cadences{{
  {1.0 / 30, 1.0 / 30, 1.0 / 30, 1.0 / 30}, {1.0 / 60, 1.0 / 60, 1.0 / 60, 1.0 / 60},
  {1.0 / 144, 1.0 / 144, 1.0 / 144, 1.0 / 144}, {0.005, 0.027, 0.011, 0.042}, {0.001, 0.001, 0.001, 0.001}
}};
template<class Function> void run(double seconds, cadence const &frames, Function update) {
  unsigned int index{0};
  double now{0};
  while(seconds - now > 1e-10) {
    double const dt{std::min(frames[index % frames.size()], seconds - now)};
    now += dt;
    update(dt, now, index++);
  }
}
void clock_checks() {
  for(auto const &frames : cadences) {
    game::timing::frame_clock clock;
    require(clock.advance(100) == 0, "first callback advanced time before establishing a timestamp");
    double total{0};
    run(3, frames, [&](double, double now, unsigned int){total += clock.advance(100 + now);});
    require(std::abs(total - 3) < 1e-9, "irregular host scheduling changed elapsed game time");
    require(clock.advance(500, false) == 0 && clock.advance(1000) == 0, "resuming a suspended callback caught up hidden-tab time");
    require(std::abs(clock.advance(1001) - 0.1) < 1e-10, "a long foreground stall exceeded the catch-up bound");
    clock.reset();
    clock.advance(0);
    require(std::abs(clock.advance(0.05, true, true) - 0.5) < 1e-10, "T did not scale elapsed time before subdivision");
  }
}
void pedestrian_checks(resources::geometry_bank &geometry) {
  for(auto const &frames : cadences) {
    world::theatre ground;
    ground.start = {0, 3000, 720};
    game::session walk{geometry, ground};
    run(4, frames, [&](double dt, double, unsigned int i){
      walk.advance_time({
        .walk_forward{true},
        .look_yaw{static_cast<int16_t>(i == 0 ? 8000 : 0)}
      }, dt);
    });
    auto const distance{static_cast<int32_t>(4 * 99 / game::timing::seconds_per_step)};
    require(std::abs(walk.pilot().position.x - distance) <= 1 && walk.pilot().position.y == 0, "walking speed changed with frame rate or lost fractional movement");
    require(walk.timer() == 4660 && walk.frame_number() == 116, "game clocks followed rendered frames instead of elapsed time");
    game::session jump{geometry, ground};
    run(1, frames, [&](double dt, double, unsigned int){jump.advance_time({.jump{true}}, dt);});
    require(std::abs(jump.pilot().position.z - 5802) <= 2 && std::abs(jump.pilot().velocity.z - 1699) <= 1, "jump trajectory changed with frame rate");
    game::session mouse{geometry, ground};
    mouse.advance_time({.look_yaw{1200}}, 0.1);
    require(mouse.pilot().attitude.heading == static_cast<maths::angle>(-8000 + 1200), "bounded substeps applied one mouse delta repeatedly");
    game::session browser{geometry, ground};
    browser.update_frame(0, {});
    auto const initial_browser{maths::world_position{browser.pilot().position}};
    browser.update_frame(1.0 / 144, {.walk_forward{true}});
    require(browser.pilot().position != initial_browser && browser.frame_number() == 0, "a display callback waited for a legacy tick before simulating movement");
    auto const before{maths::world_position{browser.pilot().position}};
    browser.suspend_clock();
    browser.update_frame(10000, {.walk_forward{true}});
    require(browser.pilot().position == before, "returning from a menu or hidden tab moved the pilot");
    browser.press(game::action::pause);
    browser.press(game::action::pause);
    browser.update_frame(20000, {.walk_forward{true}});
    require(browser.pilot().position == before, "pausing without host callbacks caught up the paused interval");
    game::session fast{geometry, ground};
    fast.update_frame(0, {});
    run(1, frames, [&](double, double now, unsigned int){fast.update_frame(now, {.walk_forward{true}}, true);});
    require(fast.timer() == 11652 && fast.frame_number() == 291, "fast-forward changed timer/animation rates across callback cadences");
  }
}
void flight_checks(resources::geometry_bank &geometry) {
  for(bool beginner : {false, true}) {
    std::optional<flight::aircraft_state> baseline;
    for(unsigned int n{0}; n < 4; ++n) {
      world::theatre theatre;
      theatre.training = true;
      game::session sortie{geometry, theatre};
      sortie.relocate({
        .title{"Timing check"},
        .position{0, 0, 200000},
        .heading{0}
      });
      sortie.set_invincible(true);
      sortie.set_beginner_flight(beginner);
      run(5, cadences[n], [&](double dt, double, unsigned int){
        sortie.advance_time({
          .stick{
            .roll{64},
            .pitch{-64}
          },
          .throttle_up{true},
          .weapons{.gun{true}}
        }, dt);
      });
      require(sortie.player() == game::player_mode::in_aircraft, "elapsed flight unexpectedly killed or ejected the pilot");
      require(sortie.sounds().gunshots == 39, "weapon cadence followed rendered frames");
      if(!baseline) baseline = sortie.craft();
      for(unsigned int axis{0}; axis < 3; ++axis) {
        require(std::abs(sortie.craft().position[axis] - baseline->position[axis]) < 250, "flight trajectory depended materially on callback frequency");
        require(std::abs(sortie.craft().velocity[axis] - baseline->velocity[axis]) < 30, "flight velocity depended materially on callback frequency");
      }
      require(std::abs(maths::word(sortie.craft().attitude.heading - baseline->attitude.heading)) < 100
        && std::abs(maths::word(sortie.craft().attitude.pitch - baseline->attitude.pitch)) < 100
        && std::abs(maths::word(sortie.craft().attitude.roll - baseline->attitude.roll)) < 100, "flight rotation depended materially on callback frequency");
    }
  }
}
enum class pitch_input {none, autopilot, taps, held};
struct pitch_response {
  unsigned int protected_frames{0};
  int rate{0};                                                                 // the largest change of pitch rate in a frame
  int attitude{0};                                                             // the largest change of pitch in a frame
};
pitch_response fly_level(resources::geometry_bank &geometry, cadence const &frames, pitch_input const input) {
  world::theatre theatre;
  theatre.training = true;
  game::session sortie{geometry, theatre};
  sortie.relocate({
    .title{"Stall forecast"},
    .position{0, 0, 50000},
    .heading{0}
  });
  sortie.set_invincible(true);
  sortie.set_beginner_flight(true);
  if(input == pitch_input::autopilot) sortie.press(game::action::toggle_autopilot);
  pitch_response response;
  run(12, frames, [&](double dt, double now, unsigned int){
    // Nose-down taps of a tenth of a second, or the stick held down for a second.
    bool const down{input == pitch_input::taps ? std::fmod(now, 0.75) < 0.1 : input == pitch_input::held && now < 1};
    int const rate{sortie.flight_response().pitch >> 16};
    auto const pitch{sortie.craft().attitude.pitch};
    sortie.advance_time({.stick{.pitch{static_cast<int16_t>(down ? -512 : 0)}}}, dt);
    if(sortie.flight_response().stall_protection) ++response.protected_frames;
    response.rate = std::max(response.rate, std::abs((sortie.flight_response().pitch >> 16) - rate));
    response.attitude = std::max(response.attitude, std::abs(static_cast<int>(maths::word(sortie.craft().attitude.pitch - pitch))));
  });
  require(sortie.player() == game::player_mode::in_aircraft, "the stall forecast's flight ended early");
  if(input == pitch_input::autopilot) require(sortie.autopilot_engaged(), "the stall forecast's autopilot disengaged");
  return response;
}
void stall_forecast_checks(resources::geometry_bank &geometry) {
  /// Level flight never forecasts a stall, and taps pitch no faster than holding the stick, at any frame time
  // Frames just over 1/60 s or 1/30 s leave a short remainder step, whose rounding once scaled up into a false forecast.
  std::array<cadence, 6> const frame_times{{
    {1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004}, {0.01668, 0.01661, 0.01675, 0.00005},
    {0.0343, 0.0343, 0.0343, 0.0343}, {0.025, 0.025, 0.025, 0.025}, {0.1, 0.1, 0.1, 0.1}, {0.001, 0.001, 0.001, 0.001}
  }};
  for(auto const &frames : frame_times) {
    auto const held{fly_level(geometry, frames, pitch_input::held)};
    for(auto const input : {pitch_input::none, pitch_input::autopilot, pitch_input::taps}) {
      auto const response{fly_level(geometry, frames, input)};
      require(response.protected_frames == 0, "level flight forecast a stall");
      // The autopilot's own height capture turns the nose up to twice as fast as the stick does, at every frame time.
      // Half as much again leaves room for platforms' rounding; the false forecast moved it twenty to a hundred times as far.
      int const allowance{input == pitch_input::autopilot ? 2 : 1};
      require(response.rate <= held.rate * allowance * 3 / 2 + 1 && response.attitude <= held.attitude * allowance * 3 / 2 + 1,
              "a frame's pitch changed faster than holding the stick");
    }
  }
}
struct stall_edge_response {
  unsigned int switches{0};                                                    // times the stall protection switched on
  int rate{0};                                                                 // the largest change of pitch rate in a frame
};
stall_edge_response fly_stall_edge(resources::geometry_bank &geometry, std::optional<cadence> const &frames) {
  /// Fly short pulls to the stall edge, at a cadence or the reference step, counting every step
  stall_edge_response response;
  for(bool const beginner : {false, true}) {
    for(int32_t const altitude : {40000, 50000, 60000}) {
      for(int const throttle_down : {0, 3, 5, 9}) {
        for(int const pull : {96, 160, 256, 384, 512}) {
          for(bool const release : {false, true}) {
            world::theatre theatre;
            theatre.training = true;
            game::session sortie{geometry, theatre};
            sortie.relocate({
              .title{"Stall edge"},
              .position{0, 0, altitude},
              .heading{0}
            });
            sortie.set_invincible(true);
            sortie.set_beginner_flight(beginner);
            for(int i{0}; i < throttle_down; ++i) sortie.press(game::action::throttle_down);
            bool protecting{false};
            auto step{[&](double const now, double const seconds) {
              // The stick held back, or let go halfway, with or without the beginner's pitch-to-level feedback.
              game::input_state const input{.stick{.pitch{static_cast<int16_t>(release && now >= 3 ? 0 : pull)}}};
              if(seconds == 0) {
                sortie.advance(input);
              } else {
                sortie.advance_time(input, seconds);
              }
              if(sortie.flight_response().stall_protection && !protecting) ++response.switches;
              protecting = sortie.flight_response().stall_protection;
            }};
            auto frame{[&](auto const &advance) {
              int const rate{sortie.flight_response().pitch >> 16};
              advance();
              response.rate = std::max(response.rate, std::abs((sortie.flight_response().pitch >> 16) - rate));
            }};
            if(!frames) {
              for(double now{0}; now < 6; now += game::timing::seconds_per_step) frame([&]{step(now, 0);});
              continue;
            }
            // Each frame is split as the session splits it, so a switch within a frame is counted too.
            run(6, *frames, [&](double dt, double now, unsigned int){
              frame([&]{
                for(double left{dt}; left > 1e-12; left -= game::timing::maximum_step) step(now - dt, std::min(left, game::timing::maximum_step));
              });
            });
          }
        }
      }
    }
  }
  return response;
}
// The stall edge's frame times, each flown in its own ctest entry: frames just over 1/60 s add a remainder step each, and
// every step once took the decision afresh.
struct stall_edge_frame_time {
  std::string_view name;
  cadence frames;
};
std::array<stall_edge_frame_time, 3> const stall_edge_frame_times{{
  {"60fps", {1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004}},
  {"jittered", {0.0169, 0.0164, 0.01672, 0.01661}},
  {"144fps", {1.0 / 144, 1.0 / 144, 1.0 / 144, 1.0 / 144}}
}};
void stall_edge_checks(resources::geometry_bank &geometry, cadence const &frames) {
  /// At the stall edge the protection switches on no more often than the original's, and moves the nose no faster
  auto const original{fly_stall_edge(geometry, std::nullopt)};
  require(original.switches > 100, "the stall edge flights no longer reach the stall protection");
  auto const response{fly_stall_edge(geometry, frames)};
  // A quarter more leaves room for platforms' rounding; deciding on every step switched it on 1.8 to 2.5 times as often.
  require(response.switches <= original.switches * 5 / 4, "the stall protection switched on more often than the original's");
  // A frame is shorter than the original's step, so its pitch rate changes no more; scaling a held target slammed the nose.
  require(response.rate <= original.rate, "the stall protection moved the nose faster than the original's");
}
struct ground_roll {
  double to_1000{-1};                                                          // seconds from a standstill at full throttle
  double to_3000{-1};
  double height{0};                                                            // mean and spread of the height rolling above 32 units
  double bounce{0};
  double stop{-1};                                                             // idle from 2500 units: seconds and distance to below 32, or a stop
  double distance{0};
};
ground_roll fly_ground_roll(resources::geometry_bank &geometry, std::optional<cadence> const &frames, bool const brakes) {
  /// Roll from a standstill at full throttle, then at idle from 2500 units of forward airspeed, at a cadence or the reference step
  ground_roll roll;
  auto advance{[&](game::session &sortie, double const seconds, game::input_state const &input, auto const &each) {
    double now{0};
    if(!frames) {
      for(; now < seconds; now += game::timing::seconds_per_step) {
        sortie.advance(input);
        each(now + game::timing::seconds_per_step, game::timing::seconds_per_step);
      }
      return;
    }
    run(seconds, *frames, [&](double dt, double at, unsigned int){
      sortie.advance_time(input, dt);
      each(at, dt);
    });
  }};
  auto start{[&]{
    return world::generate_training(geometry, {
      .kla{0},
      .vehicles{0},
      .aaa{0}
    });
  }};
  game::session takeoff{geometry, start()};
  takeoff.set_invincible(true);
  for(int i{0}; i < 9; ++i) takeoff.press(game::action::throttle_up);
  double time{0};
  double sum{0};
  double squares{0};
  advance(takeoff, 9, {}, [&](double const now, double const dt) {
    auto const &aircraft{takeoff.craft()};
    if(roll.to_1000 < 0 && aircraft.body_velocity.x >= 1000) roll.to_1000 = now;
    if(roll.to_3000 < 0 && aircraft.body_velocity.x >= 3000) roll.to_3000 = now;
    if(!aircraft.on_ground || aircraft.body_velocity.x < flight::ground_attack_airspeed) return;
    time += dt;
    sum += aircraft.position.z * dt;
    squares += static_cast<double>(aircraft.position.z) * aircraft.position.z * dt;
  });
  require(time > 0, "the ground roll never rolled");
  roll.height = sum / time;
  roll.bounce = std::sqrt(std::max(0.0, squares / time - roll.height * roll.height));
  game::session rollout{geometry, start()};
  rollout.set_invincible(true);
  for(int i{0}; i < 9; ++i) rollout.press(game::action::throttle_up);
  advance(rollout, 6, {}, [](double, double){});
  require(rollout.craft().on_ground && rollout.craft().body_velocity.x >= 2500, "the rollout's run-up did not reach its speed");
  // From the same speed as the original's run-up reached, so that both roll out alike.
  for(int i{0}; i < 9; ++i) rollout.press(game::action::throttle_down);
  int32_t const from{rollout.craft().position.x};
  double const speed{static_cast<double>(rollout.craft().body_velocity.x)};
  advance(rollout, 15, {.stick{.brakes{brakes}}}, [&](double const now, double){
    auto const &aircraft{rollout.craft()};
    // A stopped aircraft keeps the forward airspeed of its last pass.
    bool const stopped{aircraft.velocity.x == 0 && aircraft.velocity.y == 0};
    if(roll.stop >= 0 || (aircraft.body_velocity.x >= flight::ground_attack_airspeed && !stopped)) return;
    roll.stop = now;
    roll.distance = std::abs(aircraft.position.x - from) * 2500 / speed;
  });
  require(roll.stop >= 0, "the rollout never slowed to a crawl");
  return roll;
}
void ground_roll_checks(resources::geometry_bank &geometry) {
  /// On the ground the original's own arithmetic sets the pace of the roll and the bounce of the suspension, at any frame time
  for(auto const variant : {flight::aircraft_variant::standard, flight::aircraft_variant::experimental}) {
    // A whole reference interval rolls each aircraft as far as the original's pass, its rounding down included.
    for(int16_t const speed : {int16_t{-4001}, int16_t{-7}, int16_t{3}, int16_t{2999}, int16_t{32000}}) {
      flight::aircraft_state native;
      native.variant = variant;
      native.on_ground = true;
      native.position = {1000, -2000, 700};
      native.velocity = {speed, static_cast<int16_t>(-speed / 3), static_cast<int16_t>(speed % 17)};
      native.acceleration = {static_cast<int16_t>(speed % 9), -5, 3};
      auto elapsed{native};
      flight::continuous_state state;
      state.rolled = true;
      for(unsigned int axis{0}; axis < 3; ++axis) state.acceleration[axis] = native.acceleration[axis];
      flight::advance_position(native, {});
      flight::position_elapsed(elapsed, state, game::timing::seconds_per_step);
      require(elapsed.position == native.position, "rolling, a reference interval moved the aircraft otherwise than the original's pass");
    }
  }
  for(double const seconds : {1.0 / 60, 1.0 / 144, 0.001}) {
    // The wheels take any sideslip in the step it appears, as the original's pass does, whichever way the aircraft points.
    for(maths::angles const attitude : {maths::angles{}, maths::angles{.heading{8192}, .pitch{std::bit_cast<maths::angle>(int16_t{-1347})}, .roll{3000}},
                                        maths::angles{.heading{std::bit_cast<maths::angle>(int16_t{-8192})}, .pitch{0}, .roll{0}}}) {
      for(int16_t const slip : {int16_t{100}, int16_t{-2500}}) {
        flight::aircraft_state aircraft;
        aircraft.on_ground = true;
        aircraft.attitude = attitude;
        aircraft.world_to_body = maths::make_rotation(aircraft.attitude);
        aircraft.body_to_world = maths::make_inverse_rotation(aircraft.attitude);
        aircraft.body_velocity = {3000, slip, 0};
        aircraft.velocity = maths::transform(aircraft.body_to_world, aircraft.body_velocity);
        auto const start{aircraft};
        flight::continuous_state state;
        flight::forces_elapsed(aircraft, state, {}, seconds);
        // What is left is the fixed-point rotation's own error: the original's pass leaves up to 3 units here too.
        require(aircraft.body_velocity.y == 0 && std::abs(maths::transform(aircraft.world_to_body, aircraft.velocity).y) <= 4,
                "rolling, the wheels let the aircraft slip sideways");
        if(seconds != 1.0 / 60) continue;
        // A whole reference interval takes the original's pass exactly, its slip included.
        auto whole{start};
        auto native{start};
        flight::continuous_state reference;
        flight::forces_elapsed(whole, reference, {}, game::timing::seconds_per_step);
        flight::advance_forces(native, {}, {});
        require(whole.velocity == native.velocity && whole.body_velocity == native.body_velocity
                && whole.scaled_body_velocity == native.scaled_body_velocity,
                "rolling, a reference interval slipped otherwise than the original's pass");
      }
    }
  }
  {
    // The controls read the airflow the original's force pass sampled, so a whole interval's next turn is the original's.
    flight::aircraft_state native;
    native.on_ground = true;
    native.throttle = 200;
    native.world_to_body = maths::make_rotation(native.attitude);
    native.body_to_world = maths::make_inverse_rotation(native.attitude);
    native.velocity = {845, 0, 0};
    native.body_velocity = maths::transform(native.world_to_body, native.velocity);
    auto elapsed{native};
    flight::angular_response native_response;
    auto elapsed_response{native_response};
    flight::continuous_state state;
    flight::control_input const input{.roll{300}, .pitch{500}, .rudder{100}};
    flight::advance_forces(native, {}, {});
    flight::forces_elapsed(elapsed, state, {}, game::timing::seconds_per_step);
    flight::advance_controls(native, native_response, input, {}, {}, nullptr);
    flight::controls_elapsed(elapsed, elapsed_response, state, input, {}, game::timing::seconds_per_step, nullptr);
    require(elapsed.scaled_body_velocity == native.scaled_body_velocity && elapsed.attitude.heading == native.attitude.heading
            && elapsed.attitude.pitch == native.attitude.pitch && elapsed.attitude.roll == native.attitude.roll,
            "rolling, the controls read another airflow than the original's force pass sampled");
  }
  auto const original{fly_ground_roll(geometry, std::nullopt, false)};
  auto const braked_original{fly_ground_roll(geometry, std::nullopt, true)};
  std::array<cadence, 5> const frame_times{{
    {1.0 / 30 + 0.00004, 1.0 / 30 + 0.00004, 1.0 / 30 + 0.00004, 1.0 / 30 + 0.00004},
    {1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004, 1.0 / 60 + 0.00004}, {0.0169, 0.0164, 0.01672, 0.01661},
    {1.0 / 144, 1.0 / 144, 1.0 / 144, 1.0 / 144}, {0.001, 0.001, 0.001, 0.001}
  }};
  for(auto const &frames : frame_times) {
    auto const roll{fly_ground_roll(geometry, frames, false)};
    auto const braked{fly_ground_roll(geometry, frames, true)};
    // Without the original's rounding, the roll reached 1000 and 3000 units an eighth sooner and rode 20 units higher on a
    // suspension bouncing half as much again; it rolled out two fifths farther at idle and three tenths farther braking.
    require(std::abs(roll.to_1000 - original.to_1000) <= original.to_1000 / 20 && std::abs(roll.to_3000 - original.to_3000) <= original.to_3000 / 20,
            "the ground roll gathered speed at another pace than the original's");
    require(std::abs(roll.height - original.height) <= 4 && std::abs(roll.bounce - original.bounce) <= original.bounce / 5,
            "the suspension rode at another height or bounced harder than the original's");
    require(std::abs(roll.distance - original.distance) <= original.distance / 10 && std::abs(braked.distance - braked_original.distance) <= braked_original.distance / 10,
            "the rollout ran farther or shorter than the original's");
    require(std::abs(roll.stop - original.stop) <= original.stop / 10 && std::abs(braked.stop - braked_original.stop) <= braked_original.stop / 10,
            "the rollout took longer or shorter than the original's");
  }
}
void interaction_and_animation_checks(resources::geometry_bank &geometry) {
  for(unsigned int n{0}; n < 3; ++n) {
    auto theatre{world::generate_training(geometry, {
      .kla{0},
      .vehicles{0},
      .aaa{0}
    })};
    game::session takeoff{geometry, std::move(theatre)};
    takeoff.set_invincible(true);
    run(20, cadences[n], [&](double dt, double now, unsigned int){
      int const pitch{now > 8.5 ? std::clamp((maths::word(takeoff.craft().attitude.pitch) + 2500) / 8, -256, 256) : 0};
      takeoff.advance_time({
        .stick{.pitch{static_cast<int16_t>(pitch)}},
        .throttle_up{now < 0.5}
      }, dt);
    });
    require(takeoff.player() == game::player_mode::in_aircraft && takeoff.craft().position.z > 5000, "elapsed-time takeoff did not produce sustained flight");
    world::theatre ground;
    ground.training = true;
    ground.start.z = 720;
    game::session reentry{geometry, ground};
    reentry.press(game::action::eject);
    run(2, cadences[n], [&](double dt, double, unsigned int){reentry.advance_time({.walk_backward{true}}, dt);});
    require(reentry.player() == game::player_mode::on_foot, "walking away from the aircraft immediately re-entered it");
    run(3, cadences[n], [&](double dt, double, unsigned int){reentry.advance_time({.walk_forward{true}}, dt);});
    require(reentry.player() == game::player_mode::in_aircraft, "elapsed-time walking failed to re-enter an aircraft");
  }
  for(auto const &frames : cadences) {
    world::theatre theatre;
    theatre.objects.push_back({
      .position{0, 0, 200000},
      .attitude{},
      .type{world::object_type::saucer},
      .flags{0x19},
      .timer{32000},
      .health{50}
    });
    game::combat weapons{geometry, theatre};
    game::actors actors{geometry, theatre, weapons};
    maths::world_position const target{0, 0, 720};
    maths::fixed_vector const velocity{0, 0, 0};
    run(1, frames, [&](double dt, double, unsigned int){
      actors.advance({target, target, velocity, false, 0}, {
      .seconds{dt},
      .clock_tick{false}
    });
    });
    auto const expected{static_cast<maths::angle>(static_cast<int>(4000 / game::timing::seconds_per_step))};
    require(std::abs(maths::word(theatre.objects[0].attitude.heading - expected)) <= 1 && theatre.objects[0].timer == 32000, "saucer rotation waited for AI ticks or changed with callback cadence");
    std::vector<uint8_t> recording(37 * 3);
    auto put{[&](unsigned int offset, uint32_t value){
      for(unsigned int b{0}; b < 4; ++b) recording[offset + b] = static_cast<uint8_t>(value >> (b * 8));
    }};
    recording[0] = recording[37] = 11;
    recording[74] = 255;
    put(1, 10000);
    put(9, 200000);
    put(38, 10200);
    put(46, 200000);
    game::session demo{geometry, {}};
    demo.begin_recording(recording);
    require(demo.craft().position.x == 10000, "recorded demonstration did not establish its initial pose");
    run(0.25, frames, [&](double dt, double, unsigned int){demo.advance_time({.weapons{.gun{true}}}, dt);});
    require(demo.finished() && demo.sounds().gunshots == 0, "recorded playback duration or input isolation changed with callback cadence");
  }
}

void assistance_checks(resources::geometry_bank &geometry) {
  std::optional<flight::aircraft_state> baseline;
  std::optional<maths::world_position> capture_baseline;
  for(unsigned int n{0}; n < 4; ++n) {
    world::theatre theatre;
    theatre.training = true;
    game::session sortie{geometry, theatre};
    sortie.relocate({
      .title{"Autopilot timing"},
      .position{0, 0, 200000},
      .heading{0}
    });
    sortie.set_invincible(true);
    sortie.press(game::action::toggle_autopilot);
    run(10, cadences[n], [&](double dt, double, unsigned int){sortie.advance_time({}, dt);});
    require(sortie.autopilot_engaged(), "elapsed flight unexpectedly disengaged autopilot");
    if(!baseline) baseline = sortie.craft();
    for(unsigned int axis{0}; axis < 3; ++axis) {
      require(std::abs(sortie.craft().position[axis] - baseline->position[axis]) < 500, "autopilot trajectory depended materially on callback frequency");
    }
    world::theatre ground;
    ground.start = {0, 3000, 720};
    ground.objects.push_back({
      .position{6000, 0, 0},
      .attitude{},
      .type{world::object_type::ground_vehicle},
      .flags{0x15},
      .timer{32000}
    });
    game::session capture{geometry, ground};
    run(2, cadences[n], [&](double dt, double, unsigned int){capture.advance_time({}, dt);});
    require(capture.player() == game::player_mode::on_foot, "capture timing fixture finished before measuring its approach");
    auto const distance{(vec3<double>{capture.pilot().position} - vec3<double>{0, 0, 720}).length()};
    require(distance > 1700 && distance < 1900, "capture approach no longer uses its intended walking rate");
    if(!capture_baseline) capture_baseline = capture.pilot().position;
    for(unsigned int axis{0}; axis < 3; ++axis) {
      require(std::abs(capture.pilot().position[axis] - (*capture_baseline)[axis]) < 50, "capture approach speed depended on callback frequency");
    }
  }
}

void damage_impulse_checks() {
  std::optional<vec3<double>> baseline;
  for(double dt : {1.0 / 60, 1.0 / 144, 0.001}) {
    flight::aircraft_state a;
    a.velocity = {5000, 0, 0};
    a.body_velocity = {5000, 0, 0};
    a.scaled_body_velocity = {300, 0, 0};
    auto b{a};
    flight::angular_response clean;
    flight::angular_response damaged;
    clean.stability_damage = damaged.stability_damage = 120;
    flight::continuous_state plain;
    flight::continuous_state jitter;
    maths::random_source random;
    flight::controls_elapsed(a, clean, plain, {}, {}, dt, nullptr);
    flight::controls_elapsed(b, damaged, jitter, {}, {}, dt, &random);
    double const ratio{dt / game::timing::seconds_per_step};
    vec3<double> impulse{(damaged.roll + jitter.response.x - clean.roll - plain.response.x) / maths::decay(0.8125, ratio),
                         (damaged.pitch + jitter.response.y - clean.pitch - plain.response.y) / maths::decay(0.9, ratio),
                         (damaged.yaw + jitter.response.z - clean.yaw - plain.response.z) / maths::decay(0.9, ratio)};
    if(!baseline) baseline = impulse;
    for(unsigned int axis{0}; axis < 3; ++axis) require(std::abs(impulse[axis] - (*baseline)[axis]) < 2, "damage jitter weakened at higher simulation frequencies");
  }
  // Rolling, a whole reference interval turns as the original's pass does, its damage noise included.
  unsigned int shaken{0};
  for(uint32_t seed{1}; seed != 65; ++seed) {
    flight::aircraft_state native;
    native.on_ground = true;
    native.attitude.pitch = std::bit_cast<maths::angle>(int16_t{-1347});
    native.body_velocity = {3000, 0, 0};
    native.scaled_body_velocity = {187, 0, 0};
    native.world_to_body = maths::make_rotation(native.attitude);
    native.body_to_world = maths::make_inverse_rotation(native.attitude);
    native.velocity = maths::transform(native.body_to_world, native.body_velocity);
    auto elapsed{native};
    flight::angular_response native_response;
    native_response.stability_damage = 120;
    native_response.pitch = native_response.yaw = native_response.roll = 1 << 16;
    auto elapsed_response{native_response};
    maths::random_source native_random{seed};
    maths::random_source elapsed_random{seed};
    flight::continuous_state state;
    flight::advance_controls(native, native_response, {}, {}, {}, &native_random);
    flight::controls_elapsed(elapsed, elapsed_response, state, {}, {}, game::timing::seconds_per_step, &elapsed_random);
    require(elapsed.attitude.heading == native.attitude.heading && elapsed.attitude.pitch == native.attitude.pitch
      && elapsed.attitude.roll == native.attitude.roll, "rolling, damage noise turned the aircraft otherwise than the original's pass");
    if(native.attitude.heading != 0 || native.attitude.roll != 0) ++shaken;
  }
  require(shaken != 0, "rolling, damage noise never turned the aircraft");
}

void contact_checks(resources::geometry_bank &geometry) {
  for(auto const &frames : cadences) {
    world::theatre theatre;
    theatre.objects.push_back({
      .position{0, 0, 10000},
      .attitude{},
      .type{world::object_type::aircraft},
      .flags{9}
    });
    theatre.objects.push_back({
      .position{0, 0, 10000},
      .attitude{},
      .type{world::object_type::explosion},
      .flags{1}
    });
    game::combat weapons{geometry, theatre};
    theatre.objects[0].health = 100;
    theatre.objects[0].collision_group = 1;
    theatre.objects[1].collision_group = 2;
    theatre.objects[0].collision_extents = theatre.objects[1].collision_extents = maths::fixed_vector{1000, 1000, 1000};
    maths::world_position const observer{1000000, 1000000, 720};
    double phase{0};
    run(1, frames, [&](double dt, double, unsigned int){
      while(dt > 1e-12) {
        double const duration{std::min(dt, game::timing::maximum_step)};
        phase += duration;
        bool const tick{phase + 1e-12 >= game::timing::seconds_per_step};
        if(tick) phase -= game::timing::seconds_per_step;
        weapons.advance(observer, {
          .seconds{duration},
          .clock_tick{tick}
        });
        dt -= duration;
      }
    });
    require(theatre.objects[0].health == 70, "persistent collision damage increased with callback frequency");
    theatre.objects[1].position.x = 20000;
    weapons.advance(observer, {
      .seconds{0.001},
      .clock_tick{false}
    });
    theatre.objects[1].position.x = 0;
    weapons.advance(observer, {
      .seconds{0.001},
      .clock_tick{false}
    });
    require(theatre.objects[0].health == 69, "a new contact waited for the next legacy damage tick");
  }
}

void production_and_motion_checks(resources::geometry_bank &geometry) {
  std::optional<world::placed_object> baseline;
  for(auto const &frames : cadences) {
    world::theatre theatre;
    theatre.objects.push_back({
      .position{4000000, 4000000, 0},
      .attitude{},
      .type{world::object_type::kla_site},
      .flags{geometry.definition(world::object_type::kla_site).flags},
      .timer{300}
    });
    game::session sites{geometry, theatre};
    run(8, frames, [&](double dt, double, unsigned int){sites.advance_time({}, dt);});
    unsigned int children{0};
    for(auto const &object : sites.world().objects) {
      if(object.type == world::object_type::kla && object.has(world::object_flag::present)) {
        ++children;
        require(object.timer == 23968, "enemy production or lifetimes followed rendered frames");
      }
    }
    require(children == 1, "elapsed-time production violated the local population cap");
    world::placed_object object{
      .position{0, 0, 200000},
      .attitude{},
      .velocity{1000, 100, 1000},
      .motion{.gravity{20}}
    };
    maths::random_source random;
    run(5, frames, [&](double dt, double, unsigned int){
      world::advance_motion(object, true, random, {
      .seconds{dt},
      .clock_tick{false}
    });
    });
    if(!baseline) baseline = object;
    for(unsigned int axis{0}; axis < 3; ++axis) require(std::abs(object.position[axis] - baseline->position[axis]) <= 1 && std::abs(object.velocity[axis] - baseline->velocity[axis]) <= 1, "moving objects lost fractional gravity or displacement");
  }
}
}
int main(int argc, char const *const argv[]) {
  // The stall edge's flights take most of the time: each frame time's are a ctest entry of their own, so that none runs long
  // on slow Debug builds.
  std::string_view const part{argc > 1 ? argv[1] : ""};
  corncob::resources::geometry_bank geometry{corncob::resources::engine_data_asset()};
  if(part == "elapsed" && argc == 2) {
    clock_checks();
    pedestrian_checks(geometry);
    flight_checks(geometry);
    stall_forecast_checks(geometry);
    ground_roll_checks(geometry);
    production_and_motion_checks(geometry);
    interaction_and_animation_checks(geometry);
    contact_checks(geometry);
    damage_impulse_checks();
    assistance_checks(geometry);
    std::cout << "Elapsed input, walking, jumping, flight, weapons, production and motion pass at 30/60/144/1000 FPS and irregular callbacks\n";
    return 0;
  }
  if(part == "stall-edge" && argc == 3) {
    auto const frame_time{std::ranges::find(stall_edge_frame_times, std::string_view{argv[2]}, &stall_edge_frame_time::name)};
    if(frame_time != stall_edge_frame_times.end()) {
      stall_edge_checks(geometry, frame_time->frames);
      std::cout << "Stall edge flights pass with " << frame_time->name << " frames\n";
      return 0;
    }
  }
  throw std::invalid_argument{"usage: timing_checks elapsed | stall-edge 60fps|jittered|144fps"};
}
