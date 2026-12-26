#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "game/timing.h"
#include "graphics/dust_smoke.h"
#include "graphics/scene.h"
#include "graphics/view_drawing.h"
#include "graphics/world_backend.h"
#include "render/palette.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"
#ifdef CORNCOB_HEADLESS_GPU
#include "gpu/egl_context.h"
#include "gpu/world_renderer.h"
#endif // CORNCOB_HEADLESS_GPU

namespace {

namespace game = corncob::game;
namespace graphics = corncob::graphics;
namespace maths = corncob::maths;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

void require(bool const value, char const *message) {
  if(!value) throw std::runtime_error{message};
}

bool same_colour(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

std::string file_text(std::filesystem::path const &path) {
  std::ifstream file{path};
  return {std::istreambuf_iterator<char>{file}, {}};
}

// White Sands on short final, from the cockpit with its rear-view mirror, looking along the runway towards -x.
graphics::camera const final_approach{
  .position{-510'000, -8'000, 5'000},
  .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
};

// A fresh bomb crater 500 m ahead of the short final, which smokes.
world::placed_object crater_at(int32_t const x, int32_t const y) {
  return {
    .position{x, y, 0},
    .type{world::object_type::crater},
    .flags{std::to_underlying(world::object_flag::present)},
    .timer{3000},
    .pose{world::model_pose::blast_crater},
  };
}

// The player's aircraft, damaged `damage` times, flying level at 50 m/s towards -x.
graphics::aircraft_wake flying(vec3<double> const &position, unsigned int const damage) {
  graphics::aircraft_wake result{
    .position{vec3<double>{position}},
    .velocity{-5'000, 0, 0},
    .damage{damage},
  };
  result.wheels = {vec3<double>{position.x, position.y + 150, position.z - 150}, vec3<double>{position.x, position.y - 150, position.z - 150}};
  return result;
}

// Rolling on its wheels at `speed` world units a second towards -x, `height` above the ground.
graphics::aircraft_wake rolling(vec3<double> const &position, double const speed, bool const on_ground, bool const runway = false) {
  graphics::aircraft_wake result{
    .position{vec3<double>{position}},
    .velocity{-speed, 0, 0},
    .on_ground{on_ground},
    .runway{runway},
  };
  result.wheels = {vec3<double>{position.x, position.y + 150, position.z - 150}, vec3<double>{position.x, position.y - 150, position.z - 150}};
  return result;
}

void settings_checks(std::filesystem::path const &scratch) {
  /// Dust and smoke are a modern look of their own: off while the CPU draws, on while the GPU does unless chosen off,
  /// saved, flagged as --dust-smoke, and a row in Options after Propellers and vapour
  using game::look_id;
  auto const &entry{game::modern_looks[std::to_underlying(look_id::dust_smoke)]};
  require(entry.id == look_id::dust_smoke && entry.value == &graphics::scene_settings::dust_smoke && !entry.cpu_default, "the dust and smoke look entry is wrong");
  require(game::look_flag(entry) == "dust-smoke", "the dust and smoke flag is not --dust-smoke");
  require(!game::preferences{}.scene.dust_smoke && !graphics::scene_settings{}.dust_smoke, "dust and smoke are not off by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nclouds on\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(!old.scene.dust_smoke && !old.chosen(look_id::dust_smoke), "an older settings file chose dust and smoke");
  old.scene.renderer = graphics::renderer_kind::gpu;
  old.gpu_drawing = true;
  old.resolve_looks();
  require(old.scene.dust_smoke && old.scene.glow && !old.chosen(look_id::dust_smoke), "dust and smoke were not on by default while the gpu draws, or another look was not");
  old.choose(look_id::dust_smoke, true);
  old.resolve_looks();
  require(old.scene.dust_smoke, "dust and smoke chosen on were not drawn by the gpu");
  old.save(scratch / "on.cfg");
  require(file_text(scratch / "on.cfg").contains("\ndust_smoke on\n"), "dust and smoke chosen on were not saved");
  old.choose(look_id::dust_smoke, false);
  old.resolve_looks();
  require(!old.scene.dust_smoke, "dust and smoke chosen off were drawn by the gpu");
  old.save(scratch / "off.cfg");
  require(file_text(scratch / "off.cfg").contains("\ndust_smoke off\n"), "dust and smoke chosen off were not saved");
  auto reloaded{game::preferences::load(scratch / "off.cfg")};
  reloaded.gpu_drawing = true;
  reloaded.resolve_looks();
  require(reloaded.chosen(look_id::dust_smoke) && !reloaded.scene.dust_smoke, "dust and smoke chosen off were not read back");
  // A settings file that turned the look on while it started off keeps it on as a choice.
  auto chosen_on{game::preferences::load(scratch / "on.cfg")};
  require(chosen_on.chosen(look_id::dust_smoke) && chosen_on.scene.dust_smoke, "dust and smoke chosen on were not read back");
  chosen_on.gpu_drawing = true;
  chosen_on.resolve_looks();
  require(chosen_on.chosen(look_id::dust_smoke) && chosen_on.scene.dust_smoke, "dust and smoke chosen on were not drawn by the gpu");

  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 20; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.dust_smoke && front.options().chosen(look_id::dust_smoke) && game::preferences::load(scratch / "redux.cfg").scene.dust_smoke,
          "Options did not turn dust and smoke on and save them");
  auto const &scene{front.options().scene};
  require(!scene.clouds && !scene.time_of_day_skies && !scene.prop_vapour && !scene.living_people && !scene.haze && !scene.glow && !scene.building_shadows
          && scene.renderer == graphics::renderer_kind::cpu, "the dust and smoke option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.dust_smoke && !game::preferences::load(scratch / "redux.cfg").scene.dust_smoke, "Options did not turn dust and smoke off again");
  // The row before it is Propellers and vapour, and the one after the Ground texture.
  front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.prop_vapour && !front.options().scene.dust_smoke, "the row before dust and smoke is not Propellers and vapour");
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.ground_texture && !front.options().scene.dust_smoke, "the row after dust and smoke is not the Ground texture");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void field_checks() {
  /// The field is the same for the same moment and moves with the clock; each source raises what it should and nothing
  /// else does; the memory notes touchdowns and explosions and forgets when the clock goes back; sand is told from grass
  auto white_sands{world::load_theatre("white_sands")};
  vec3<double> const eye{vec3<double>{final_approach.position}};
  graphics::smoke_memory const empty;
  auto field{[&](world::theatre const &theatre, std::span<unsigned int const> burning, graphics::smoke_memory const &memory,
                 std::optional<graphics::aircraft_wake> const &wake, double const seconds){
    return graphics::dust_smoke_field(theatre, burning, memory, wake, eye, seconds, graphics::smoke_frame::range);
  }};
  auto same{[](std::vector<graphics::smoke_puff> const &a, std::vector<graphics::smoke_puff> const &b){
    return std::ranges::equal(a, b, [](auto const &p, auto const &q){
      return p.centre.x == q.centre.x && p.centre.y == q.centre.y && p.centre.z == q.centre.z && p.radius == q.radius && p.density == q.density && p.seed == q.seed;
    });
  }};
  require(field(white_sands, {}, empty, std::nullopt, 10).empty(), "White Sands raised dust or smoke with nothing to raise it");

  // A crater smokes, the same at the same moment, otherwise later, and less as it fades; a spent one does not.
  white_sands.objects.push_back(crater_at(-560'000, -8'000));
  unsigned int const crater{static_cast<unsigned int>(white_sands.objects.size() - 1)};
  auto const smoking{field(white_sands, {}, empty, std::nullopt, 10)};
  std::cout << "A fresh crater: " << smoking.size() << " puffs\n";
  require(!smoking.empty() && same(smoking, field(white_sands, {}, empty, std::nullopt, 10)), "a crater's smoke is not the same at the same moment");
  require(!same(smoking, field(white_sands, {}, empty, std::nullopt, 10.5)), "a crater's smoke did not move with the clock");
  require(std::ranges::all_of(smoking, [](auto const &puff){return puff.centre.z > 0 && puff.density > 0 && puff.density <= 1;}),
          "a crater's smoke went below the ground or out of its density's range");
  auto density{[](std::vector<graphics::smoke_puff> const &puffs){
    double total{0};
    for(auto const &puff : puffs) total += puff.density;
    return total;
  }};
  white_sands.objects[crater].timer = 600;
  require(density(field(white_sands, {}, empty, std::nullopt, 10)) < density(smoking) * 0.6, "a fading crater did not smoke less");
  white_sands.objects[crater].timer = 0;
  require(field(white_sands, {}, empty, std::nullopt, 10).empty(), "a spent crater smoked");
  // A crater placed with the scenery, as the Slalom's pond is, is no bomb's and does not smoke.
  white_sands.objects[crater].timer = 3000;
  white_sands.objects[crater].pose = world::model_pose::normal;
  require(field(white_sands, {}, empty, std::nullopt, 10).empty(), "a scenery crater smoked");
  white_sands.objects[crater].pose = world::model_pose::blast_crater;
  // Nor does a planted charge's crater, whose timer never runs down: it would smoke at full strength for ever.
  {
    auto planted{white_sands};
    planted.objects[crater].flags |= std::to_underlying(world::object_flag::special);
    require(field(planted, {}, empty, std::nullopt, 10).empty(), "a planted charge's crater smoked");
  }
  white_sands.objects[crater].timer = 3000;
  require(graphics::dust_smoke_field(white_sands, {}, empty, std::nullopt, vec3<double>{eye.x + 5'000'000, eye.y, eye.z}, 10, graphics::smoke_frame::range).empty(),
          "a crater 50 km away smoked");
  white_sands.objects.pop_back();

  // A burning wreck's plume rises above it and leans with the wind; it is far thicker than a crater's smoke.
  std::array<unsigned int, 1> constexpr radar{37};
  auto const plume{field(white_sands, radar, empty, std::nullopt, 30)};
  auto const &base{white_sands.objects[radar[0]].position};
  double highest{0};
  for(auto const &puff : plume) highest = std::max(highest, puff.centre.z - base.z);
  std::cout << "A burning wreck: " << plume.size() << " puffs, rising " << highest / 100 << " m\n";
  require(plume.size() > 40 && highest > 3'000 && density(plume) > density(smoking), "a burning wreck's plume did not rise thick above it");
  // A wreck still moving, as a generator orb does as it collapses, has none until it rests: the column would move with it.
  {
    auto falling{white_sands};
    falling.objects[radar[0]].velocity = {0, 0, -200};
    require(field(falling, radar, empty, std::nullopt, 30).empty(), "a falling wreck's plume moved with it");
  }
  // A wreck first seen burning in a frame that follows on from another rises from then, its column growing as it burns;
  // one already burning when first seen, as in a single frame, has its whole column. So does a fresh bomb crater.
  {
    auto highest_over{[&](std::vector<graphics::smoke_puff> const &puffs){
      double result{0};
      for(auto const &puff : puffs) result = std::max(result, puff.centre.z - base.z);
      return result;
    }};
    graphics::smoke_memory kindling;
    kindling.observe(white_sands, {}, std::nullopt, 29.5);
    kindling.observe(white_sands, {}, std::nullopt, 29.6, radar);
    auto const young{field(white_sands, radar, kindling, std::nullopt, 30)};
    std::cout << "A wreck burning for 0.4 s: " << young.size() << " puffs, rising " << highest_over(young) / 100 << " m\n";
    require(!young.empty() && highest_over(young) < 1'000 && density(young) < density(plume) * 0.2, "a wreck just set burning had a whole column");
    kindling.observe(white_sands, {}, std::nullopt, 50, radar);
    require(same(field(white_sands, radar, kindling, std::nullopt, 50), field(white_sands, radar, empty, std::nullopt, 50)),
            "a wreck burning for 20 s did not have its whole column");
    graphics::smoke_memory already;
    already.observe(white_sands, {}, std::nullopt, 30, radar);
    require(same(field(white_sands, radar, already, std::nullopt, 30), plume), "a wreck already burning when first seen had no whole column");
    auto bombed{white_sands};
    bombed.objects.push_back(crater_at(-560'000, -8'000));
    graphics::smoke_memory bombing;
    bombing.observe(white_sands, {}, std::nullopt, 9.5);
    bombing.observe(bombed, {}, std::nullopt, 9.6);
    auto const fresh{field(bombed, {}, bombing, std::nullopt, 10)};
    require(density(fresh) < density(field(bombed, {}, empty, std::nullopt, 10)) * 0.2, "a crater just made had a whole column of smoke");
  }

  // A damaged aircraft trails smoke, more the more it is damaged; an undamaged one trails none, in the air raises no
  // dust, and on the ground raises dust only when it rolls fast enough.
  vec3<double> const ahead{-540'000, -8'000, 5'000};
  require(field(white_sands, {}, empty, flying(ahead, 0), 10).empty(), "an undamaged aircraft trailed smoke");
  auto const light{field(white_sands, {}, empty, flying(ahead, 6), 10)};
  auto const heavy{field(white_sands, {}, empty, flying(ahead, 30), 10)};
  std::cout << "A trail at damage 6: density " << density(light) << ", at damage 30: " << density(heavy) << '\n';
  require(!light.empty() && density(heavy) > density(light) * 2, "more damage did not trail more smoke");
  require(std::ranges::all_of(heavy, [&](auto const &puff){return puff.centre.x >= ahead.x - 1'000;}), "a trail lay ahead of the aircraft");
  vec3<double> const runway{-700'000, -8'000, 150};
  require(field(white_sands, {}, empty, rolling(runway, 3'000, false), 10).empty(), "an aircraft in the air raised dust");
  require(field(white_sands, {}, empty, rolling(runway, 300, true), 10).empty(), "an aircraft taxiing slowly raised dust");
  auto const sand_dust{field(white_sands, {}, empty, rolling(runway, 5'000, true), 10)};
  auto const paving_dust{field(white_sands, {}, empty, rolling(runway, 5'000, true, true), 10)};
  require(!sand_dust.empty() && density(paving_dust) < density(sand_dust), "rolling on the runway raised as much dust as on the sand");
  // A trail first seen whole, as when the look is turned on, stays where it was drawn once the aircraft is left.
  {
    graphics::smoke_memory fresh;
    fresh.observe(white_sands, {}, flying(ahead, 30), 10);
    auto const drawn{field(white_sands, {}, fresh, flying(ahead, 30), 10)};
    fresh.observe(white_sands, {}, std::nullopt, 10.01);
    auto const kept{field(white_sands, {}, fresh, std::nullopt, 10.01)};
    require(!drawn.empty() && kept.size() + 1 >= drawn.size(), "a trail first seen whole vanished when the aircraft was left");
  }
  // Left or lost, as when the pilot ejects or the aircraft is destroyed, the aircraft puts out no more, but its trail and
  // dust stay where they were put out and fade as they would have; a frame that follows on from none has none of them.
  {
    graphics::smoke_memory left;
    auto smoking_landing{[&](double const at){
      auto wake{rolling({runway.x - 6'000 * (at - 20), runway.y, runway.z}, 6'000, true)};
      wake.damage = 30;
      return wake;
    }};
    for(unsigned int frame{0}; frame != 60; ++frame) left.observe(white_sands, {}, smoking_landing(20 + frame / 30.0), 20 + frame / 30.0);
    // A break in the path, as after the map, where the clock stood still, changes nothing already put out.
    {
      auto going{left};
      going.observe(white_sands, {}, smoking_landing(21.99), 21.99);
      auto broken{left};
      broken.lapse();
      broken.observe(white_sands, {}, smoking_landing(21.99), 21.99);
      auto const before{field(white_sands, {}, going, smoking_landing(21.99), 21.99)};
      auto const after{field(white_sands, {}, broken, smoking_landing(21.99), 21.99)};
      require(before.size() == after.size() && std::ranges::equal(before, after, [](auto const &p, auto const &q){
                return (p.centre - q.centre).length() < 1 && p.radius == q.radius && p.seed == q.seed;
              }), "a break in the aircraft's path changed its trail");
    }
    // A jump, as through a portal, within the step of the clock the last frame was in: the broken path keeps that step.
    {
      graphics::smoke_memory long_flown;
      for(unsigned int frame{0}; frame != 150; ++frame) long_flown.observe(white_sands, {}, smoking_landing(17 + frame / 30.0), 17 + frame / 30.0);
      auto going{long_flown};
      going.observe(white_sands, {}, smoking_landing(21.99), 21.99);
      auto jumped{smoking_landing(21.99)};
      jumped.position.y += 300'000;
      for(auto &wheel : jumped.wheels) wheel.y += 300'000;
      long_flown.observe(white_sands, {}, jumped, 21.99);
      auto near_path{[&](std::vector<graphics::smoke_puff> const &puffs){
        std::vector<graphics::smoke_puff> result;
        for(auto const &puff : puffs) if(std::abs(puff.centre.y - runway.y) < 100'000) result.push_back(puff);
        return result;
      }};
      auto const before{near_path(field(white_sands, {}, going, smoking_landing(21.99), 21.99))};
      auto const after{near_path(field(white_sands, {}, long_flown, jumped, 21.99))};
      require(!before.empty() && before.size() == after.size() && std::ranges::equal(before, after, [](auto const &p, auto const &q){
                return (p.centre - q.centre).length() < 1 && p.radius == q.radius && p.seed == q.seed;
              }), "a jump took the broken path's last step");
    }
    auto const flown{field(white_sands, {}, left, smoking_landing(21.99), 21.99)};
    left.observe(white_sands, {}, std::nullopt, 22);
    auto const lingering{field(white_sands, {}, left, std::nullopt, 22)};
    std::cout << "A trail and dust as the aircraft was left: " << flown.size() << " puffs, " << lingering.size() << " just after\n";
    require(lingering.size() > flown.size() / 2, "an aircraft's trail and dust vanished when it was left");
    // Boarding another aircraft starts its own path; the last one's trail and dust still fade where they were.
    auto boarded{rolling({runway.x - 20'000, runway.y + 3'000, runway.z}, 0, true)};
    boarded.aircraft = 1;
    auto still{left};
    still.observe(white_sands, {}, boarded, 22.5);
    auto const after_boarding{field(white_sands, {}, still, boarded, 22.5)};
    require(still.at(static_cast<int64_t>(std::floor(22.5 / graphics::smoke_memory::step))) && !after_boarding.empty()
            && std::ranges::all_of(after_boarding, [&](auto const &puff){return puff.centre.x > runway.x - 20'000 + 3'000;}),
            "boarding another aircraft wiped the last one's trail, or the new one trailed it");
    // Boarding yet another before that has faded keeps both earlier paths' trails.
    auto second{rolling({runway.x - 20'000, runway.y + 30'000, runway.z}, 6'000, true)};
    second.aircraft = 1;
    second.damage = 30;
    auto twice{left};
    twice.observe(white_sands, {}, second, 22.5);
    auto third{boarded};
    third.aircraft = 2;
    twice.observe(white_sands, {}, third, 22.6);
    auto const both{field(white_sands, {}, twice, third, 22.6)};
    require(std::ranges::any_of(both, [&](auto const &puff){return std::abs(puff.centre.y - runway.y) < 5'000;})
            && std::ranges::any_of(both, [&](auto const &puff){return std::abs(puff.centre.y - runway.y - 30'000) < 5'000;}),
            "a second break in the path wiped the first one's trail");
    // Boarding another after a while unobserved keeps the steps between as they were drawn, along the path then flown,
    // when yet another is boarded.
    {
      auto gap{left};
      gap.observe(white_sands, {}, second, 23);
      auto kept{gap};
      kept.observe(white_sands, {}, second, 23.5);
      gap.observe(white_sands, {}, third, 23.5);
      auto near_second{[&](std::vector<graphics::smoke_puff> const &puffs){
        std::vector<graphics::smoke_puff> result;
        for(auto const &puff : puffs) if(std::abs(puff.centre.y - runway.y - 30'000) < 5'000) result.push_back(puff);
        return result;
      }};
      auto const flying_on{near_second(field(white_sands, {}, kept, second, 23.5))};
      auto const switched{near_second(field(white_sands, {}, gap, third, 23.5))};
      require(switched.size() > flying_on.size() / 2 && std::ranges::all_of(switched, [&](auto const &puff){
                return std::ranges::any_of(flying_on, [&](auto const &other){
                  return (puff.centre - other.centre).length() < 1 && puff.radius == other.radius && puff.seed == other.seed;
                });
              }), "the steps before an aircraft was boarded were drawn again along another's course");
    }
    left.observe(white_sands, {}, std::nullopt, 23);
    require(density(field(white_sands, {}, left, std::nullopt, 23)) < density(lingering), "a left aircraft's trail did not fade");
    left.observe(white_sands, {}, std::nullopt, 25.5);
    require(field(white_sands, {}, left, std::nullopt, 25.5).empty(), "a left aircraft's trail never faded");
  }

  // The memory: a touchdown seen between two frames, then dust where it happened; an explosion, then smoke; a clock
  // that goes back forgets them.
  graphics::smoke_memory memory;
  // Flying in at 60 m/s and 3 m up, `at` seconds into the session.
  auto landing{[&](double const at){return rolling({runway.x - 6'000 * (at - 20), runway.y, 300}, 6'000, false);}};
  double seconds{20};
  for(unsigned int frame{0}; frame != 30; ++frame) {
    seconds = 20 + frame / 30.0;
    memory.observe(white_sands, {}, landing(seconds), seconds);
  }
  require(memory.events().empty() && memory.at(static_cast<int64_t>(std::floor(seconds / graphics::smoke_memory::step))) != nullptr,
          "the memory did not note the aircraft's path, or noted an event before any");
  seconds += 1.0 / 30;
  memory.observe(white_sands, {}, rolling({runway.x - 6'000 * (seconds - 20), runway.y, runway.z}, 6'000, true), seconds);
  require(memory.events().size() == 1 && memory.events()[0].touchdown, "a touchdown was not noted");
  auto const burst{field(white_sands, {}, memory, std::nullopt, seconds + 0.5)};
  require(!burst.empty(), "a touchdown raised no dust");
  // Frames at another rate note the same straight path.
  graphics::smoke_memory other;
  for(unsigned int frame{0}; frame != 60; ++frame) other.observe(white_sands, {}, landing(20 + frame / 60.0), 20 + frame / 60.0);
  auto const index{static_cast<int64_t>(std::floor(20.5 / graphics::smoke_memory::step))};
  require(memory.at(index) && other.at(index) && std::abs(memory.at(index)->position.x - other.at(index)->position.x) < 1e-3
          && std::abs(memory.at(index)->position.x - landing(static_cast<double>(index) * graphics::smoke_memory::step).position.x) < 1e-3,
          "the memory's straight path depends on the frame rate");
  auto exploding{white_sands};
  exploding.objects.push_back({.position{-560'000, -8'000, 2'000}, .type{world::object_type::explosion}, .flags{std::to_underlying(world::object_flag::present)},
                               .timer{5}});
  memory.observe(exploding, {}, std::nullopt, seconds + 1);
  exploding.objects.back().timer = 2;
  memory.observe(exploding, {}, std::nullopt, seconds + 1.1);
  require(memory.events().size() == 2 && !memory.events()[1].touchdown, "an explosion was not noted once");
  // A new explosion in the same slot, its timer started again, is another.
  exploding.objects.back().timer = 5;
  memory.observe(exploding, {}, std::nullopt, seconds + 1.2);
  exploding.objects.back().timer = 4;
  memory.observe(exploding, {}, std::nullopt, seconds + 1.25);
  require(memory.events().size() == 3, "a new explosion in an old one's slot was not noted once");
  // After frames that did not draw the look, one still going is not noted again, but a later one in its slot, after the
  // one seen there must have gone, is, though its timer has run down as far.
  memory.lapse();
  exploding.objects.back().timer = 3;
  memory.observe(exploding, {}, std::nullopt, seconds + 1.28);
  require(memory.events().size() == 3, "an explosion still going after a lapse was noted again");
  memory.lapse();
  exploding.objects.back().timer = 2;
  memory.observe(exploding, {}, std::nullopt, seconds + 3);
  require(memory.events().size() == 4, "a new explosion in an old one's slot after a lapse was not noted");
  require(field(white_sands, {}, memory, std::nullopt, seconds + 10).size() > burst.size() / 4, "an explosion left no smoke");
  require(field(white_sands, {}, memory, std::nullopt, seconds + 1 + graphics::smoke_memory::lasting + 1).empty(), "an explosion's smoke never faded");
  // A jump, through a portal or to another mission's start, is no path: the memory starts again where it landed.
  graphics::smoke_memory jumping;
  for(unsigned int frame{0}; frame != 30; ++frame) jumping.observe(white_sands, {}, landing(20 + frame / 30.0), 20 + frame / 30.0);
  auto jumped{landing(21)};
  jumped.position.x += 5'000'000;
  jumping.observe(white_sands, {}, jumped, 21);
  auto const newest{static_cast<int64_t>(std::floor(21 / graphics::smoke_memory::step))};
  require(jumping.at(newest) && jumping.at(newest)->position.x == jumped.position.x && !jumping.at(newest - 1), "a jump was remembered as a path");
  // Another aircraft taken over, however near, is no path either.
  graphics::smoke_memory switching;
  for(unsigned int frame{0}; frame != 30; ++frame) switching.observe(white_sands, {}, landing(20 + frame / 30.0), 20 + frame / 30.0);
  auto other_aircraft{landing(21)};
  other_aircraft.aircraft = 1;
  switching.observe(white_sands, {}, other_aircraft, 21);
  require(switching.at(newest) && !switching.at(newest - 1), "a path ran from one aircraft into another");
  // The first frame's step of the grid is where the aircraft was then on its course, not where it is in that frame.
  graphics::smoke_memory starting;
  starting.observe(white_sands, {}, landing(20.04), 20.04);
  auto const start{static_cast<int64_t>(std::floor(20.04 / graphics::smoke_memory::step))};
  require(starting.at(start) && std::abs(starting.at(start)->position.x - landing(static_cast<double>(start) * graphics::smoke_memory::step).position.x) < 1e-3,
          "the first frame's sample was put at another moment's place");
  memory.observe(white_sands, {}, std::nullopt, 1);
  require(memory.events().empty(), "a clock that went back did not forget");

  // Sand is pale or yellow to red, and not dark: vehicles raise dust in the deserts and the wasteland, not on grass or ice.
  for(auto const &[theatre, sand] : {std::pair{"white_sands", true}, std::pair{"wasteland", true}, std::pair{"other_worlds/quari", true}, std::pair{"morning", false},
                                     std::pair{"dusk", false}, std::pair{"other_worlds/flatland", false}, std::pair{"other_worlds/iceworld", false},
                                     std::pair{"other_worlds/tundra", false}, std::pair{"other_worlds/midnight", false}}) {
    auto const ground{graphics::ground_colour(world::load_theatre(theatre), eye)};
    std::cout << theatre << ": ground (" << +ground.red << ", " << +ground.green << ", " << +ground.blue << ") is " << (graphics::sandy(ground) ? "" : "not ") << "sand\n";
    require(graphics::sandy(ground) == sand, "a theatre's ground was taken for sand, or its sand was not");
  }
  // Magenta is not sand, though it is a red that is not dark.
  require(!graphics::sandy({220, 60, 200}) && graphics::sandy({220, 150, 90}), "magenta was taken for sand, or orange was not");
  // A vehicle on sand raises dust as it drives, and none parked; one on grass raises none, nor one on a runway's paving.
  graphics::paving const paved{.centre{-560'000, -8'000, 0}, .extents{20'000, 3'000, 100}};
  for(auto const &[name, sand] : {std::pair{"white_sands", true}, std::pair{"morning", false}}) {
    auto theatre{world::load_theatre(name)};
    theatre.objects.push_back({.position{-560'000, -8'000, 0}, .velocity{-400, 0, 0}, .type{world::object_type::rescue_van},
                               .flags{std::to_underlying(world::object_flag::present)}});
    graphics::smoke_memory seen;
    seen.observe(theatre, {}, std::nullopt, 10);
    require(field(theatre, {}, seen, std::nullopt, 10).empty() != sand, "a vehicle driving raised dust off sand, or none on it");
    graphics::smoke_memory runway_seen;
    runway_seen.observe(theatre, std::span{&paved, 1}, std::nullopt, 10);
    require(field(theatre, {}, runway_seen, std::nullopt, 10).empty(), "a vehicle on a runway's paving raised dust");
    // A runway raised overhead, as Quari's lowest are 60 metres up in boxes 80 metres high, is not under its wheels.
    graphics::paving const raised{.centre{-560'000, -8'000, 6'000}, .extents{20'000, 3'000, 8'000}};
    graphics::smoke_memory under_seen;
    under_seen.observe(theatre, std::span{&raised, 1}, std::nullopt, 10);
    require(field(theatre, {}, under_seen, std::nullopt, 10).empty() != sand, "a vehicle under a raised runway raised no dust off sand, or some on grass");
    theatre.objects.back().velocity = {0, 0, 0};
    graphics::smoke_memory parked;
    parked.observe(theatre, {}, std::nullopt, 10);
    require(field(theatre, {}, parked, std::nullopt, 10).empty(), "a parked vehicle raised dust");
  }
  // A vehicle's dust stays where it raised it: driving one way, then turning, it lies along the way it came; stopping,
  // it fades out; gone, its fades out too, rather than vanishing with it.
  {
    auto theatre{white_sands};
    theatre.objects.push_back({.position{-560'000, -8'000, 0}, .velocity{-400, 0, 0}, .type{world::object_type::rescue_van},
                               .flags{std::to_underlying(world::object_flag::present)}});
    auto &van{theatre.objects.back()};
    graphics::smoke_memory seen;
    double at{10};
    auto drive{[&](double const until){
      for(; at < until - 1e-9; at += 1.0 / 30) {
        van.position.x = static_cast<int32_t>(-560'000 + van.velocity.x / game::timing::seconds_per_step * (at - 10));
        seen.observe(theatre, {}, std::nullopt, at);
      }
    }};
    drive(11);
    std::cout << "A van driving: " << seen.wisps().size() << " puffs remembered\n";
    require(!seen.wisps().empty() && std::ranges::all_of(seen.wisps(), [](auto const &wisp){return wisp.position.y == -8'000;}), "a van's dust was not along its way");
    // A frame after a gap of more than a second puts out no puff twice.
    {
      auto gap{seen};
      auto later{theatre};
      later.objects.back().position.x = static_cast<int32_t>(-560'000 + van.velocity.x / game::timing::seconds_per_step * (at + 1.1 - 10));
      gap.observe(later, {}, std::nullopt, at + 1.1);
      std::vector<double> times;
      for(auto const &wisp : gap.wisps()) times.push_back(wisp.seconds);
      std::ranges::sort(times);
      require(std::ranges::adjacent_find(times) == times.end(), "a frame after a gap put out a van's puffs twice");
    }
    // A van that jumps, or a fragment in its slot, is a new source: its puffs are put out along its present course.
    {
      auto jumped{seen};
      auto later{theatre};
      later.objects.back().position.x += 5'000'000;
      jumped.observe(later, {}, std::nullopt, at + 0.01);
      require(std::ranges::count_if(jumped.wisps(), [&](auto const &wisp){return wisp.position.x > -560'000 + 4'000'000;}) > 100,
              "a van that jumped raised no trail of dust where it landed");
      auto replaced{seen};
      later = theatre;
      later.objects.back().type = world::object_type::incendiary_fragment;
      replaced.observe(later, {}, std::nullopt, at + 0.01);
      require(std::ranges::count_if(replaced.wisps(), [](auto const &wisp){return !wisp.dust;}) > 10, "a fragment in a van's slot trailed no wisp of smoke");
    }
    // A burning fragment that falls and another put out in its slot between two frames, a few metres away, is a new
    // source too, told by its timer, which counts down from its start: its wisps lie along its own course, not on the
    // way from the old one.
    {
      auto fragments{white_sands};
      fragments.objects.push_back({.position{-560'000, -8'000, 30'000}, .velocity{-100, 0, 0}, .type{world::object_type::incendiary_fragment},
                                   .flags{std::to_underlying(world::object_flag::present)}, .timer{100}});
      auto &fragment{fragments.objects.back()};
      graphics::smoke_memory burning;
      for(unsigned int frame{0}; frame != 30; ++frame) {
        fragment.position.x -= 100;
        fragment.timer -= 1;
        burning.observe(fragments, {}, std::nullopt, 10 + frame / 30.0);
      }
      fragment.position = {fragment.position.x + 500, -8'000 + 500, 30'000};
      fragment.velocity = {0, 100, 0};
      fragment.timer = 140;
      burning.observe(fragments, {}, std::nullopt, 11);
      auto const along{std::ranges::count_if(burning.wisps(), [&](auto const &wisp){return !wisp.dust && wisp.position.x == fragment.position.x;})};
      require(along > 10, "a new fragment in a fallen one's slot had its wisps drawn from where the old one was");
    }
    // With the look off for a moment, frames go unobserved: a van that takes another's slot then, a few metres on, has its
    // puffs put out along its own course, not on the way from the old one; and one that drove on puts out none twice.
    {
      auto lapsed{seen};
      auto later{theatre};
      lapsed.lapse();
      later.objects.back().position.x += 500;
      lapsed.observe(later, {}, std::nullopt, at + 0.5);
      require(std::ranges::none_of(lapsed.wisps(), [&](auto const &wisp){return wisp.seconds > at - 1.0 / 30 && wisp.position.x < later.objects.back().position.x;}),
              "a van taking another's slot while the look was off had its dust drawn from where the old one was");
      auto drove{seen};
      later = theatre;
      drove.lapse();
      later.objects.back().position.x = static_cast<int32_t>(-560'000 + van.velocity.x / game::timing::seconds_per_step * (at + 0.5 - 10));
      drove.observe(later, {}, std::nullopt, at + 0.5);
      std::vector<double> times;
      for(auto const &wisp : drove.wisps()) times.push_back(wisp.seconds);
      std::ranges::sort(times);
      require(std::ranges::adjacent_find(times) == times.end() && !times.empty() && times.back() > at,
              "a van that drove on while the look was off put out puffs twice, or none");
    }
    van.velocity = {0, -400, 0};
    // The last frame before the turn.
    double const turned{at - 1.0 / 30};
    for(unsigned int frame{0}; frame != 6; ++frame, at += 1.0 / 30) {
      van.position.y -= 400;
      seen.observe(theatre, {}, std::nullopt, at);
    }
    require(std::ranges::all_of(seen.wisps(), [&](auto const &wisp){return wisp.seconds > turned || wisp.position.y == -8'000;}),
            "a van's dust swung round when it turned");
    van.velocity = {0, 0, 0};
    seen.observe(theatre, {}, std::nullopt, at);
    require(!field(theatre, {}, seen, std::nullopt, at + 0.3).empty(), "a van's dust vanished when it stopped");
    van.flags = 0;
    seen.observe(theatre, {}, std::nullopt, at + 0.3);
    require(!field(theatre, {}, seen, std::nullopt, at + 0.3).empty(), "a van's dust vanished with it");
    seen.observe(theatre, {}, std::nullopt, at + 2.5);
    require(field(theatre, {}, seen, std::nullopt, at + 2.5).empty() && seen.wisps().empty(), "a van's dust never faded");
  }

  // Seen from the eye: in model units, the nearest puffs thinned, dark at night, and gone beyond a draw distance.
  white_sands.objects.push_back(crater_at(-560'000, -8'000));
  auto const rotation{maths::make_rotation(final_approach.attitude)};
  auto const puffs{field(white_sands, {}, empty, std::nullopt, 10)};
  auto const day{graphics::frame_dust_smoke(white_sands, render::ega_palette, graphics::palette_effect_tables([](graphics::colour_table &){}), puffs,
                                            final_approach.position, rotation, {0, 0, 1}, false)};
  require(day.puffs.size() == puffs.size() && day.fade_end * 2 == graphics::smoke_frame::range, "a frame did not keep its field's puffs out to the range");
  require(std::ranges::all_of(day.puffs, [](auto const &puff){return puff.centre.x > 0;}), "smoke 500 m ahead was not ahead in camera space");
  auto const night{graphics::frame_dust_smoke(world::load_theatre("other_worlds/midnight"), render::ega_palette, graphics::palette_effect_tables([](graphics::colour_table &){}),
                                              puffs, final_approach.position, rotation, {0, 0, 1}, false)};
  require(std::ranges::all_of(std::views::iota(size_t{0}, day.puffs.size()), [&](size_t const i){return night.puffs[i].colour[0] < day.puffs[i].colour[0] * 0.5;}),
          "smoke was not darker at night");
  auto const short_sight{graphics::frame_dust_smoke(white_sands, render::ega_palette, graphics::palette_effect_tables([](graphics::colour_table &){}), puffs,
                                                    final_approach.position, rotation, {0, 0, 1}, false, 0.2)};
  require(short_sight.puffs.empty(), "smoke 500 m away showed beyond a 200 m draw distance");
}

struct drawn {
  render::framebuffer output;
  graphics::render_statistics statistics;
  uint32_t random{0};
};

drawn render_with(world::theatre const &theatre, graphics::camera const &eye, graphics::world_backend *const backend, bool const dust_smoke, bool const looks = false,
                  bool const building_shadows = false) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.renderer = backend ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
  settings.dust_smoke = dust_smoke;
  settings.haze = looks;
  settings.sun_lighting = looks;
  settings.building_shadows = building_shadows;
  renderer.configure(settings);
  renderer.attach(backend);
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  drawn result;
  game::session session{geometry, world::load_theatre("white_sands")};
  graphics::instrument_telemetry const telemetry{
    .aircraft{session.craft()},
    .controls{},
  };
  result.statistics = renderer.render(theatre, eye, 0, 0, random, result.output, eye.cockpit ? &telemetry : nullptr);
  result.random = random.next();
  return result;
}

bool same_counts(graphics::render_statistics const &a, graphics::render_statistics const &b) {
  return a.objects == b.objects && a.polygons == b.polygons && a.lines == b.lines && a.discs == b.discs;
}

// Notes the dust and smoke handed to it, drawing nothing.
class noting_backend final : public graphics::world_backend {
public:
  unsigned int frames{0};
  unsigned int smoky{0};

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &, render::framebuffer &) override {
    ++frames;
    if(frame.dust_smoke) ++smoky;
  }
};

// The short final with a smoking crater 500 m ahead and a damaged aircraft 300 m ahead trailing smoke.
graphics::camera smoky_final(world::theatre &theatre) {
  theatre.objects.push_back(crater_at(-560'000, -8'000));
  graphics::camera eye{final_approach};
  eye.elapsed = 10;
  eye.wake = flying({-540'000, -8'000, 5'000}, 30);
  return eye;
}

void cpu_checks() {
  /// The CPU renderer never draws dust or smoke: its frames, what it counts and the simulation's random numbers are the
  /// same with them on; the GPU is handed them only when they are on; and the session tells them its aircraft
  for(auto const &[name, theatre_name] : {std::pair{"White Sands", "white_sands"}, std::pair{"Morning", "morning"}, std::pair{"Midnight", "other_worlds/midnight"}}) {
    auto theatre{world::load_theatre(theatre_name)};
    auto const eye{smoky_final(theatre)};
    for(bool const looks : {false, true}) {
      auto const off{render_with(theatre, eye, nullptr, false, looks)};
      auto const on{render_with(theatre, eye, nullptr, true, looks)};
      require(std::ranges::equal(off.output.pixels, on.output.pixels, same_colour), "the cpu renderer drew dust or smoke");
      require(same_counts(off.statistics, on.statistics) && off.random == on.random, "dust and smoke changed what the cpu renderer drew or the simulation's numbers");
      noting_backend without;
      noting_backend with;
      auto const gpu_off{render_with(theatre, eye, &without, false, looks)};
      auto const gpu_on{render_with(theatre, eye, &with, true, looks)};
      require(without.frames == 1 && without.smoky == 0, "the gpu was handed dust and smoke while they were off");
      require(with.frames == 1 && with.smoky == 1, "the gpu was not handed dust and smoke while they were on");
      require(same_counts(gpu_off.statistics, gpu_on.statistics) && gpu_off.random == gpu_on.random,
              "dust and smoke changed what the scene recorded or the simulation's numbers");
    }
    std::cout << name << ": the cpu draws the same with dust and smoke on\n";
  }
  // The session tells the drawn view of the aircraft flown, undamaged, and of none while the player is on foot; the camera
  // gameplay reads for every object it updates does not carry it.
  resources::geometry_bank geometry{resources::engine_data_asset()};
  game::session session{geometry, world::load_theatre("white_sands")};
  require(!session.render_camera().wake, "a pilot on foot trailed an aircraft's dust and smoke");
  session.begin_scripted_flight({-600'000, -8'000, 30'000}, {.heading{32'768}, .pitch{0}, .roll{0}}, 4'000, 160, false, 7);
  auto const wake{session.render_camera().wake};
  require(wake && wake->damage == 0 && !wake->on_ground, "a flight's camera did not carry its aircraft, flying and undamaged");
  require(!session.camera().wake, "the camera gameplay reads carried the aircraft's dust and smoke");
  require(wake->velocity.x < -1'000 && std::abs(wake->velocity.y) < 100, "the aircraft's velocity in world units a second is not along its heading");
  require(std::abs(wake->wheels[0].z - wake->wheels[1].z) < 50 && std::hypot(wake->wheels[0].x - wake->wheels[1].x, wake->wheels[0].y - wake->wheels[1].y) > 100
          && wake->wheels[0].z < wake->position.z, "the aircraft's wheels are not level, apart and beneath it");
  std::cout << "A flight's aircraft at " << wake->velocity.length() / 100 << " m/s, its wheels " << (wake->wheels[0] - wake->wheels[1]).length() / 100 << " m apart\n";
}

#ifdef CORNCOB_HEADLESS_GPU

// At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
bool in_view(unsigned int const x, unsigned int const y) {
  return y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690);
}

class drawing_backend final : public graphics::world_backend {
private:
  corncob::gpu::world_renderer &gpu;

public:
  explicit drawing_backend(corncob::gpu::world_renderer &gpu) : gpu{gpu} {}

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override {
    if(!gpu.draw(frame, drawing, output)) throw std::runtime_error{gpu.failure()};
  }
};

struct changes {
  unsigned int view{0};                                                        // Pixels changed in the views.
  unsigned int panel{0};                                                       // Around them.
  int brightened{0};                                                           // The most a pixel's channels' sum rose by.
};
changes compare(drawn const &a, drawn const &b) {
  changes result;
  for(unsigned int y{0}; y != 700; ++y) {
    for(unsigned int x{0}; x != 1280; ++x) {
      auto const &p{a.output.pixels[y * 1280 + x]};
      auto const &q{b.output.pixels[y * 1280 + x]};
      if(same_colour(p, q)) continue;
      if(!in_view(x, y)) {
        ++result.panel;
        continue;
      }
      ++result.view;
      result.brightened = std::max(result.brightened, (q.red + q.green + q.blue) - (p.red + p.green + p.blue));
    }
  }
  return result;
}

void scene_checks(corncob::gpu::world_renderer &gpu) {
  /// On the GPU, the crater's smoke and the aircraft's trail show ahead and leave the panel alone, the same moment draws
  /// the same, an undamaged aircraft trails nothing, night keeps them dark and a fade to black hides them
  drawing_backend backend{gpu};
  auto white_sands{world::load_theatre("white_sands")};
  auto const eye{smoky_final(white_sands)};
  for(bool const looks : {false, true}) {
    char const *const name{looks ? " with haze and sun lighting" : ""};
    auto const off{render_with(white_sands, eye, &backend, false, looks)};
    auto const on{render_with(white_sands, eye, &backend, true, looks)};
    auto const shown{compare(off, on)};
    std::cout << "White Sands' short final" << name << ": dust and smoke change " << shown.view << " view pixels\n";
    require(shown.panel == 0, "dust or smoke changed the cockpit panel");
    require(shown.view > 2000, "no smoke showed ahead");
    require(std::ranges::equal(on.output.pixels, render_with(white_sands, eye, &backend, true, looks).output.pixels, same_colour),
            "the same moment drew other dust and smoke");
    auto later{eye};
    later.elapsed = 11;
    require(compare(on, render_with(white_sands, later, &backend, true, looks)).view > 100, "the smoke did not move with the clock");
    // Its shadows still land fully opaque.
    auto const shaded{render_with(white_sands, eye, &backend, true, looks, true)};
    require(std::ranges::all_of(shaded.output.pixels, [](auto const &p){return p.alpha == 255;}), "shadows beneath smoke left the frame less than opaque");
  }
  // Without the crater, an undamaged aircraft trails nothing.
  {
    auto clear{world::load_theatre("white_sands")};
    auto plain{final_approach};
    plain.elapsed = 10;
    plain.wake = flying({-540'000, -8'000, 5'000}, 0);
    auto const nothing{compare(render_with(clear, plain, &backend, false), render_with(clear, plain, &backend, true))};
    require(nothing.view == 0 && nothing.panel == 0, "an undamaged aircraft trailed smoke on the gpu");
    plain.wake = flying({-540'000, -8'000, 5'000}, 30);
    auto const trail{compare(render_with(clear, plain, &backend, false), render_with(clear, plain, &backend, true))};
    std::cout << "A trail at damage 30 changes " << trail.view << " view pixels\n";
    require(trail.view > 500 && trail.panel == 0, "a damaged aircraft's trail did not show");
  }
  // Midnight's smoke stays dark.
  auto midnight{world::load_theatre("other_worlds/midnight")};
  auto const night_eye{smoky_final(midnight)};
  auto const night{compare(render_with(midnight, night_eye, &backend, false), render_with(midnight, night_eye, &backend, true))};
  std::cout << "Midnight: dust and smoke change " << night.view << " view pixels, brightening one by at most " << night.brightened << " levels\n";
  require(night.panel == 0 && night.view > 500 && night.brightened < 3 * 50, "night smoke was bright");
  // A fade to black hides it with everything else, in the original colours and in full colour.
  for(bool const looks : {false, true}) {
    graphics::camera dark{eye};
    dark.palette_brightness = 0;
    auto const faded{render_with(white_sands, dark, &backend, true, looks)};
    require(std::ranges::all_of(std::views::iota(0u, 1280u * 700u), [&](unsigned int const i){
      auto const &p{faded.output.pixels[i]};
      return !in_view(i % 1280, i / 1280) || (p.red == 0 && p.green == 0 && p.blue == 0);
    }), "a fade to black left the smoke showing");
  }
}

void veil_checks(corncob::gpu::world_renderer &gpu) {
  /// Drawn straight from a recording: a puff covers the sky and anything far behind it, veils something within 5 km at
  /// most as much as see_through allows, hides nothing in front of it, and fades out at the field's edge
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  std::array<graphics::perspective_view, 2> const views{{{
    .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{50},
    .rear{false},
  }, {
    .bounds{0, 0, 0, 0},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{50},
    .rear{true},
  }}};
  graphics::shown_colours const colours{render::ega_palette};
  // A dense round puff straight ahead, `x` model units away, with the ground far below.
  auto smoke{[](double const x, double const radius){
    graphics::smoke_frame result;
    result.ground = -1e7;
    result.puffs.push_back({graphics::view_point{x, 0, 0}, graphics::view_point{x, 0, 0}, radius, 1, 1, {40, 38, 37}, 17});
    return result;
  }};
  auto draw{[&](graphics::smoke_frame const *const dust_smoke, std::optional<double> const wall){
    graphics::view_drawing drawing;
    drawing.begin(views);
    drawing.clear_depth_buffer();
    if(wall) {
      std::array const square{graphics::view_point{*wall, *wall, *wall}, graphics::view_point{*wall, -*wall, *wall}, graphics::view_point{*wall, -*wall, -*wall},
                              graphics::view_point{*wall, *wall, -*wall}};
      drawing.in(views[0]).polygon(square, 15);
    }
    graphics::world_frame const frame{{width, height}, views, maths::make_rotation({}), colours, 0, nullptr, {}, nullptr, {}, {}, nullptr, {}, nullptr, nullptr,
                                      dust_smoke};
    render::framebuffer output;
    output.width = width;
    output.height = height;
    output.pixels.assign(width * height, {});
    require(gpu.draw(frame, drawing, output), "the gpu renderer could not draw dust and smoke");
    return output;
  }};
  auto centre{[&](render::framebuffer const &output){return output.pixels[50 * width + 100];}};
  auto changed{[&](render::framebuffer const &a, render::framebuffer const &b){
    return static_cast<unsigned int>(std::ranges::count_if(std::views::iota(0u, width * height), [&](unsigned int const i){return !same_colour(a.pixels[i], b.pixels[i]);}));
  }};
  auto difference{[&](render::framebuffer const &a, render::framebuffer const &b){
    auto const p{centre(a)};
    auto const q{centre(b)};
    return std::abs(p.red - q.red) + std::abs(p.green - q.green) + std::abs(p.blue - q.blue);
  }};
  auto const ahead{smoke(20'000, 3'000)};                                      // 400 m away, 60 m across.
  auto const sky{draw(nullptr, std::nullopt)};
  auto const smoked{draw(&ahead, std::nullopt)};
  require(!same_colour(centre(sky), centre(smoked)) && same_colour(sky.pixels[0], smoked.pixels[0]), "smoke did not cover the sky behind it, or only it");
  // Over a white wall 1 km away it veils, but less than over one 20 km away, which it covers.
  auto const near_veiled{difference(draw(nullptr, 50'000), draw(&ahead, 50'000))};
  auto const far_veiled{difference(draw(nullptr, 1'000'000), draw(&ahead, 1'000'000))};
  std::cout << "Smoke over a wall 1 km away changes it by " << near_veiled << " levels, over one 20 km away by " << far_veiled << '\n';
  require(near_veiled > 0 && near_veiled < far_veiled, "smoke over something within 5 km was not kept see-through");
  require(changed(draw(nullptr, 5'000), draw(&ahead, 5'000)) == 0, "smoke hid something in front of it");
  // The 5 km is measured along each pixel's ray, as the clouds measure it: over a wall 4 km ahead a puff straight ahead
  // stays see-through, but one near the view's edge, where the ray to the wall runs 5.4 km, covers it fully.
  {
    auto aside{smoke(20'000, 3'000)};
    aside.puffs[0].offset = aside.puffs[0].centre = graphics::view_point{20'000, 18'000, 0};
    auto pixel{[&](render::framebuffer const &output){return output.pixels[50 * width + 10];}};
    auto const plain{draw(nullptr, 200'000)};
    auto level{[](render::rgba_pixel const &a, render::rgba_pixel const &b){return std::abs(a.red - b.red) + std::abs(a.green - b.green) + std::abs(a.blue - b.blue);}};
    auto const middle{level(centre(plain), centre(draw(&ahead, 200'000)))};
    auto const edge{level(pixel(plain), pixel(draw(&aside, 200'000)))};
    std::cout << "Smoke over a wall 4 km ahead changes it by " << middle << " levels straight ahead, by " << edge << " near the view's edge\n";
    require(middle > 0 && edge > middle, "smoke near the view's edge was kept see-through over something more than 5 km along its ray");
  }
  auto const beyond{smoke(900'000, 20'000)};
  require(changed(sky, draw(&beyond, std::nullopt)) == 0, "smoke beyond the field's edge showed");
}

#endif // CORNCOB_HEADLESS_GPU

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc < 2) throw std::invalid_argument{"usage: dust_smoke_checks settings SCRATCH|field|cpu|gpu"};
  std::string_view const mode{argv[1]};
  if(mode == "settings") {
    if(argc != 3) throw std::invalid_argument{"usage: dust_smoke_checks settings SCRATCH"};
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    settings_checks(scratch);
    std::filesystem::remove_all(scratch);
    std::cout << "Dust and smoke settings checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "field") {
    field_checks();
    std::cout << "Dust and smoke field checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "cpu") {
    cpu_checks();
    std::cout << "Dust and smoke cpu renderer checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode != "gpu") throw std::invalid_argument{"unknown mode"};
#ifdef CORNCOB_HEADLESS_GPU
  std::unique_ptr<corncob::gpu::gl_context> context;
  try {
    context = corncob::gpu::make_headless_context();
  } catch(std::exception const &error) {
    std::cout << "Skipped: no headless OpenGL 3.3 context: " << error.what() << '\n';
    return 77;
  }
  auto const gpu{std::make_unique<corncob::gpu::world_renderer>(*context)};
  std::cout << "GPU renderer: " << gpu->device() << '\n';
  veil_checks(*gpu);
  scene_checks(*gpu);
  std::cout << "Dust and smoke gpu renderer checks passed\n";
  return EXIT_SUCCESS;
#else
  std::cout << "Skipped: built without EGL\n";
  return 77;
#endif // CORNCOB_HEADLESS_GPU
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
