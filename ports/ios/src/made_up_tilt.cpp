#include "made_up_tilt.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <utility>
#include "game/joystick.h"
#include "game/session.h"
#include "screen_turn.h"

namespace corncob::ios {

namespace {

double radians(double const degrees) {
  return degrees * std::numbers::pi / 180.0;
}

// A number from 0 to 1, but never 0, the same for the same count: SplitMix64's.
double uniform(std::uint64_t const count) {
  std::uint64_t z{count * 0x9e3779b97f4a7c15u + 0x9e3779b97f4a7c15u};
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
  z ^= z >> 31;
  return (static_cast<double>(z >> 11) + 1.0) / 9'007'199'254'740'992.0;
}

// The sensor's noise on one of a sample's angles, in degrees: normally distributed, by Box and Muller's method.
double noise(std::int64_t const sample, unsigned int const angle) {
  double constexpr deviation{0.25};
  auto const count{static_cast<std::uint64_t>(sample) * 4u + angle * 2u};
  return deviation * std::sqrt(-2.0 * std::log(uniform(count))) * std::cos(2.0 * std::numbers::pi * uniform(count + 1));
}

double tremor(double const seconds, double const first_hertz, double const first_phase, double const second_hertz, double const second_phase) {
  return 0.6 * std::sin(2.0 * std::numbers::pi * first_hertz * seconds + first_phase) + 0.5 * std::sin(2.0 * std::numbers::pi * second_hertz * seconds + second_phase);
}

double mean(std::vector<double> const &values) {
  double total{0};
  for(double const value : values) total += value;
  return total / static_cast<double>(values.size());
}

double deviation(std::vector<double> const &values) {
  double const centre{mean(values)};
  double total{0};
  for(double const value : values) total += (value - centre) * (value - centre);
  return std::sqrt(total / static_cast<double>(values.size()));
}

// An angle in degrees followed through its wraps at half a turn, so that it changes smoothly.
std::vector<double> unwrapped(std::vector<double> const &angles) {
  std::vector<double> result;
  for(double const angle : angles) {
    if(result.empty()) {
      result.push_back(angle);
      continue;
    }
    double const change{std::remainder(angle - result.back(), 360.0)};
    result.push_back(result.back() + change);
  }
  return result;
}

double constexpr never{std::numeric_limits<double>::quiet_NaN()};

// When values first reaches level, rising, in seconds, between the samples either side of it; none if never.
std::optional<double> reaches(std::vector<double> const &values, double const level) {
  for(std::size_t i{1}; i < values.size(); ++i) {
    if(values[i] >= level && values[i - 1] < level) {
      double const between{(level - values[i - 1]) / (values[i] - values[i - 1])};
      return (static_cast<double>(i - 1) + between) / samples_per_second;
    }
  }
  return std::nullopt;
}

// The first sample, in seconds, at which values has reached level; NaN if none has.
double first_at(std::vector<double> const &values, double const level) {
  auto const found{std::ranges::find_if(values, [&](double const value){return value >= level;})};
  return found == values.end() ? never : static_cast<double>(found - values.begin()) / samples_per_second;
}

} // anonymous namespace

tilt_vec3 held_at(double const roll, double const back) {
  double const r{radians(roll)};
  double const b{radians(back)};
  double const across{std::sin(r) * std::cos(b)};
  double const up{-std::cos(r) * std::cos(b)};
  return {up, -across, -std::sin(b)};
}

tilt_vec3 as_measured(tilt_vec3 const held, tilt_orientation const orientation, int const quarters) {
  // Landscape left is landscape right upside down.
  return screen_gravity(orientation == TILT_LANDSCAPE_LEFT ? tilt_vec3{-held.x, -held.y, held.z} : held, -quarters);
}

walking_stretch const *walking_stretch_at(double const seconds) {
  auto const found{std::ranges::find_if(walking_stretches, [&](walking_stretch const &stretch){return seconds >= stretch.from && seconds < stretch.to;})};
  return found == std::end(walking_stretches) ? nullptr : &*found;
}

tilt_vec3 walking_gravity(double const seconds) {
  if(seconds < stepping_out_seconds) return held_at(-8.5, seconds < 0 ? 45.0 : 10.0);
  auto const *const stretch{walking_stretch_at(seconds)};
  if(!stretch) return held_at(0.0, 10.0);
  auto const hold{held_at(stretch->roll, stretch->back)};
  // Turned about the screen's upright, which is along these axes' x.
  double const pushed{radians(stretch->push * std::clamp(std::min(seconds - stretch->from, stretch->to - seconds) / walking_push_seconds, 0.0, 1.0))};
  return {hold.x, hold.y * std::cos(pushed) + hold.z * std::sin(pushed), hold.z * std::cos(pushed) - hold.y * std::sin(pushed)};
}

tilt_vec3 walking_rotation(double const seconds) {
  // By the right-hand rule, a turn to the right is one about straight down, as gravity points.
  auto const *const stretch{walking_stretch_at(seconds)};
  auto const down{walking_gravity(seconds)};
  double const rate{stretch ? radians(stretch->round) : 0.0};
  double push{0};
  if(stretch) {
    if(seconds - stretch->from < walking_push_seconds) push = radians(stretch->push) / walking_push_seconds;
    if(stretch->to - seconds < walking_push_seconds) push = -radians(stretch->push) / walking_push_seconds;
  }
  return {down.x * rate + push, down.y * rate, down.z * rate};
}

double moved_right(maths::world_position const &from, maths::world_position const &to, maths::angle const heading) {
  auto const left{maths::rotation_real({static_cast<double>(heading), 0, 0}).apply({0, 1, 0})};
  double constexpr units_per_metre{100.0};
  return -((static_cast<double>(to.x) - from.x) * left.x + (static_cast<double>(to.y) - from.y) * left.y) / units_per_metre;
}

std::vector<std::string> walking_record::frame(double const seconds, double const turned, double const strafed, double const pitch) {
  std::vector<std::string> lines;
  for(; stretch < std::size(walking_stretches) && seconds >= walking_stretches[stretch].to; ++stretch) {
    lines.push_back(close());
    started = false;
  }
  if(stretch >= std::size(walking_stretches) || seconds < walking_stretches[stretch].from + 1.0) return lines;
  if(!started) {
    started = true;
    first_at = seconds;
    turned_from = turned;
    strafed_from = strafed;
    pitch_least = pitch_most = pitch;
    frames = 0;
  }
  last_at = seconds;
  turned_last = turned;
  strafed_last = strafed;
  pitch_least = std::min(pitch_least, pitch);
  pitch_most = std::max(pitch_most, pitch);
  ++frames;
  return lines;
}

std::string walking_record::close() const {
  auto const &done{walking_stretches[stretch]};
  if(!started || frames < 2 || last_at <= first_at) return std::format("walking hand, {}: too few frames to measure", done.name);
  double const turn{turned_last - turned_from};
  double const strafe{strafed_last - strafed_from};
  bool const straight{std::abs(turn) <= 0.5};
  bool const in_place{std::abs(strafe) <= 0.05};
  bool const still{straight && in_place};
  bool const level{std::abs(pitch_least) <= 0.5 && std::abs(pitch_most) <= 0.5};
  bool const steady{pitch_most - pitch_least <= 0.1};
  bool meant{false};
  switch(done.what) {
  case walking_stretch::meant::level:
    meant = still && level && steady;
    break;
  case walking_stretch::meant::left:
    meant = turn <= -20.0 && in_place && level;
    break;
  case walking_stretch::meant::right:
    meant = turn >= 20.0 && in_place && level;
    break;
  case walking_stretch::meant::up:
    meant = still && steady && pitch_least >= 5.0;
    break;
  case walking_stretch::meant::down:
    meant = still && steady && pitch_most <= -5.0;
    break;
  case walking_stretch::meant::strafe_left:
    meant = straight && level && strafe <= -1.0;
    break;
  case walking_stretch::meant::strafe_right:
    meant = straight && level && strafe >= 1.0;
    break;
  case walking_stretch::meant::climb_in:
    break;                                                                     // Aboard, the pilot would have stopped walking before its end.
  }
  return std::format("walking hand, {}: turned {:+.1f} degrees in {:.1f} s, {:+.1f} a second, moved {:+.1f} m sideways (positive right); view pitch {:+.2f} to {:+.2f} degrees "
                     "(positive up): {}",
                     done.name, turn, last_at - first_at, turn / (last_at - first_at), strafe, pitch_least, pitch_most, meant ? "as meant" : "NOT as meant");
}

double shaky_hand::roll(double const seconds) {
  return seconds >= turn_from && seconds < turn_to ? 16.0 : 4.0;
}

double shaky_hand::back(double) {
  return 44.0;
}

tilt_vec3 shaky_hand::gravity(std::int64_t const sample) {
  double const seconds{static_cast<double>(sample) / samples_per_second};
  return held_at(roll(seconds) + tremor(seconds, 8.7, 0.3, 11.3, 1.9) + noise(sample, 0),
                 back(seconds) + tremor(seconds, 9.4, 1.1, 10.6, 2.6) + noise(sample, 1));
}

bool flying_clear(game::session const &sortie) {
  return !sortie.craft().on_ground && sortie.player() == game::player_mode::in_aircraft && sortie.craft().position.z - sortie.world().start.z >= 10'000;
}

void steadiness::stick(double const seconds, tilt_axes const axes) {
  sticks.push_back({seconds, axes});
}

void steadiness::aircraft(double const seconds, double const roll, double const pitch) {
  attitudes.push_back({seconds, {roll, pitch}});
}

std::optional<steadiness::summary> steadiness::summarise() const {
  if(sticks.size() < 2 || attitudes.size() < 2) return std::nullopt;
  double const stick_seconds{sticks.back().seconds - sticks.front().seconds};
  if(stick_seconds <= 0) return std::nullopt;
  summary result{};
  for(int axis{0}; axis != 2; ++axis) {
    std::vector<double> stick;
    std::vector<double> engine;
    for(auto const &sample : sticks) {
      int16_t const value{axis == 0 ? sample.axes.x : sample.axes.y};
      stick.push_back(value);
      engine.push_back(game::joystick_axis(value));
    }
    result.stick_sd[axis] = deviation(stick);
    result.engine_sd[axis] = deviation(engine);
    int reversals{0};
    int heading{0};
    for(std::size_t i{1}; i < engine.size(); ++i) {
      int const now{engine[i] > engine[i - 1] ? 1 : engine[i] < engine[i - 1] ? -1 : 0};
      if(now == 0) continue;
      if(heading != 0 && now != heading) ++reversals;
      heading = now;
    }
    result.engine_reversals[axis] = reversals / stick_seconds;
    std::vector<double> angle;
    std::vector<double> seconds;
    for(auto const &sample : attitudes) {
      angle.push_back(sample.angles[axis]);
      seconds.push_back(sample.seconds);
    }
    angle = unwrapped(angle);
    // The attitude at even steps of a sample apart, interpolated between the frames, so that frames shown unevenly, as a
    // simulator's are, don't count as shake.
    std::vector<double> even;
    for(std::size_t frame{0}, step{0};; ++step) {
      double const at{seconds.front() + static_cast<double>(step) / samples_per_second};
      if(at > seconds.back()) break;
      while(seconds[frame + 1] < at) ++frame;
      double const span{seconds[frame + 1] - seconds[frame]};
      double const share{span > 0 ? (at - seconds[frame]) / span : 1.0};
      even.push_back(angle[frame] + (angle[frame + 1] - angle[frame]) * share);
    }
    // Shake: how far each step is from the average of the half second about it, for steps with that half second whole
    // within the stretch.
    std::size_t constexpr half_window{static_cast<std::size_t>(samples_per_second / 4)};
    std::vector<double> off;
    for(std::size_t i{half_window}; i + half_window < even.size(); ++i) {
      double total{0};
      for(std::size_t j{i - half_window}; j <= i + half_window; ++j) total += even[j];
      off.push_back(even[i] - total / static_cast<double>(2 * half_window + 1));
    }
    double squares{0};
    for(double const value : off) squares += value * value;
    result.shake[axis] = off.empty() ? 0.0 : std::sqrt(squares / static_cast<double>(off.size()));
    // Wander: how far it strays from the straight line that best fits it.
    double const time_centre{static_cast<double>(even.size() - 1) / 2};
    double const angle_centre{mean(even)};
    double covariance{0};
    double variance{0};
    for(std::size_t i{0}; i != even.size(); ++i) {
      covariance += (static_cast<double>(i) - time_centre) * (even[i] - angle_centre);
      variance += (static_cast<double>(i) - time_centre) * (static_cast<double>(i) - time_centre);
    }
    double const slope{variance > 0 ? covariance / variance : 0.0};
    std::vector<double> strays;
    for(std::size_t i{0}; i != even.size(); ++i) strays.push_back(even[i] - angle_centre - slope * (static_cast<double>(i) - time_centre));
    result.wander[axis] = deviation(strays);
  }
  return result;
}

std::string describe(shaky_window const &window, bool const raw, steadiness::summary const &summary) {
  return std::format("shaky hand, {}, {}: stick sd {:.0f} {:.0f} of 32767; through the joystick response sd {:.2f} {:.2f} of 512, reversing {:.1f} {:.1f} times a second; "
                     "aircraft shake {:.3f} {:.3f} degrees, wander {:.2f} {:.2f} degrees (roll then pitch)",
                     window.name, raw ? "raw" : "steadied", summary.stick_sd[0], summary.stick_sd[1], summary.engine_sd[0], summary.engine_sd[1],
                     summary.engine_reversals[0], summary.engine_reversals[1], summary.shake[0], summary.shake[1], summary.wander[0], summary.wander[1]);
}

steady_lag measure_lag() {
  double constexpr size{15.0};
  int constexpr before{30};
  auto steadied{[](auto const &angle){
    tilt_steady steady{};
    std::vector<double> raw;
    std::vector<double> out;
    for(int sample{0}; sample != 900; ++sample) {
      double const degrees{angle(static_cast<double>(sample) / samples_per_second)};
      raw.push_back(degrees);
      out.push_back(tilt_steady_step(&steady, {radians(degrees), 0.0}, 1.0 / samples_per_second).roll * 180.0 / std::numbers::pi);
    }
    return std::pair{raw, out};
  }};
  steady_lag lag{};
  double const step_from{before / samples_per_second};
  auto const [step_raw, step_out]{steadied([&](double const seconds){return seconds < step_from ? 0.0 : size;})};
  lag.step_half = (first_at(step_out, size * 0.5) - first_at(step_raw, size * 0.5)) * 1000.0;
  lag.step_most = (first_at(step_out, size * 0.9) - first_at(step_raw, size * 0.9)) * 1000.0;
  auto const [move_raw, move_out]{steadied([&](double const seconds){
    double const share{std::clamp((seconds - step_from) / 0.15, 0.0, 1.0)};
    return size * share * share * (3.0 - 2.0 * share);
  })};
  lag.move_half = (reaches(move_out, size * 0.5).value_or(never) - reaches(move_raw, size * 0.5).value_or(never)) * 1000.0;
  lag.move_most = (reaches(move_out, size * 0.9).value_or(never) - reaches(move_raw, size * 0.9).value_or(never)) * 1000.0;
  double constexpr drift{5.0};
  auto const [drift_raw, drift_out]{steadied([&](double const seconds){return drift * seconds;})};
  lag.drift = (drift_raw.back() - drift_out.back()) / drift * 1000.0;
  return lag;
}

std::string describe(steady_lag const &lag) {
  return std::format("steadied tilt's lag: a step of 15 degrees at once, half in {:.0f} ms and nine tenths in {:.0f} ms; a quick move of 15 degrees over "
                     "150 ms, {:.0f} ms and {:.0f} ms behind; a slow drift of 5 degrees a second, {:.0f} ms behind",
                     lag.step_half, lag.step_most, lag.move_half, lag.move_most, lag.drift);
}

} // namespace corncob::ios
