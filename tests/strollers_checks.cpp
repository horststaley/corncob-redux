#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "graphics/strollers.h"
#include "resources/world_scenery.h"

// The properties of src/graphics/aristotle-spec.md, tried on strollers of every size the scenery's reader takes, and what
// that reader refuses.
namespace {

namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace resources = corncob::resources;

using point = maths::world_position;

void require(bool const value, std::string_view const message) {
  if(!value) throw std::runtime_error{std::string{message}};
}

resources::scenery_stroller walker(std::vector<point> loop, double const speed) {
  return {.loop{std::move(loop)}, .speed{speed}, .start{0}, .frame_time{0.5}, .frames{7, 9}, .heading{1'234}};
}

struct side {
  point from;
  point to;
  long double length;
};
std::vector<side> sides(resources::scenery_stroller const &stroller) {
  std::vector<side> result;
  for(size_t i{0}; i != stroller.loop.size(); ++i) {
    auto const &from{stroller.loop[i]};
    auto const &to{stroller.loop[(i + 1) % stroller.loop.size()]};
    long double const x{static_cast<long double>(to.x) - from.x};
    long double const y{static_cast<long double>(to.y) - from.y};
    long double const z{static_cast<long double>(to.z) - from.z};
    result.push_back({{from.x, from.y, from.z}, {to.x, to.y, to.z}, std::sqrt(x * x + y * y + z * z)});
  }
  return result;
}

long double from_side(side const &part, point const &place) {
  /// How far a place is from the nearest point of a side, on the axis where it is furthest
  long double const x{static_cast<long double>(part.to.x) - part.from.x};
  long double const y{static_cast<long double>(part.to.y) - part.from.y};
  long double const z{static_cast<long double>(part.to.z) - part.from.z};
  long double const px{static_cast<long double>(place.x) - part.from.x};
  long double const py{static_cast<long double>(place.y) - part.from.y};
  long double const pz{static_cast<long double>(place.z) - part.from.z};
  long double const square{x * x + y * y + z * z};
  long double const along{square == 0 ? 0 : std::clamp((px * x + py * y + pz * z) / square, 0.0L, 1.0L)};
  return std::max({std::abs(px - x * along), std::abs(py - y * along), std::abs(pz - z * along)});
}

bool fits(side const &part, maths::angle const own, maths::angle const heading) {
  /// Whether a heading is a side's own, to one step of a heading
  double const x{static_cast<double>(part.to.x) - part.from.x};
  double const y{static_cast<double>(part.to.y) - part.from.y};
  if(x == 0 && y == 0) return heading == own;
  double const difference{std::remainder(std::atan2(y, x) * 32768 / std::numbers::pi - heading, 65536.0)};
  return std::abs(difference) <= 1;
}

double apart(point const &a, point const &b, double const allowed) {
  /// The least length of the way between two places once each axis is let off `allowed`
  auto axis{[&](int32_t const from, int32_t const to){return std::max(std::abs(static_cast<double>(to) - from) - allowed, 0.0);}};
  return std::hypot(axis(a.x, b.x), axis(a.y, b.y), axis(a.z, b.z));
}

void standing_checks() {
  /// A stroller with nowhere to go is exactly at its first point, facing its own way, and still shows its frames in turn
  point const place{std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::min(), 5};
  for(auto const &stroller : {walker({point{place}}, 300), walker({point{place}, {place.x - 9, place.y, 5}}, 0), walker({point{place}, point{place}, point{place}}, 300)}) {
    for(double const clock : {0.0, 0.25, 77.7, 1e9, 1e300, std::numeric_limits<double>::max()}) {
      auto const now{graphics::stroll(stroller, clock)};
      require(now.position == place && now.heading == 1'234, "a standing stroller moved or turned");
      require(now.frame < 2, "a standing stroller showed no frame of its own");
    }
    require(graphics::stroll(stroller, 0.25).frame == 0 && graphics::stroll(stroller, 0.5).frame == 1 && graphics::stroll(stroller, 1).frame == 0,
            "a standing stroller's frames didn't follow each other");
  }
}

struct expected {
  double clock;
  point position;
  maths::angle heading;
};
void follows(resources::scenery_stroller const &stroller, std::vector<expected> const &walk) {
  /// Holds a stroller to places and headings worked out by hand
  for(auto const &[clock, position, heading] : walk) {
    auto const now{graphics::stroll(stroller, clock)};
    require(now.position == position, "a stroller was in the wrong place at " + std::to_string(clock));
    require(now.heading == heading, "a stroller faced the wrong way at " + std::to_string(clock));
  }
}

void walking_checks() {
  /// A square walk by hand: where it is on each side, which way it faces, at its corners and round again
  auto square{walker({{0, 0, 0}, {1'000, 0, 0}, {1'000, 0, 0}, {1'000, 1'000, 0}, {1'000, 1'000, 500}, {0, 1'000, 500}, {0, 0, 500}}, 100)};
  follows(square, {
    {0, {0, 0, 0}, 0}, {2.5, {250, 0, 0}, 0}, {10, {1'000, 0, 0}, 16'384}, {15, {1'000, 500, 0}, 16'384},
    {22, {1'000, 1'000, 200}, 1'234}, {30, {500, 1'000, 500}, 32'768}, {40, {0, 500, 500}, 49'152},
    {48, {0, 0, 200}, 1'234}, {50, {0, 0, 0}, 0}, {52.5, {250, 0, 0}, 0},
  });
  square.start = 15;
  require(graphics::stroll(square, 0).position == point{1'000, 500, 0}, "a stroller didn't start along its way");
}

void slow_checks() {
  /// Sides as long as an axis allows at the slowest whole speed, in a corner of the world: the clock's last second still moves it by one
  int32_t constexpr east{std::numeric_limits<int32_t>::max()};
  int32_t constexpr south{std::numeric_limits<int32_t>::min()};
  int32_t constexpr most{1'000'000};
  auto slow{walker({{east, south, 0}, {east - most, south, 0}, {east - most, south + most, 0}, {east, south + most, 0}}, 1)};
  follows(slow, {
    {0, {east, south, 0}, 32'768}, {1, {east - 1, south, 0}, 32'768}, {999'999, {east - most + 1, south, 0}, 32'768}, {1'000'000, {east - most, south, 0}, 16'384},
  });
  slow.start = 1'000'000;
  follows(slow, {{0, {east - most, south, 0}, 16'384}, {999'999, {east - most, south + most - 1, 0}, 16'384}, {1'000'000, {east - most, south + most, 0}, 0}});

  // Slower than the reader takes but for standing: a thousandth of a unit a second, and the least speed there is.
  follows(walker({{0, 0, 0}, {1'000, 0, 0}}, 1e-3), {{499'000, {499, 0, 0}, 0}, {999'000, {999, 0, 0}, 0}, {1'001'000, {999, 0, 0}, 32'768}, {2'001'000, {1, 0, 0}, 0}});
  follows(walker({{7, 0, 0}, {7, 1'000, 0}}, std::numeric_limits<double>::denorm_min()), {{0, {7, 0, 0}, 16'384}, {1'000'000, {7, 0, 0}, 16'384}});
}

void short_lap_checks() {
  /// A lap of 0.4 milliseconds, at the greatest speed: the way out and the way back are told apart, after 2,500,000,000 laps too
  auto const quick{walker({{0, 0, 0}, {20, 0, 0}}, 100'000)};
  for(double const laps : {0.0, 0.4, 1'000.0, 1'000'000.0}) {
    follows(quick, {{laps + 0.00005, {5, 0, 0}, 0}, {laps + 0.0001, {10, 0, 0}, 0}, {laps + 0.00025, {15, 0, 0}, 32'768}, {laps + 0.0003, {10, 0, 0}, 32'768}});
  }

  // The shortest lap there is, of 20 microseconds: it is only ever at one of the two points, and gets to both.
  auto const quickest{walker({{0, 0, 0}, {1, 0, 0}}, 100'000)};
  std::array<unsigned int, 2> seen{};
  for(unsigned int i{0}; i != 1'000; ++i) {
    auto const now{graphics::stroll(quickest, 999'999 + i * 1e-3 + i * 1e-6)};
    require((now.position == point{0, 0, 0} || now.position == point{1, 0, 0}) && (now.heading == 0 || now.heading == 32'768), "a stroller left the shortest lap");
    ++seen[static_cast<size_t>(now.position.x)];
  }
  require(seen[0] > 400 && seen[1] > 400, "a stroller kept to one end of the shortest lap");
}

void uneven_checks() {
  /// Sides a million times apart in length: the short ones are neither passed over nor lengthened, on the first lap or the second
  auto uneven{walker({{0, 0, 0}, {1, 0, 0}, {1, 1'000'000, 0}, {0, 1'000'000, 0}}, 1)};
  for(double const laps : {0.0, 2'000'002.0}) {
    follows(uneven, {
      {laps, {0, 0, 0}, 0}, {laps + 0.75, {1, 0, 0}, 0}, {laps + 1, {1, 0, 0}, 16'384}, {laps + 2, {1, 1, 0}, 16'384}, {laps + 1'000'000, {1, 999'999, 0}, 16'384},
      {laps + 1'000'001, {1, 1'000'000, 0}, 32'768}, {laps + 1'000'001.75, {0, 1'000'000, 0}, 32'768}, {laps + 1'000'002, {0, 1'000'000, 0}, 49'152},
      {laps + 2'000'001, {0, 1, 0}, 49'152},
    });
  }
  uneven.speed = 100'000;
  follows(uneven, {
    {0.000'007, {1, 0, 0}, 0}, {5.000'01, {1, 500'000, 0}, 16'384}, {10.000'018, {0, 1'000'000, 0}, 32'768}, {15.000'02, {0, 500'000, 0}, 49'152},
    {20.000'027, {1, 0, 0}, 0}, {25.000'03, {1, 500'000, 0}, 16'384}, {30.000'038, {0, 1'000'000, 0}, 32'768},
  });
}

void frame_checks() {
  /// A clock exactly at a change shows the new frame, and the one before it the old, from the first change to the latest
  auto still{walker({point{0, 0, 0}}, 0)};
  still.frames.resize(16);
  still.frame_time = 0.25;
  for(uint64_t const change : {1ull, 15ull, 16ull, 17ull, 3'999'999ull, 4'000'000ull}) {
    double const clock{static_cast<double>(change) * still.frame_time};
    require(graphics::stroll(still, clock).frame == change % 16, "a stroller's frame came late");
    require(graphics::stroll(still, std::nextafter(clock, 0.0)).frame == (change - 1) % 16, "a stroller's frame came early");
  }
  still.start = 1'000'000;
  require(graphics::stroll(still, 999'999.75).frame == 7'999'999 % 16 && graphics::stroll(still, 1'000'000).frame == 0, "a stroller's frames lost count with a late start");

  // Of every length the reader takes to ten seconds and every count: the round's last moment never rounds up to a frame past the last.
  // The round's own end is rounded to a clock that can be just short of it, so the clocks to each side of that one are tried.
  still.start = 0;
  for(unsigned int hundredths{1}; hundredths <= 1'000; ++hundredths) {
    still.frame_time = hundredths / 100.0;
    for(size_t count{1}; count <= 16; ++count) {
      still.frames.resize(count);
      double const round{still.frame_time * static_cast<double>(count)};
      require(graphics::stroll(still, std::nextafter(round, 0.0)).frame == count - 1, "a stroller's round ended out of its frames");
      require(graphics::stroll(still, std::nextafter(round, std::numeric_limits<double>::infinity())).frame == 0, "a stroller's round didn't start again");
    }
  }
}

resources::scenery_stroller any_stroller(std::mt19937_64 &random) {
  /// One within the reader's bounds, its sizes spread from the least to the greatest
  auto whole{[&](int64_t const low, int64_t const high){return std::uniform_int_distribution<int64_t>{low, high}(random);}};
  auto spread{[&](double const low, double const high){return std::exp(std::uniform_real_distribution{std::log(low), std::log(high)}(random));}};
  auto const reach{static_cast<int64_t>(spread(1, 500'000))};
  bool const uneven{whole(0, 1) == 0};                                         // each point with a reach of its own, for long sides beside short ones
  std::vector<point> loop;
  int32_t constexpr furthest{std::numeric_limits<int32_t>::max() - 500'000};   // so that no point is past the world's edge
  point const middle{static_cast<int32_t>(whole(-furthest, furthest)), static_cast<int32_t>(whole(-furthest, furthest)), 0};
  for(auto count{whole(1, 64)}; count != 0; --count) {
    if(!loop.empty() && whole(0, 5) == 0) {
      loop.push_back(point{loop.back()});
      continue;
    }
    bool const climbs{!loop.empty() && whole(0, 5) == 0};
    auto const own_reach{uneven ? static_cast<int64_t>(spread(1, 500'000)) : reach};
    auto coordinate{[&](int32_t const centre){return static_cast<int32_t>(centre + whole(-own_reach, own_reach));}};
    loop.push_back({climbs ? loop.back().x : coordinate(middle.x), climbs ? loop.back().y : coordinate(middle.y), coordinate(middle.z)});
  }
  return {
    .loop{std::move(loop)},
    .speed{whole(0, 9) == 0 ? 0 : spread(1e-3, 100'000)},
    .start{whole(0, 2) == 0 ? 0 : spread(0.01, 1'000'000)},
    .frame_time{spread(0.01, 1'000)},
    .frames{std::vector<unsigned int>(static_cast<size_t>(whole(1, 16)))},
    .heading{static_cast<maths::angle>(whole(0, 65'535))},
  };
}

void property_checks() {
  std::mt19937_64 random{245};
  for(unsigned int n{0}; n != 3'000; ++n) {
    auto const stroller{any_stroller(random)};
    auto const loop{sides(stroller)};
    long double length{0};
    for(auto const &part : loop) length += part.length;
    bool const moves{stroller.speed > 0 && length > 0};
    auto clock{[&]{return std::uniform_real_distribution{0.0, n % 2 == 0 ? 1'000'000.0 : 100.0}(random);}};
    for(unsigned int i{0}; i != 40; ++i) {
      double const first{clock()};
      auto const now{graphics::stroll(stroller, first)};
      auto const again{graphics::stroll(stroller, first)};
      require(again.position == now.position && again.heading == now.heading && again.frame == now.frame, "a stroller changed with the clock stopped");
      require(std::ranges::any_of(loop, [&](side const &part){return from_side(part, now.position) <= 1;}), "a stroller left its loop");

      // Its frame and its side, at a time within a millisecond of the clock.
      auto near{[&](auto const &holds){return holds(0.0L) || holds(-0.001L) || holds(0.001L);}};
      long double const time{static_cast<long double>(first) + stroller.start};
      require(near([&](long double const late){
        return static_cast<size_t>(std::fmod(std::floor((time + late) / stroller.frame_time), static_cast<long double>(stroller.frames.size()))) == now.frame;
      }), "a stroller's frame was out of turn");
      if(moves) {
        auto on_side{[&](long double const at){
          long double left{std::fmod(std::max(at, 0.0L) * stroller.speed, length)};
          for(auto const &part : loop) {
            if(part.length > 0 && left < part.length) return fits(part, stroller.heading, now.heading);
            left -= part.length;
          }
          return false;
        }};
        // A fast walker on a short loop passes many sides in two milliseconds, so every place it is at in them is tried.
        bool followed{false};
        for(int step{0}; step <= 1'000 && !followed; ++step) followed = on_side(time + step * 1e-6L) || on_side(time - step * 1e-6L);
        require(followed, "a stroller faced away from its side");
      } else require(now.position == stroller.loop.front() && now.heading == stroller.heading, "a stroller with nowhere to go moved");

      // It never jumps, a little later or much later, and whole laps bring it back.
      for(double const second : {std::min(first + 1.0 / 60, 1'000'000.0), clock()}) {
        auto const then{graphics::stroll(stroller, second)};
        require(apart(now.position, then.position, 2) <= stroller.speed * std::abs(second - first) + 1e-6, "a stroller jumped");
        if(!moves) continue;
        long double const covered{(static_cast<long double>(second) - first) * stroller.speed};
        long double const over{std::abs(std::remainder(covered, length))};
        require(apart(now.position, then.position, 2) <= over + 1e-6L, "a stroller was elsewhere after whole laps");
      }
    }
    for(double const late : {1'000'001.0, 1e9, 1e19, 1e100, 1e300, std::numeric_limits<double>::max()}) {
      auto const now{graphics::stroll(stroller, late)};
      require(now.frame < stroller.frames.size(), "a stroller showed no frame of its own, late");
      require(std::ranges::any_of(loop, [&](side const &part){return from_side(part, now.position) <= 1;}), "a stroller left its loop, late");
      require(now.heading == stroller.heading || std::ranges::any_of(loop, [&](side const &part){return part.length > 0 && fits(part, stroller.heading, now.heading);}),
              "a stroller faced along no side, late");
    }
  }
}

void refused(std::string_view const text, std::string_view const reason) {
  std::string const whole{"scenery 1\nmodel left\npoint 1  0 0 0\nmodel right\npoint 2  0 0 0\nmodel hut\nsolid 0 0 0  1 1 1\n"
    "model blind\nscreen 0 0 0  1 1 1\nmodel tent\nshelter 0 0 1  1 0 1  1 1 1  0 1 1\n" + std::string{text}};
  try {
    resources::parse_world_scenery(whole);
  } catch(std::invalid_argument const &error) {
    if(!std::string_view{error.what()}.contains(reason)) throw std::runtime_error{std::string{"a malformed stroller was refused for another reason: "} + error.what()};
    return;
  }
  throw std::runtime_error{std::string{"a malformed stroller was accepted: "} + std::string{text}};
}

void format_checks() {
  auto const scenery{resources::parse_world_scenery(
    "scenery 1\nmodel left\npoint 1  0 0 0\nmodel right\npoint 2  0 0 0\n"
    "stroll 90 140 250 45  left right left\nthrough 1 2 3\nthrough 1000001 2 3\n"
    "stroll -90 0 0 1  right\nthrough -2147483648 2147483647 0\n"
    "place left 0 0 0 0\n")};
  require(scenery.strollers.size() == 2 && scenery.pieces.size() == 1, "the strollers were misread");
  auto const &first{scenery.strollers[0]};
  require(first.speed == 140 && first.start == 2.5 && first.frame_time == 0.45 && first.heading == 16'384, "a stroller's numbers were misread");
  require(first.frames == std::vector{0u, 1u, 0u} && first.loop.size() == 2 && first.loop[1] == point{1'000'001, 2, 3}, "a stroller's frames or points were misread");
  require(scenery.strollers[1].heading == 49'152 && scenery.strollers[1].loop[0] == point{std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max(), 0},
          "the last stroller was misread");

  std::string points;
  for(unsigned int i{0}; i != 64; ++i) points += "through 0 0 0\n";
  std::string frames;
  for(unsigned int i{0}; i != 16; ++i) frames += " left";
  std::string const most{"stroll 0 100000 100000000 100000" + frames};
  resources::parse_world_scenery("scenery 1\nmodel left\npoint 1  0 0 0\n" + most + "\n" + points);
  refused(most + " left\nthrough 0 0 0\n", "16 frames");
  refused(most + "\n" + points + "through 0 0 0\n", "64 points");
  refused("stroll 0 1 0 1\n", "stroll takes");
  refused("stroll 0 100001 0 1  left\n", "speed");
  refused("stroll 0 -1 0 1  left\n", "speed");
  refused("stroll 0 1 100000001 1  left\n", "start");
  refused("stroll 0 1 -1 1  left\n", "start");
  refused("stroll 0 1 0 0  left\n", "frame's time");
  refused("stroll 0 1 0 100001  left\n", "frame's time");
  refused("stroll 361 1 0 1  left\n", "heading");
  refused("stroll 0 1 0 1  nobody\n", "no model is named");
  for(std::string const model : {"hut", "blind", "tent"}) refused("stroll 0 1 0 1  " + model + "\nthrough 0 0 0\n", "no boxes");
  refused("stroll 0 1 0 1  left\n", "no point");
  refused("stroll 0 1 0 1  left\nplace left 0 0 0 0\n", "no point");
  refused("through 0 0 0\n", "follows the stroller");
  refused("stroll 0 1 0 1  left\nthrough 0 0 0\nplace left 0 0 0 0\nthrough 0 0 0\n", "follows the stroller");
  refused("stroll 0 1 0 1  left\nthrough 0 0\n", "position x y z");
  refused("stroll 0 1 0 1  left\nthrough 0 0 0\nthrough 0 1000001 0\n", "1000000 apart");
  refused("stroll 0 1 0 1  left\nthrough -2147483648 0 0\nthrough 2147483647 0 0\n", "1000000 apart");
  refused("stroll 0 1 0 1  left\nthrough 0 0 0\nthrough 0 0 900000\nthrough 0 0 1800000\n", "from its first");
}

} // anonymous namespace

int main() {
  try {
    format_checks();
    standing_checks();
    walking_checks();
    slow_checks();
    short_lap_checks();
    uneven_checks();
    frame_checks();
    property_checks();
  } catch(std::exception const &error) {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
