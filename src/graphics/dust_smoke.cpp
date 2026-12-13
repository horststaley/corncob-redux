#include "dust_smoke.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include "game/timing.h"
#include "graphics/clouds.h"

namespace corncob::graphics {

namespace {

// Seconds the longest-lasting puff of a vehicle's dust lasts, and the aircraft's smoke trail.
double constexpr longest_dust{2.2};
double constexpr trail_life{3.0};

uint32_t scramble(uint32_t value) noexcept {
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  value ^= value >> 16;
  return value;
}

// A puff's own stream of numbers, the same whenever it is asked for.
class sequence {
private:
  uint32_t state;

public:
  explicit sequence(uint32_t const seed) noexcept : state{seed} {}
  double next() noexcept {
    state += 0x9e3779b9u;
    return scramble(state) / 4294967296.0;
  }
  double between(double const low, double const high) noexcept {return low + (high - low) * next();}
};

uint32_t puff_seed(uint32_t const source, int64_t const index) noexcept {
  return scramble(source ^ scramble(static_cast<uint32_t>(index) * 0x8da6b343u ^ static_cast<uint32_t>(index >> 32) * 0xd8163841u));
}

double smoothstep(double const low, double const high, double const value) noexcept {
  double const t{std::clamp((value - low) / (high - low), 0.0, 1.0)};
  return t * t * (3 - 2 * t);
}

std::array<double, 3> blend(std::array<double, 3> const &from, std::array<double, 3> const &to, double const amount) noexcept {
  return {from[0] + (to[0] - from[0]) * amount, from[1] + (to[1] - from[1]) * amount, from[2] + (to[2] - from[2]) * amount};
}

std::array<double, 3> levels(render::rgba_pixel const &colour) noexcept {
  return {static_cast<double>(colour.red), static_cast<double>(colour.green), static_cast<double>(colour.blue)};
}

// Calls emit(index, age) for each puff a source puts out every `period` seconds on the game's clock that is younger
// than `life` at `seconds`, oldest first.
template<typename Emit>
void emissions(double const period, double const life, double const seconds, Emit &&emit) {
  auto const newest{static_cast<int64_t>(std::floor(seconds / period))};
  auto const oldest{static_cast<int64_t>(std::floor((seconds - life) / period)) + 1};
  for(int64_t index{oldest}; index <= newest; ++index) {
    double const age{seconds - static_cast<double>(index) * period};
    if(age >= 0 && age < life) emit(index, age);
  }
}

// How far a puff has risen after `age` seconds, rising at `speed` world units a second at first and slowing over
// `slowing` seconds.
double risen(double const speed, double const slowing, double const age) noexcept {
  return speed * slowing * (1 - std::exp(-age / slowing));
}

// Dust raised from a ground of this colour: a little darker and greyer than it, so that it shows over its own ground.
std::array<double, 3> dust_colour(render::rgba_pixel const &ground) noexcept {
  auto const own{levels(ground)};
  return blend({own[0] * 0.85, own[1] * 0.85, own[2] * 0.85}, {184, 172, 152}, 0.4);
}

// How far something going at `before` and then `after` world units a second can have gone in `seconds`, with room to
// spare: further is a jump, through a portal or to another mission's start, not a path.
double reach(vec3<double> const &before, vec3<double> const &after, double const seconds) noexcept {
  return std::max(before.length(), after.length()) * seconds * 2 + 2'000;
}

bool paved(std::span<paving const> const runways, vec3<double> const &position) noexcept {
  return std::ranges::any_of(runways, [&](paving const &runway){
    return std::abs(position.x - runway.centre.x) < runway.extents.x && std::abs(position.y - runway.centre.y) < runway.extents.y;
  });
}

// A bomb's crater, which smokes: a crater placed with the scenery, such as the Slalom's pond, does not. Nor does a
// planted charge's, marked special, whose timer the game holds still so that it never fades; its explosion's smoke is
// its own.
bool blast_crater(world::placed_object const &object) noexcept {
  return object.has(world::object_flag::present) && object.type == world::object_type::crater && object.pose == world::model_pose::blast_crater
         && !object.has(world::object_flag::special);
}

} // anonymous namespace

bool sandy(render::rgba_pixel const &ground) noexcept {
  /// Sand is pale, as White Sands' gypsum is, or not dark with a hue from red-pink to yellow; grass, ice and magenta are not
  double const red{ground.red / 255.0};
  double const green{ground.green / 255.0};
  double const blue{ground.blue / 255.0};
  double const brightest{std::max({red, green, blue})};
  double const darkest{std::min({red, green, blue})};
  if(brightest < 0.45) return false;
  double const saturation{(brightest - darkest) / brightest};
  if(saturation <= 0.2 && brightest >= 0.75) return true;
  if(brightest == darkest) return false;
  double hue{0};
  if(brightest == red) {
    hue = 60 * (green - blue) / (brightest - darkest);
  } else if(brightest == green) {
    hue = 60 * (2 + (blue - red) / (brightest - darkest));
  } else {
    hue = 60 * (4 + (red - green) / (brightest - darkest));
  }
  if(hue < 0) hue += 360;
  return hue <= 62 || hue >= 340;
}

render::rgba_pixel ground_colour(world::theatre const &theatre, vec3<double> const &position) noexcept {
  /// As scene_renderer's palette unpacks the ground of the tile there, or the EGA green where it has no colours
  auto tile{[](double const value){
    return static_cast<unsigned int>(std::clamp(static_cast<int64_t>(std::floor((value - world::theatre::origin) / world::theatre::tile_size)), int64_t{0}, int64_t{7}));
  }};
  uint64_t packed{0};
  for(auto const byte : theatre.tiles[tile(position.y) * world::theatre::columns + tile(position.x)].packed_colours) packed = (packed << 8) | byte;
  if(packed == 0) return {0, 170, 0};
  auto component{[packed](unsigned int const shift){
    unsigned int const value{static_cast<unsigned int>((packed >> shift) & 63u)};
    return static_cast<uint8_t>((value << 2) | (value >> 4));
  }};
  return {component(14), component(8), component(2)};
}

void smoke_memory::observe(world::theatre const &theatre, std::span<paving const> const runways, std::optional<aircraft_wake> const &wake,
                           double const seconds, std::span<unsigned int const> const burning) {
  /// Samples between this frame and the last on the grid, so that frames at other times give the same path
  if(last && seconds < *last) {
    *this = {};
  }
  // A frame follows on from the last unless frames went unobserved between them.
  bool const follows{last && !lapsed};
  // The same aircraft going on from where it was: not another one boarded or taken over, nor a jump.
  bool const continuous{follows && last_wake && wake && wake->aircraft == last_wake->aircraft && seconds - *last <= 1.0
                        && (wake->position - last_wake->position).length() <= reach(last_wake->velocity, wake->velocity, seconds - *last)};
  auto const newest{static_cast<int64_t>(std::floor(seconds / step))};
  // Without the aircraft, left or lost, its path is kept as long as its trails could last.
  if(wake) {
    int64_t index{continuous ? static_cast<int64_t>(std::floor(*last / step)) + 1 : newest};
    // A path that breaks off is kept apart, so that what was put out along it fades where it was.
    if(!samples.empty() && (!continuous || index != first + static_cast<int64_t>(samples.size()))) {
      // The new path takes up from the step after the broken one, which keeps its own last step. The steps between,
      // which the memory has not, are kept as they were drawn, where the aircraft would have been on its present course,
      // so that they stay where they were put.
      if(!continuous) index = std::max(first + static_cast<int64_t>(samples.size()), newest - static_cast<int64_t>(std::ceil(span / step)));
      left.push_back({first, std::exchange(samples, {})});
      if(left.size() > most_paths) left.erase(left.begin());
    }
    if(samples.empty()) first = index;
    for(; index <= newest; ++index) {
      double const at{static_cast<double>(index) * step};
      double const share{continuous && seconds > *last ? std::clamp((at - *last) / (seconds - *last), 0.0, 1.0) : 1.0};
      auto const &before{continuous ? *last_wake : *wake};
      // With no last frame to go from, the step before this frame is where the aircraft was on its present course.
      auto const back{continuous ? vec3<double>{0, 0, 0} : wake->velocity * (seconds - at)};
      auto between{[share](vec3<double> const &from, vec3<double> const &to){return from + (to - from) * share;}};
      samples.push_back({
        .position{between(before.position, wake->position) - back},
        .velocity{between(before.velocity, wake->velocity)},
        .wheels{between(before.wheels[0], wake->wheels[0]) - back, between(before.wheels[1], wake->wheels[1]) - back},
        .damage{share < 0.5 ? before.damage : wake->damage},
        .on_ground{share < 0.5 ? before.on_ground : wake->on_ground},
        .runway{share < 0.5 ? before.runway : wake->runway},
      });
    }
  }
  auto const oldest{newest - static_cast<int64_t>(std::ceil(span / step))};
  while(!samples.empty() && first < oldest) {
    samples.pop_front();
    ++first;
  }
  for(auto &broken : left) {
    while(!broken.samples.empty() && broken.first < oldest) {
      broken.samples.pop_front();
      ++broken.first;
    }
  }
  std::erase_if(left, [](path const &broken){return broken.samples.empty();});
  // A touchdown: the wheels on the ground that were not in the last frame, as hard as they press and as fast as it goes.
  if(continuous && !last_wake->on_ground && wake->on_ground) {
    double const speed{std::hypot(wake->velocity.x, wake->velocity.y) / 100};
    remembered.push_back({
      .seconds{seconds},
      .position{(wake->wheels[0] + wake->wheels[1]) * 0.5},
      .velocity{vec3<double>{wake->velocity}},
      .across{(wake->wheels[0] - wake->wheels[1]) * 0.5},
      .strength{std::clamp(0.45 + wake->compression + speed / 150, 0.0, 1.0)},
      // Where it touched down, to the centimetre, as well as when: two in one step of the clock, a bounce, differ.
      .seed{puff_seed(0x70c4d0u ^ scramble(static_cast<uint32_t>(static_cast<int64_t>(std::floor(wake->position.x)))
                                           ^ scramble(static_cast<uint32_t>(static_cast<int64_t>(std::floor(wake->position.y))))), newest)},
      .touchdown{true},
      .runway{wake->runway},
    });
  }
  // An explosion: one in a slot that showed none in the last frame, or a new one there, whose timer, which counts down
  // from its start, has gone up since, or which came after the one shown there must have gone, its timer run out, as
  // after frames that did not draw the look.
  std::vector<std::pair<unsigned int, uint16_t>> shown;
  for(unsigned int index{0}; index != theatre.objects.size(); ++index) {
    auto const &object{theatre.objects[index]};
    if(object.type != world::object_type::explosion || !object.has(world::object_flag::present)) continue;
    shown.emplace_back(index, object.timer);
    auto const seen{std::ranges::find(exploding, index, &std::pair<unsigned int, uint16_t>::first)};
    if(seen != exploding.end() && object.timer <= seen->second && seconds - *last <= (seen->second + 2) * game::timing::seconds_per_step) continue;
    remembered.push_back({
      .seconds{seconds},
      .position{vec3<double>{object.position}},
      .velocity{0, 0, 0},
      .across{0, 0, 0},
      .strength{1},
      .seed{puff_seed(0xe8b105u ^ index, newest)},
      .touchdown{false},
      .runway{false},
    });
  }
  exploding = std::move(shown);
  // Wrecks burning at rest and bomb craters: when each was first seen, so that its plume rises from then. One seen
  // before keeps its time; a crater whose timer, which counts down from its lifetime, has gone up is another. One first
  // seen in a frame that follows on from none, or after frames that did not draw the look, may have burned for as long
  // as it might, its plume whole.
  std::vector<fire> lit;
  auto note{[&](unsigned int const slot, bool const crater, uint16_t const timer){
    auto const before{std::ranges::find_if(fires, [&](fire const &item){return item.slot == slot && item.crater == crater && (!crater || timer <= item.timer);})};
    lit.push_back({slot, crater, timer, before != fires.end() ? before->since : follows ? seconds : -std::numeric_limits<double>::infinity()});
  }};
  for(auto const index : burning) {
    if(index < theatre.objects.size() && theatre.objects[index].velocity == maths::fixed_vector{0, 0, 0}) note(index, false, 0);
  }
  for(unsigned int index{0}; index != theatre.objects.size(); ++index) {
    auto const &object{theatre.objects[index]};
    if(blast_crater(object)) note(index, true, object.timer);
  }
  fires = std::move(lit);
  // Vehicles and burning fragments: the puffs each puts out on its grid of the clock since the last frame, where it was
  // between the two; for one not seen going there, those it would have put out before on its present course. A vehicle
  // puts out puffs the more often the faster it goes, halving their period up to three times so that they still
  // overlap at the 30 to 230 m/s the original's vehicles drive at, and its trail is about 200 m at most; it keeps one
  // speed for long stretches, so its period rarely changes. It raises dust from sand, not from a runway's paving.
  // The same source seen before, but not in the last frame, is given none of the puffs it put out by then a second
  // time; one that jumped, or another in its slot, is a new source. A fragment's timer counts down from its start, as an
  // explosion's does, so one whose timer has gone up is another put out in the same slot. A vehicle's is not kept so,
  // but a new one stands still where it is launched, putting out nothing in its first frame.
  for(unsigned int index{0}; index != theatre.objects.size(); ++index) {
    auto const &object{theatre.objects[index]};
    bool const fragment{object.type == world::object_type::incendiary_fragment};
    if(!object.has(world::object_flag::present)
       || (!fragment && object.type != world::object_type::ground_vehicle && object.type != world::object_type::rescue_van)) continue;
    vec3<double> const position{vec3<double>{object.position}};
    vec3<double> const velocity{vec3<double>{object.velocity} / game::timing::seconds_per_step};
    auto before{std::ranges::find(tracks, index, &track::slot)};
    bool const same{before != tracks.end() && before->type == object.type && (!fragment || object.timer <= before->timer)
                    && (position - before->position).length() <= reach(before->velocity, velocity, seconds - before->seen)};
    bool const going{same && follows && before->seen == *last && seconds - *last <= 1.0};
    track const previous{before != tracks.end() ? *before : track{}};
    track const current{.slot{index}, .type{object.type}, .position{vec3<double>{position}}, .velocity{vec3<double>{velocity}}, .seen{seconds},
                        .timer{object.timer}};
    if(before != tracks.end()) {
      *before = current;
    } else {
      tracks.push_back(current);
    }
    double const speed{std::hypot(velocity.x, velocity.y)};
    if(!fragment && speed < 100) continue;
    int const halvings{fragment ? 0 : std::clamp(static_cast<int>(std::ceil(std::log2(speed / 4'000))), 0, 3)};
    double const period{fragment ? 0.04 : 0.03 / (1 << halvings)};
    double const life{fragment ? 1.0 : std::min(longest_dust, 20'000 / speed)};
    uint32_t const source{fragment ? scramble(0x1f0a6au ^ index) : scramble(0x7e41c1u ^ index ^ static_cast<uint32_t>(halvings) << 24)};
    auto const latest{static_cast<int64_t>(std::floor(seconds / period))};
    auto tick{static_cast<int64_t>(std::floor((going ? *last : same ? std::max(previous.seen, seconds - life) : seconds - life) / period)) + 1};
    for(; tick <= latest; ++tick) {
      double const at{static_cast<double>(tick) * period};
      if(seconds - at >= life) continue;
      double const share{going ? std::clamp((at - *last) / (seconds - *last), 0.0, 1.0) : 1.0};
      vec3<double> const was{going ? previous.position + (position - previous.position) * share : position - velocity * (seconds - at)};
      vec3<double> const moving{going ? previous.velocity + (velocity - previous.velocity) * share : velocity};
      std::array<double, 3> colour{78, 76, 73};
      if(!fragment) {
        if(std::hypot(moving.x, moving.y) < 100 || paved(runways, was)) continue;
        auto const ground{ground_colour(theatre, was)};
        if(!sandy(ground)) continue;
        colour = dust_colour(ground);
      }
      trailing.push_back({.seconds{at}, .position{vec3<double>{was}}, .velocity{vec3<double>{moving}}, .life{life}, .seed{puff_seed(source, tick)},
                          .colour{colour}, .dust{!fragment}});
    }
  }
  // Sources gone are kept as long as anything they put out could last.
  std::erase_if(tracks, [seconds](track const &item){return seconds - item.seen > longest_dust;});
  std::erase_if(trailing, [seconds](wisp const &item){return seconds - item.seconds >= item.life;});
  std::erase_if(remembered, [seconds](event const &item){return seconds - item.seconds > lasting;});
  if(remembered.size() > most_events) remembered.erase(remembered.begin(), remembered.end() - most_events);
  last = seconds;
  last_wake = wake;
  lapsed = false;
}

double smoke_memory::kindled(unsigned int const slot, bool const crater) const noexcept {
  auto const found{std::ranges::find_if(fires, [&](fire const &item){return item.slot == slot && item.crater == crater;})};
  return found != fires.end() ? found->since : -std::numeric_limits<double>::infinity();
}

smoke_memory::sample const *smoke_memory::at(int64_t const index) const noexcept {
  if(index < first || index >= first + static_cast<int64_t>(samples.size())) return nullptr;
  return &samples[static_cast<size_t>(index - first)];
}

smoke_memory::sample const *smoke_memory::left_at(size_t const path, int64_t const index) const noexcept {
  if(path >= left.size()) return nullptr;
  auto const &broken{left[left.size() - 1 - path]};
  if(index < broken.first || index >= broken.first + static_cast<int64_t>(broken.samples.size())) return nullptr;
  return &broken.samples[static_cast<size_t>(index - broken.first)];
}

std::vector<smoke_puff> dust_smoke_field(world::theatre const &theatre, std::span<unsigned int const> burning, smoke_memory const &memory,
                                         std::optional<aircraft_wake> const &wake, vec3<double> const &eye, double const seconds, double const range) {
  /// Each source puts out puffs on a fixed grid of the clock, each drawing its own numbers from its source and step
  std::vector<smoke_puff> result;
  auto const layer{theatre_clouds(theatre)};
  // Near the ground the wind blows at half its strength at the clouds' height.
  vec3<double> const wind{layer.wind_x * 0.5, layer.wind_y * 0.5, 0};
  auto near{[&](vec3<double> const &position, double const reach){
    return std::hypot(position.x - eye.x, position.y - eye.y) <= range + reach;
  }};
  auto add{[&](vec3<double> const &at, double const radius, double const squash, double const density, std::array<double, 3> const &colour,
               sequence &random){
    // Nothing sinks below the ground.
    vec3<double> centre{at};
    centre.z = std::max(centre.z, radius * squash * 0.4);
    if(density > 1.0 / 256) result.push_back({std::move(centre), radius, squash, std::min(density, 1.0), colour, random.between(0, 256)});
  }};

  // A burning wreck's plume, rising, leaning with the wind and spreading as it goes, black at first and greying; a fresh
  // bomb crater's thinner, paler smoke, which fades as the crater does.
  auto plume{[&](uint32_t const source, vec3<double> const &base, double const strength, bool const smoulder, double const since){
    double const period{smoulder ? 0.4 : 0.25};
    double const life{smoulder ? 12.0 : 18.0};
    double const start{smoulder ? 150.0 : 260.0};
    double const growth{smoulder ? 90.0 : 130.0};
    std::array<double, 3> const young{smoulder ? std::array<double, 3>{92, 88, 82} : std::array<double, 3>{30, 28, 27}};
    std::array<double, 3> const old{smoulder ? std::array<double, 3>{128, 124, 118} : std::array<double, 3>{88, 86, 84}};
    emissions(period, life, seconds, [&](int64_t const index, double const age){
      if(seconds - age < since) return;
      sequence random{puff_seed(source, index)};
      double const radius{start + growth * age * random.between(0.8, 1.2)};
      double const share{age / life};
      vec3<double> centre{base + wind * age};
      centre.z += risen(smoulder ? 320 : 650, 10, age);
      centre.x += random.between(-0.35, 0.35) * radius;
      centre.y += random.between(-0.35, 0.35) * radius;
      centre.z += random.between(-0.2, 0.2) * radius;
      double const density{(smoulder ? 0.55 : 0.85) * strength * smoothstep(0, 0.6, age) * (1 - smoothstep(0.45, 1, share)) * std::sqrt(start / radius)};
      add(centre, radius, 1, density, blend(young, old, smoothstep(0, 0.7, share)), random);
    });
  }};
  for(auto const index : burning) {
    if(index >= theatre.objects.size()) continue;
    auto const &object{theatre.objects[index]};
    vec3<double> const base{vec3<double>{object.position}};
    // The plume is drawn from where the wreck is now, so a wreck still moving, such as a generator orb collapsing, has
    // none until it comes to rest: otherwise the whole column would move with it.
    if(!near(base, 15'000) || object.velocity != maths::fixed_vector{0, 0, 0}) continue;
    plume(scramble(0x9a1e00u ^ index), {base.x, base.y, std::max(base.z, 0.0)}, 1, false, memory.kindled(index, false));
  }
  for(unsigned int index{0}; index != theatre.objects.size(); ++index) {
    auto const &object{theatre.objects[index]};
    if(!blast_crater(object)) continue;
    // A crater's timer runs down from its lifetime; its smoke thins out over the last 1500 steps of it.
    vec3<double> const position{vec3<double>{object.position}};
    double const strength{std::clamp(object.timer / 1500.0, 0.0, 1.0)};
    if(strength > 0 && near(position, 10'000)) plume(scramble(0xc4a7e4u ^ index), {position.x, position.y, 0}, strength, true, memory.kindled(index, true));
  }

  // What vehicles and burning fragments put out, as the memory has it: a vehicle's dust, starting behind it and spreading
  // low; a fragment's short wisp of smoke, rising.
  double const drift{wind.length() * longest_dust + 2'000};
  for(auto const &wisp : memory.wisps()) {
    double const age{seconds - wisp.seconds};
    if(age < 0 || age >= wisp.life || !near(wisp.position, drift)) continue;
    sequence random{wisp.seed};
    if(wisp.dust) {
      double const speed{std::hypot(wisp.velocity.x, wisp.velocity.y)};
      vec3<double> const along{wisp.velocity.x / speed, wisp.velocity.y / speed, 0};
      double const radius{220 + 380 * age * random.between(0.8, 1.2)};
      vec3<double> centre{wisp.position - along * 250 + wind * age};
      centre.x += random.between(-0.3, 0.3) * radius;
      centre.y += random.between(-0.3, 0.3) * radius;
      centre.z = radius * 0.4 + 60 * age;
      double const amount{std::min(1.0, speed / 800)};
      add(centre, radius, 0.6, 0.55 * amount * smoothstep(0, 0.05, age) * (1 - smoothstep(0.3, 1, age / wisp.life)), wisp.colour, random);
    } else {
      double const radius{60 + 200 * age};
      vec3<double> centre{wisp.position + wind * age};
      centre.z += 150 * age;
      add(centre, radius, 1, 0.5 * (1 - age), wisp.colour, random);
    }
  }

  // The player's aircraft: smoke trailing behind it once damaged, thicker and darker the more it is, and dust from its
  // wheels as it rolls. Each puff starts where the aircraft was at its step of the clock, as the memory has it, or, before
  // the memory reaches, where it would have been on its present course. Once the aircraft is left or lost, only what
  // the memory has of its path. Paths that broke off, such as the last aircraft's, go on putting out what they put out,
  // each step from the newest path that has it, with the same seeds, so that nothing changes as a path breaks off; the
  // present course is not taken back over their steps.
  // Its trails reach back to where it was 3 seconds ago, which the memory has, or as far as it flew in them.
  auto const trailed{[&]{
    if(wake && near(wake->position, trail_life * wake->velocity.length() + 5'000)) return true;
    auto const newest{static_cast<int64_t>(std::floor(seconds / smoke_memory::step))};
    for(auto index{newest - static_cast<int64_t>(std::ceil(trail_life / smoke_memory::step))}; index <= newest; ++index) {
      if(auto const *const sample{memory.at(index)}; sample && near(sample->position, 5'000)) return true;
      for(size_t path{0}; path != memory.left_paths(); ++path) {
        if(auto const *const sample{memory.left_at(path, index)}; sample && near(sample->position, 5'000)) return true;
      }
    }
    return false;
  }};
  if(trailed()) {
    auto each{[&](int64_t const index, double const age, auto const &put){
      auto const *sample{memory.at(index)};
      for(size_t path{0}; !sample && path != memory.left_paths(); ++path) sample = memory.left_at(path, index);
      if(sample) {
        put(*sample);
      } else if(wake) {
        auto const back{wake->velocity * age};
        put(smoke_memory::sample{wake->position - back, vec3<double>{wake->velocity}, {wake->wheels[0] - back, wake->wheels[1] - back}, wake->damage,
                                 wake->on_ground, wake->runway});
      }
    }};
    emissions(smoke_memory::step, trail_life, seconds, [&](int64_t const index, double const age){
      each(index, age, [&](smoke_memory::sample const &sample){
        double const damage{std::clamp((static_cast<double>(sample.damage) - 1) / 24, 0.0, 1.0)};
        if(damage <= 0) return;
        sequence random{puff_seed(0x5a0c3du, index)};
        double const radius{(80 + 160 * damage) + (120 + 160 * damage) * age * random.between(0.8, 1.2)};
        vec3<double> centre{sample.position + wind * age};
        centre.z += 100 * age;
        centre.x += random.between(-0.25, 0.25) * radius;
        centre.y += random.between(-0.25, 0.25) * radius;
        centre.z += random.between(-0.25, 0.25) * radius;
        double const density{(0.25 + 0.6 * damage) * smoothstep(0, 0.1, age) * (1 - smoothstep(0.3, 1, age / trail_life))};
        add(centre, radius, 1, density, blend({150, 148, 145}, {32, 30, 29}, damage), random);
      });
    });
    double constexpr dust_life{2.5};
    emissions(smoke_memory::step, dust_life, seconds, [&](int64_t const index, double const age){
      each(index, age, [&](smoke_memory::sample const &sample){
        double const speed{std::hypot(sample.velocity.x, sample.velocity.y)};
        if(!sample.on_ground || speed < 400) return;
        sequence random{puff_seed(0xd057u, index)};
        for(auto const &wheel : sample.wheels) {
          auto const ground{ground_colour(theatre, wheel)};
          double const surface{sample.runway ? 0.35 : sandy(ground) ? 1.0 : 0.6};
          double const amount{surface * std::clamp((speed - 400) / 3500, 0.0, 1.0)};
          double const radius{200 + 260 * age * random.between(0.8, 1.2)};
          vec3<double> centre{wheel + wind * age};
          centre.x += random.between(-0.3, 0.3) * radius;
          centre.y += random.between(-0.3, 0.3) * radius;
          centre.z = wheel.z + radius * 0.35 + 50 * age;
          double const density{0.5 * amount * smoothstep(0, 0.1, age) * (1 - smoothstep(0.25, 1, age / dust_life))};
          add(centre, radius, 0.55, density, dust_colour(ground), random);
        }
      });
    });
  }

  // What the memory keeps: a touchdown's burst of dust, or of tyre smoke on a runway, and an explosion's smoke, each
  // put out over its first moments, then drifting, spreading and fading where it happened.
  for(auto const &event : memory.events()) {
    if(!near(event.position, 20'000)) continue;
    double const since{seconds - event.seconds};
    if(since < 0) continue;
    if(event.touchdown) {
      auto const ground{ground_colour(theatre, event.position)};
      auto const colour{event.runway ? blend(dust_colour(ground), {206, 205, 203}, 0.5) : dust_colour(ground)};
      double const strength{event.strength * (event.runway ? 0.7 : 1.0)};
      // Puffs under each wheel along its first moments on the ground, billowing up and out.
      double constexpr life{5.0};
      for(unsigned int n{0}; n != 20; ++n) {
        sequence random{puff_seed(event.seed, n)};
        double const after{n / 2 * 0.05};
        double const age{since - after};
        if(age < 0 || age >= life) continue;
        double const radius{200 + 450 * std::sqrt(age) * random.between(0.8, 1.2)};
        vec3<double> centre{event.position + event.velocity * after + event.across * ((n & 1u) != 0 ? 1.0 : -1.0) + wind * age};
        centre.x += random.between(-0.4, 0.4) * radius;
        centre.y += random.between(-0.4, 0.4) * radius;
        centre.z = event.position.z + radius * 0.4 + 60 * age;
        add(centre, radius, 0.6, 0.65 * strength * smoothstep(0, 0.08, age) * (1 - smoothstep(0.2, 1, age / life)), colour, random);
      }
    } else {
      double constexpr life{22.0};
      for(unsigned int n{0}; n != 9; ++n) {
        sequence random{puff_seed(event.seed, n)};
        double const age{since - n * 0.15};
        if(age < 0 || age >= life) continue;
        double const radius{250 + 150 * age * random.between(0.8, 1.2)};
        vec3<double> centre{event.position + wind * age};
        centre.x += random.between(-0.5, 0.5) * radius;
        centre.y += random.between(-0.5, 0.5) * radius;
        centre.z = std::max(event.position.z, 0.0) + risen(350, 8, age) + random.between(-0.3, 0.3) * radius;
        double const density{0.75 * event.strength * smoothstep(0, 0.4, age) * (1 - smoothstep(0.35, 1, age / life)) * std::sqrt(250 / radius)};
        add(centre, radius, 1, density, blend({42, 40, 39}, {104, 102, 99}, smoothstep(0, 0.7, age / life)), random);
      }
    }
  }
  return result;
}

smoke_frame frame_dust_smoke(world::theatre const &theatre, colour_table const &palette, channel_tables const &effects, std::span<smoke_puff const> puffs,
                             maths::world_position const &eye, maths::rotation const &rotation, vec3<double> const &sunlight, bool const sun_lighting,
                             double const draw_distance) {
  /// Puffs from the eye in model units, half world units, thinned where they come about the eye itself
  auto const layer{theatre_clouds(theatre)};
  smoke_frame result;
  double const visible{smoke_frame::visible(draw_distance)};
  result.fade_end = visible * 0.5;
  result.fade_start = result.fade_end * 2 / 3;
  view_point const origin{eye};
  result.ground = -origin.z * 0.5;
  // Night stays dark: dust and smoke take the night's dimness, as faces do.
  double const shade{layer.dark ? 0.32 : 1.0};
  for(auto const &puff : puffs) {
    auto const offset{(puff.centre - origin) * 0.5};
    double const radius{puff.radius * 0.5};
    // A puff about the eye, such as a trail's newest seen from the cockpit, would fill the view.
    double const density{puff.density * smoothstep(radius, radius * 2.5 + 150, offset.length())};
    if(density <= 1.0 / 256 || offset.length() - radius > result.fade_end) continue;
    view_point centre;
    for(unsigned int i{0}; i != 3; ++i) centre[i] = (rotation.rows[i].x * offset.x + rotation.rows[i].y * offset.y + rotation.rows[i].z * offset.z) / 32768.0;
    result.puffs.push_back({view_point{offset}, std::move(centre), radius, puff.squash, density,
                            {puff.colour[0] * shade, puff.colour[1] * shade, puff.colour[2] * shade}, puff.seed});
  }
  result.effects = effects;
  if(sun_lighting) {
    // Lit as the clouds are, by the theatre-wide sky's sunlight or moonlight, but softer still: smoke is thin.
    auto lit{palette};
    lit[11] = layer.sky;
    auto const sun{theatre_light(theatre, lit, sunlight)};
    result.light = sun.direction;
    for(unsigned int channel{0}; channel != 3; ++channel) {
      result.ambient[channel] = 0.6 + 0.4 * sun.ambient[channel];
      result.diffuse[channel] = 0.55 * sun.diffuse[channel];
    }
    result.brightest = sun.brightest;
  } else if(layer.dark) {
    result.ambient = {0.9, 0.9, 0.9};
    result.diffuse = {0.1, 0.1, 0.1};
    result.brightest = 1;
  } else {
    result.ambient = {0.74, 0.74, 0.76};
    result.diffuse = {0.3, 0.29, 0.28};
  }
  return result;
}

} // namespace corncob::graphics
