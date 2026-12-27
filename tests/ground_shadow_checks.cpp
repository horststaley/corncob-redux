#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>
#include "flight/landing.h"
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/depth_raster.h"
#include "graphics/full_colour.h"
#include "graphics/ground_shadow.h"
#include "graphics/scene.h"
#include "graphics/world_backend.h"
#include "render/palette.h"
#include "resources/assets.h"

namespace {

namespace flight = corncob::flight;
namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool near(double const a, double const b) {
  return std::abs(a - b) < 1e-9;
}

int luminance(render::rgba_pixel const &colour) {
  return 299 * colour.red + 587 * colour.green + 114 * colour.blue;
}

void helper_checks() {
  /// Casters, sunlight, flattening, fading, dithering, shades, ellipses, clipping and the per-frame mask
  using enum world::object_type;
  for(auto const type : {aircraft, ground_vehicle, rescue_van, ground_crew}) require(graphics::casts_shadow(type), "a shadow caster was left out");
  for(auto const type : {runway_piece, control_tower, saucer, puff, bullets, internal_aircraft}) require(!graphics::casts_shadow(type), "a non-caster casts a shadow");

  world::sky_parameters sky{};
  auto const noon{graphics::shadow_direction(sky, false)};
  require(noon && near(noon->x, 0.0) && near(noon->y, std::sqrt(0.5)) && near(noon->z, -std::sqrt(0.5)) && near(noon->length(), 1.0),
    "a 45 degree sun did not shine away from its billboard");
  require(!graphics::shadow_direction(sky, true), "a dark sky cast shadows");
  for(int const angle : {14'000, -15'000}) {
    sky.sun_angle = static_cast<maths::angle>(angle);
    auto const low{graphics::shadow_direction(sky, false)};
    require(low && low->z < 0 && (low->y > 0) == (angle > 0) && near(low->length(), 1.0), "the Morning or Dusk sun cast no shadow");
  }
  for(int const angle : {16'000, -16'000, 20'000, 32'768}) {
    sky.sun_angle = static_cast<maths::angle>(angle);
    require(!graphics::shadow_direction(sky, false), "a sun on or below the horizon cast shadows");
  }

  vec3<double> const point{300.0, -40.0, 1000.0};
  auto const flat{graphics::flatten(point, *noon, 200.0)};
  require(near(flat.z, 200.0) && near(flat.x, 300.0) && near(flat.y, -40.0 + 800.0), "flattening missed the surface or the sunlight");
  require(near(graphics::flatten(flat, *noon, 200.0).y, flat.y), "a point on the surface moved");

  require(graphics::shadow_strength(-5.0) == 1.0 && graphics::shadow_strength(0.0) == 1.0 && graphics::shadow_strength(graphics::ground_shadow::full_height) == 1.0,
    "low shadows are not at full strength");
  require(graphics::shadow_strength(graphics::ground_shadow::fade_height) == 0.0 && graphics::shadow_strength(5000.0) == 0.0 && graphics::shadow_strength(std::nan("")) == 0.0,
    "high shadows did not vanish");
  for(double height{0.0}, last{1.0}; height < 200.0; height += 0.5) {
    double const strength{graphics::shadow_strength(height)};
    require(strength >= 0.0 && strength <= last, "shadow strength rose with height");
    last = strength;
  }
  require(graphics::shadow_coverage(0.0) == 0 && graphics::shadow_coverage(1.0) == graphics::ground_shadow::full_coverage
    && graphics::shadow_coverage(2.0) == graphics::ground_shadow::full_coverage && graphics::shadow_coverage(std::nan("")) == 0, "coverage is out of range");
  for(unsigned int coverage{0}; coverage <= 16; ++coverage) {
    for(unsigned int block{0}; block != 3; ++block) {
      unsigned int shaded{0};
      for(unsigned int y{block * 4}; y != block * 4 + 4; ++y) {
        for(unsigned int x{block * 8}; x != block * 8 + 4; ++x) shaded += graphics::shadow_dithered(x, y, coverage) ? 1 : 0;
      }
      require(shaded == coverage, "a dither block shaded the wrong number of pixels");
    }
  }

  // In sixteen colours a shadow's level rides in an indexed pixel's high bits; a full shadow is each colour's darker
  // shade, the same hue, and black lifts faintly towards the dark grey.
  require(graphics::shadow_level(0) == 0 && graphics::shadow_level(graphics::ground_shadow::full_coverage) == graphics::ground_shadow::levels
    && graphics::shadow_level(100) == graphics::ground_shadow::levels, "a shadow's level is out of range");
  for(unsigned int coverage{1}; coverage <= graphics::ground_shadow::full_coverage; ++coverage) {
    require(graphics::shadow_level(coverage) >= graphics::shadow_level(coverage - 1), "a shadow's level fell as it strengthened");
  }
  require(graphics::shadowed_index(14, 15) == 0xfe && graphics::shadowed_index(0x12, 20) == 0xf2 && (graphics::shadowed_index(7, 9) & 15u) == 7,
    "a shadowed pixel lost its colour or its level");
  auto const &grey{render::ega_palette[graphics::ground_shadow::shade]};
  for(unsigned int i{0}; i != 16; ++i) {
    auto const &colour{render::ega_palette[i]};
    auto const shaded{graphics::shaded_colour(colour, 256, grey, {0, 0, 0})};
    auto const none{graphics::shaded_colour(colour, 0, grey, {0, 0, 0})};
    require(none.red == colour.red && none.green == colour.green && none.blue == colour.blue, "a shadow of no strength shaded its colour");
    if(i == 0) {
      require(shaded.red > 0 && shaded.red == shaded.green && shaded.green == shaded.blue && 2 * shaded.red <= grey.red / 2, "black did not lift faintly towards dark grey");
      continue;
    }
    // Dark blue, nearly as dark as black, lifts towards the same grey, as full colour has always lifted it.
    if(2 * luminance(colour) < luminance(grey) / 2) continue;
    require(luminance(shaded) < luminance(colour), "a shade brightened its colour");
    auto kept{[](uint8_t const from, uint8_t const to){return from == 0 ? to == 0 : std::abs(to * 256.0 / from - graphics::ground_shadow::kept_light) < 3.0;}};
    require(kept(colour.red, shaded.red) && kept(colour.green, shaded.green) && kept(colour.blue, shaded.blue), "a shade is not its colour's darker shade");
    auto const half{graphics::shaded_colour(colour, graphics::level_strength(8), grey, {0, 0, 0})};
    require(luminance(half) < luminance(colour) && luminance(half) > luminance(shaded), "a weaker shadow was not a lighter shade");
  }

  auto const ellipse{graphics::disc_shadow({0.0, 0.0, 5.0}, 10.0, *noon)};
  require(ellipse.size() == 8 && std::ranges::all_of(ellipse, [](auto const &p){return near(p.z, 5.0);}), "a disc's shadow left its plane");
  auto const [low_y, high_y]{std::ranges::minmax(ellipse | std::views::transform([](auto const &p){return p.y;}))};
  auto const [low_x, high_x]{std::ranges::minmax(ellipse | std::views::transform([](auto const &p){return p.x;}))};
  require(near(high_y, 10.0 * std::sqrt(2.0)) && near(low_y, -high_y) && near(high_x, 10.0) && near(low_x, -10.0), "a disc's shadow is not drawn out along the sunlight");

  std::array const square{vec3<double>{-2.0, -2.0, 0.0}, vec3<double>{2.0, -2.0, 0.0}, vec3<double>{2.0, 2.0, 0.0}, vec3<double>{-2.0, 2.0, 0.0}};
  auto const clipped{graphics::clip_to_rectangle(square, -1.0, 3.0, 0.0, 5.0)};
  require(clipped.size() >= 4 && std::ranges::all_of(clipped, [](auto const &p){return p.x >= -1.0 && p.x <= 2.0 && p.y >= 0.0 && p.y <= 2.0;}), "clipping left the rectangle");
  require(graphics::clip_to_rectangle(square, 5.0, 6.0, 5.0, 6.0).empty(), "a polygon outside the rectangle survived clipping");

  for(auto const type : {control_tower, tower_doorway, radar_base, radar_dish, generator_orb, destroyed_generator_orb, mindbender, fuel_dump, destroyed_fuel_dump, aaa_site, mortar, saucer_site, survey_marker, filled_small_step_forcefield, runway_piece, runway_end, runway_end_1}) {
    require(graphics::casts_static_shadow(type, false), "a building was left out of the static casters");
  }
  for(auto const type : {aircraft, ground_vehicle, rescue_van, ground_crew, internal_aircraft, puff, explosion, bullets, crater, barrage_balloon, portal}) {
    require(!graphics::casts_static_shadow(type, false) && !graphics::casts_static_shadow(type, true), "something that moves, floats or lies flat is a static caster");
  }
  for(auto const type : {kla_site, vehicle_site, fence_1, fence_1a, fence_1b, small_step_forcefield, tet}) {
    require(!graphics::casts_static_shadow(type, false) && !graphics::casts_static_shadow(type, true), "something drawn only in lines is a static caster");
  }
  require(graphics::casts_static_shadow(control_tower, true) && !graphics::casts_static_shadow(saucer_site, true), "slalom's flying traffic, drawn as aircraft, casts a building's shadow");
  require(!graphics::casts_static_shadow(saucer, false) && !graphics::casts_static_shadow(shell, false), "a saucer or a shell outside slalom is a static caster");
  require(graphics::casts_static_shadow(saucer, true) && graphics::casts_static_shadow(shell, true), "slalom's barn and trees cast no shadow");
  require(graphics::static_shadow_reach(0.0) == 1.0 && graphics::static_shadow_reach(graphics::ground_shadow::static_full_reach) == 1.0
          && graphics::static_shadow_reach(graphics::ground_shadow::static_reach) == 0.0 && graphics::static_shadow_reach(std::nan("")) == 0.0,
          "static shadows do not fade out with distance");
  for(double distance{0.0}, last{1.0}; distance < 15'000.0; distance += 50.0) {
    double const reach{graphics::static_shadow_reach(distance)};
    require(reach >= 0.0 && reach <= last, "a static shadow grew with distance");
    last = reach;
  }
  std::array const resting{vec3<double>{0.0, 0.0, 10.1}, vec3<double>{5.0, 0.0, 9.9}, vec3<double>{5.0, 5.0, 10.0}};
  std::array const standing{vec3<double>{0.0, 0.0, 10.0}, vec3<double>{5.0, 0.0, 10.0}, vec3<double>{5.0, 0.0, 12.0}};
  require(graphics::rests_on(resting, 10.0, 0.25) && !graphics::rests_on(standing, 10.0, 0.25), "a face lying on the surface was told from one standing on it wrongly");
  std::array const wall{vec3<double>{0.0, 0.0, -2.0}, vec3<double>{4.0, 0.0, -2.0}, vec3<double>{4.0, 0.0, 2.0}, vec3<double>{0.0, 0.0, 2.0}};
  auto const above{graphics::clip_above(wall, 0.0)};
  require(above.size() == 4 && std::ranges::all_of(above, [](auto const &p){return p.z >= 0.0;})
          && std::ranges::count_if(above, [](auto const &p){return near(p.z, 0.0);}) == 2, "a wall was not cut off at the surface");
  require(graphics::clip_above(wall, 3.0).empty() && graphics::clip_above(wall, -2.0).size() == 4, "a face wholly below or above the surface was clipped wrongly");
  auto const below{graphics::clip_below(wall, 0.0)};
  require(below.size() == 4 && std::ranges::all_of(below, [](auto const &p){return p.z <= 0.0;})
          && std::ranges::count_if(below, [](auto const &p){return near(p.z, 0.0);}) == 2, "a wall was not cut off below a height");
  require(graphics::clip_below(wall, -3.0).empty() && std::ranges::equal(graphics::clip_below(wall, 2.0), wall), "a face wholly above or below a height was clipped wrongly");

  // While the GPU draws, a static shadow fades out along the ground in its strength's steps, from the long full reach to
  // the long reach: under a 45 degree sun a part h metres up casts h metres off, under a lower sun farther.
  using graphics::ground_shadow;
  auto const sun{[](double const degrees){
    double const elevation{degrees * std::numbers::pi / 180.0};
    return vec3<double>{0.0, std::cos(elevation), -std::sin(elevation)};
  }};
  for(double const degrees : {45.0, 13.1, 7.6}) {
    double const rise{std::tan(degrees * std::numbers::pi / 180.0)};
    for(double const strength : {1.0, 0.75, 0.2, 0.02}) {
      auto const steps{graphics::long_shadow_steps(strength, sun(degrees))};
      unsigned int const coverage{graphics::shadow_coverage(strength)};
      require(steps.size() == coverage && (steps.empty() || steps.front().coverage == coverage), "a long shadow's fade did not start at its full strength");
      for(size_t n{0}; n != steps.size(); ++n) {
        require(steps[n].coverage == coverage - n && steps[n].top <= ground_shadow::long_reach * rise + 1e-9
                  && steps[n].top >= ground_shadow::long_full_reach * rise - 1e-9 && (n == 0 || steps[n].top > steps[n - 1].top),
                "a long shadow's fade was not in steps of its strength between its reaches");
        // Halfway up the step, the strength faded by distance rounds to the step's coverage.
        double const middle{((n == 0 ? 0.0 : steps[n - 1].top) + steps[n].top) / 2 / rise};
        double const kept{std::clamp((ground_shadow::long_reach - middle) / (ground_shadow::long_reach - ground_shadow::long_full_reach), 0.0, 1.0)};
        require(graphics::shadow_coverage(strength * kept) == steps[n].coverage, "a long shadow's step does not match its fade");
      }
    }
  }
  // White Sands' 320 metre tower, under its 45 degree sun, casts whole at full strength; under Dusk's, its top casts nothing.
  require(graphics::long_shadow_steps(1.0, sun(45.0)).front().top > 320.0, "a high sun's tower shadow faded");
  require(graphics::long_shadow_steps(1.0, sun(7.6)).back().top < 320.0, "a low sun's tower shadow ran on to the horizon");
  require(graphics::long_shadow_steps(0.0, sun(7.6)).empty(), "a shadow of no strength had steps");
  // With the sun overhead every part casts beneath itself, whole, at full strength.
  auto const overhead{graphics::long_shadow_steps(1.0, {0.0, 0.0, -1.0})};
  require(overhead.size() == ground_shadow::full_coverage && overhead.front().top > 1e9, "an overhead sun faded a shadow");
  // A ball's outline, square to the sunlight, flattens to its shadow's ellipse, so a ball across a fade's steps slices.
  vec3<double> const ball{3.0, -4.0, 20.0};
  for(auto const &direction : {sun(45.0), sun(7.6), vec3<double>{0.0, 0.0, -1.0}}) {
    auto const outline{graphics::disc_outline(ball, 10.0, direction)};
    auto const shadow{graphics::disc_shadow(graphics::flatten(ball, direction, 5.0), 10.0, direction)};
    require(outline.size() == shadow.size(), "a ball's outline and its shadow differ in corners");
    for(size_t n{0}; n != outline.size(); ++n) {
      auto const offset{outline[n] - ball};
      auto const flat{graphics::flatten(outline[n], direction, 5.0)};
      require(near(offset.length(), 10.0) && near(offset.x * direction.x + offset.y * direction.y + offset.z * direction.z, 0.0)
                && near(flat.x, shadow[n].x) && near(flat.y, shadow[n].y) && near(flat.z, shadow[n].z),
              "a ball's outline is not square to the sunlight, or does not flatten to its shadow");
    }
  }

  graphics::shadow_mask mask;
  mask.resize(16, 8, true);
  require(mask.claim(3, 2) && !mask.claim(3, 2) && mask.claim(15, 7), "a pixel was shaded twice in one frame");
  // In full colour a caster covers a pixel as much as the most any of its polygons does: faces that overlap once
  // flattened, such as a wing's top and bottom, must not add their fringes up into a hard edge. Then the strongest
  // caster on a pixel decides it.
  mask.begin_caster(256);
  mask.cover(5, 100, 0.5);
  mask.cover(5, 200, 0.25);
  mask.cover(5, 100, 0.25);
  mask.cover(6, 64, 0.5);
  mask.begin_caster(128);
  mask.cover(5, 255, 0.5);
  mask.cover(6, 255, 0.5);
  auto const shaded{mask.shaded_pixels()};
  require(shaded.size() == 2 && shaded[0].index == 5 && shaded[0].strength == 201 && shaded[0].reciprocal_depth == 0.5f
          && shaded[1].index == 6 && shaded[1].strength == 128, "full-colour shadow coverage was not the most per caster");
  mask.clear();
  require(mask.claim(3, 2) && mask.claim(15, 7) && mask.shaded_pixels().empty(), "clearing kept shaded pixels");
}

void shade_checks() {
  /// A full-colour shadow dims the surface beneath the haze and leaves the haze in front of it as it was, to the shade
  /// the indexed view shows
  render::framebuffer output;
  output.width = 2;
  output.height = 1;
  output.pixels.assign(2, {});
  graphics::colour_table const palette{render::ega_palette};
  graphics::colour_target colour{output, palette, graphics::palette_effect_tables([](graphics::colour_table &){}), false,
                                 {.horizon{100, 120, 140}, .sky{}, .zenith{}, .distance{1000}}};
  // Both pixels lie the same distance along their rays.
  graphics::perspective_view const view{.bounds{0, 0, 2, 1}, .focal_x{1}, .focal_y{1}, .centre_x{1}, .centre_y{0.5}, .rear{false}};
  render::rgba_pixel const surface{200, 100, 50};
  // A full shadow keeps kept_light/256 of the surface's light.
  auto darker{[](uint8_t const value){return static_cast<uint8_t>((value * graphics::ground_shadow::kept_light + 128u) / 256u);}};
  render::rgba_pixel const shadowed{darker(surface.red), darker(surface.green), darker(surface.blue)};
  // Without haze, as sun lighting and smooth edges draw, nothing is hazed, shadows included.
  for(auto const [hazy, distance] : {std::pair{true, 1.0}, {true, 700.0}, {true, 2000.0}, {false, 700.0}, {false, 2000.0}}) {
    colour.haze = hazy;
    colour.write(view, 0, 0, surface, 1 / distance);
    colour.darken(view, 0, 0, 1 / distance, 256, graphics::ground_shadow::shade);
    colour.write(view, 1, 0, shadowed, 1 / distance);
    auto const &shaded{output.pixels[0]};
    auto const &expected{output.pixels[1]};
    auto near{[](uint8_t const a, uint8_t const b){return std::abs(a - b) <= 2;}};
    require(near(shaded.red, expected.red) && near(shaded.green, expected.green) && near(shaded.blue, expected.blue),
            "a full-colour shadow dimmed the haze in front of it");
  }
  // Black, with nothing darker, lifts faintly: halfway to dark grey, by the shadow's amount.
  colour.haze = false;
  colour.write(view, 0, 0, {0, 0, 0}, 1 / 700.0);
  colour.darken(view, 0, 0, 1 / 700.0, 256, graphics::ground_shadow::shade);
  int const faint{render::ega_palette[graphics::ground_shadow::shade].red * static_cast<int>(256 - graphics::ground_shadow::kept_light) / 512};
  require(std::abs(output.pixels[0].red - faint) <= 2 && output.pixels[0].red > 0, "a full-colour shadow did not lift black faintly");
  // Without haze, full colour shows each palette colour under a shadow of each level as the indexed view's shade of it,
  // partial shadows, as an aircraft climbs, included.
  for(unsigned int level{1}; level <= graphics::ground_shadow::levels; ++level) {
    for(unsigned int i{0}; i != 16; ++i) {
      colour.write(view, 0, 0, render::ega_palette[i], 1 / 700.0);
      colour.darken(view, 0, 0, 1 / 700.0, graphics::level_strength(level), graphics::ground_shadow::shade);
      auto const indexed{graphics::shaded_colour(render::ega_palette[i], graphics::level_strength(level), render::ega_palette[graphics::ground_shadow::shade], {0, 0, 0})};
      auto const &full{output.pixels[0]};
      require(std::abs(full.red - indexed.red) <= 1 && std::abs(full.green - indexed.green) <= 1 && std::abs(full.blue - indexed.blue) <= 1,
              "full colour and sixteen colours shade a colour differently");
    }
  }
  // The GPU's views in the palette's colours show the indexed frame's shade, and beneath its clouds only the share of
  // the ground the clouds let show takes it: the clouds stay, and a thick cloud hides the shadow.
  auto const desert{render::ega_palette[14]};
  auto const shade{graphics::shaded_colour(desert, 256, render::ega_palette[graphics::ground_shadow::shade], {0, 0, 0})};
  output.pixels[0] = desert;
  colour.overlay_shaded(0, 14, graphics::ground_shadow::levels, 255);
  require(output.pixels[0].red == shade.red && output.pixels[0].green == shade.green && output.pixels[0].blue == shade.blue,
          "the GPU's palette colours shaded a colour unlike the indexed frame");
  render::rgba_pixel const cloud{255, 255, 255};
  auto const mix{[](uint8_t const a, uint8_t const b){return static_cast<uint8_t>((a + b + 1) / 2);}};
  render::rgba_pixel const veiled{mix(cloud.red, desert.red), mix(cloud.green, desert.green), mix(cloud.blue, desert.blue)};
  output.pixels[0] = veiled;
  colour.overlay_shaded(0, 14, graphics::ground_shadow::levels, 128);
  // Half of the shaded ground through the cloud.
  auto const near{[](uint8_t const value, uint8_t const expected){return std::abs(value - expected) <= 2;}};
  require(near(output.pixels[0].red, mix(cloud.red, shade.red)) && near(output.pixels[0].green, mix(cloud.green, shade.green))
              && near(output.pixels[0].blue, mix(cloud.blue, shade.blue)) && output.pixels[0].red < veiled.red,
          "a shadow beneath a cloud in the GPU's palette colours did not keep the cloud");
  output.pixels[0] = cloud;
  colour.overlay_shaded(0, 14, graphics::ground_shadow::levels, 0);
  require(output.pixels[0].red == 255 && output.pixels[0].green == 255 && output.pixels[0].blue == 255, "a shadow showed through a thick cloud");
  // Under the palette's effects, which can lift black, or, as its cycling can, show it brighter than the shade, full
  // colour and the GPU's palette colours shade a colour as the indexed frame does, towards black as the effects show it,
  // and a shadow on black still shows.
  auto const effect_checks{[&](auto const &effect, uint8_t const black_red){
    graphics::colour_target lifted{output, palette, graphics::palette_effect_tables(effect), false, {.horizon{100, 120, 140}, .sky{}, .zenith{}, .distance{1000}}};
    lifted.haze = false;
    graphics::colour_table shown{render::ega_palette};
    effect(shown);
    graphics::colour_table blacks{};
    effect(blacks);
    require(blacks[0].red == black_red, "the palette's effects did not move black");
    for(unsigned int i{0}; i != 16; ++i) {
      auto const expected{graphics::shaded_colour(shown[i], 256, shown[graphics::ground_shadow::shade], blacks[0])};
      lifted.write(view, 0, 0, render::ega_palette[i], 1 / 700.0);
      lifted.darken(view, 0, 0, 1 / 700.0, 256, graphics::ground_shadow::shade);
      output.pixels[1] = shown[i];
      lifted.overlay_shaded(1, static_cast<uint8_t>(i), graphics::ground_shadow::levels, 255);
      auto const &full{output.pixels[0]};
      auto const &gpu{output.pixels[1]};
      require(std::abs(full.red - expected.red) <= 1 && std::abs(full.green - expected.green) <= 1 && std::abs(full.blue - expected.blue) <= 1
                && gpu.red == expected.red && gpu.green == expected.green && gpu.blue == expected.blue,
              "under the palette's effects, the renderers shade a colour differently");
      if(i == 0) require(expected.red != shown[0].red || expected.green != shown[0].green || expected.blue != shown[0].blue, "under the palette's effects, a shadow on black vanished");
    }
  }};
  effect_checks([](graphics::colour_table &colours){
    for(auto &c : colours) c = {static_cast<uint8_t>(32 + c.red * 3 / 4), static_cast<uint8_t>(32 + c.green * 3 / 4), static_cast<uint8_t>(32 + c.blue * 3 / 4)};
  }, 32);
  effect_checks([](graphics::colour_table &colours){
    for(auto &c : colours) c = {static_cast<uint8_t>(255 - c.red / 2), static_cast<uint8_t>(255 - c.green / 2), static_cast<uint8_t>(255 - c.blue / 2)};
  }, 255);
}

void preference_checks(std::filesystem::path const &scratch) {
  /// The setting is off by default with the CPU renderer, saves with the other display settings and toggles from Options
  require(!game::preferences{}.scene.aircraft_shadows, "aircraft shadows are not off by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrunway_detail 1\n";
  }
  require(!game::preferences::load(scratch / "legacy.cfg").scene.aircraft_shadows, "an older settings file enabled aircraft shadows");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.aircraft_shadows && !front.options().scene.runway_detail && game::preferences::load(scratch / "redux.cfg").scene.aircraft_shadows,
    "Options did not turn aircraft shadows on and save them");
  front.command(game::interface_command::accept);
  require(!front.options().scene.aircraft_shadows && !game::preferences::load(scratch / "redux.cfg").scene.aircraft_shadows, "Options did not turn aircraft shadows off again");
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

maths::angle binary_angle(double const radians) {
  return static_cast<maths::angle>(static_cast<int32_t>(std::lround(radians * 32768.0 / std::numbers::pi)));
}

// A frame as shown, one packed colour per pixel, so that frames and their pixels compare at once.
struct shown_colours {
  unsigned int width{0};
  std::vector<uint32_t> pixels;
};

uint32_t pack(render::rgba_pixel const &colour) {
  return static_cast<uint32_t>(colour.red) << 16 | static_cast<uint32_t>(colour.green) << 8 | colour.blue;
}

shown_colours packed(render::framebuffer const &frame) {
  shown_colours result{frame.width, {}};
  for(auto const &pixel : frame.pixels) result.pixels.push_back(pack(pixel));
  return result;
}

render::rgba_pixel unpack(uint32_t const colour) {
  return {static_cast<uint8_t>(colour >> 16), static_cast<uint8_t>(colour >> 8), static_cast<uint8_t>(colour)};
}

struct frame_pair {
  shown_colours off;
  shown_colours on;
  std::array<render::rgba_pixel, 16> colours;
  render::framebuffer shown_off;
  render::framebuffer shown_on;
};

frame_pair render_pair(resources::geometry_bank &geometry, world::theatre const &theatre, graphics::camera const &eye, bool const haze = false, bool const lit = false,
                       bool const smooth = false, unsigned int const threads = 1, bool const living = false) {
  /// The same frame drawn with shadows off and on, in 1280x700 so the cockpit panel's scale is exactly two
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  frame_pair result;
  for(bool const shadows : {false, true}) {
    graphics::scene_settings settings;
    settings.resolution = {1280, 700};
    settings.aircraft_shadows = shadows;
    settings.haze = haze;
    settings.sun_lighting = lit;
    settings.smooth_edges = smooth;
    settings.render_threads = threads;
    settings.living_people = living;
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(eye.position, random);
    render::framebuffer frame;
    renderer.render(theatre, eye, 0, 0, random, frame);
    (shadows ? result.on : result.off) = packed(frame);
    (shadows ? result.shown_on : result.shown_off) = frame;
    result.colours = renderer.colours();
  }
  return result;
}

// A GPU that fails, so that the CPU draws instead.
class failing_backend final : public graphics::world_backend {
protected:
  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {
    throw std::runtime_error{"failing backend"};
  }
};

render::framebuffer render_failing_gpu(resources::geometry_bank &geometry, world::theatre const &theatre, graphics::camera const &eye, bool const shadows) {
  /// A frame the GPU renderer is chosen for but fails, in 1280x700 as render_pair draws
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.aircraft_shadows = shadows;
  settings.renderer = graphics::renderer_kind::gpu;
  failing_backend backend;
  graphics::scene_renderer renderer{geometry, cockpit};
  renderer.configure(settings);
  renderer.attach(&backend);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  render::framebuffer frame;
  renderer.render(theatre, eye, 0, 0, random, frame);
  return frame;
}

bool same_pixels(render::framebuffer const &a, render::framebuffer const &b) {
  /// The same colours, pixel for pixel
  return std::ranges::equal(a.pixels, b.pixels, [](render::rgba_pixel const &x, render::rgba_pixel const &y){
    return x.red == y.red && x.green == y.green && x.blue == y.blue;
  });
}

graphics::camera looking(maths::world_position const &from, maths::world_position const &to, bool const cockpit = false) {
  auto const delta{vec3<double>{to} - vec3<double>{from}};
  return {
    .position{maths::world_position{from}},
    .attitude{
      .heading{binary_angle(std::atan2(delta.y, delta.x))},
      .pitch{binary_angle(-std::atan2(delta.z, std::hypot(delta.x, delta.y)))},
    },
    .cockpit{cockpit},
  };
}

frame_pair render_buildings(resources::geometry_bank &geometry, world::theatre const &theatre, graphics::camera const &eye, bool const haze = false,
                            bool const aircraft = false) {
  /// The same frame drawn with building shadows off and on, as render_pair draws it, with aircraft shadows as asked in both
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  frame_pair result;
  for(bool const shadows : {false, true}) {
    graphics::scene_settings settings;
    settings.resolution = {1280, 700};
    settings.building_shadows = shadows;
    settings.aircraft_shadows = aircraft;
    settings.haze = haze;
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    maths::random_source random{7};
    renderer.initialise(eye.position, random);
    render::framebuffer frame;
    renderer.render(theatre, eye, 0, 0, random, frame);
    (shadows ? result.on : result.off) = packed(frame);
    (shadows ? result.shown_on : result.shown_off) = frame;
    result.colours = renderer.colours();
  }
  return result;
}

void render_checks() {
  /// Shadows only darken the ground under low casters, vanish high up or with a low sun, and stay mirrored correctly
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const base{world::decode_theatre(resources::white_sands_asset())};
  auto const parked{std::ranges::find_if(base.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
  require(parked != base.objects.end(), "White Sands has no parked aircraft");
  auto with_aircraft{[&](maths::world_position const &position){
    auto theatre{base};
    auto plane{*parked};
    plane.position = position;
    plane.attitude = {};
    theatre.objects.push_back(plane);
    return theatre;
  }};
  // Open desert north of the runway; White Sands' 45 degree sun throws shadows towards +y.
  maths::world_position const low{-300'000, 2'000, 1'500};
  auto const pair{render_pair(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}))};
  // In sixteen colours a full shadow shows each pixel's colour as its darker shade, solidly, with no dither.
  unsigned int darkened{0};
  for(size_t i{0}; i != pair.off.pixels.size(); ++i) {
    auto const before{pair.off.pixels[i]};
    auto const after{pair.on.pixels[i]};
    if(before == after) continue;
    ++darkened;
    require(after == pack(graphics::shaded_colour(unpack(before), 256, pair.colours[graphics::ground_shadow::shade], {0, 0, 0})),
            "a shadow drew something other than its colour's shade");
  }
  std::cout << "Low aircraft: " << darkened << " pixels in shadow\n";
  require(darkened > 1000, "a low aircraft cast no visible shadow");
  // Should the GPU renderer fail, the CPU draws the shadows as ever; gpu_checks compares the GPU's own with these.
  require(same_pixels(render_failing_gpu(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), true), pair.shown_on),
          "a failing gpu's frame lost its shadows");

  // With haze, the full-colour view darkens the ground's own colour as well.
  auto const hazed{render_pair(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), true)};
  unsigned int dimmed{0};
  for(size_t i{0}; i != hazed.shown_off.pixels.size(); ++i) {
    auto const before{hazed.shown_off.pixels[i]};
    auto const after{hazed.shown_on.pixels[i]};
    if(before.red == after.red && before.green == after.green && before.blue == after.blue) continue;
    ++dimmed;
    // What is nearly black lifts part way towards dark grey, so that shadows show faintly on black runways.
    if(after.red <= before.red && after.green <= before.green && after.blue <= before.blue) {
      require(2 * (after.red + after.green + after.blue) >= before.red + before.green + before.blue, "a full-colour shadow was not translucent");
    } else {
      require(before.red + before.green + before.blue < 3 * 64 && after.red + after.green + after.blue < 3 * 128, "a full-colour shadow brightened a coloured pixel");
    }
  }
  std::cout << "Low aircraft in full colour: " << dimmed << " pixels in shadow\n";
  require(dimmed > 1000, "a low aircraft cast no full-colour shadow");
  // With sun lighting as well, the lit ground darkens under a shadow to the same share of its light as unlit ground.
  auto const lit{render_pair(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), true, true)};
  unsigned int lit_dimmed{0};
  int hazed_loss{0};
  int lit_loss{0};
  for(size_t i{0}; i != lit.shown_off.pixels.size(); ++i) {
    auto const before{lit.shown_off.pixels[i]};
    auto const after{lit.shown_on.pixels[i]};
    if(before.red == after.red && before.green == after.green && before.blue == after.blue) continue;
    ++lit_dimmed;
    if(after.red > before.red || after.green > before.green || after.blue > before.blue) {
      require(before.red + before.green + before.blue < 3 * 64 && after.red + after.green + after.blue < 3 * 128, "a lit shadow brightened a coloured pixel");
      continue;
    }
    auto const &unlit_before{hazed.shown_off.pixels[i]};
    auto const &unlit_after{hazed.shown_on.pixels[i]};
    if(unlit_before.red != before.red || unlit_before.green != before.green || unlit_before.blue != before.blue) continue;
    auto sum{[](render::rgba_pixel const &colour){return colour.red + colour.green + colour.blue;}};
    hazed_loss += sum(unlit_before) - sum(unlit_after);
    lit_loss += sum(before) - sum(after);
  }
  std::cout << "Low aircraft with sun lighting: " << lit_dimmed << " pixels in shadow, darkened by " << lit_loss << " against " << hazed_loss << " unlit\n";
  require(lit_dimmed > 1000 && hazed_loss > 0 && lit_loss > 0, "a lit shadow did not darken the lit ground");
  // Sun lighting draws in full colour without haze, and there too the shadow darkens the ground translucently.
  auto const unhazed{render_pair(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), false, true)};
  unsigned int translucent{0};
  for(size_t i{0}; i != unhazed.shown_off.pixels.size(); ++i) {
    auto const before{unhazed.shown_off.pixels[i]};
    auto const after{unhazed.shown_on.pixels[i]};
    if(before.red == after.red && before.green == after.green && before.blue == after.blue) continue;
    if(after.red <= before.red && after.green <= before.green && after.blue <= before.blue) {
      require(3 * (after.red + after.green + after.blue) >= before.red + before.green + before.blue, "a shadow without haze was not translucent");
      ++translucent;
    } else {
      require(before.red + before.green + before.blue < 3 * 64 && after.red + after.green + after.blue < 3 * 128, "a shadow without haze brightened a coloured pixel");
    }
  }
  std::cout << "Low aircraft in full colour without haze: " << translucent << " pixels darkened translucently\n";
  require(translucent > 1000, "a shadow without haze did not darken the full-colour view");
  // With smooth edges too, the shadow's inside darkens as before, with no seams where its polygons meet, and its
  // outline blends over a pixel.
  auto const smooth{render_pair(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), true, true, true)};
  auto same{[](render::rgba_pixel const &a, render::rgba_pixel const &b, int const tolerance){
    return std::abs(a.red - b.red) <= tolerance && std::abs(a.green - b.green) <= tolerance && std::abs(a.blue - b.blue) <= tolerance;
  }};
  auto sum{[](render::rgba_pixel const &colour){return colour.red + colour.green + colour.blue;}};
  unsigned int inside{0};
  unsigned int outline{0};
  double inside_kept{0};
  double outline_kept{0};
  for(size_t i{0}; i != smooth.shown_off.pixels.size(); ++i) {
    auto const before{smooth.shown_off.pixels[i]};
    auto const after{smooth.shown_on.pixels[i]};
    if(same(before, after, 0)) continue;
    if(after.red > before.red || after.green > before.green || after.blue > before.blue) {
      require(sum(before) < 3 * 64 && sum(after) < 3 * 128, "a smooth shadow brightened a coloured pixel");
      continue;
    }
    bool const covered{!same(lit.shown_off.pixels[i], lit.shown_on.pixels[i], 0)};
    if(covered && same(lit.shown_off.pixels[i], before, 0)) {
      ++inside;
      inside_kept += static_cast<double>(sum(after)) / sum(before);
      require(same(after, lit.shown_on.pixels[i], 2), "a smooth shadow's inside darkened differently");
    } else if(!covered && sum(before) > 3 * 64) {
      ++outline;
      outline_kept += static_cast<double>(sum(after)) / sum(before);
    }
  }
  // Shadows are drawn on the finished frame, so they come out the same however many threads drew it.
  for(bool const colour : {false, true}) {
    auto const shared{render_pair(geometry, with_aircraft(low), looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), colour, colour, colour, 4)};
    auto const &alone{colour ? smooth : pair};
    require(shared.on.pixels == alone.on.pixels && same_pixels(shared.shown_on, alone.shown_on), "shadows differed when four threads drew the frame");
  }
  std::cout << "Low aircraft with smooth edges: " << inside << " pixels inside the shadow, " << outline << " blended around it\n";
  require(inside > 1000 && outline > 100 && outline_kept / outline > inside_kept / inside + 0.1, "a smooth shadow's edge did not blend");
  // Halfway up the fade, sixteen colours and full colour both shade the whole shadow, solidly, in a lighter shade.
  auto const lifted{with_aircraft({-300'000, -6'000, 9'000})};
  auto const fading{render_pair(geometry, lifted, looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}))};
  auto const fading_hazed{render_pair(geometry, lifted, looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}), true)};
  unsigned int solid{0};
  unsigned int faded{0};
  for(size_t i{0}; i != fading.off.pixels.size(); ++i) {
    auto const before{fading.off.pixels[i]};
    auto const after{fading.on.pixels[i]};
    faded += fading_hazed.off.pixels[i] != fading_hazed.on.pixels[i];
    if(before == after) continue;
    ++solid;
    auto const colour{unpack(before)};
    auto const full{graphics::shaded_colour(colour, 256, fading.colours[graphics::ground_shadow::shade], {0, 0, 0})};
    // Between the colour and its full shade: black, such as the ground's dots, lifts less far.
    auto const shown{luminance(unpack(after))};
    require(std::min(luminance(colour), luminance(full)) < shown && shown < std::max(luminance(colour), luminance(full)), "a fading shadow was not a lighter shade");
  }
  std::cout << "Aircraft 90 metres up: " << solid << " pixels in shadow in sixteen colours and " << faded << " in full colour\n";
  require(solid > 1000 && faded * 10 > solid * 9 && solid * 10 > faded * 9, "a fading shadow was dithered");

  auto const high{render_pair(geometry, with_aircraft({-300'000, 20'000, 30'000}), looking({-300'000, -6'000, 2'500}, {-300'000, 50'000, 0}))};
  require(high.off.pixels == high.on.pixels, "an aircraft 300 metres up cast a shadow");
  auto const high_hazed{render_pair(geometry, with_aircraft({-300'000, 20'000, 30'000}), looking({-300'000, -6'000, 2'500}, {-300'000, 50'000, 0}), true)};
  require(same_pixels(high_hazed.shown_off, high_hazed.shown_on), "an aircraft 300 metres up cast a full-colour shadow");
  auto sunset{with_aircraft(low)};
  sunset.sky.sun_angle = 16'200;
  auto const dark{render_pair(geometry, sunset, looking({-300'000, -4'000, 2'000}, {-300'000, 4'000, 0}))};
  require(dark.off.pixels == dark.on.pixels, "a sun on the horizon cast shadows");

  // Walking in first person with the sun behind: the walker is not drawn, but their shadow lies ahead.
  graphics::camera walking{.position{maths::world_position{-300'000, 0, 720}}, .attitude{.heading{16'384}, .pitch{4'000}}, .cockpit{false}};
  auto const alone{render_pair(geometry, base, walking)};
  require(alone.off.pixels == alone.on.pixels, "nothing cast a shadow, yet one was drawn");
  walking.body = world::placed_object{.position{-300'000, 0, 0}, .attitude{.heading{16'384}}, .type{world::object_type::ground_crew}, .flags{1}};
  auto const walker{render_pair(geometry, base, walking)};
  require(walker.off.pixels != walker.on.pixels, "the first-person walker cast no shadow");
  // With living people the walker, and the pilot the chase camera follows, cast their figures' shadows instead. Standing,
  // a figure's outline is the player model's own, so these are falling, arms and legs spread.
  auto shaded{[](frame_pair const &pair){
    std::vector<bool> result(pair.off.pixels.size());
    for(size_t i{0}; i != result.size(); ++i) result[i] = pair.off.pixels[i] != pair.on.pixels[i];
    return result;
  }};
  // Looking further down, to see the whole shadow.
  auto looking_down{walking};
  looking_down.attitude.pitch = 10'000;
  graphics::player_presence const falling{.position{-300'000, 0, 720}, .on_foot{true}, .standing{false}, .climb{-4000}};
  auto falling_down{looking_down};
  falling_down.player = falling;
  auto const model{shaded(render_pair(geometry, base, falling_down))};
  auto const figure{shaded(render_pair(geometry, base, falling_down, false, false, false, 1, true))};
  auto chase{looking({-300'000, -1'500, 600}, {-300'000, 500, 0})};
  chase.external = true;
  chase.subject = walking.body;
  auto falling_chase{chase};
  falling_chase.player = falling;
  auto const followed{shaded(render_pair(geometry, base, falling_chase))};
  auto const followed_figure{shaded(render_pair(geometry, base, falling_chase, false, false, false, 1, true))};
  std::cout << "Walker's shadow: " << std::ranges::count(model, true) << " pixels from the player model, " << std::ranges::count(figure, true)
            << " from a living figure; followed, " << std::ranges::count(followed, true) << " and " << std::ranges::count(followed_figure, true) << "\n";
  require(std::ranges::count(figure, true) > 1000 && figure != model && std::ranges::count(followed_figure, true) > 1000 && followed_figure != followed,
          "a living figure cast the player model's shadow");
  // A walk in the chase view leaves the stride mid-step; back in first person the body stands all the same.
  {
    auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
    graphics::scene_settings settings;
    settings.resolution = {1280, 700};
    settings.living_people = true;
    // What the body's shadow covers in first person, from previews that leave the renderer as it was.
    auto first_person{[&](graphics::scene_renderer &renderer){
      maths::random_source const random{7};
      std::array<render::framebuffer, 2> frames;
      for(bool const shadows : {false, true}) {
        settings.aircraft_shadows = shadows;
        renderer.configure(settings);
        renderer.preview(base, looking_down, 0, 0, random, frames[shadows ? 1 : 0]);
      }
      std::vector<bool> result(frames[0].pixels.size());
      for(size_t i{0}; i != result.size(); ++i) {
        auto const &a{frames[0].pixels[i]};
        auto const &b{frames[1].pixels[i]};
        result[i] = a.red != b.red || a.green != b.green || a.blue != b.blue;
      }
      return result;
    }};
    maths::random_source random{7};
    graphics::scene_renderer fresh{geometry, cockpit};
    fresh.configure(settings);
    fresh.initialise(looking_down.position, random);
    graphics::scene_renderer walked{geometry, cockpit};
    walked.configure(settings);
    walked.initialise(looking_down.position, random);
    auto runner{chase};
    for(unsigned int step{0}; step != 8; ++step) {
      runner.subject->position.y += 40;
      runner.player = graphics::player_presence{.position{runner.subject->position.x, runner.subject->position.y, runner.subject->position.z}, .on_foot{true}, .walking{true}, .standing{true}};
      render::framebuffer frame;
      walked.render(base, runner, step, static_cast<uint16_t>(step * 100), random, frame);
    }
    auto const standing{first_person(fresh)};
    auto const after_walk{first_person(walked)};
    unsigned int differing{0};
    for(size_t i{0}; i != standing.size(); ++i) differing += standing[i] != after_walk[i] ? 1u : 0u;
    // The two renderers' ground points differ, which can change a few pixels the shadow covers.
    std::cout << "First-person body after a chase walk: " << std::ranges::count(after_walk, true) << " shadow pixels, " << differing << " differing from standing\n";
    require(std::ranges::count(standing, true) > 1000 && differing * 100 < static_cast<unsigned int>(std::ranges::count(standing, true)),
            "the first-person body kept the chase view's stride");
  }

  // The same walker on the control tower's walkable roof: the shadow lies on the roof, not on the desert far below.
  auto towered{base};
  auto const tower{std::ranges::find_if(towered.objects, [](auto const &object){return object.type == world::object_type::control_tower;})};
  require(tower != towered.objects.end(), "White Sands has no control tower");
  tower->collision_extents = maths::fixed_vector{geometry.definition(tower->type).collision_extents};
  int32_t const roof{flight::raised_walking_height(tower->position.z, tower->collision_extents.z)};
  graphics::camera on_roof{.position{maths::world_position{tower->position.x, tower->position.y, roof + flight::landing_state::aircraft_height}},
                           .attitude{.heading{16'384}, .pitch{4'000}}};
  on_roof.body = world::placed_object{.position{tower->position.x, tower->position.y, roof}, .attitude{.heading{16'384}}, .type{world::object_type::ground_crew}, .flags{1}};
  auto const rooftop{render_pair(geometry, towered, on_roof)};
  require(rooftop.off.pixels != rooftop.on.pixels, "a walker on the tower roof cast no shadow there");

  // Two runway pieces end to end, raised 30 metres: an aircraft's shadow carries on across their seam as over one piece.
  auto const piece{std::ranges::find_if(base.objects, [](auto const &object){return object.type == world::object_type::runway_piece;})};
  require(piece != base.objects.end(), "White Sands has no runway piece");
  maths::fixed_vector const extents{geometry.definition(piece->type).collision_extents};
  // On a runway, seen low as on a low pass, a smooth shadow's outline blends on its near side, below it, as on its far
  // side: the runway a pixel nearer the camera than the shadow's edge is nearer by more than the depth test allows, so
  // the fringe is tested at the shadow's own plane.
  {
    int const x{static_cast<int>(piece->position.x)};
    int const y{static_cast<int>(piece->position.y)};
    int const z{static_cast<int>(piece->position.z)};
    auto const theatre{with_aircraft({x, y, z + 1'500})};
    auto const camera{looking({x + 7'000, y - 7'000, z + 2'200}, {x, y + 2'000, z})};
    auto const hard{render_pair(geometry, theatre, camera, true, true)};
    auto const soft{render_pair(geometry, theatre, camera, true, true, true)};
    size_t const width{soft.shown_on.width};
    auto covered{[&](size_t const n){return !same(hard.shown_off.pixels[n], hard.shown_on.pixels[n], 0);}};
    std::array<unsigned int, 2> edge{};
    std::array<unsigned int, 2> blended{};
    for(size_t i{width}; i + width < soft.shown_on.pixels.size(); ++i) {
      for(size_t const side : {0u, 1u}) {
        // Side 0 is the pixel below, nearer the camera; side 1 the pixel above. Only the runway around the shadow counts.
        size_t const next{side == 0 ? i + width : i - width};
        if(!covered(i) || covered(next) || !same(soft.shown_off.pixels[next], soft.shown_off.pixels[i], 8)) continue;
        ++edge[side];
        blended[side] += !same(soft.shown_on.pixels[next], soft.shown_off.pixels[next], 0);
      }
    }
    std::cout << "Smooth shadow on a runway: " << blended[0] << " of " << edge[0] << " pixels below it blended, " << blended[1] << " of " << edge[1] << " above\n";
    // On the black runway the shadow shows faintly: black lifts, by the shadow's share, towards half the dark grey, the
    // same in sixteen colours as in full colour.
    auto const indexed{render_pair(geometry, theatre, camera)};
    auto const faint{pack(graphics::shaded_colour({0, 0, 0}, 256, indexed.colours[graphics::ground_shadow::shade], {0, 0, 0}))};
    unsigned int black{0};
    unsigned int lifted_black{0};
    int brightest{0};
    for(size_t i{0}; i != hard.shown_on.pixels.size(); ++i) {
      if(hard.shown_off.pixels[i].red != 0 || !covered(i)) continue;
      ++black;
      brightest = std::max<int>(brightest, hard.shown_on.pixels[i].red);
      lifted_black += indexed.off.pixels[i] == 0 && indexed.on.pixels[i] == faint;
    }
    std::cout << "Shadow on black runway: " << black << " pixels, brightest " << brightest << " in full colour, " << lifted_black << " lifted in sixteen colours\n";
    require(black > 1000 && lifted_black * 10 > black * 9, "a shadow on black did not lift it faintly in sixteen colours");
    require(brightest > 0 && 2 * brightest <= render::ega_palette[graphics::ground_shadow::shade].red, "a shadow on black lifted more than halfway to the shade");
    require(edge[0] > 100 && edge[1] > 100 && blended[0] * 10 > edge[0] * 9 && blended[1] * 10 > edge[1] * 9, "a smooth shadow's near edge did not blend");
  }
  auto over_raised{[&](int32_t const along, std::optional<graphics::camera> const &from = std::nullopt){
    auto theatre{with_aircraft({-300'000 + along, 0, 4'000})};
    for(int32_t const centre : {-300'000, -300'000 + 2 * extents.x}) {
      auto top{*piece};
      top.position = {centre, 0, 3'000};
      top.collision_extents = extents;
      theatre.objects.push_back(top);
    }
    auto const pair{render_pair(geometry, theatre, from.value_or(looking({-300'000 + along, -6'000, 7'000}, {-300'000 + along, 3'000, 3'000})))};
    unsigned int changed{0};
    for(size_t i{0}; i != pair.off.pixels.size(); ++i) changed += pair.off.pixels[i] != pair.on.pixels[i];
    return changed;
  }};
  unsigned int const centred{over_raised(0)};
  unsigned int const seam{over_raised(extents.x)};
  std::cout << "Raised runway: " << centred << " shadow pixels over one piece, " << seam << " across a seam\n";
  // The runway is black, so the shadow lifts it faintly.
  require(centred > 500 && seam * 10 > centred * 9, "a shadow was cut at the seam between raised runway pieces");
  // From beneath the raised runway its top cannot be seen, and the sunlight it catches must not reach the ground below.
  unsigned int const beneath{over_raised(0, looking({-300'000, -6'000, 720}, {-300'000, 6'000, 0}))};
  std::cout << "Beneath a raised runway: " << beneath << " shadow pixels\n";
  require(beneath == 0, "a shadow fell through a raised runway above the eye");

  // In first person the player's own aircraft is not drawn, whatever the view, but still casts its shadow.
  graphics::camera seated{.position{maths::world_position{-300'000, 0, 1'500}}, .attitude{.heading{16'384}, .pitch{4'000}}};
  seated.body = *parked;
  seated.body->position = seated.position;
  seated.body->attitude = {.heading{16'384}};
  auto const own{render_pair(geometry, base, seated)};
  require(own.off.pixels != own.on.pixels, "the player's own aircraft cast no shadow in first person");
  seated.external = true;
  require(render_pair(geometry, base, seated).on.pixels == own.off.pixels, "an external camera cast the hidden body's shadow");

  // Cockpit facing +x with an aircraft behind and to the right: its shadow falls to the left, and the mirror keeps left on the left.
  maths::world_position const eye{-300'000, 0, 1'200};
  maths::world_position const behind{-308'000, -1'500, 3'000};
  auto const mirror{render_pair(geometry, with_aircraft(behind), {.position{maths::world_position{eye}}, .attitude{}})};
  auto const empty{render_pair(geometry, base, {.position{maths::world_position{eye}}, .attitude{}})};
  unsigned int const width{mirror.off.width};
  double shadow_x{0.0};
  double aircraft_x{0.0};
  unsigned int shadow_pixels{0};
  unsigned int aircraft_pixels{0};
  for(size_t i{0}; i != mirror.off.pixels.size(); ++i) {
    unsigned int const x{static_cast<unsigned int>(i % width)};
    unsigned int const y{static_cast<unsigned int>(i / width)};
    if(mirror.on.pixels[i] != mirror.off.pixels[i]) {
      // The mirror's view is 336 <= x < 944, 508 <= y < 690 at this size; the forward view looks away from the shadow.
      require(x >= 336 && x < 944 && y >= 508 && y < 690, "a shadow behind the aircraft showed outside the mirror");
      shadow_x += x;
      ++shadow_pixels;
    }
    if(mirror.off.pixels[i] != empty.off.pixels[i] && y >= 508) {
      aircraft_x += x;
      ++aircraft_pixels;
    }
  }
  std::cout << "Mirror: " << shadow_pixels << " shadow and " << aircraft_pixels << " aircraft pixels\n";
  require(shadow_pixels > 100 && aircraft_pixels > 100, "the mirror showed no aircraft or no shadow");
  require(shadow_x / shadow_pixels < 640.0 && aircraft_x / aircraft_pixels > 640.0, "the mirror reversed the shadow's side");
}

bool same_angles(maths::angles const &a, maths::angles const &b) {
  return a.heading == b.heading && a.pitch == b.pitch && a.roll == b.roll;
}

bool same_simulation(game::session &a, game::session &b) {
  auto const &x{a.craft()};
  auto const &y{b.craft()};
  bool const aircraft{x.position == y.position && same_angles(x.attitude, y.attitude) && x.velocity == y.velocity && x.body_velocity == y.body_velocity
    && x.acceleration == y.acceleration && x.throttle == y.throttle && x.angle_of_attack == y.angle_of_attack && x.on_ground == y.on_ground && x.stalled == y.stalled};
  bool const objects{std::ranges::equal(a.world().objects, b.world().objects, [](world::placed_object const &p, world::placed_object const &q){
    return p.position == q.position && same_angles(p.attitude, q.attitude) && p.velocity == q.velocity && p.type == q.type && p.flags == q.flags
      && p.timer == q.timer && p.health == q.health && p.pose == q.pose && p.collision_extents == q.collision_extents;
  })};
  return aircraft && objects && a.player() == b.player() && a.pilot().position == b.pilot().position && a.random_stream().seed() == b.random_stream().seed()
    && a.timer() == b.timer() && a.frame_number() == b.frame_number() && a.results().encode() == b.results().encode()
    && a.aircraft_damage().total == b.aircraft_damage().total && a.finished() == b.finished();
}

void simulation_checks() {
  /// Drawing every step of an approach, touchdown and rollout in the chase view with shadows on leaves the simulation exactly as with them off
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::decode_theatre(resources::white_sands_asset())};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "White Sands has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session plain{geometry, theatre()};
  game::session shadowed{geometry, theatre()};
  graphics::scene_settings settings;
  graphics::scene_renderer plain_renderer{geometry, cockpit};
  plain_renderer.configure(settings);
  settings.aircraft_shadows = true;
  graphics::scene_renderer shadowed_renderer{geometry, cockpit};
  shadowed_renderer.configure(settings);
  plain_renderer.initialise(plain.render_camera().position, plain.random_stream());
  shadowed_renderer.initialise(shadowed.render_camera().position, shadowed.random_stream());
  render::framebuffer plain_frame;
  render::framebuffer shadowed_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_plain{[&]{draw(plain, plain_renderer, plain_frame);}};
  auto draw_shadowed{[&]{draw(shadowed, shadowed_renderer, shadowed_frame);}};
  auto step{[&](game::input_state const &input){
    plain.advance(input, std::function_ref<void()>{draw_plain});
    shadowed.advance(input, std::function_ref<void()>{draw_shadowed});
    require(same_simulation(plain, shadowed), "aircraft shadows changed the simulation");
  }};
  for(unsigned int ready{0}; ready != 8 && plain.player() == game::player_mode::on_foot; ++ready) step({});
  require(plain.player() == game::player_mode::in_aircraft, "shadow fixture pilot could not board");
  // Short final to the White Sands runway, which runs west from x = -5734 m along y = -80 m, seen from the chase camera.
  world::mission_start const approach{
    .title{"Runway approach"},
    .position{maths::world_position{-520'000, -8'000, 3'000}},
    .heading{32'768},
  };
  plain.relocate(approach);
  shadowed.relocate(approach);
  plain.press(game::action::third_person);
  shadowed.press(game::action::third_person);
  require(same_simulation(plain, shadowed), "relocation diverged");
  for(unsigned int n{0}; n != 6; ++n) {
    plain.press(game::action::throttle_down);
    shadowed.press(game::action::throttle_down);
  }
  unsigned int differing_frames{0};
  unsigned int runway_contacts{0};
  for(unsigned int n{0}; n != 900 && !plain.finished(); ++n) {
    int16_t const pitch{std::bit_cast<int16_t>(plain.craft().attitude.pitch)};
    step({
      .stick{
        .pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))},
        .brakes{plain.craft().on_ground},
      },
    });
    if(!same_pixels(plain_frame, shadowed_frame)) ++differing_frames;
    if(plain.craft().on_ground) ++runway_contacts;
  }
  std::cout << "Chase approach: " << differing_frames << " frames with shadows, " << runway_contacts << " steps on the ground, final z=" << plain.craft().position.z << '\n';
  require(differing_frames != 0, "aircraft shadows drew nothing on the approach");
  require(runway_contacts != 0, "shadow fixture never touched down");
}

void building_checks(std::filesystem::path const &scratch) {
  /// Buildings cast shadows on the ground beside them, but not far off, at night or from flat runways; Options saves the look
  require(!game::preferences{}.scene.building_shadows, "building shadows are not off by default with the cpu");
  {
    resources::collection assets{resources::front_end_asset()};
    game::campaign_store career{scratch};
    game::front_end front{assets, career, true};
    front.options().classic_menus = true;
    front.character('o');
    require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
    front.command(game::interface_command::home);
    for(unsigned int n{0}; n != 15; ++n) front.command(game::interface_command::down);
    front.command(game::interface_command::next);
    auto const &scene{front.options().scene};
    require(scene.building_shadows && game::preferences::load(scratch / "redux.cfg").scene.building_shadows, "Options did not turn building shadows on and save them");
    require(!scene.aircraft_shadows && !scene.sharp_instruments && !front.options().sustained_fire && front.options().fullscreen == game::preferences{}.fullscreen,
            "the building shadows option changed another setting");
    front.command(game::interface_command::accept);
    require(!front.options().scene.building_shadows && !game::preferences::load(scratch / "redux.cfg").scene.building_shadows,
            "Options did not turn building shadows off again");
  }

  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const base{world::decode_theatre(resources::white_sands_asset())};
  auto const tower{std::ranges::find_if(base.objects, [](auto const &object){return object.type == world::object_type::control_tower;})};
  require(tower != base.objects.end(), "White Sands has no control tower");
  maths::world_position const at{tower->position};
  // The tower alone, so that nothing else casts.
  auto alone{base};
  alone.objects = {*tower};
  // From 100 metres west and 100 up, looking down at the ground north of the tower, where White Sands' 45 degree sun
  // throws its shadow.
  auto const beside{looking({at.x - 10'000, at.y + 2'500, 10'000}, {at.x, at.y + 2'500, 0})};
  auto const pair{render_buildings(geometry, alone, beside)};
  unsigned int darkened{0};
  for(size_t i{0}; i != pair.off.pixels.size(); ++i) {
    auto const before{pair.off.pixels[i]};
    auto const after{pair.on.pixels[i]};
    if(before == after) continue;
    ++darkened;
    require(after == pack(graphics::shaded_colour(unpack(before), 256, pair.colours[graphics::ground_shadow::shade], {0, 0, 0})),
            "a building's shadow drew something other than its colour's shade");
  }
  std::cout << "Control tower: " << darkened << " pixels in shadow\n";
  require(darkened > 2000, "the control tower cast no visible shadow");
  // In full colour it darkens the ground's own colour, as an aircraft's shadow does.
  auto const hazed{render_buildings(geometry, alone, beside, true)};
  unsigned int dimmed{0};
  for(size_t i{0}; i != hazed.shown_off.pixels.size(); ++i) {
    auto const before{hazed.shown_off.pixels[i]};
    auto const after{hazed.shown_on.pixels[i]};
    dimmed += before.red != after.red || before.green != after.green || before.blue != after.blue;
  }
  std::cout << "Control tower in full colour: " << dimmed << " pixels in shadow\n";
  require(dimmed > 2000, "the control tower cast no full-colour shadow");
  // A fuel dump, an anti-aircraft site and a mortar site on the ground, all drawn as discs resting on it, cast too, as does
  // the wreck that a destroyed fuel dump, aircraft, radar or tower leaves 31 metres up; a survey marker's flat square does not.
  for(auto const &[type, height] : {std::pair{world::object_type::fuel_dump, 0}, {world::object_type::aaa_site, 0}, {world::object_type::mortar, 0},
                                     {world::object_type::destroyed_fuel_dump, 3'100}, {world::object_type::survey_marker, 0}}) {
    auto standing{alone};
    auto &object{standing.objects.front()};
    object.type = type;
    object.position.z = height;
    object.attitude = {};
    object.collision_extents = maths::fixed_vector{geometry.definition(type).collision_extents};
    auto const cast{render_buildings(geometry, standing, beside)};
    unsigned int shaded{0};
    for(size_t i{0}; i != cast.off.pixels.size(); ++i) shaded += cast.off.pixels[i] != cast.on.pixels[i];
    std::cout << "Object type " << std::to_underlying(type) << " on the ground: " << shaded << " pixels in shadow\n";
    if(type == world::object_type::survey_marker) {
      require(shaded == 0, "a survey marker's flat square cast a shadow");
    } else {
      require(shaded > 200, "a fuel dump, anti-aircraft site, mortar site or wreck cast no shadow");
    }
  }
  // With aircraft shadows on as well, the tower's shadow is added to theirs.
  auto const both{render_buildings(geometry, base, beside, false, true)};
  require(both.off.pixels != both.on.pixels, "building shadows drew nothing beside aircraft shadows");
  // Far off, and at night, there are none.
  auto const far{render_buildings(geometry, alone, looking({at.x - 1'300'000, at.y, 30'000}, {at.x, at.y + 3'000, 0}))};
  require(far.off.pixels == far.on.pixels, "a building 13 kilometres off cast a shadow");
  auto night{alone};
  night.sky.sun_angle = 16'200;
  auto const dark{render_buildings(geometry, night, beside)};
  require(dark.off.pixels == dark.on.pixels, "a sun on the horizon cast building shadows");

  // A runway piece on the ground casts nothing; raised 30 metres, it casts its shadow on the desert below rather than on itself.
  auto const piece{std::ranges::find_if(base.objects, [](auto const &object){return object.type == world::object_type::runway_piece && object.position.z == 0;})};
  require(piece != base.objects.end(), "White Sands has no runway piece on the ground");
  auto runway{base};
  runway.objects = {*piece};
  runway.objects.front().position = {-300'000, 0, 0};
  runway.objects.front().collision_extents = maths::fixed_vector{geometry.definition(piece->type).collision_extents};
  auto const above{looking({-320'000, 25'000, 6'000}, {-300'000, 3'000, 0})};
  auto const flat{render_buildings(geometry, runway, above)};
  require(flat.off.pixels == flat.on.pixels, "a runway on the ground cast a shadow");
  runway.objects.front().position.z = 3'000;
  auto const raised{render_buildings(geometry, runway, above)};
  require(raised.off.pixels != raised.on.pixels, "a raised runway cast no shadow on the ground below");
}

} // anonymous namespace

int main(int argc, char const *const argv[]) {
  if(argc != 2) throw std::invalid_argument{"scratch directory required"};
  std::filesystem::path const scratch{argv[1]};
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  helper_checks();
  shade_checks();
  preference_checks(scratch);
  render_checks();
  simulation_checks();
  std::filesystem::remove_all(scratch);
  std::filesystem::create_directories(scratch);
  building_checks(scratch);
  std::filesystem::remove_all(scratch);
  std::cout << "Aircraft and building shadow helpers, settings, rendering and unchanged simulation checks passed\n";
  return EXIT_SUCCESS;
}
