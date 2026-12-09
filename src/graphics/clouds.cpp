#include "clouds.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include "render/palette.h"

namespace corncob::graphics {

namespace {

uint32_t scramble(uint32_t value) noexcept {
  value ^= value >> 16;
  value *= 0x7feb352du;
  value ^= value >> 15;
  value *= 0x846ca68bu;
  value ^= value >> 16;
  return value;
}

// A cell's own stream of numbers, the same wherever and whenever it is asked for.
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

uint32_t cell_seed(uint32_t const seed, int64_t const column, int64_t const row) noexcept {
  return scramble(seed ^ scramble(static_cast<uint32_t>(column) * 0x8da6b343u ^ static_cast<uint32_t>(row) * 0xd8163841u));
}

render::rgba_pixel mix(render::rgba_pixel const &from, render::rgba_pixel const &to, double const amount) noexcept {
  auto channel{[amount](uint8_t const a, uint8_t const b){return static_cast<uint8_t>(std::lround(a + (b - a) * amount));}};
  return {channel(from.red, to.red), channel(from.green, to.green), channel(from.blue, to.blue)};
}

} // anonymous namespace

cloud_layer theatre_clouds(world::theatre const &theatre) {
  /// The whole theatre's sky decides its clouds, so that they stay put as the eye crosses tiles whose palettes differ
  uint64_t red{0};
  uint64_t green{0};
  uint64_t blue{0};
  uint64_t coloured{0};
  uint32_t seed{0x811c9dc5u};
  auto hash{[&seed](uint32_t const value){seed = scramble(seed ^ value) * 0x01000193u;}};
  for(auto const &tile : theatre.tiles) {
    uint64_t packed{0};
    for(auto const byte : tile.packed_colours) packed = (packed << 8) | byte;
    hash(static_cast<uint32_t>(packed) ^ static_cast<uint32_t>(packed >> 32) * 0x9e3779b9u);
    // Tiles without colours of their own fall back to the EGA sky, so the theatre's own colours decide when it has any.
    if(packed == 0) continue;
    auto component{[packed](unsigned int const shift){
      unsigned int const value{static_cast<unsigned int>((packed >> shift) & 63u)};
      return static_cast<unsigned int>((value << 2) | (value >> 4));
    }};
    // As scene_renderer's palette unpacks each tile's sky.
    red += component(32);
    green += component(26);
    blue += component(20);
    ++coloured;
  }
  if(coloured == 0) {
    auto const &sky{render::ega_palette[11]};
    red = sky.red;
    green = sky.green;
    blue = sky.blue;
    coloured = 1;
  }
  bool const dark{((red / coloured) >> 2) + ((green / coloured) >> 2) + ((blue / coloured) >> 2) <= 48};
  hash(theatre.sky.sun_angle);
  hash(theatre.sky.sun_colour);
  hash(theatre.sky.stars ? 1u : 0u);
  hash(theatre.environment.sea_level_density);
  hash(theatre.environment.atmosphere_height);
  cloud_layer result;
  result.seed = seed;
  result.dark = dark;
  result.sky = {static_cast<uint8_t>(red / coloured), static_cast<uint8_t>(green / coloured), static_cast<uint8_t>(blue / coloured)};
  // Day skies are a third covered, alien ones with stars by day less, night skies hold only a few, and thin air fewer.
  double cover{dark ? 0.06 : 0.34};
  if(theatre.sky.stars && !dark) cover *= 0.6;
  cover *= std::clamp(theatre.environment.sea_level_density / 5957.0, 0.0, 1.0);
  result.cover = cover < 0.01 ? 0.0 : cover;
  sequence random{seed};
  result.base = random.between(100'000, 150'000);
  double const speed{random.between(400, 800)};
  double const heading{random.between(0, 2 * std::numbers::pi)};
  result.wind_x = speed * std::cos(heading);
  result.wind_y = speed * std::sin(heading);
  return result;
}

std::vector<cloud_puff> cloud_field(cloud_layer const &layer, vec3<double> const &eye, double const seconds, double const range) {
  /// Each cloud is a core, a ring of lower puffs around it and rounded puffs on top, all from its cell's numbers
  std::vector<cloud_puff> result;
  if(layer.cover <= 0) return result;
  double constexpr cell{cloud_layer::cell_size};
  double const drift_x{layer.wind_x * seconds};
  double const drift_y{layer.wind_y * seconds};
  auto const reach{static_cast<int64_t>(std::ceil(range / cell)) + 1};
  auto const column{static_cast<int64_t>(std::floor((eye.x - drift_x) / cell))};
  auto const row{static_cast<int64_t>(std::floor((eye.y - drift_y) / cell))};
  for(int64_t i{column - reach}; i <= column + reach; ++i) {
    for(int64_t j{row - reach}; j <= row + reach; ++j) {
      sequence random{cell_seed(layer.seed, i, j)};
      if(random.next() >= layer.cover) continue;
      double const x{(static_cast<double>(i) + random.between(0.2, 0.8)) * cell + drift_x};
      double const y{(static_cast<double>(j) + random.between(0.2, 0.8)) * cell + drift_y};
      if(std::hypot(x - eye.x, y - eye.y) > range) continue;
      double const size{random.between(40'000, 105'000)};
      double const height{size * random.between(0.75, 1.2)};
      double const base{layer.base + random.between(-6'000, 6'000)};
      double const stretch{random.between(1.0, 1.5)};
      double const heading{random.between(0, 2 * std::numbers::pi)};
      double const along_x{std::cos(heading)};
      double const along_y{std::sin(heading)};
      // The height the cloud's lighting runs up to: its top puffs' tops, or its core's if that rises higher.
      double top{base + height};
      // A puff at (u, v) across the cloud, stretched along its heading.
      auto place{[&](double const u, double const v, double const z, double const radius, double const squash, double const density){
        double const across{u * stretch};
        result.push_back({
          .centre{x + across * along_x - v * along_y, y + across * along_y + v * along_x, z},
          .radius{radius},
          .squash{squash},
          .base{base},
          .top{top},
          .density{density},
          .seed{random.between(0, 256)},
        });
      }};
      double const core{size * random.between(0.5, 0.62)};
      double const core_squash{random.between(0.6, 0.72)};
      top = std::max(top, base + 2 * core * core_squash);
      place(0, 0, base + core * core_squash, core, core_squash, random.between(0.8, 1.0));
      auto const ring{7 + static_cast<int>(random.next() * 5)};
      double const phase{random.between(0, 2 * std::numbers::pi)};
      for(int n{0}; n != ring; ++n) {
        double const angle{phase + 2 * std::numbers::pi * n / ring + random.between(-0.3, 0.3)};
        double const distance{size * random.between(0.45, 0.72)};
        double const radius{size * random.between(0.26, 0.4)};
        double const squash{random.between(0.6, 0.78)};
        // Drawn in this order on every compiler, not left to the order of a call's arguments.
        double const lift{random.between(1.0, 1.15)};
        double const density{random.between(0.6, 0.95)};
        place(distance * std::cos(angle), distance * std::sin(angle), base + radius * squash * lift, radius, squash, density);
      }
      auto const tops{3 + static_cast<int>(random.next() * 4)};
      for(int n{0}; n != tops; ++n) {
        double const angle{random.between(0, 2 * std::numbers::pi)};
        double const distance{size * random.between(0.0, 0.45)};
        double const radius{size * random.between(0.22, 0.36)};
        double const squash{random.between(0.85, 1.0)};
        place(distance * std::cos(angle), distance * std::sin(angle), base + height - radius * squash, radius, squash, random.between(0.7, 1.0));
      }
    }
  }
  return result;
}

cloud_frame frame_clouds(world::theatre const &theatre, colour_table const &palette, channel_tables const &effects, maths::world_position const &eye,
                         double const seconds, maths::rotation const &rotation, vec3<double> const &sunlight, bool const sun_lighting,
                         double const draw_distance) {
  /// Puffs from the eye in model units, half world units, as the scene places everything else
  auto const layer{theatre_clouds(theatre)};
  cloud_frame result;
  // They fade out by the field's range, or by the draw distance where that is nearer, over the same share of it.
  double const visible{draw_distance > 0 ? std::min(cloud_frame::range, draw_distance * 100'000) : cloud_frame::range};
  result.fade_end = visible * 0.5;
  result.fade_start = result.fade_end * 32 / 45;
  view_point const origin{eye};
  for(auto const &puff : cloud_field(layer, origin, seconds, visible + cloud_frame::reach)) {
    auto const offset{(puff.centre - origin) * 0.5};
    view_point centre;
    for(unsigned int i{0}; i != 3; ++i) centre[i] = (rotation.rows[i].x * offset.x + rotation.rows[i].y * offset.y + rotation.rows[i].z * offset.z) / 32768.0;
    result.puffs.push_back({view_point{offset}, view_point{centre}, puff.radius * 0.5, puff.squash, (puff.base - origin.z) * 0.5, (puff.top - origin.z) * 0.5, puff.density, puff.seed});
  }
  // The whole theatre's sky, as decides whether it is night, so that the clouds keep their colour from tile to tile.
  auto const &sky{layer.sky};
  result.effects = effects;
  if(layer.dark) {
    // Night stays dark: clouds a little paler than the sky, and thinner.
    result.colour = mix(sky, {96, 104, 124}, 0.35);
    result.opacity = 0.7;
  } else {
    result.colour = mix({255, 255, 255}, sky, 0.06);
  }
  if(sun_lighting) {
    // The theatre's sunlight, or moonlight by night, tinting the clouds as it tints faces, but softer.
    // Lit as the theatre-wide sky says, as its colour and darkness are.
    auto lit{palette};
    lit[11] = layer.sky;
    auto const sun{theatre_light(theatre, lit, sunlight)};
    result.light = sun.direction;
    for(unsigned int channel{0}; channel != 3; ++channel) {
      result.ambient[channel] = 0.5 + 0.5 * sun.ambient[channel];
      result.diffuse[channel] = 0.75 * sun.diffuse[channel];
    }
    result.brightest = sun.brightest;
  } else if(layer.dark) {
    result.ambient = {0.85, 0.85, 0.85};
    result.diffuse = {0.15, 0.15, 0.15};
    result.brightest = 1;
  } else {
    result.ambient = {0.62, 0.63, 0.66};
    result.diffuse = {0.42, 0.41, 0.39};
  }
  return result;
}

} // namespace corncob::graphics
