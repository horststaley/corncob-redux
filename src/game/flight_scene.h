#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include "game/session.h"

namespace corncob::game {

// Metres per second for one unit of an aircraft's velocity: a unit moves 1/16 cm per native step, or 1/4 cm in the
// experimental aircraft.
double metres_per_second(flight::aircraft_state const &craft);

// A named flight for repeatable sequences: theatre, start, seed and scripted pilot. Frame 0 comes lead_in
// updates after the start, once the pilot has settled onto its path.
struct flight_scene {
  std::string_view name;
  std::string_view world;
  vec3<double> start;                                                          // metres
  vec3<double> attitude;                                                       // heading, pitch, bank in degrees
  int16_t speed;
  uint16_t throttle;
  bool flaps;
  uint32_t seed;
  unsigned int lead_in;                                                        // updates at 60 per second
  double aim_x, slope, flare_height, flare_time;
  double duration;                                                             // seconds from frame 0 that the game's --scene flies
  double hold_height{0};                                                       // metres; above zero, a level flight at that height

  maths::world_position start_position() const;
  maths::angles start_attitude() const;
};

std::span<flight_scene const> flight_scenes() noexcept;
// The scene of that name, or none.
flight_scene const *find_flight_scene(std::string_view name) noexcept;

// Flies the live flight model down a straight glide path, flares and lands, with stick and throttle alone; or, for a
// scene with a hold height, flies level at that height. Its inputs depend only on the aircraft's state, so the flight
// repeats exactly from the same start.
class approach_pilot {
private:
  flight_scene const &scene;
  double previous_climb{0};
  bool flaring{false};

public:
  explicit approach_pilot(flight_scene const &scene) : scene{scene} {}
  // Called for each update of the game, so many a second.
  flight::control_input operator()(session &game, double updates_per_second = 60);
};

// A scene flown in the game's window: its aircraft placed and its lead-in flown at the start, then the wall clock's
// time flown in whole 1/60 s updates, the remainder carried over, so that it flies the same path however fast or
// unevenly frames come, as the capture tool flies it.
class scripted_flight {
private:
  flight_scene const &scene;
  approach_pilot pilot;
  flight::control_input last{};
  double owed{0};
  unsigned int updates{0};

public:
  static double constexpr update_seconds{1.0 / 60};
  explicit scripted_flight(flight_scene const &scene) : scene{scene}, pilot{scene} {}
  void start(session &game);
  // Flies the whole updates in seconds of the wall clock and what was carried over, until the scene's duration;
  // returns the seconds flown. Nothing is flown while the game is paused, and those seconds are dropped.
  double advance(session &game, double seconds);
  bool finished() const noexcept;
  // The stick as the pilot set it for the last update, for the cockpit's stick position.
  flight::control_input const &stick() const noexcept {return last;}
};

} // namespace corncob::game
