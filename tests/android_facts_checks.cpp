#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <string_view>
#include <utility>
#include <vector>
#include "ports/android/src/device_motion.h"
#include "ports/android/src/exact_sums.h"
#include "ports/android/src/frame_pacer.h"
#include "ports/android/src/screen_area.h"
#include "ports/ios/src/screen_turn.h"
#include "ports/ios/src/tilt_centre.h"

// What Android's sensors and display tell the shared app, checked against ports/android/src/aristotle-spec.md: the number
// in each comment is the property's there.

namespace {

namespace android = corncob::android;
namespace ios = corncob::ios;
using android::device_motion;
using android::frame_pacer;
using android::screen_facts;
using android::window_facts;
using ios::menu_place;

double constexpr nan{std::numeric_limits<double>::quiet_NaN()};
double constexpr infinity{std::numeric_limits<double>::infinity()};
double constexpr least{std::numeric_limits<double>::denorm_min()};
double constexpr largest{std::numeric_limits<double>::max()};

unsigned int failures{0};
std::mt19937_64 random{266};

void check(bool const passed, std::string_view const what) {
  if(passed) return;
  if(++failures <= 40) std::cerr << "FAILED: " << what << '\n';
}

double between(double const low, double const high) {
  return std::uniform_real_distribution{low, high}(random);
}

// Bit for bit, as a NaN is itself and a zero has its sign.
bool same(double const a, double const b) {
  return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}
bool same(tilt_vec3 const &a, tilt_vec3 const &b) {
  return same(a.x, b.x) && same(a.y, b.y) && same(a.z, b.z);
}
bool same(tilt_angles const &a, tilt_angles const &b) {
  return same(a.roll, b.roll) && same(a.pitch, b.pitch);
}
bool near(double const a, double const b) {
  return std::abs(a - b) <= 1e-6;
}
bool near(menu_place const &a, menu_place const &b) {
  return near(a.left, b.left) && near(a.top, b.top) && near(a.left + a.width, b.left + b.width) && near(a.top + a.height, b.top + b.height);
}

void check_readings() {
  // 1
  device_motion motion;
  check(!motion.sample(), "no reading, no sample");
  motion.gravity(0, 0, 9.81, 5);
  auto flat{motion.sample()};
  check(flat && flat->gravity.z == -1 && flat->gravity.x == 0 && flat->gravity.y == 0 && same(flat->at, 5), "face up is gravity of -1 out of the screen");
  for(int count{0}; count < 10000; ++count) {
    tilt_vec3 const read{between(-30, 30), between(-30, 30), between(-30, 30)};
    double const at{between(0, 1e6)};
    if(count % 2 == 0) motion.gravity(read.x, read.y, read.z, at);
    else motion.acceleration(read.x, read.y, read.z, at);
    auto const sample{motion.sample()};
    check(sample && same(sample->gravity, {-read.x / 9.81, -read.y / 9.81, -read.z / 9.81}) && same(sample->at, at), "the latest of either sensor, once divided, with its time");
  }

  // 2
  std::array<std::array<double, 4>, 10> const useless{{
    {nan, 1, 1, 1}, {1, infinity, 1, 1}, {1, 1, -infinity, 1}, {1, 1, 1, nan}, {1, 1, 1, infinity}, {0, 0, 0, 1}, {-0.0, 0, -0.0, 1}, {least, -least, least, 1}, {nan, nan, nan, nan},
    {0, 0, 0, nan},
  }};
  for(auto const &[x, y, z, at] : useless) {
    for(bool const accelerometer : {false, true}) {
      motion.gravity(1, 2, 3, 4);
      if(accelerometer) motion.acceleration(x, y, z, at);
      else motion.gravity(x, y, z, at);
      motion.rotation(1, 2, 3, 5);
      check(!motion.sample(), std::format("a reading of {} {} {} at {} is none, and no older one stands in for it", x, y, z, at));
      motion.gravity(3, 2, 1, 6);
      check(motion.sample().has_value(), "the next good one is a sample again");
    }
  }
  motion.gravity(0, 1e-300, 0, 4);
  check(motion.sample().has_value(), "however weak");

  // 3
  motion.forget();
  check(!motion.sample(), "forgotten");
  motion.gravity(1, 2, 3, 4);
  check(motion.sample() && same(motion.sample()->rotation, {0, 0, 0}), "no rotation read is none");
  for(auto const &turn : std::array<tilt_vec3, 4>{{{0.5, -0.25, 3}, {nan, 1, 2}, {infinity, -infinity, -0.0}, {least, largest, 0}}}) {
    motion.rotation(turn.x, turn.y, turn.z, nan);
    check(motion.sample() && same(motion.sample()->rotation, turn) && same(motion.sample()->at, 4), "rotation is passed on as it is, its time unused");
    motion.gravity(1, 2, 3, 4);
    check(motion.sample() && same(motion.sample()->rotation, turn), "to later holds too");
  }
  motion.forget();
  motion.gravity(1, 2, 3, 4);
  check(motion.sample() && same(motion.sample()->rotation, {0, 0, 0}), "and forgotten with the rest");

  // 4
  check(!device_motion{}.measures(), "no sensors before any are told of");
  motion.set_measures(true);
  check(motion.measures() && motion.sample().has_value(), "sensors, and the sample as it was");
  motion.forget();
  check(motion.measures() && !motion.sample(), "forgetting the readings isn't forgetting the sensors");
  motion.gravity(nan, 0, 0, 1);
  check(motion.measures(), "nor is a bad reading");
  motion.set_measures(false);
  check(!motion.measures(), "none any more");
}

// The device's axes as they are for what the player sees, right, up and out of the screen, in Surface.ROTATION_0 to 270.
tilt_vec3 on_device(tilt_vec3 const &seen, int const rotation) {
  switch(rotation) {
  case 0:
    return seen;
  case 1:
    return {seen.y, -seen.x, seen.z};
  case 2:
    return {-seen.x, -seen.y, seen.z};
  default:
    return {-seen.y, seen.x, seen.z};
  }
}

std::optional<ios::motion_sample> sample_of(tilt_vec3 const &hold, tilt_vec3 const &turn, int const rotation) {
  device_motion motion;
  tilt_vec3 const held{on_device(hold, rotation)};
  tilt_vec3 const turned{on_device(turn, rotation)};
  motion.rotation(turned.x, turned.y, turned.z, 1);
  motion.gravity(held.x, held.y, held.z, 1);
  return motion.sample();
}

ios::tilt_screen tilt_at(int const rotation) {
  return android::measure_screen({.width{2400}, .height{1080}, .rotation{rotation}}).tilt;
}

tilt_angles angles_of(tilt_vec3 const &hold, tilt_vec3 const &reference, int const rotation) {
  auto const screen{tilt_at(rotation)};
  auto const held{sample_of(hold, {}, rotation)};
  auto const from{sample_of(reference, {}, rotation)};
  if(!held || !from) return {nan, nan};
  return tilt_deflection(ios::screen_gravity(held->gravity, screen.quarters), screen.orientation, ios::screen_gravity(from->gravity, screen.quarters));
}

// What a device at rest measures, the push up, as the player sees it, turned clockwise and leant back from upright.
tilt_vec3 hold_of(double const clockwise, double const back) {
  double const roll{clockwise * std::numbers::pi / 180};
  double const lean{back * std::numbers::pi / 180};
  return {-9.81 * std::sin(roll) * std::cos(lean), 9.81 * std::cos(roll) * std::cos(lean), 9.81 * std::sin(lean)};
}

void check_every_way_up() {
  // 5 and 6: one hold, one swing, on a screen each way up and each way mounted
  std::normal_distribution<double> spread;
  std::array<double, 8> const odd{0.0, -0.0, least, -least, 1e-300, 1e300, 9.81, -9.81};
  auto any{[&]{return tilt_vec3{spread(random) * 6, spread(random) * 6, spread(random) * 6};}};
  auto strange{[&]{return tilt_vec3{odd[random() % odd.size()], odd[random() % odd.size()], odd[random() % odd.size()]};}};
  for(int count{0}; count < 300000; ++count) {
    tilt_vec3 const hold{count % 4 == 3 ? strange() : any()};
    tilt_vec3 reference{count % 8 == 3 ? strange() : any()};
    if(count % 4 == 0) reference = hold;
    if(count % 4 == 1) reference = {hold.x + spread(random) * 1e-14, hold.y, hold.z + spread(random) * 1e-14};
    tilt_vec3 const turn{count % 4 == 3 ? strange() : any()};
    auto const iphone{sample_of(hold, turn, 1)};
    auto const angles{angles_of(hold, reference, 1)};
    double const swing{iphone ? tilt_swing_rate(iphone->gravity, iphone->rotation) : 0};
    for(int const rotation : {0, 2, 3}) {
      auto const sample{sample_of(hold, turn, rotation)};
      check(sample.has_value() == iphone.has_value(), "a hold is a sample each way up or none");
      check(same(angles_of(hold, reference, rotation), angles), std::format("a hold tilts alike at rotation {}", rotation));
      if(sample) check(same(tilt_swing_rate(sample->gravity, sample->rotation), swing), std::format("a swing is measured alike at rotation {}", rotation));
    }
  }

  double const degree{std::numbers::pi / 180};
  for(int rotation{0}; rotation < 4; ++rotation) {
    for(double const back : {-80.0, -40.0, 0.0, 40.0, 80.0}) {                 // From lying down, the screen over the face, to nearly flat on a table.
      auto const clockwise{angles_of(hold_of(20, back), hold_of(0, back), rotation)};
      check(clockwise.roll > 0, std::format("clockwise is right, {} degrees back at rotation {}", back, rotation));
      check(angles_of(hold_of(-20, back), hold_of(0, back), rotation).roll < 0, "and anticlockwise left");
      check(near(angles_of(hold_of(0, back + 20), hold_of(0, back), rotation).pitch, -20 * degree) &&
            near(angles_of(hold_of(0, back - 20), hold_of(0, back), rotation).pitch, 20 * degree), "the top towards the player is positive, as far as it is tilted");
    }
    // A swing is positive clockwise from above, and the right-hand rule's turns are anticlockwise.
    auto const over_table{sample_of(hold_of(0, 90), {0, 0, -1}, rotation)};
    auto const over_face{sample_of(hold_of(0, -90), {0, 0, 1}, rotation)};
    auto const upright{sample_of(hold_of(0, 0), {0, -1, 0}, rotation)};
    for(auto const &swung : {over_table, over_face, upright}) {
      check(swung && near(tilt_swing_rate(swung->gravity, swung->rotation), 1 / degree), std::format("clockwise from above is positive, flat, over the face and upright at rotation {}", rotation));
    }
  }
}

// How a hand tilts or turns the device: the screen turned clockwise like a wheel, its right side pushed away, or the player
// turning round to the right with it.
enum class hand {wheel, push, round};

// The push up and the rotation of a device leant back from upright and moved so by an angle, at so much a second, in degrees,
// as the player sees them.
std::pair<tilt_vec3, tilt_vec3> moved(hand const how, double const back, double const angle, double const speed) {
  double const degree{std::numbers::pi / 180};
  double const rate{speed * degree};
  auto const start{hold_of(0, back)};
  switch(how) {
  case hand::wheel:
    return {hold_of(angle, back), {0, 0, -rate}};
  case hand::push:
    return {{-start.z * std::sin(angle * degree), start.y, start.z * std::cos(angle * degree)}, {0, rate, 0}};
  default:
    return {start, {-start.x / 9.81 * rate, -start.y / 9.81 * rate, -start.z / 9.81 * rate}};
  }
}

// How fast the tilt turns the pilot on foot, in degrees a second, positive right, once a hand has moved the device by an
// angle in half a second and then held it for one, or the fastest of a turn round: as the app reads it at each of so many
// frames a second, from sensors that each measure so many times a second, at moments of their own.
double turned_by(hand const how, double const back, double const angle, int const rotation, double const per_second, int const frames = 60) {
  double constexpr began{0.5};
  double constexpr over{0.5};
  device_motion motion;
  ios::tilt_centre centre;
  auto const screen{tilt_at(rotation)};
  auto const at_moment{[&](double const at) {
    double const share{std::clamp((at - began) / over, 0.0, 1.0)};
    double const speed{share > 0 && share < 1 ? angle * std::numbers::pi / over / 2 * std::sin(std::numbers::pi * share) : 0};
    return moved(how, back, angle * (1 - std::cos(std::numbers::pi * share)) / 2, speed);
  }};
  centre.shown({.started{true}, .flying{true}}, 0);
  double turn{0};
  double fastest{0};
  int holds{0};
  int turns{0};
  for(int frame{0}; frame < 2 * frames; ++frame) {
    double const now{static_cast<double>(frame) / frames};
    for(; holds / per_second <= now; ++holds) {
      auto const up{on_device(at_moment(holds / per_second).first, rotation)};
      motion.gravity(up.x, up.y, up.z, holds / per_second + 5);
    }
    for(; (turns + 0.4) / per_second <= now; ++turns) {
      auto const spin{on_device(at_moment((turns + 0.4) / per_second).second, rotation)};
      motion.rotation(spin.x, spin.y, spin.z, (turns + 0.4) / per_second + 5);
    }
    auto const reading{centre.read(motion.sample(), screen, 1, now)};
    centre.shown({.flying{true}}, now);
    if(!reading || !reading->measured) continue;
    turn = tilt_walk_turn(reading->walk.tilt, reading->sensitivity);
    if(std::abs(turn) > std::abs(fastest)) fastest = turn;
  }
  return how == hand::round ? fastest : turn;
}

void check_walking() {
  // On foot, by the shared tilt from Android's sensors: the lean alone is too little for a push nearly upright or a wheel
  // nearly flat, so these need the gyroscope's swing the right way round.
  for(int rotation{0}; rotation < 4; ++rotation) {
    for(double const back : {8.0, 24.0, 45.0, 60.0, 75.0}) {
      for(auto const how : {hand::wheel, hand::push}) {
        double const usual{turned_by(how, back, 25, rotation, 60)};
        auto const which{std::format("{} {} degrees back at rotation {}", how == hand::wheel ? "a wheel's turn" : "a push", back, rotation)};
        check(usual > 20, std::format("{} to the right turns the pilot right, not at {:.1f}", which, usual));
        check(near(turned_by(how, back, -25, rotation, 60), -usual), which + " to the left turns the pilot left as fast");
        for(double const per_second : {50.0, 100.0, 200.0}) {
          double const other{turned_by(how, back, 25, rotation, per_second)};
          check(std::abs(other - usual) < 5, std::format("{} turns at {:.1f} by {} samples a second, and at {:.1f} by 60", which, other, per_second, usual));
        }
        for(int const frames : {90, 100}) {
          double const other{turned_by(how, back, 25, rotation, 100, frames)};
          check(std::abs(other - usual) < 5, std::format("{} turns at {:.1f} at {} frames a second, and at {:.1f} at 60", which, other, frames, usual));
        }
      }
      check(turned_by(hand::round, back, 90, rotation, 60) == 0, std::format("turning round {} degrees back at rotation {} turns nobody", back, rotation));
    }
  }
}

struct known_rate {
  double given;
  double rate;
  double steps;
};
std::array<known_rate, 22> constexpr known_rates{{
  {59.94, 59.94, 1}, {60, 60, 1}, {90, 90, 1}, {100, 100, 1}, {119.88, 119.88, 2}, {120, 120, 2}, {144, 144, 2}, {165, 165, 2}, {239.76, 239.76, 4}, {240, 240, 4}, {30, 30, 1}, {1, 1, 1},
  {58.9, 58.9, 1}, {1000, 1000, 16}, {118, 118, 2}, {177, 177, 3}, {0, 60, 1}, {-0.0, 60, 1}, {-120, 60, 1}, {nan, 60, 1}, {infinity, 60, 1}, {-infinity, 60, 1},
}};

void check_rates() {
  // 7
  check(same(frame_pacer{}.interval(), 1.0 / 60), "60 Hz until told");
  frame_pacer pacer;
  for(auto const &[given, rate, steps] : known_rates) {
    pacer.set_refresh(240);
    pacer.set_refresh(given);
    check(same(pacer.interval(), steps / rate), std::format("a display of {} Hz has a frame every {} refreshes", given, steps));
  }
  for(int whole{1}; whole <= 16; ++whole) {
    double const edge{59.0 * whole};
    pacer.set_refresh(edge);
    check(same(pacer.interval(), whole / edge), std::format("{} Hz is {} refreshes a frame", edge, whole));
    double const below{std::nextafter(edge, 0)};
    pacer.set_refresh(below);
    check(same(pacer.interval(), std::max(whole - 1, 1) / below), std::format("just under {} Hz is one fewer", edge));
  }
  for(double const huge : {1e6, 1e15, 1e18, 1e300, largest}) {
    pacer.set_refresh(huge);
    check(pacer.interval() * huge >= 1, std::format("{} Hz is at least one refresh a frame", huge));
  }
  pacer.set_refresh(least);
  check(pacer.interval() > 0, "as is the slowest");
}

void check_order() {
  // 8 and 9
  frame_pacer pacer;
  for(double const no_time : {nan, infinity, -infinity}) check(!pacer.due(no_time), "no time is no refresh");
  check(pacer.due(10), "the first is due");
  check(!pacer.due(10) && !pacer.due(9.9) && !pacer.due(10) && !pacer.due(9) && !pacer.due(nan), "again, or up to a second earlier, is ignored");
  check(pacer.due(10 + 1.0 / 60), "and changes nothing");
  frame_pacer other;
  check(other.due(10) && !other.due(9.5) && other.due(8.9), "more than a second back is the clock begun again");
  check(!other.due(8.9) && !other.due(8.901) && other.due(8.92), "and goes on from there");
  // Exactly a second, and as little more as can be told: a difference that rounds to a second either way.
  for(double const start : {1.0, 0.3, 1e6, 12345.678}) {
    frame_pacer exact;
    double const second{start - 1};
    bool const whole{std::fma(1.0, start, -1.0) == second && second + 1 == start && android::exact_sum{start, -1}.rest == 0};
    if(!whole) continue;
    check(exact.due(start) && !exact.due(second), "a second back exactly is ignored");
    check(exact.due(std::nextafter(second, -infinity)), "any more is not");
  }
  frame_pacer finest;
  check(finest.due(1) && !finest.due(least) && !finest.due(0) && finest.due(-least), "even by a difference that rounds to a second");
  frame_pacer first;
  check(first.due(least) && first.due(-1), "or from a time that the second swallows");
  frame_pacer far;
  check(far.due(largest) && far.due(-largest) && far.due(largest), "from one end of time to the other");

  frame_pacer faster;
  check(faster.due(10) && !faster.due(10.006), "too soon at 60 Hz");
  faster.set_refresh(100);
  check(!faster.due(10.006) && faster.due(10.0061), "a time told of again is ignored though the rate now has it due");

  pacer.start_afresh();
  check(pacer.due(3), "afresh, any time is due");
  pacer.start_afresh();
  check(pacer.due(3), "the same one too");
  pacer.set_refresh(120);
  check(!pacer.due(3) && !pacer.due(2.5) && !pacer.due(3 + 1.0 / 120) && pacer.due(3 + 2.0 / 120), "a new rate starts nothing afresh");
}

void check_pace() {
  // 10, against the rule itself: random calls, some of them stray, late, repeated or out of order
  std::array<double, 12> const rates{1, 24, 59.94, 60, 90, 100, 119.88, 120, 144, 165, 240, 1000};
  for(double const epoch : {0.0, 9e6, 4294967000.0}) {
    for(double const rate : rates) {
      frame_pacer pacer;
      pacer.set_refresh(rate);
      double const steps{std::max(std::floor(rate / 59), 1.0)};
      double latest{epoch};
      double drawn{epoch};
      pacer.due(epoch);
      for(int count{0}; count < 3000; ++count) {
        double const at{latest + between(-0.3, 1.8) / rate * (count % 50 == 0 ? 9 : 1)};
        bool const due{pacer.due(at)};
        if(at <= latest && at >= latest - 1) {
          check(!due, "one out of order is ignored");
          continue;
        }
        bool const afresh{at < latest - 1};
        latest = at;
        double const over{at - drawn - (steps - 0.5) / rate};
        if(afresh || std::abs(over) > 2e-6) check(due == (afresh || over >= 0), std::format("due by the time since the last frame, at {} Hz", rate));
        // 12
        if(at - drawn >= steps / rate) check(due, "never more than a frame's refreshes later");
        if(due) drawn = at;
      }
    }
  }
  // 11: refreshes up to 0.24 of one early or late, and a display whose rate isn't quite what it says
  for(double const epoch : {0.0, 9e6, 4294967000.0}) {
    for(double const rate : rates) {
      for(double const really : {1.0, 0.999, 1.001}) {
        int const steps{std::max(static_cast<int>(rate / 59), 1)};
        double const early{really == 1 ? 0.24 : 0.2};
        frame_pacer pacer;
        pacer.set_refresh(rate);
        double const count_to{std::min(4000.0, 250 * rate)};
        for(int count{0}; count < count_to; ++count) {
          pacer.interval();
          pacer.due(nan);
          pacer.set_refresh(rate);
          double const at{epoch + (count + between(-early, early)) * really / rate};
          check(pacer.due(at) == (count % steps == 0), std::format("one refresh in {} at {} Hz, however unevenly they come", steps, rate));
        }
      }
    }
  }
  frame_pacer stray;
  check(stray.due(1) && !stray.due(1 + 1.0 / 180) && stray.due(1 + 1.0 / 60), "a stray call between two refreshes is no refresh");
}

// 13, as it is stated: from min(a, W) to max(min(a, W), W - b), and the buttons' brought within it.
menu_place expected(window_facts const &window, bool const buttons) {
  auto const sensible{[](double const given){return std::isfinite(given) && given >= 0 ? given : 0;}};
  double const density{std::isfinite(window.density) && window.density > 0 ? window.density : 1};
  auto const &corner{window.corners};
  std::array<double, 4> const picture{
    std::max({sensible(window.cutout[0]), sensible(corner[0]), sensible(corner[3])}), sensible(window.cutout[1]),
    std::max({sensible(window.cutout[2]), sensible(corner[1]), sensible(corner[2])}), sensible(window.cutout[3]),
  };
  auto const along{[&](double const size, std::size_t const before, std::size_t const after){
    double const from{std::min(picture[before], size)};
    double const to{std::max(from, size - picture[after])};
    if(!buttons) return std::array{from, to};
    double const start{std::clamp(std::max(picture[before], sensible(window.gestures[before])), from, to)};
    double const end{std::clamp(size - std::max(picture[after], sensible(window.gestures[after])), from, to)};
    return std::array{start, std::max(start, end)};
  }};
  auto const [left, right]{along(sensible(window.width), 0, 2)};
  auto const [top, bottom]{along(sensible(window.height), 1, 3)};
  return {left / density, top / density, (right - left) / density, (bottom - top) / density};
}

void check_screen() {
  // A phone on its side, its camera's hole at the left; and the same turned over.
  window_facts phone{
    .width{2400}, .height{1080}, .density{2.625}, .cutout{136, 0, 0, 0}, .corners{100, 100, 100, 100}, .gestures{80, 0, 80, 63}, .rotation{1}, .refresh{120}, .mounted_width{1080},
    .mounted_height{2400},
  };
  auto const seen{android::measure_screen(phone)};
  check(near(seen.clear, {136 / 2.625, 0, (2400 - 236) / 2.625, 1080 / 2.625}), "the picture is clear of the hole and the corners, to the top and the bottom");
  check(near(seen.reach, {136 / 2.625, 0, (2400 - 236) / 2.625, (1080 - 63) / 2.625}), "the buttons of the home bar too");
  check(seen.tilt.width == 1080 && seen.tilt.height == 2400 && seen.refresh == 120 && same(seen.scale, 2.625), "the rest as told");

  // A phone of 411 points' height keeps the top's edge for the system, and one of 360 has the buttons there; the other edges are kept either way.
  phone.gestures = {80, 63, 80, 40};
  check(android::gestures_taken(phone) == phone.gestures, "a high window's buttons leave the top's edge");
  phone.height = 360 * 2.625;
  check(android::gestures_taken(phone) == std::array<double, 4>{80, 0, 80, 40}, "a low window's buttons use the top's edge, and no other");
  phone.height = 375 * 2.625 + 63;
  check(android::gestures_taken(phone) == phone.gestures, "a window with just enough left keeps it");
  for(double const none : {0.0, nan, infinity, -5.0}) check(android::gestures_taken({.height{none}, .density{none}, .gestures{1, 2, 3, 4}})[1] == 0, "one without a size is low");

  // 18
  struct {
    int rotation;
    tilt_orientation orientation;
    int quarters;
    bool settled;
  } constexpr ways[]{
    {0, TILT_LANDSCAPE_RIGHT, 1, true}, {1, TILT_LANDSCAPE_RIGHT, 0, true}, {2, TILT_LANDSCAPE_LEFT, 1, true}, {3, TILT_LANDSCAPE_LEFT, 0, true}, {4, TILT_LANDSCAPE_RIGHT, 0, false},
    {-1, TILT_LANDSCAPE_RIGHT, 0, false}, {std::numeric_limits<int>::min(), TILT_LANDSCAPE_RIGHT, 0, false}, {std::numeric_limits<int>::max(), TILT_LANDSCAPE_RIGHT, 0, false},
  };
  for(auto const &[rotation, orientation, quarters, settled] : ways) {
    auto const tilt{tilt_at(rotation)};
    check(tilt.orientation == orientation && tilt.quarters == quarters && tilt.settled == settled, std::format("rotation {}", rotation));
  }

  std::array<double, 9> const odd{0, -0.0, nan, infinity, -infinity, -5, least, largest, 1e6};
  auto pick{[&](double const most, int const share){return static_cast<int>(random() % 100) < share ? odd[random() % odd.size()] : between(0, most);}};
  for(int count{0}; count < 200000; ++count) {
    int const share{count % 4 == 0 ? 40 : count % 4 == 1 ? 5 : 0};
    double const most{count % 3 == 0 ? 1500.0 : 200.0};
    window_facts window{
      .width{pick(3000, share)}, .height{pick(1500, share)}, .density{share != 0 && random() % 3 == 0 ? odd[random() % odd.size()] : between(0.1, 6)}, .rotation{static_cast<int>(random() % 4)},
      .refresh{pick(240, share)}, .mounted_width{pick(3000, share)}, .mounted_height{pick(3000, share)},
    };
    bool const bare{count % 10 == 0};
    for(auto *const four : {&window.cutout, &window.corners, &window.gestures}) {
      for(auto &each : *four) each = bare ? odd[random() % 6] : pick(most, share);
    }
    auto const screen{android::measure_screen(window)};
    // 15
    for(auto const &place : {screen.clear, screen.reach}) check(place.width >= 0 && place.height >= 0, "no size is negative or no number");
    // 16
    if(bare) {
      for(auto const &place : {screen.clear, screen.reach}) {
        check(place.left == 0 && place.top == 0 && same(place.width, screen.width) && same(place.height, screen.height), "with nothing taken, all of the window is clear");
      }
    }
    // 17, 19 and 20
    auto const sensible{[](double const given){return std::isfinite(given) && given > 0 ? given : 0;}};
    double const density{sensible(window.density) > 0 ? window.density : 1};
    check(same(screen.width, sensible(window.width) / density) && same(screen.height, sensible(window.height) / density) && same(screen.scale, density), "the window in points");
    check(same(screen.tilt.width, sensible(window.mounted_width)) && same(screen.tilt.height, sensible(window.mounted_height)), "the panel in pixels");
    check(same(screen.refresh, window.refresh), "its rate as told");
    // 13 and 14, for the sizes they are stated for
    bool stated{density >= 0.1 && density <= 100 && sensible(window.width) <= 1e6 && sensible(window.height) <= 1e6};
    for(auto const &four : {window.cutout, window.corners, window.gestures}) stated = stated && std::ranges::all_of(four, [&](double const each){return sensible(each) <= 1e6;});
    if(!stated) continue;
    check(near(screen.clear, expected(window, false)) && near(screen.reach, expected(window, true)), "what is clear is as stated");
    auto inside{[](menu_place const &inner, menu_place const &outer){
      return inner.left >= outer.left - 1e-6 && inner.top >= outer.top - 1e-6 && inner.left + inner.width <= outer.left + outer.width + 1e-6 &&
             inner.top + inner.height <= outer.top + outer.height + 1e-6;
    }};
    check(inside(screen.reach, screen.clear) && inside(screen.clear, {0, 0, screen.width, screen.height}), "the buttons' part is in the picture's, and that in the window");
  }
}

void check_exclusions() {
  // 21 and 22
  screen_facts const screen{.width{900}, .height{400}};
  auto one{[&](menu_place const &control, screen_facts const &on){return android::gesture_exclusions(std::span{&control, 1}, on);}};
  auto gives{[&](menu_place const &control, std::vector<menu_place> const &wanted, std::string_view const what){check(one(control, screen) == wanted, what);}};
  gives({20, 100, 60, 200}, {{0, 100, 80, 200}}, "a control near the left is kept from the edge on");
  gives({820, 100, 60, 200}, {{820, 100, 80, 200}}, "one near the right to the edge");
  gives({300, 100, 60, 200}, {}, "one in the middle isn't");
  gives({48, 0, 10, 10}, {{0, 0, 58, 10}}, "48 points is near");
  gives({std::nextafter(48.0, 49.0), 0, 10, 10}, {}, "and any more isn't");
  gives({842, 0, 10, 10}, {{842, 0, 58, 10}}, "from the right too");
  gives({std::nextafter(842.0, 0.0), 0, 10, 10}, {}, "to the last bit");
  gives({40, 0, 830, 10}, {{0, 0, 900, 10}}, "one across it all is kept across it all");
  gives({-30, -20, 60, 60}, {{0, 0, 30, 40}}, "one partly out is cut");
  gives({870, 380, 60, 60}, {{870, 380, 30, 20}}, "at the far corner too");
  gives({-60, 0, 60, 60}, {}, "one that only touches the window isn't in it");
  gives({0, 400, 60, 60}, {}, "nor one below it");
  gives({0, 0, 0, 60}, {}, "one of no size is none");
  gives({0, 0, 60, -1}, {}, "nor one of less");
  for(double const bad : {nan, infinity, -infinity}) {
    for(auto const &control : {menu_place{bad, 0, 9, 9}, menu_place{0, bad, 9, 9}, menu_place{0, 0, bad, 9}, menu_place{0, 0, 9, bad}}) gives(control, {}, "nor one that is nowhere");
  }
  // Near by a sum that rounds to the edge from below it, and height that a sum would round away.
  double const sliver{std::ldexp(1.0, -60)};
  check(one({841, 0, 11, 10}, screen).size() == 1 && one({852, 0, sliver, 10}, screen).size() == 1 && one({852 - std::ldexp(1.0, -43), 0, sliver, 10}, screen).empty() &&
        one({-sliver, 0, 852, 10}, {.width{900}, .height{400}}).size() == 1, "near by the exact sum");
  check(one({500, 0, 352 - std::ldexp(1.0, -44), 10}, screen).empty(), "and not by the rounded one");
  auto const thin{one({0, 5, 10, sliver}, screen)};
  check(thin.size() == 1 && thin.front().height > 0, "the thinnest control has a place");
  check(one({5, 5, 10, 10}, {.width{40}, .height{40}}) == std::vector{menu_place{0, 5, 40, 10}}, "in a narrow window both edges are near");
  check(one({-5, -5, 10, 10}, {}).empty(), "a window of no size holds nothing");

  auto number{[&]{
    std::array<double, 10> const odd{0, 48, -48, 1e6, -1e6, least, -least, nan, infinity, sliver};
    return random() % 8 == 0 ? odd[random() % odd.size()] : between(-200, 1100);
  }};
  for(int count{0}; count < 100000; ++count) {
    screen_facts const on{.width{random() % 9 == 0 ? 0.0 : between(0, count % 3 == 0 ? 120 : 1200)}, .height{between(0, 600)}};
    std::vector<menu_place> controls(random() % 5);
    for(auto &each : controls) each = {number(), number(), number(), number()};
    auto const places{android::gesture_exclusions(controls, on)};
    std::vector<menu_place> wanted;
    for(auto const &[left, top, width, height] : controls) {
      if(!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(width) || !std::isfinite(height) || !(width > 0) || !(height > 0)) continue;
      double const right{left + width};
      double const bottom{top + height};
      if(std::min(right, on.width) <= std::max(left, 0.0) && !(left >= 0 && left < on.width)) continue;
      if(std::min(bottom, on.height) <= std::max(top, 0.0) && !(top >= 0 && top < on.height)) continue;
      bool const at_left{left <= 48};
      bool const at_right{right >= on.width - 48};
      if(!at_left && !at_right) continue;
      double const from{at_left ? 0 : left};
      double const upper{std::max(top, 0.0)};
      wanted.push_back({from, upper, (at_right ? on.width : std::min(right, on.width)) - from, std::min(bottom, on.height) - upper});
    }
    check(places.size() <= controls.size(), "no more places than controls");
    check(std::ranges::equal(places, wanted, [](auto const &a, auto const &b){return near(a, b);}), "each control near an edge has its place, in order");
    for(auto const &place : places) {
      check(place.width > 0 && place.height > 0 && place.left >= 0 && place.top >= 0 && place.left + place.width <= on.width + 1e-6 && place.top + place.height <= on.height + 1e-6,
            "which is in the window");
      check(place.left == 0 || near(place.left + place.width, on.width), "and at an edge");
    }
  }
}

} // anonymous namespace

int main() {
  check_readings();
  check_every_way_up();
  check_walking();
  check_rates();
  check_order();
  check_pace();
  check_screen();
  check_exclusions();
  if(failures != 0) {
    std::cerr << failures << " checks of what Android tells the app failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "What Android tells the app passed\n";
  return EXIT_SUCCESS;
}
