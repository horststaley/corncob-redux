#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <numbers>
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
#include "graphics/clouds.h"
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

// White Sands on short final, from the cockpit with its rear-view mirror.
graphics::camera const final_approach{
  .position{-510'000, -8'000, 5'000},
  .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
};

void settings_checks(std::filesystem::path const &scratch) {
  /// Clouds are a modern look of their own: off while the CPU draws, on while the GPU does unless chosen off, saved,
  /// flagged as --clouds, and a row in Options after Sharp instruments
  using game::look_id;
  auto const &entry{game::modern_looks[std::to_underlying(look_id::clouds)]};
  require(entry.id == look_id::clouds && entry.value == &graphics::scene_settings::clouds && !entry.cpu_default, "the clouds look entry is wrong");
  require(game::look_flag(entry) == "clouds", "the clouds flag is not --clouds");
  require(!game::preferences{}.scene.clouds && !graphics::scene_settings{}.clouds, "clouds are not off by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nsharp_instruments on\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(!old.scene.clouds && !old.chosen(look_id::clouds), "an older settings file chose clouds");
  old.scene.renderer = graphics::renderer_kind::gpu;
  old.gpu_drawing = true;
  old.resolve_looks();
  require(old.scene.clouds, "clouds were not on by default while the gpu draws");
  old.choose(look_id::clouds, false);
  old.resolve_looks();
  require(!old.scene.clouds, "clouds chosen off were drawn by the gpu");
  old.save(scratch / "off.cfg");
  require(file_text(scratch / "off.cfg").contains("\nclouds off\n"), "clouds chosen off were not saved");
  auto reloaded{game::preferences::load(scratch / "off.cfg")};
  reloaded.gpu_drawing = true;
  reloaded.resolve_looks();
  require(reloaded.chosen(look_id::clouds) && !reloaded.scene.clouds, "clouds chosen off were not read back");

  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 17; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.clouds && front.options().chosen(look_id::clouds) && game::preferences::load(scratch / "redux.cfg").scene.clouds,
          "Options did not turn clouds on and save them");
  auto const &scene{front.options().scene};
  require(!front.options().sustained_fire && !scene.building_shadows && !scene.sharp_instruments && !scene.living_people && !scene.haze && !scene.glow && !scene.aircraft_shadows
          && scene.renderer == graphics::renderer_kind::cpu,
          "the clouds option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.clouds && !game::preferences::load(scratch / "redux.cfg").scene.clouds, "Options did not turn clouds off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void field_checks() {
  /// Each theatre's layer comes from its own sky and air; the field is the same for the same place and time, drifts
  /// with the wind, keeps to its range and sits on flat bases at the layer's height
  std::cout << std::fixed << std::setprecision(3);
  auto show{[](std::string_view const name){
    auto const theatre{world::load_theatre(name)};
    auto const layer{graphics::theatre_clouds(theatre)};
    std::cout << std::left << std::setw(24) << name << std::right << (layer.dark ? " night" : " day  ") << " cover " << layer.cover << " base "
              << std::setw(5) << std::lround(layer.base / 100) << " m wind " << std::setprecision(1) << std::hypot(layer.wind_x, layer.wind_y) / 100 << " m/s\n"
              << std::setprecision(3);
    return layer;
  }};
  for(auto const &definition : world::theatre_catalog) {
    auto const layer{show(definition.name)};
    require(!layer.dark && layer.cover > 0.1, "an original theatre has no day clouds");
  }
  for(auto const &definition : world::other_worlds_catalog) {
    auto const layer{show(definition.name)};
    if(definition.name == "other_worlds/midnight") require(layer.dark && layer.cover > 0 && layer.cover <= 0.06, "Midnight's clouds are not few and dark");
  }

  auto const white_sands{world::load_theatre("white_sands")};
  auto const layer{graphics::theatre_clouds(white_sands)};
  auto const again{graphics::theatre_clouds(world::load_theatre("white_sands"))};
  require(layer.seed == again.seed && layer.base == again.base && layer.wind_x == again.wind_x && layer.wind_y == again.wind_y, "White Sands' layer changed");
  require(layer.base >= 100'000 && layer.base <= 150'000, "the layer is not 1 to 1.5 km up");
  double const wind{std::hypot(layer.wind_x, layer.wind_y)};
  require(wind >= 400 && wind <= 800, "the wind is not 4 to 8 m/s");

  vec3<double> const eye{-510'000, -8'000, 5'000};
  double constexpr range{graphics::cloud_frame::range};
  auto const field{graphics::cloud_field(layer, eye, 30, range)};
  auto const same{graphics::cloud_field(layer, eye, 30, range)};
  require(!field.empty(), "White Sands has no clouds");
  auto same_puff{[](graphics::cloud_puff const &a, graphics::cloud_puff const &b, vec3<double> const &shift){
    return std::abs(a.centre.x + shift.x - b.centre.x) < 1e-3 && std::abs(a.centre.y + shift.y - b.centre.y) < 1e-3 && a.centre.z == b.centre.z && a.radius == b.radius
           && a.squash == b.squash && a.base == b.base && a.top == b.top && a.density == b.density && a.seed == b.seed;
  }};
  require(std::ranges::equal(field, same, [&](auto const &a, auto const &b){return same_puff(a, b, {});}), "the same place and time gave other clouds");
  // A minute later, seen from a point that drifted with them, every cloud has moved with the wind.
  double constexpr later{60};
  vec3<double> const drift{layer.wind_x * later, layer.wind_y * later, 0};
  auto const drifted{graphics::cloud_field(layer, eye + drift, 30 + later, range)};
  require(std::ranges::equal(field, drifted, [&](auto const &a, auto const &b){return same_puff(a, b, drift);}), "the clouds did not drift with the wind");
  require(!std::ranges::equal(field, graphics::cloud_field(layer, eye, 30 + later, range), [&](auto const &a, auto const &b){return same_puff(a, b, {});}),
          "the clouds stood still");

  // Flat bases at the layer's height, tops above them, and every cloud within its range.
  for(auto const &puff : field) {
    require(puff.base >= layer.base - 6'000 && puff.base <= layer.base + 6'000, "a cloud's base is off the layer");
    require(puff.centre.z - puff.radius * puff.squash >= puff.base - 1, "a puff hangs below its cloud's base");
    require(puff.top > puff.base + 20'000, "a cloud is too flat");
    require(puff.centre.z + puff.radius * puff.squash <= puff.top + 1, "a puff rises above the top its cloud is lit up to");
    require(std::hypot(puff.centre.x - eye.x, puff.centre.y - eye.y) < range + 200'000, "a cloud lies beyond the field's range");
    require(puff.density > 0 && puff.density <= 1 && puff.radius > 0, "a puff is empty");
  }
  // About the layer's cover of cells hold a cloud: count clouds by their distinct bases over a wide field. No puff
  // reaches further from its cloud's core, at its centre, than the frame allows for, so that a cloud gathered just
  // beyond the field's edge lies wholly beyond the distance clouds fade out by.
  auto const wide{graphics::cloud_field(layer, {0, 0, 0}, 0, 6'000'000)};
  std::vector<double> bases;
  double farthest{0};
  graphics::cloud_puff const *core{nullptr};
  for(auto const &puff : wide) {
    if(bases.empty() || bases.back() != puff.base) {
      bases.push_back(puff.base);
      core = &puff;
    }
    farthest = std::max(farthest, std::hypot(puff.centre.x - core->centre.x, puff.centre.y - core->centre.y) + puff.radius);
  }
  std::cout << "White Sands: a puff reaches up to " << std::lround(farthest / 100) << " m from its cloud's centre\n";
  require(farthest <= graphics::cloud_frame::reach, "a puff reaches further from its cloud's centre than the frame gathers for");
  require(graphics::cloud_frame{}.fade_end * 2 <= graphics::cloud_frame::range, "clouds fade out beyond the field's range");
  double const cells{std::numbers::pi * 20 * 20};
  double const share{static_cast<double>(bases.size()) / cells};
  std::cout << "White Sands: " << bases.size() << " clouds within 60 km, " << share << " of cells (cover " << layer.cover << ")\n";
  require(std::abs(share - layer.cover) < 0.05, "the share of cells holding a cloud is not the layer's cover");

  // A frame's clouds: the same for the same eye and time, dark and thinner at night, white by day.
  auto const rotation{maths::make_rotation(final_approach.attitude)};
  auto frame{[&](world::theatre const &theatre, double const seconds){
    return graphics::frame_clouds(theatre, render::ega_palette, graphics::palette_effect_tables([](graphics::colour_table &){}), final_approach.position, seconds,
                                  rotation, {0, 0, 1}, false);
  }};
  auto const one{frame(white_sands, 30)};
  auto const two{frame(white_sands, 30)};
  require(one.puffs.size() == two.puffs.size() && std::ranges::equal(one.puffs, two.puffs, [](auto const &a, auto const &b){
    return a.offset.x == b.offset.x && a.offset.y == b.offset.y && a.offset.z == b.offset.z && a.centre.x == b.centre.x && a.centre.y == b.centre.y && a.centre.z == b.centre.z;
  }), "a frame's clouds changed");
  require(one.colour.red > 200 && one.colour.green > 200 && one.colour.blue > 200 && one.opacity == 1, "day clouds are not white");
  auto const night{frame(world::load_theatre("other_worlds/midnight"), 30)};
  require(night.colour.red + night.colour.green + night.colour.blue < 3 * 128 && night.opacity < 1, "night clouds are not dark");
  // Puffs are drawn in order of their power distance from the eye, not their centres' distance: a small puff 1 km
  // straight ahead and a big one, its centre farther and off to the side, that does not meet it but hides its edge,
  // in model units.
  graphics::cloud_frame::puff const small{{53'058, 0, 0}, {53'058, 0, 0}, 6'213, 1, -6'213, 6'213, 1, 0};
  graphics::cloud_frame::puff const big{{15'042, 52'377, 0}, {15'042, 52'377, 0}, 54'403, 1, -54'403, 54'403, 1, 0};
  require(big.offset.length() > small.offset.length() && graphics::draw_order(big) < graphics::draw_order(small),
          "a big puff in front of a small one with a nearer centre would be drawn behind it");
  // Along some ray across the small puff, towards the big one, the big one is the nearer.
  {
    auto first_hit{[](graphics::cloud_frame::puff const &puff, vec3<double> const &ray){
      double const b{ray.x * puff.offset.x + ray.y * puff.offset.y + ray.z * puff.offset.z};
      double const c{puff.offset.x * puff.offset.x + puff.offset.y * puff.offset.y + puff.offset.z * puff.offset.z - puff.radius * puff.radius};
      return b * b > c ? b - std::sqrt(b * b - c) : -1.0;
    }};
    bool hidden{false};
    for(int step{0}; step != 1000 && !hidden; ++step) {
      double const angle{step * 0.0002};
      vec3<double> const ray{std::cos(angle), std::sin(angle), 0};
      double const near_small{first_hit(small, ray)};
      double const near_big{first_hit(big, ray)};
      hidden = near_small > 0 && near_big > 0 && near_big < near_small;
    }
    require(hidden, "the big puff hides none of the small one, so the order check above proves nothing");
  }
  // In model units, half world units, from the eye: a puff of a cloud gathered at the edge reaches beyond it.
  require(std::ranges::all_of(one.puffs, [](auto const &puff){return puff.base > 0 && puff.top > puff.base && std::hypot(puff.offset.x, puff.offset.y) < (graphics::cloud_frame::range + 2 * graphics::cloud_frame::reach) * 0.5;}),
          "a frame's puffs are not above the eye and within range");
  require(one.fade_end * 2 == graphics::cloud_frame::range && one.fade_start == graphics::cloud_frame{}.fade_start,
          "with no draw distance the clouds do not fade out by the field's range");
  // A draw distance brings the distance they fade out by nearer, and they are gathered only that far.
  auto const near{graphics::frame_clouds(white_sands, render::ega_palette, graphics::palette_effect_tables([](graphics::colour_table &){}),
                                         final_approach.position, 30, rotation, {0, 0, 1}, false, 5)};
  require(near.fade_end == 250'000 && near.fade_start < near.fade_end && near.puffs.size() < one.puffs.size()
          && std::ranges::all_of(near.puffs, [](auto const &puff){return std::hypot(puff.offset.x, puff.offset.y) < (500'000 + 2 * graphics::cloud_frame::reach) * 0.5;}),
          "a 5 km draw distance did not bring the clouds' fade and field in to 5 km");
}

struct drawn {
  render::framebuffer output;
  graphics::render_statistics statistics;
  uint32_t random{0};
};

drawn render_with(world::theatre const &theatre, graphics::camera const &eye, graphics::world_backend *const backend, bool const clouds, bool const looks = false,
                  double const draw_distance = 0, bool const building_shadows = false) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.renderer = backend ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
  settings.clouds = clouds;
  settings.haze = looks;
  settings.sun_lighting = looks;
  settings.draw_distance = draw_distance;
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

// Notes the clouds handed to it, drawing nothing.
class noting_backend final : public graphics::world_backend {
public:
  unsigned int frames{0};
  unsigned int clouded{0};
  size_t puffs{0};

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &, render::framebuffer &) override {
    ++frames;
    if(frame.clouds) {
      ++clouded;
      puffs = frame.clouds->puffs.size();
    }
  }
};

void cpu_checks() {
  /// The CPU renderer never draws clouds: its frames, what it counts and the simulation's random numbers are the same
  /// with them on; the GPU is handed them only when they are on; and the session's clock drifts them
  graphics::camera high{.position{-150'000, -8'000, 80'000}, .attitude{.heading{32'768}, .pitch{2'000}, .roll{3'000}}};
  graphics::camera above{.position{-300'000, -8'000, 300'000}, .attitude{.heading{32'768}, .pitch{0}, .roll{0}}};
  above.elapsed = 600;
  for(auto const &[name, theatre_name] : {std::pair{"White Sands", "white_sands"}, std::pair{"Dusk", "dusk"}, std::pair{"Midnight", "other_worlds/midnight"}}) {
    auto const theatre{world::load_theatre(theatre_name)};
    for(auto const &eye : {final_approach, high, above}) {
      for(bool const looks : {false, true}) {
        auto const off{render_with(theatre, eye, nullptr, false, looks)};
        auto const on{render_with(theatre, eye, nullptr, true, looks)};
        require(std::ranges::equal(off.output.pixels, on.output.pixels, same_colour), "the cpu renderer drew clouds");
        require(same_counts(off.statistics, on.statistics) && off.random == on.random, "clouds changed what the cpu renderer drew or the simulation's numbers");
        noting_backend without;
        noting_backend with;
        auto const gpu_off{render_with(theatre, eye, &without, false, looks)};
        auto const gpu_on{render_with(theatre, eye, &with, true, looks)};
        require(without.frames == 1 && without.clouded == 0, "the gpu was handed clouds while they were off");
        require(with.frames == 1 && with.clouded == 1, "the gpu was not handed clouds while they were on");
        require(same_counts(gpu_off.statistics, gpu_on.statistics) && gpu_off.random == gpu_on.random,
                "clouds changed what the scene recorded or the simulation's numbers");
      }
    }
    std::cout << name << ": the cpu draws the same with clouds on\n";
  }
  // The session's game clock, which every camera carries, drifts them.
  resources::geometry_bank geometry{resources::engine_data_asset()};
  game::session session{geometry, world::load_theatre("white_sands")};
  require(session.camera().elapsed == 0, "a new session's clouds have drifted");
  session.advance_time(game::input_state{}, 2);
  require(session.camera().elapsed > 1.5 && session.camera().elapsed < 2.5 && session.render_camera().elapsed == session.camera().elapsed,
          "the session's clock does not drift the clouds");
}

#ifdef CORNCOB_HEADLESS_GPU

// At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
bool in_view(unsigned int const x, unsigned int const y) {
  return y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690);
}

// Draws with the GPU, noting the views it was handed.
class watching_backend final : public graphics::world_backend {
private:
  corncob::gpu::world_renderer &gpu;

public:
  std::vector<graphics::perspective_view> views;

  explicit watching_backend(corncob::gpu::world_renderer &gpu) : gpu{gpu} {}

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override {
    views.assign(frame.views.begin(), frame.views.end());
    if(!gpu.draw(frame, drawing, output)) throw std::runtime_error{gpu.failure()};
  }
};

// The same eye 4 km up, above the clouds.
graphics::camera high_over(graphics::camera eye) {
  eye.position.z = 400'000;
  return eye;
}

struct changes {
  unsigned int view{0};                                                        // Pixels changed in the views.
  unsigned int panel{0};                                                       // Around them.
  unsigned int above{0};                                                       // In the views above their horizon row, level flight's.
  unsigned int below{0};
  unsigned int brightest{0};                                                   // The most a changed pixel's channels add to.
};
changes compare(drawn const &a, drawn const &b, std::span<graphics::perspective_view const> const views) {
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
      result.brightest = std::max(result.brightest, static_cast<unsigned int>(q.red + q.green + q.blue));
      for(auto const &view : views) {
        if(static_cast<int>(x) < view.bounds.left || static_cast<int>(x) >= view.bounds.right || static_cast<int>(y) < view.bounds.top
           || static_cast<int>(y) >= view.bounds.bottom) continue;
        ++(y + 0.5 < view.centre_y ? result.above : result.below);
        break;
      }
    }
  }
  return result;
}

void scene_checks(corncob::gpu::world_renderer &gpu) {
  /// On the GPU, seen from below the clouds lie above the horizon and from above below it; flying inside one fogs the
  /// view; the panel is never touched; the same time draws the same clouds, and a later one moves them
  auto const white_sands{world::load_theatre("white_sands")};
  watching_backend backend{gpu};
  for(bool const looks : {false, true}) {
    char const *const name{looks ? " with haze and sun lighting" : ""};
    auto const off{render_with(white_sands, final_approach, &backend, false, looks)};
    auto const on{render_with(white_sands, final_approach, &backend, true, looks)};
    auto const below{compare(off, on, backend.views)};
    std::cout << "White Sands from below" << name << ": clouds change " << below.view << " view pixels, " << below.above << " above the horizon\n";
    require(below.panel == 0, "clouds changed the cockpit panel");
    require(below.view > 1000, "no clouds showed from below");
    require(below.below == 0, "clouds seen from below showed below the horizon");
    require(std::ranges::equal(on.output.pixels, render_with(white_sands, final_approach, &backend, true, looks).output.pixels, same_colour),
            "the same time drew other clouds");
    auto later{final_approach};
    later.elapsed = 300;
    require(compare(on, render_with(white_sands, later, &backend, true, looks), backend.views).view > 100, "the clouds did not drift");

    auto const high{high_over(final_approach)};
    auto const above{compare(render_with(white_sands, high, &backend, false, looks), render_with(white_sands, high, &backend, true, looks), backend.views)};
    std::cout << "White Sands from above" << name << ": clouds change " << above.view << " view pixels, " << above.below << " below the horizon\n";
    require(above.panel == 0 && above.view > 1000 && above.above == 0, "clouds seen from above did not lie below the horizon");
  }
  // Inside the biggest puff near the runway the whole view fogs, near things too.
  auto const field{graphics::cloud_field(graphics::theatre_clouds(white_sands), vec3<double>{final_approach.position}, 0, 1'000'000)};
  require(!field.empty(), "no clouds near White Sands' runway");
  auto const biggest{std::ranges::max_element(field, {}, [](auto const &puff){return puff.radius * puff.density;})};
  graphics::camera inside{final_approach};
  inside.position = {static_cast<int32_t>(biggest->centre.x), static_cast<int32_t>(biggest->centre.y), static_cast<int32_t>(biggest->centre.z)};
  auto const fogged{compare(render_with(white_sands, inside, &backend, false), render_with(white_sands, inside, &backend, true), backend.views)};
  std::cout << "White Sands inside a cloud: " << fogged.view << " view pixels change\n";
  require(fogged.panel == 0 && fogged.view > (1280 * 400 + 608 * 182) * 9 / 10, "flying inside a cloud did not fog the view");
  // Straight down from 2.8 km over it, above every cloud's top, every ray of the main view reaches the ground within
  // 3.8 km, nearer than a building, vehicle or aircraft clears a cloud: the ground, which draws no depth, stays covered,
  // so most of the view changes.
  graphics::camera overhead{final_approach};
  overhead.position = {static_cast<int32_t>(biggest->centre.x), static_cast<int32_t>(biggest->centre.y), 280'000};
  overhead.attitude = {.heading{32'768}, .pitch{16'384}, .roll{0}};
  auto const covered{compare(render_with(white_sands, overhead, &backend, false), render_with(white_sands, overhead, &backend, true), backend.views)};
  std::cout << "White Sands straight down from 2.8 km: clouds change " << covered.view << " view pixels\n";
  require(covered.panel == 0 && covered.view > 1280 * 400 * 3 / 4, "the ground near the eye cleared the clouds over it");
  // With a 1 km draw distance the clouds, every one of them over 1 km away on the short final, are not drawn.
  auto const short_sight{compare(render_with(white_sands, final_approach, &backend, false, false, 1), render_with(white_sands, final_approach, &backend, true, false, 1),
                                 backend.views)};
  std::cout << "White Sands with a 1 km draw distance: clouds change " << short_sight.view << " view pixels\n";
  require(short_sight.view == 0 && short_sight.panel == 0, "clouds showed beyond the draw distance");
  // Shadows go on the finished frame, after the clouds, but darken a pixel only as much as its clouds let it show
  // through: from 2.3 km up, through a cloud onto the airfield 3.7 km away, the buildings' shadows, all beneath it,
  // darken the ground without it and barely darken the cloud.
  graphics::camera through{final_approach};
  through.position = {-822'200, 280'000, 230'000};
  through.attitude = {.heading{49'152}, .pitch{7'029}, .roll{0}};
  for(bool const looks : {false, true}) {
    auto const plain{render_with(white_sands, through, &backend, false, looks)};
    auto const shadowed{render_with(white_sands, through, &backend, false, looks, 0, true)};
    auto const clouded{render_with(white_sands, through, &backend, true, looks)};
    auto const both{render_with(white_sands, through, &backend, true, looks, 0, true)};
    auto brightness{[](render::rgba_pixel const &p){return 299 * p.red + 587 * p.green + 114 * p.blue;}};
    unsigned int shaded{0};
    long long clear{0};
    long long veiled{0};
    for(unsigned int i{0}; i != 1280u * 700u; ++i) {
      if(!in_view(i % 1280, i / 1280) || same_colour(plain.output.pixels[i], shadowed.output.pixels[i])) continue;
      ++shaded;
      clear += brightness(plain.output.pixels[i]) - brightness(shadowed.output.pixels[i]);
      veiled += brightness(clouded.output.pixels[i]) - brightness(both.output.pixels[i]);
    }
    std::cout << "White Sands through a cloud onto the airfield" << (looks ? " with haze and sun lighting" : "") << ": building shadows shade " << shaded
              << " view pixels, darkening them by " << clear / 1000 << " without the cloud and " << veiled / 1000 << " through it\n";
    require(shaded > 100 && clear > 0 && std::abs(veiled) * 10 < clear, "shadows beneath a cloud darkened it");
    require(std::ranges::all_of(both.output.pixels, [](auto const &p){return p.alpha == 255;}), "shadows beneath clouds left the frame less than opaque");
  }
  // Midnight's few clouds stay dark.
  auto const midnight{world::load_theatre("other_worlds/midnight")};
  for(auto const &eye : {final_approach, high_over(final_approach)}) {
    auto const night{compare(render_with(midnight, eye, &backend, false), render_with(midnight, eye, &backend, true), backend.views)};
    std::cout << "Midnight: clouds change " << night.view << " view pixels, the brightest adding to " << night.brightest << '\n';
    require(night.panel == 0 && night.brightest < 3 * 150, "night clouds were bright");
  }
  // They are shown through the palette's effects: a fade to black hides them with everything else, in the original
  // colours and in full colour.
  for(bool const looks : {false, true}) {
    graphics::camera dark{final_approach};
    dark.palette_brightness = 0;
    auto const faded{render_with(white_sands, dark, &backend, true, looks)};
    require(std::ranges::all_of(std::views::iota(0u, 1280u * 700u), [&](unsigned int const i){
      auto const &p{faded.output.pixels[i]};
      return !in_view(i % 1280, i / 1280) || (p.red == 0 && p.green == 0 && p.blue == 0);
    }), "a fade to black left the clouds showing");
  }
}

void clearing_checks(corncob::gpu::world_renderer &gpu) {
  /// Drawn straight from a recording: a cloud covers the sky and anything far behind it, thins to clear over anything
  /// within 5 km, hides nothing in front of it, fades out at the field's edge, and fogs everything from inside it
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
  // A round puff straight ahead, `x` model units away.
  auto cloud{[](double const x, double const radius){
    graphics::cloud_frame result;
    result.puffs.push_back({graphics::view_point{x, 0, 0}, graphics::view_point{x, 0, 0}, radius, 1, -radius, radius, 1, 17});
    return result;
  }};
  auto draw{[&](graphics::cloud_frame const *const clouds, std::optional<double> const wall){
    graphics::view_drawing drawing;
    drawing.begin(views);
    drawing.clear_depth_buffer();
    if(wall) {
      std::array const square{graphics::view_point{*wall, *wall, *wall}, graphics::view_point{*wall, -*wall, *wall}, graphics::view_point{*wall, -*wall, -*wall},
                              graphics::view_point{*wall, *wall, -*wall}};
      drawing.in(views[0]).polygon(square, 4);
    }
    graphics::world_frame const frame{{width, height}, views, maths::make_rotation({}), colours, 0, nullptr, {}, nullptr, {}, {}, clouds};
    render::framebuffer output;
    output.width = width;
    output.height = height;
    output.pixels.assign(width * height, {});
    require(gpu.draw(frame, drawing, output), "the gpu renderer could not draw clouds");
    return output;
  }};
  auto centre{[&](render::framebuffer const &output){return output.pixels[50 * width + 100];}};
  auto changed{[&](render::framebuffer const &a, render::framebuffer const &b){
    return static_cast<unsigned int>(std::ranges::count_if(std::views::iota(0u, width * height), [&](unsigned int const i){return !same_colour(a.pixels[i], b.pixels[i]);}));
  }};
  auto const ahead{cloud(40'000, 20'000)};                                     // 800 m away, 400 m across.
  auto const sky{draw(nullptr, std::nullopt)};
  auto const clouded{draw(&ahead, std::nullopt)};
  require(!same_colour(centre(sky), centre(clouded)) && same_colour(sky.pixels[0], clouded.pixels[0]), "a cloud did not cover the sky behind it, or only it");
  require(centre(clouded).red > 128 && centre(clouded).green > 128 && centre(clouded).blue > 128, "a day cloud is not pale");
  for(auto const &[distance, clear] : {std::pair{150'000.0, true}, std::pair{1'000'000.0, false}}) {
    auto const plain{draw(nullptr, distance)};
    auto const behind{draw(&ahead, distance)};
    require((changed(plain, behind) == 0) == clear, clear ? "a cloud hid something within 5 km" : "a cloud did not cover something far behind it");
  }
  // Between 4 and 5 km it thins out: over something 4.5 km away, half as thick as over something far.
  auto difference{[&](double const distance){
    auto const a{centre(draw(nullptr, distance))};
    auto const b{centre(draw(&ahead, distance))};
    return std::abs(a.red - b.red) + std::abs(a.green - b.green) + std::abs(a.blue - b.blue);
  }};
  auto const thinned{difference(225'000)};
  auto const covered{difference(1'000'000)};
  std::cout << "A cloud over a wall 4.5 km away changes it by " << thinned << " levels, over one 20 km away by " << covered << '\n';
  require(thinned > 0 && thinned < covered, "a cloud over something 4.5 km away did not thin");
  require(changed(draw(nullptr, 10'000), draw(&ahead, 10'000)) == 0, "a cloud hid something in front of it");
  auto const beyond{cloud(2'400'000, 100'000)};
  require(changed(sky, draw(&beyond, std::nullopt)) == 0, "a cloud beyond the field's edge showed");
  auto const around{cloud(0, 20'000)};
  auto const close_wall{draw(nullptr, 1'000)};
  require(changed(close_wall, draw(&around, 1'000)) > width * height * 9 / 10, "inside a cloud, a near wall did not fog");
}

#endif // CORNCOB_HEADLESS_GPU

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc < 2) throw std::invalid_argument{"usage: clouds_checks settings SCRATCH|field|cpu|gpu"};
  std::string_view const mode{argv[1]};
  if(mode == "settings") {
    if(argc != 3) throw std::invalid_argument{"usage: clouds_checks settings SCRATCH"};
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    settings_checks(scratch);
    std::filesystem::remove_all(scratch);
    std::cout << "Cloud settings checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "field") {
    field_checks();
    std::cout << "Cloud field checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "cpu") {
    cpu_checks();
    std::cout << "Cloud cpu renderer checks passed\n";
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
  clearing_checks(*gpu);
  scene_checks(*gpu);
  std::cout << "Cloud gpu renderer checks passed\n";
  return EXIT_SUCCESS;
#else
  std::cout << "Skipped: built without EGL\n";
  return 77;
#endif // CORNCOB_HEADLESS_GPU
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
