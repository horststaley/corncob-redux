#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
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
#include "graphics/depth_raster.h"
#include "graphics/scene.h"
#include "graphics/view_drawing.h"
#include "graphics/world_backend.h"
#include "render/palette.h"
#include "resources/assets.h"
#include "resources/world_scenery.h"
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

// The most any channel differs by.
int channel_difference(render::rgba_pixel const &a, render::rgba_pixel const &b) {
  return std::max({std::abs(a.red - b.red), std::abs(a.green - b.green), std::abs(a.blue - b.blue)});
}

// Shapes recorded for the renderer as the scene records them, each in the views its mask names (bit n: view n).
enum class shape {
  polygon,
  line,
  point,
  disc,
  star,
};
class recording {
private:
  std::span<graphics::perspective_view const> views;

public:
  graphics::view_drawing drawing;

  explicit recording(std::span<graphics::perspective_view const> const views) : views{views} {drawing.begin(views);}
  void clear() {drawing.begin(views);}
  // What follows is drawn over a cleared depth buffer, as the scene's objects are after its sky.
  void next_pass() {drawing.clear_depth_buffer();}
  void add(shape const kind, graphics::colour_index const colour, unsigned int const mask, std::span<graphics::view_point const> const points,
           double const size = 1.0, std::optional<double> const anchor = std::nullopt) {
    for(unsigned int index{0}; index != views.size(); ++index) {
      if((mask & (1u << index)) == 0) continue;
      auto const &view{views[index]};
      switch(kind) {
      case shape::polygon:
        drawing.in(view).polygon(points, colour, anchor);
        break;
      case shape::line:
        drawing.in(view).line({points[0].x, points[0].y, points[0].z}, {points[1].x, points[1].y, points[1].z}, colour, anchor);
        break;
      case shape::point:
        for(auto const &point : points) drawing.in(view).point(point, colour, size);
        break;
      case shape::disc:
        drawing.in(view).disc({points[0].x, points[0].y, points[0].z}, size, colour, anchor);
        break;
      case shape::star:
        for(auto const &point : points) drawing.star(view, {static_cast<int>(point.x), static_cast<int>(point.y)}, colour);
        break;
      }
    }
  }
};

// Counts the frames it is asked to draw, drawing nothing, or fails on the first.
class test_backend final : public graphics::world_backend {
public:
  unsigned int frames{0};
  bool fail{false};

protected:
  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {
    ++frames;
    if(fail) throw std::runtime_error{"test backend failure"};
  }
};

// White Sands on short final, from the cockpit with its rear-view mirror.
graphics::camera const final_approach{
  .position{-510'000, -8'000, 5'000},
  .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
};

struct drawn {
  render::framebuffer output;
  graphics::render_statistics statistics;
};

// The modern looks a frame is drawn with.
struct modern_look {
  bool haze{false};
  bool sun_lighting{false};
  bool smooth_edges{false};
  bool glow{false};
  bool shadows{false};
  bool buildings{false};
};

drawn render_with(world::theatre const &theatre, graphics::camera const &eye, graphics::world_backend *const backend,
                  graphics::renderer_kind const kind, render::video_mode const video = render::video_mode::ega, bool const runway_detail = false,
                  bool const replacements = false, modern_look const &look = {}) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, video};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.renderer = kind;
  settings.runway_detail = runway_detail;
  settings.replacement_models = replacements;
  settings.haze = look.haze;
  settings.sun_lighting = look.sun_lighting;
  settings.smooth_edges = look.smooth_edges;
  settings.glow = look.glow;
  settings.aircraft_shadows = look.shadows;
  settings.building_shadows = look.buildings;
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
  return result;
}

void settings_checks(std::filesystem::path const &scratch) {
  /// The renderer is cpu by default, saves with the other display settings and switches from Options
  require(game::preferences{}.scene.renderer == graphics::renderer_kind::cpu, "the renderer is not cpu by default");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\n";
  }
  require(game::preferences::load(scratch / "legacy.cfg").scene.renderer == graphics::renderer_kind::cpu, "an older settings file chose the gpu");
  {
    std::ofstream unknown{scratch / "unknown.cfg"};
    unknown << "renderer vulkan\n";
  }
  require(game::preferences::load(scratch / "unknown.cfg").scene.renderer == graphics::renderer_kind::cpu, "an unknown renderer was accepted");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  front.command(game::interface_command::up);
  front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.renderer == graphics::renderer_kind::gpu && game::preferences::load(scratch / "redux.cfg").scene.renderer == graphics::renderer_kind::gpu,
          "Options did not choose the gpu and save it");
  require(!front.options().scene.haze && !front.options().scene.runway_detail && !front.options().scene.smooth_edges, "the renderer option changed another setting");
  front.command(game::interface_command::accept);
  require(front.options().scene.renderer == graphics::renderer_kind::cpu && game::preferences::load(scratch / "redux.cfg").scene.renderer == graphics::renderer_kind::cpu,
          "Options did not choose the cpu again");
  front.command(game::interface_command::down);
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void fallback_checks() {
  /// The CPU renderer draws whenever the backend is not chosen, not able, or not meant for the view
  auto const theatre{world::load_theatre("white_sands")};
  auto const cpu{render_with(theatre, final_approach, nullptr, graphics::renderer_kind::cpu)};
  test_backend unused;
  require(std::ranges::equal(render_with(theatre, final_approach, &unused, graphics::renderer_kind::cpu).output.pixels, cpu.output.pixels, same_colour),
          "an attached backend changed the cpu renderer");
  require(unused.frames == 0, "the cpu renderer used the backend");
  require(std::ranges::equal(render_with(theatre, final_approach, nullptr, graphics::renderer_kind::gpu).output.pixels, cpu.output.pixels, same_colour),
          "choosing the gpu without a backend changed the picture");

  test_backend failing;
  failing.fail = true;
  auto const fallen{render_with(theatre, final_approach, &failing, graphics::renderer_kind::gpu)};
  require(failing.frames == 1 && failing.failure() == "test backend failure", "a failing backend was not noted");
  require(std::ranges::equal(fallen.output.pixels, cpu.output.pixels, same_colour), "a failing backend's frame was not drawn by the cpu");
  require(fallen.statistics.polygons == cpu.statistics.polygons && fallen.statistics.objects == cpu.statistics.objects, "a failing backend's frame miscounted");

  test_backend counting;
  auto const recorded{render_with(theatre, final_approach, &counting, graphics::renderer_kind::gpu)};
  require(counting.frames == 1, "the gpu renderer did not use the backend");
  require(recorded.statistics.polygons == cpu.statistics.polygons && recorded.statistics.lines == cpu.statistics.lines
            && recorded.statistics.discs == cpu.statistics.discs && recorded.statistics.objects == cpu.statistics.objects,
          "the gpu renderer counted what it drew differently");

  graphics::camera map{final_approach};
  map.map_mode = true;
  map.cockpit = false;
  map.position.z = 3'000'000;
  map.attitude.pitch = 16'384;
  test_backend mapping;
  require(std::ranges::equal(render_with(theatre, map, &mapping, graphics::renderer_kind::gpu).output.pixels,
                             render_with(theatre, map, nullptr, graphics::renderer_kind::cpu).output.pixels, same_colour) && mapping.frames == 0,
          "the map did not keep the cpu renderer");
  test_backend monochrome;
  require(std::ranges::equal(render_with(theatre, final_approach, &monochrome, graphics::renderer_kind::gpu, render::video_mode::hercules).output.pixels,
                             render_with(theatre, final_approach, nullptr, graphics::renderer_kind::cpu, render::video_mode::hercules).output.pixels, same_colour)
            && monochrome.frames == 0,
          "the monochrome display did not keep the cpu renderer");

  // Looks never chosen follow the same test, so they fall back with the renderer.
  test_backend working;
  require(graphics::gpu_draws(graphics::renderer_kind::gpu, &working, render::video_mode::ega), "a working gpu does not draw");
  require(!graphics::gpu_draws(graphics::renderer_kind::cpu, &working, render::video_mode::ega), "the gpu draws with the cpu chosen");
  require(!graphics::gpu_draws(graphics::renderer_kind::gpu, nullptr, render::video_mode::ega), "the gpu draws without a context");
  require(!graphics::gpu_draws(graphics::renderer_kind::gpu, &failing, render::video_mode::ega), "the gpu draws after failing");
  require(!graphics::gpu_draws(graphics::renderer_kind::gpu, &working, render::video_mode::hercules), "the gpu draws the monochrome display");
}

void replacement_settings_checks(std::filesystem::path const &scratch) {
  /// Replacement models are off by default with the CPU renderer and on while the GPU draws, save with the other display
  /// settings and switch from Options
  require(!game::preferences{}.scene.replacement_models, "replacement models are on by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nrenderer gpu\n";
  }
  auto gpu_default{game::preferences::load(scratch / "legacy.cfg")};
  gpu_default.gpu_drawing = true;
  gpu_default.resolve_looks();
  require(gpu_default.scene.replacement_models && !gpu_default.chosen(game::look_id::replacement_models),
          "an older settings file without replacement models did not turn them on with the gpu");
  {
    std::ofstream off{scratch / "off.cfg"};
    off << "renderer gpu\nreplacement_models 0\n";
  }
  auto const saved{game::preferences::load(scratch / "off.cfg")};
  require(!saved.scene.replacement_models && saved.scene.renderer == graphics::renderer_kind::gpu, "a settings file did not turn replacement models off");
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  front.command(game::interface_command::up);
  front.command(game::interface_command::next);
  require(front.options().scene.replacement_models && game::preferences::load(scratch / "redux.cfg").scene.replacement_models,
          "Options did not turn replacement models on and save it");
  require(front.options().scene.renderer == graphics::renderer_kind::cpu && !front.options().scene.runway_detail, "the replacement models option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.replacement_models && !game::preferences::load(scratch / "redux.cfg").scene.replacement_models,
          "Options did not turn replacement models off again");
  front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

// Every modern look as the scene sees it, in look_id order.
std::array<bool, 15> looks_of(graphics::scene_settings const &s) {
  return {s.runway_detail, s.haze, s.sun_lighting, s.smooth_edges, s.glow, s.living_people, s.aircraft_shadows, s.replacement_models, s.sharp_instruments,
          s.building_shadows, s.clouds, s.time_of_day_skies, s.prop_vapour, s.dust_smoke, s.ground_texture};
}

std::string file_text(std::filesystem::path const &path) {
  std::ifstream file{path};
  return {std::istreambuf_iterator<char>{file}, {}};
}

void default_look_checks(std::filesystem::path const &scratch) {
  /// Looks never chosen are all on while the GPU draws, and as before while the CPU does; a choice, saved or flagged, wins
  using game::look_id;
  std::array<bool, 15> all_on{};
  all_on.fill(true);
  auto const master{looks_of(graphics::scene_settings{})};
  require(std::ranges::all_of(game::modern_looks, [](game::look_entry const &look){return graphics::scene_settings{}.*look.value == look.cpu_default;}),
          "a look's cpu default is not the scene's");

  // Fresh settings: the CPU's looks as before, the GPU's default looks on while it draws, and the CPU's again if it falls back.
  game::preferences fresh;
  require(looks_of(fresh.scene) == master && looks_of(game::preferences::load(scratch / "missing.cfg").scene) == master, "fresh settings changed the cpu's looks");
  fresh.scene.renderer = graphics::renderer_kind::gpu;
  fresh.resolve_looks();
  require(looks_of(fresh.scene) == master, "choosing the gpu turned looks on before it draws");
  fresh.gpu_drawing = true;
  fresh.resolve_looks();
  require(looks_of(fresh.scene) == all_on, "fresh settings did not turn the gpu's default looks on while it draws");
  require(std::ranges::none_of(fresh.looks, [](std::optional<bool> const &choice){return choice.has_value();}), "a default became a choice");
  fresh.gpu_drawing = false;
  fresh.resolve_looks();
  require(looks_of(fresh.scene) == master, "falling back to the cpu kept the gpu's defaults");

  // Saved settings tell a look never chosen from one chosen off.
  fresh.choose(look_id::glow, false);
  fresh.choose(look_id::haze, true);
  require(!fresh.scene.glow && fresh.scene.haze, "a choice did not take effect at once");
  fresh.save(scratch / "choices.cfg");
  auto const text{file_text(scratch / "choices.cfg")};
  require(text.contains("\nglow off\n") && text.contains("\nhaze on\n") && text.contains("\nsun_lighting default\n"), "the looks were not saved as on, off or default");
  auto reloaded{game::preferences::load(scratch / "choices.cfg")};
  require(reloaded.chosen(look_id::glow) && reloaded.chosen(look_id::haze) && !reloaded.chosen(look_id::sun_lighting), "saved choices were not read back");
  require(!reloaded.scene.glow && reloaded.scene.haze && !reloaded.scene.sun_lighting, "saved choices did not apply with the cpu");
  reloaded.gpu_drawing = true;
  reloaded.resolve_looks();
  require(!reloaded.scene.glow && reloaded.scene.haze && reloaded.scene.sun_lighting && reloaded.scene.runway_detail, "a look chosen off did not stay off with the gpu");

  // Older settings files saved every look as 1 or 0: a 1 stays chosen on, and a 0 reads as never chosen, but for the
  // replacement models, which were on by default, so a 0 there was chosen. A look not saved yet is never chosen.
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nglow 0\nreplacement_models 0\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(old.chosen(look_id::haze) && !old.chosen(look_id::glow) && old.chosen(look_id::replacement_models) && !old.chosen(look_id::runway_detail),
          "an older settings file's choices were misread");
  require(old.scene.haze && !old.scene.glow && !old.scene.replacement_models && !old.scene.runway_detail, "an older settings file changed the cpu's looks");
  old.gpu_drawing = true;
  old.resolve_looks();
  require(old.scene.haze && old.scene.glow && !old.scene.replacement_models && old.scene.runway_detail && old.scene.living_people,
          "an older settings file's looks did not follow the gpu");

  // A flag chooses over the saved settings, as --glow on --haze off would.
  require(game::look_flag(game::modern_looks[std::to_underlying(look_id::smooth_edges)]) == "smooth-edges", "a look's flag is misnamed");
  auto flagged{game::preferences::load(scratch / "choices.cfg")};
  flagged.choose(look_id::glow, true);
  flagged.choose(look_id::haze, false);
  flagged.gpu_drawing = true;
  flagged.resolve_looks();
  require(flagged.scene.glow && !flagged.scene.haze && flagged.scene.smooth_edges, "a flag did not win over the saved settings");

  // In Options: glow turned on and off again, then the GPU chosen, keeps glow off and turns the rest of its default looks on.
  auto const career_directory{scratch / "options"};
  std::filesystem::create_directories(career_directory);
  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{career_directory};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::end);
  for(int step{0}; step < 8; ++step) front.command(game::interface_command::up);
  front.command(game::interface_command::accept);
  require(front.options().scene.glow, "Options did not turn glow on");
  front.command(game::interface_command::accept);
  require(!front.options().scene.glow && front.options().chosen(look_id::glow), "Options did not turn glow off as a choice");
  for(int step{0}; step < 6; ++step) front.command(game::interface_command::down);
  front.command(game::interface_command::accept);
  require(front.options().scene.renderer == graphics::renderer_kind::gpu, "Options did not choose the gpu");
  // As the game does each frame once the GPU draws.
  front.options().gpu_drawing = true;
  front.options().resolve_looks();
  auto expected{all_on};
  expected[std::to_underlying(look_id::glow)] = false;
  require(looks_of(front.options().scene) == expected, "the gpu did not turn on its default looks but the one chosen off");
  auto saved{game::preferences::load(career_directory / "redux.cfg")};
  saved.gpu_drawing = true;
  saved.resolve_looks();
  require(looks_of(saved.scene) == expected && saved.scene.renderer == graphics::renderer_kind::gpu, "the gpu's looks were not saved as chosen");
  // A look on by the GPU's default turns off as a choice.
  for(int step{0}; step < 4; ++step) front.command(game::interface_command::up);
  front.command(game::interface_command::accept);
  require(!front.options().scene.haze && front.options().chosen(look_id::haze) && !game::preferences::load(career_directory / "redux.cfg").scene.haze,
          "Options did not turn the gpu's default haze off");
}

void fallback_look_checks() {
  /// A frame the GPU fails to draw is drawn with the CPU's looks, not with the GPU's defaults it was configured for
  auto const theatre{world::load_theatre("white_sands")};
  game::preferences gpu;
  gpu.scene.resolution = {1280, 700};
  gpu.scene.renderer = graphics::renderer_kind::gpu;
  gpu.gpu_drawing = true;
  gpu.resolve_looks();
  auto cpu_looks{gpu.scene};
  gpu.apply_looks(cpu_looks, false);
  require(looks_of(cpu_looks) == looks_of(graphics::scene_settings{}), "the cpu's looks are not its defaults");
  auto frame_of{[&theatre](graphics::scene_settings const &settings, std::optional<graphics::scene_settings> const &fallback, graphics::world_backend *const backend,
                           bool const fall_back = false, bool const preview = false){
    resources::geometry_bank geometry{resources::engine_data_asset()};
    auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
    graphics::scene_renderer renderer{geometry, cockpit};
    renderer.configure(settings);
    if(fallback) renderer.configure_fallback(*fallback);
    renderer.attach(backend);
    if(fall_back) renderer.fall_back();
    maths::random_source random{7};
    renderer.initialise(final_approach.position, random);
    render::framebuffer output;
    if(preview) {
      renderer.preview(theatre, final_approach, 0, 0, random, output);
    } else {
      renderer.render(theatre, final_approach, 0, 0, random, output);
    }
    return output;
  }};
  auto const cpu{frame_of(cpu_looks, std::nullopt, nullptr)};
  test_backend failing;
  failing.fail = true;
  require(std::ranges::equal(frame_of(gpu.scene, cpu_looks, &failing).pixels, cpu.pixels, same_colour) && failing.frames == 1,
          "a frame the gpu failed was not drawn with the cpu's looks");
  test_backend unguarded;
  unguarded.fail = true;
  require(!std::ranges::equal(frame_of(gpu.scene, std::nullopt, &unguarded).pixels, cpu.pixels, same_colour),
          "the gpu's default looks drew the cpu's picture, so the check above proves nothing");
  // The ending's last flight page, which the CPU draws with the backend detached, falls back the same way.
  require(std::ranges::equal(frame_of(gpu.scene, cpu_looks, nullptr, true).pixels, cpu.pixels, same_colour),
          "a frame the cpu drew in the gpu's place, falling back, was not drawn with the cpu's looks");
  // Paused and free-camera frames are previews, drawn by a copy of the renderer, which falls back the same way.
  test_backend previewing;
  previewing.fail = true;
  require(std::ranges::equal(frame_of(gpu.scene, cpu_looks, &previewing, false, true).pixels, frame_of(cpu_looks, std::nullopt, nullptr, false, true).pixels, same_colour)
            && previewing.frames == 1,
          "a preview the gpu failed was not drawn with the cpu's looks");
}

// Everything the scene drew, counted.
bool same_counts(graphics::render_statistics const &a, graphics::render_statistics const &b) {
  return a.objects == b.objects && a.polygons == b.polygons && a.lines == b.lines && a.discs == b.discs;
}

// Every polygon, line and disc drawn: the replacements that keep the original's look add lines as well as faces.
unsigned int shapes(graphics::render_statistics const &statistics) {
  return statistics.polygons + statistics.lines + statistics.discs;
}

void replacement_drawing_checks() {
  /// Only the GPU renderer draws replacement models, each in place of its type's normal look; every other stage, and a
  /// frame the GPU fails to draw, keeps the original models
  auto const theatre{world::load_theatre("white_sands")};
  auto const cpu{render_with(theatre, final_approach, nullptr, graphics::renderer_kind::cpu)};
  auto const cpu_with_setting{render_with(theatre, final_approach, nullptr, graphics::renderer_kind::cpu, render::video_mode::ega, false, true)};
  require(std::ranges::equal(cpu_with_setting.output.pixels, cpu.output.pixels, same_colour) && same_counts(cpu_with_setting.statistics, cpu.statistics),
          "the cpu renderer drew replacement models");
  for(bool const runway_detail : {false, true}) {
    test_backend plain;
    test_backend replaced;
    auto const original{render_with(theatre, final_approach, &plain, graphics::renderer_kind::gpu, render::video_mode::ega, runway_detail, false)};
    auto const models{render_with(theatre, final_approach, &replaced, graphics::renderer_kind::gpu, render::video_mode::ega, runway_detail, true)};
    require(plain.frames == 1 && replaced.frames == 1, "the gpu renderer did not draw");
    require(same_counts(original.statistics, render_with(theatre, final_approach, nullptr, graphics::renderer_kind::cpu, render::video_mode::ega, runway_detail).statistics),
            "the gpu renderer without replacement models drew other shapes than the cpu");
    require(models.statistics.objects == original.statistics.objects, "replacement models changed which objects are drawn");
    require(shapes(models.statistics) > shapes(original.statistics) + 100, "the gpu renderer drew no replacement models on White Sands' final approach");
  }
  test_backend failing;
  failing.fail = true;
  auto const fallen{render_with(theatre, final_approach, &failing, graphics::renderer_kind::gpu, render::video_mode::ega, false, true)};
  require(std::ranges::equal(fallen.output.pixels, cpu.output.pixels, same_colour) && same_counts(fallen.statistics, cpu.statistics),
          "a frame the gpu failed to draw kept replacement models");

  // One object alone in front of the camera, in each stage it can be in.
  auto alone{[&](world::placed_object object, auto const &change){
    auto result{theatre};
    change(object);
    result.objects = {object};
    return result;
  }};
  auto counts{[&](world::theatre const &scene, graphics::camera const &eye, bool const replacements){
    test_backend backend;
    auto const statistics{render_with(scene, eye, &backend, graphics::renderer_kind::gpu, render::video_mode::ega, false, replacements).statistics};
    require(backend.frames == 1, "the gpu renderer did not draw");
    return statistics;
  }};
  using enum world::object_type;
  auto const plane{*std::ranges::find_if(theatre.objects, [](auto const &object){return object.type == aircraft && object.position.z < 1000;})};
  graphics::camera const beside_plane{
    .position{plane.position.x + 4'000, plane.position.y, plane.position.z + 300},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
    .cockpit{false},
  };
  struct stage {
    char const *name;
    world::object_type type;
    world::model_pose pose;
    uint16_t flags;
    bool replaced;
  };
  // White Sands' parked aircraft is the experimental one, and its crashed one burns.
  std::array const stages{
    stage{"the aircraft", aircraft, world::model_pose::normal, 0x00f9, true},
    stage{"an internal aircraft", internal_aircraft, world::model_pose::normal, 0x00e1, true},
    stage{"a damaged aircraft", aircraft, world::model_pose::damaged, 0x00f9, false},
    stage{"a burning aircraft", aircraft, world::model_pose::normal, 0x01f9, false},
    stage{"the experimental aircraft", aircraft, world::model_pose::normal, 0x20f9, true},
  };
  for(auto const &[name, type, pose, flags, replaced] : stages) {
    auto const scene{alone(plane, [&](world::placed_object &object){
      object.type = type;
      object.pose = pose;
      object.flags = flags;
    })};
    auto const original{counts(scene, beside_plane, false)};
    auto const models{counts(scene, beside_plane, true)};
    require(original.objects == 1 && models.objects == 1, "the aircraft stage fixture is out of view");
    if(replaced) {
      require(shapes(models) > shapes(original), (std::string{"no replacement model was drawn for "} + name).c_str());
    } else {
      require(same_counts(models, original), (std::string{"a replacement model was drawn for "} + name).c_str());
    }
  }
  auto const tower{*std::ranges::find(theatre.objects, control_tower, &world::placed_object::type)};
  graphics::camera const before_tower{
    .position{tower.position.x + 40'000, tower.position.y, 8'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
    .cockpit{false},
  };
  auto const standing{alone(tower, [](world::placed_object &){})};
  require(shapes(counts(standing, before_tower, true)) > shapes(counts(standing, before_tower, false)), "no replacement model was drawn for the tower");
  // A destroyed tower becomes a wreck of another type, as the game's combat leaves it.
  auto const wrecked{alone(tower, [](world::placed_object &object){
    object.type = destroyed_fuel_dump;
    object.pose = world::model_pose::radar_wreck;
    object.position.z = 3100;
  })};
  auto const wreck{counts(wrecked, before_tower, true)};
  require(wreck.objects == 1 && same_counts(wreck, counts(wrecked, before_tower, false)), "a replacement model was drawn for the tower's wreck");

  // White Sands' other objects, each alone and seen from above: a normal look is replaced, and a burning wreck keeps its
  // original. The rescue van, which comes only when called, is made from the tower, and its wreck is the van tipped over.
  struct look {
    char const *name;
    world::object_type type;
    world::model_pose pose;
    bool wrecked_van;
    bool replaced;
  };
  std::array const looks{
    look{"a generator orb", generator_orb, world::model_pose::normal, false, true},
    look{"a damaged generator orb", generator_orb, world::model_pose::damaged, false, false},
    look{"the radar dish", radar_dish, world::model_pose::normal, false, true},
    look{"the radar dish's wreck", radar_dish, world::model_pose::radar_wreck, false, false},
    look{"the radar base", radar_base, world::model_pose::normal, false, true},
    look{"the radar base's wreck", radar_base, world::model_pose::radar_wreck, false, false},
    look{"a platform step", filled_small_step_forcefield, world::model_pose::normal, false, true},
    look{"a survey marker", survey_marker, world::model_pose::normal, false, true},
    look{"the tower's doorway", tower_doorway, world::model_pose::normal, false, true},
    look{"the rescue van", rescue_van, world::model_pose::normal, false, true},
    look{"the rescue van's wreck", rescue_van, world::model_pose::normal, true, true},
  };
  for(auto const &[name, type, pose, wrecked_van, replaced] : looks) {
    auto const found{std::ranges::find(theatre.objects, type, &world::placed_object::type)};
    auto const scene{alone(found == theatre.objects.end() ? tower : *found, [&](world::placed_object &object){
      object.type = type;
      object.pose = pose;
      if(type == rescue_van) object.position.z = wrecked_van ? 428 : 0;
      if(wrecked_van) object.attitude = {.heading{0}, .pitch{2400}, .roll{20'000}};
    })};
    auto const &object{scene.objects.front()};
    graphics::camera const above{
      .position{object.position.x + 20'000, object.position.y, object.position.z + 20'000},
      .attitude{.heading{32'768}, .pitch{8'192}, .roll{0}},
      .cockpit{false},
    };
    auto const original{counts(scene, above, false)};
    auto const models{counts(scene, above, true)};
    require(original.objects == 1 && models.objects == 1, (std::string{"the stage fixture is out of view: "} + name).c_str());
    if(replaced) {
      require(shapes(models) > shapes(original), (std::string{"no replacement model was drawn for "} + name).c_str());
    } else {
      require(same_counts(models, original), (std::string{"a replacement model was drawn for "} + name).c_str());
    }
  }
}

#ifdef CORNCOB_HEADLESS_GPU

// Every draw the renderers make in these checks first has each sampler its program uses looked at, as macOS's
// OpenGL looks at it: a texture on the sampler's unit, given its first level, of a kind the sampler can read, filtered
// as that kind must be, and not attached to the framebuffer drawn to. Elsewhere a draw that breaks these just reads
// zero or something undefined, which the pictures needn't show; macOS says so in its log.
namespace sampling {

namespace gl = corncob::gpu;

struct procedures {
  void (CORNCOB_GL_CALL *draw_arrays)(gl::GLenum, gl::GLint, gl::GLsizei){nullptr};
  void (CORNCOB_GL_CALL *get_integer)(gl::GLenum, gl::GLint *){nullptr};
  void (CORNCOB_GL_CALL *get_program)(gl::GLuint, gl::GLenum, gl::GLint *){nullptr};
  void (CORNCOB_GL_CALL *get_active_uniform)(gl::GLuint, gl::GLuint, gl::GLsizei, gl::GLsizei *, gl::GLint *, gl::GLenum *, gl::GLchar *){nullptr};
  gl::GLint (CORNCOB_GL_CALL *get_uniform_location)(gl::GLuint, gl::GLchar const *){nullptr};
  void (CORNCOB_GL_CALL *get_uniform)(gl::GLuint, gl::GLint, gl::GLint *){nullptr};
  void (CORNCOB_GL_CALL *active_texture)(gl::GLenum){nullptr};
  void (CORNCOB_GL_CALL *get_level_parameter)(gl::GLenum, gl::GLint, gl::GLenum, gl::GLint *){nullptr};
  void (CORNCOB_GL_CALL *get_parameter)(gl::GLenum, gl::GLenum, gl::GLint *){nullptr};
  void (CORNCOB_GL_CALL *get_attachment)(gl::GLenum, gl::GLenum, gl::GLenum, gl::GLint *){nullptr};
};

procedures loaded;
gl::gl_loader real_loader{nullptr};
std::vector<std::string> failures;
unsigned long draws{0};

enum class reading {floats, unsigned_integers, integers};

reading read_as(gl::GLint const format) {
  switch(format) {
  case 0x8232: case 0x8234: case 0x8236: case 0x8238: case 0x823A: case 0x823C: case 0x8D70: case 0x8D71: case 0x8D76: case 0x8D77: case 0x8D7C:
  case 0x8D7D: case 0x906F:
    return reading::unsigned_integers;
  case 0x8231: case 0x8233: case 0x8235: case 0x8237: case 0x8239: case 0x823B: case 0x8D82: case 0x8D83: case 0x8D88: case 0x8D89: case 0x8D8E:
  case 0x8D8F:
    return reading::integers;
  default:
    return reading::floats;
  }
}

char const *named(reading const kind) {
  return kind == reading::floats ? "float" : kind == reading::unsigned_integers ? "unsigned integer" : "integer";
}

void fail(std::string const &failure) {
  if(std::ranges::find(failures, failure) == failures.end()) failures.push_back(failure);
}

void CORNCOB_GL_CALL checked_draw_arrays(gl::GLenum const mode, gl::GLint const first, gl::GLsizei const count) {
  ++draws;
  gl::GLint major{0};
  gl::GLint minor{0};
  loaded.get_integer(gl::gl::major_version, &major);
  loaded.get_integer(gl::gl::minor_version, &minor);
  if(major == 3 && minor == 0) {
    // OpenGL ES 3.0, as the desktop's is 3.3 or newer, can't be asked what a texture holds.
    loaded.draw_arrays(mode, first, count);
    return;
  }
  gl::GLint program{0};
  loaded.get_integer(0x8B8D, &program);  // CURRENT_PROGRAM
  gl::GLint active{0};
  loaded.get_integer(0x84E0, &active);  // ACTIVE_TEXTURE
  gl::GLint drawn_to{0};
  loaded.get_integer(0x8CA6, &drawn_to);  // DRAW_FRAMEBUFFER_BINDING
  gl::GLint uniforms{0};
  if(program != 0) loaded.get_program(static_cast<gl::GLuint>(program), 0x8B86, &uniforms);  // ACTIVE_UNIFORMS
  std::vector<std::pair<gl::GLint, reading>> units;
  std::string names;
  std::vector<std::string> found;
  for(gl::GLint index{0}; index != uniforms; ++index) {
    std::array<gl::GLchar, 128> name{};
    gl::GLsizei length{0};
    gl::GLint size{0};
    gl::GLenum type{0};
    loaded.get_active_uniform(static_cast<gl::GLuint>(program), static_cast<gl::GLuint>(index), static_cast<gl::GLsizei>(name.size()), &length, &size, &type, name.data());
    reading expected{};
    if(type == 0x8B5E) expected = reading::floats;  // SAMPLER_2D
    else if(type == 0x8DD2) expected = reading::unsigned_integers;  // UNSIGNED_INT_SAMPLER_2D
    else if(type == 0x8DCA) expected = reading::integers;  // INT_SAMPLER_2D
    else continue;
    names += std::string{names.empty() ? "" : ", "} + name.data();
    gl::GLint unit{0};
    loaded.get_uniform(static_cast<gl::GLuint>(program), loaded.get_uniform_location(static_cast<gl::GLuint>(program), name.data()), &unit);
    auto const where{std::string{name.data()} + " (a " + named(expected) + " sampler on unit " + std::to_string(unit) + ")"};
    for(auto const &[other, kind] : units) {
      if(other == unit && kind != expected) found.push_back(where + " shares its unit with a sampler of another kind");
    }
    units.emplace_back(unit, expected);
    loaded.active_texture(0x84C0 + static_cast<gl::GLenum>(unit));
    gl::GLint texture{0};
    loaded.get_integer(0x8069, &texture);  // TEXTURE_BINDING_2D
    if(texture == 0) {
      found.push_back(where + " has no texture bound");
      continue;
    }
    gl::GLint width{0};
    gl::GLint format{0};
    loaded.get_level_parameter(0x0DE1, 0, 0x1000, &width);  // TEXTURE_WIDTH
    loaded.get_level_parameter(0x0DE1, 0, 0x1003, &format);  // TEXTURE_INTERNAL_FORMAT
    if(width == 0) {
      found.push_back(where + " has texture " + std::to_string(texture) + ", never given its first level");
      continue;
    }
    if(read_as(format) != expected) {
      found.push_back(where + " has texture " + std::to_string(texture) + ", of " + named(read_as(format)) + " format 0x" + std::format("{:x}", format));
    }
    gl::GLint minifying{0};
    gl::GLint magnifying{0};
    gl::GLint base{0};
    gl::GLint top{0};
    loaded.get_parameter(0x0DE1, 0x2801, &minifying);  // TEXTURE_MIN_FILTER
    loaded.get_parameter(0x0DE1, 0x2800, &magnifying);  // TEXTURE_MAG_FILTER
    loaded.get_parameter(0x0DE1, 0x813C, &base);  // TEXTURE_BASE_LEVEL
    loaded.get_parameter(0x0DE1, 0x813D, &top);  // TEXTURE_MAX_LEVEL
    bool const mipmapped{minifying != 0x2600 && minifying != 0x2601};  // NEAREST, LINEAR
    if(mipmapped && top != base) found.push_back(where + " has texture " + std::to_string(texture) + ", filtered between levels it may not have");
    if(read_as(format) != reading::floats && ((minifying != 0x2600 && minifying != 0x2700) || magnifying != 0x2600)) {  // NEAREST, NEAREST_MIPMAP_NEAREST
      found.push_back(where + " has texture " + std::to_string(texture) + ", an integer one filtered linearly");
    }
    if(drawn_to != 0) {
      std::array<gl::GLenum, 10> attachments{0x8D00, 0x8D20};  // DEPTH_ATTACHMENT, STENCIL_ATTACHMENT
      for(gl::GLenum colour{0}; colour != 8; ++colour) attachments[2 + colour] = 0x8CE0 + colour;  // COLOR_ATTACHMENT0
      for(auto const attachment : attachments) {
        gl::GLint kind{0};
        loaded.get_attachment(0x8CA9, attachment, 0x8CD0, &kind);  // DRAW_FRAMEBUFFER, FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE
        if(kind != 0x1702) continue;  // TEXTURE
        gl::GLint attached{0};
        loaded.get_attachment(0x8CA9, attachment, 0x8CD1, &attached);  // FRAMEBUFFER_ATTACHMENT_OBJECT_NAME
        if(attached == texture) found.push_back(where + " has texture " + std::to_string(texture) + ", attached to the framebuffer drawn to");
      }
    }
  }
  loaded.active_texture(static_cast<gl::GLenum>(active));
  for(auto const &each : found) fail("a draw with the program sampling " + names + ": " + each);
  loaded.draw_arrays(mode, first, count);
}

gl::gl_procedure look_up(char const *const name) {
  if(std::string_view{name} == "glDrawArrays") return reinterpret_cast<gl::gl_procedure>(&checked_draw_arrays);
  return real_loader(name);
}

template<typename procedure>
void load(procedure &into, char const *const name) {
  into = reinterpret_cast<procedure>(real_loader(name));
  if(!into) throw std::runtime_error{std::string{"the headless context has no "} + name};
}

// The context the renderers draw in, its draws checked.
class checked_context final : public gl::gl_context {
private:
  std::unique_ptr<gl::gl_context> context;

public:
  explicit checked_context(std::unique_ptr<gl::gl_context> checked) :
    context{std::move(checked)} {
    if(real_loader && real_loader != context->loader()) throw std::logic_error{"checked contexts have one loader"};
    real_loader = context->loader();
    load(loaded.draw_arrays, "glDrawArrays");
    load(loaded.get_integer, "glGetIntegerv");
    load(loaded.get_program, "glGetProgramiv");
    load(loaded.get_active_uniform, "glGetActiveUniform");
    load(loaded.get_uniform_location, "glGetUniformLocation");
    load(loaded.get_uniform, "glGetUniformiv");
    load(loaded.active_texture, "glActiveTexture");
    load(loaded.get_level_parameter, "glGetTexLevelParameteriv");
    load(loaded.get_parameter, "glGetTexParameteriv");
    load(loaded.get_attachment, "glGetFramebufferAttachmentParameteriv");
  }
  void make_current() override {context->make_current();}
  void release() noexcept override {context->release();}
  gl::gl_loader loader() const noexcept override {return &look_up;}
};

// A context that can be lost, counting the calls of OpenGL made after that.
gl::gl_api kept_api;
bool lost{false};
unsigned long late_calls{0};

template<auto entry, typename result, typename... arguments>
gl::gl_procedure counted(result (CORNCOB_GL_CALL *)(arguments...)) {
  return reinterpret_cast<gl::gl_procedure>(+[](arguments... given) -> result {
    if(!lost) return (kept_api.*entry)(given...);
    ++late_calls;
    return result();
  });
}

gl::gl_procedure look_up_counted(char const *const name) {
#define CORNCOB_GL_COUNT(result, entry, ...) if(std::string_view{name} == "gl" #entry) return counted<&gl::gl_api::entry>(kept_api.entry);
  CORNCOB_GL_FUNCTIONS(CORNCOB_GL_COUNT)
#undef CORNCOB_GL_COUNT
  return nullptr;
}

class losable_context final : public gl::gl_context {
private:
  std::unique_ptr<gl::gl_context> context;

public:
  explicit losable_context(std::unique_ptr<gl::gl_context> losable) :
    context{std::move(losable)} {
    context->make_current();
    kept_api = gl::load_gl(context->loader());
  }
  void make_current() override {
    if(lost) throw std::runtime_error{"the context is lost"};
    context->make_current();
  }
  void release() noexcept override {context->release();}
  gl::gl_loader loader() const noexcept override {return &look_up_counted;}
};

// Throws naming every kind of draw that broke them, once each.
void check(std::string_view const checks) {
  if(std::exchange(draws, 0) == 0) throw std::runtime_error{std::string{checks} + ": no draw was checked"};
  if(failures.empty()) return;
  std::string all;
  for(auto const &each : failures) all += "\n  " + each;
  throw std::runtime_error{std::string{checks} + ": " + std::to_string(failures.size()) + " kinds of draw sample what they can't read:" + all};
}

} // namespace sampling

// At 1280x700 the panel is drawn at double size below row 400; the mirror spans x 336..944, rows 508..690.
bool in_view(unsigned int const x, unsigned int const y) {
  return y < 400 || (x >= 336 && x < 944 && y >= 508 && y < 690);
}

void scene_checks(corncob::gpu::world_renderer &gpu) {
  /// The GPU's views match the CPU's but for a few edge pixels, and the overlay around them is the CPU's exactly
  auto const theatre{world::load_theatre("white_sands")};
  for(bool const runway_detail : {false, true}) {
    for(auto eye : {final_approach, graphics::camera{.position{-150'000, -8'000, 80'000}, .attitude{.heading{32'768}, .pitch{2'000}, .roll{3'000}}}}) {
      auto const cpu{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu, render::video_mode::ega, runway_detail)};
      auto const drawn{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu, render::video_mode::ega, runway_detail)};
      require(gpu.failure().empty(), ("the gpu renderer failed on White Sands: " + gpu.failure()).c_str());
      unsigned int view_changes{0};
      unsigned int panel_changes{0};
      for(unsigned int y{0}; y != 700; ++y) {
        for(unsigned int x{0}; x != 1280; ++x) {
          if(!same_colour(cpu.output.pixels[y * 1280 + x], drawn.output.pixels[y * 1280 + x])) ++(in_view(x, y) ? view_changes : panel_changes);
        }
      }
      std::cout << "White Sands" << (runway_detail ? " with runway detail" : "") << ": " << view_changes << " view pixels differ from the cpu's\n";
      require(panel_changes == 0, "the gpu renderer changed the cockpit panel");
      require(view_changes < 1280 * 700 / 1000, "the gpu renderer's views differ from the cpu's in more than 0.1% of pixels");
    }
  }
  graphics::camera dark{final_approach};
  dark.palette_brightness = 0;
  require(std::ranges::all_of(render_with(theatre, dark, &gpu, graphics::renderer_kind::gpu).output.pixels, [](auto const &p){return p.red == 0 && p.green == 0 && p.blue == 0;}),
          "a fade to black left the gpu's views showing");
}

// How two frames at 1280x700 differ: in their views, at all and by more than two levels of a channel, and around them.
struct frame_difference {
  unsigned int view{0};
  unsigned int beyond{0};
  unsigned int panel{0};
};
frame_difference compare_frames(render::framebuffer const &a, render::framebuffer const &b) {
  frame_difference result;
  for(unsigned int y{0}; y != 700; ++y) {
    for(unsigned int x{0}; x != 1280; ++x) {
      auto const &p{a.pixels[y * 1280 + x]};
      auto const &q{b.pixels[y * 1280 + x]};
      if(same_colour(p, q)) continue;
      if(!in_view(x, y)) {
        ++result.panel;
        continue;
      }
      ++result.view;
      if(channel_difference(p, q) > 2) ++result.beyond;
    }
  }
  return result;
}

void look_checks(corncob::gpu::world_renderer &gpu) {
  /// With each modern look it draws, alone and together, the GPU draws the full-colour view as the CPU does: within two
  /// levels of each channel but where an edge falls on another pixel, as it does without them, and the panel around it
  /// the same. Glow shows only around lights, so by day it may change nothing, on either renderer.
  struct scene {
    char const *name;
    char const *theatre;
    graphics::camera eye;
  };
  graphics::camera faded{final_approach};
  faded.palette_brightness = 160;
  std::array<scene, 6> const scenes{{
    {"White Sands", "white_sands", final_approach},
    {"White Sands, high and banked", "white_sands", {.position{-150'000, -8'000, 80'000}, .attitude{.heading{32'768}, .pitch{2'000}, .roll{3'000}}}},
    // On its side and pitched down, the mirror's horizon crosses rows at whole columns, where the split must not round.
    {"White Sands, on its side", "white_sands", {.position{-460'000, -8'000, 60'000}, .attitude{.heading{0}, .pitch{57'344}, .roll{49'152}}}},
    {"White Sands, fading", "white_sands", faded},
    {"Dusk", "dusk", final_approach},
    {"Midnight", "other_worlds/midnight", final_approach},
  }};
  struct look {
    char const *name;
    modern_look settings;
  };
  std::array<look, 6> constexpr looks{{
    {"haze", {.haze = true}},
    {"sun lighting", {.sun_lighting = true}},
    {"haze and sun lighting", {.haze = true, .sun_lighting = true}},
    {"smooth edges", {.smooth_edges = true}},
    {"glow", {.glow = true}},
    {"haze, sun lighting, smooth edges and glow", {.haze = true, .sun_lighting = true, .smooth_edges = true, .glow = true}},
  }};
  auto const ega{render::video_mode::ega};
  for(auto const &[name, theatre_name, eye] : scenes) {
    auto const theatre{world::load_theatre(theatre_name)};
    auto const plain{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu)};
    auto const cpu_plain{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu)};
    auto const edges{compare_frames(cpu_plain.output, plain.output)};
    for(auto const &[look_name, settings] : looks) {
      auto const cpu{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu, ega, false, false, settings)};
      auto const drawn{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu, ega, false, false, settings)};
      require(gpu.failure().empty(), "the gpu renderer failed to draw a modern look");
      require(same_counts(cpu.statistics, drawn.statistics), "the gpu renderer drew other shapes than the cpu's with a modern look");
      auto const difference{compare_frames(cpu.output, drawn.output)};
      auto const changed{compare_frames(plain.output, drawn.output)};
      auto const cpu_changed{compare_frames(cpu_plain.output, cpu.output)};
      std::cout << name << " with " << look_name << ": " << difference.view << " view pixels differ from the cpu's, " << difference.beyond
                << " by more than two levels (" << edges.beyond << " without it); the look changes " << changed.view << " (" << cpu_changed.view
                << " on the cpu)\n";
      require(difference.panel == 0, "a modern look on the gpu changed the cockpit panel");
      require(cpu_changed.view <= 100 || changed.view > 100, "a modern look changed nothing in the gpu's views");
      require(difference.view < 1280 * 700 / 1000, "the gpu's look differs from the cpu's in more than 0.1% of view pixels");
      require(difference.beyond <= edges.beyond + 1280 * 700 / 10'000, "the gpu's look differs from the cpu's by more than two levels away from its edges");
    }
  }
}

void snow_checks(corncob::gpu::world_renderer &gpu) {
  /// The GPU draws the mall's falling snow where the CPU does, in the forward view and the mirror, without the modern looks and with them. Thousands of
  /// flakes have so many edges that smooth ones differ by a level or two in more pixels than elsewhere, so only greater differences count.
  auto const mall{world::load_theatre("other_worlds/snowmall")};
  auto dry{mall};
  auto without{*mall.scenery};
  without.snow.reset();
  dry.scenery = std::make_shared<resources::world_scenery const>(std::move(without));
  graphics::camera const eye{.position{926'800, 1'504'000, 9'000}, .attitude{.heading{49'152}}};
  auto const ega{render::video_mode::ega};
  for(modern_look const &settings : {modern_look{}, modern_look{.haze = true, .sun_lighting = true, .smooth_edges = true, .glow = true}}) {
    auto const cpu{render_with(mall, eye, nullptr, graphics::renderer_kind::cpu, ega, false, false, settings)};
    auto const drawn{render_with(mall, eye, &gpu, graphics::renderer_kind::gpu, ega, false, false, settings)};
    auto const clear{render_with(dry, eye, &gpu, graphics::renderer_kind::gpu, ega, false, false, settings)};
    require(gpu.failure().empty(), "the gpu renderer failed to draw the snow");
    require(same_counts(cpu.statistics, drawn.statistics) && drawn.statistics.discs > clear.statistics.discs + 300, "the gpu renderer drew other snow than the cpu's");
    auto const difference{compare_frames(cpu.output, drawn.output)};
    auto const snow{compare_frames(clear.output, drawn.output)};
    std::cout << "The mall in the snow: " << difference.beyond << " view pixels differ from the cpu's by more than two levels; the snow changes " << snow.beyond << '\n';
    require(difference.panel == 0 && difference.beyond < 1280 * 700 / 1000, "the gpu's snow differs from the cpu's in more than 0.1% of view pixels");
    require(snow.beyond > 2'000, "the gpu's snow is not seen");
  }
}

void shadow_checks(corncob::gpu::world_renderer &gpu) {
  /// Aircraft shadows on the GPU's views darken what the CPU's darken, as the CPU's darken it: in the palette's colours,
  /// faintly on black, and in full colour; with replacement models, the shadow follows the model drawn
  auto const white_sands{world::load_theatre("white_sands")};
  auto const parked{std::ranges::find_if(white_sands.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
  auto const piece{std::ranges::find(white_sands.objects, world::object_type::runway_piece, &world::placed_object::type)};
  require(parked != white_sands.objects.end() && piece != white_sands.objects.end(), "White Sands has no parked aircraft or runway piece");
  // The aircraft, which has a replacement model, low over open desert north of the runway and over the black runway,
  // seen from a cockpit above and behind it; White Sands' sun throws its shadow ahead.
  auto const runway{piece->position};
  struct fixture {
    char const *name;
    maths::world_position plane;
    bool black;
  };
  std::array<fixture, 2> const fixtures{{
    {"over the desert", {-300'000, 2'000, 1'500}, false},
    {"over the runway", {runway.x, runway.y, runway.z + 1'500}, true},
  }};
  struct look {
    char const *name;
    modern_look settings;
  };
  std::array<look, 3> constexpr looks{{
    {"the palette's colours", {}},
    {"haze", {.haze = true}},
    {"haze, sun lighting, smooth edges and glow", {.haze = true, .sun_lighting = true, .smooth_edges = true, .glow = true}},
  }};
  auto const ega{render::video_mode::ega};
  // The pixels shadows change, between frames drawn without and with them.
  auto changes{[](render::framebuffer const &off, render::framebuffer const &on){
    std::vector<bool> result(off.pixels.size());
    for(size_t i{0}; i != result.size(); ++i) result[i] = !same_colour(off.pixels[i], on.pixels[i]);
    return result;
  }};
  for(auto const &[where, position, black] : fixtures) {
    auto theatre{white_sands};
    auto plane{*parked};
    plane.position = position;
    plane.attitude = {};
    plane.flags = 0x00f9;
    theatre.objects.push_back(plane);
    graphics::camera const eye{.position{position.x, position.y - 6'000, position.z + 500}, .attitude{.heading{16'384}, .pitch{2'500}, .roll{0}}};
    for(auto const &[name, settings] : looks) {
      auto shadowed{settings};
      shadowed.shadows = true;
      auto const cpu{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu, ega, false, false, settings)};
      auto const cpu_shadows{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu, ega, false, false, shadowed)};
      std::array<std::vector<bool>, 2> changed;
      for(bool const replacements : {false, true}) {
        auto const drawn{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu, ega, false, replacements, settings)};
        auto const shadows{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu, ega, false, replacements, shadowed)};
        require(gpu.failure().empty(), "the gpu renderer failed to draw shadows");
        auto &shadowed_pixels{changed[replacements ? 1 : 0]};
        shadowed_pixels = changes(drawn.output, shadows.output);
        auto const count{std::ranges::count(shadowed_pixels, true)};
        auto const panel{compare_frames(drawn.output, shadows.output).panel};
        require(panel == 0, "shadows on the gpu changed the cockpit panel");
        if(replacements) {
          std::cout << "Shadows " << where << " on replacement models, with " << name << ": " << count << " view pixels shadowed\n";
          require(count > 1000, "a replacement model cast no shadow on the gpu");
          continue;
        }
        auto const cpu_count{std::ranges::count(changes(cpu.output, cpu_shadows.output), true)};
        auto const difference{compare_frames(cpu_shadows.output, shadows.output)};
        auto const edges{compare_frames(cpu.output, drawn.output)};
        std::cout << "Shadows " << where << " with " << name << ": " << count << " view pixels shadowed (" << cpu_count << " on the cpu); " << difference.view
                  << " view pixels differ from the cpu's, " << difference.beyond << " by more than two levels (" << edges.view << " and " << edges.beyond
                  << " without shadows)\n";
        require(cpu_count > 1000, "the shadow fixture casts no shadow");
        if(black && !settings.haze) {
          // In the palette's colours, the black runway under the shadow lifts faintly towards dark grey.
          auto const faint{std::ranges::count_if(std::views::iota(size_t{0}, cpu.output.pixels.size()), [&](size_t const i){
            auto const &before{drawn.output.pixels[i]};
            return before.red == 0 && before.green == 0 && before.blue == 0 && !same_colour(before, shadows.output.pixels[i]);
          })};
          require(faint > 100, "the gpu's shadow does not show faintly on the black runway");
        }
        require(std::abs(count - cpu_count) <= cpu_count / 100, "the gpu's shadow covers other pixels than the cpu's");
        require(difference.view <= edges.view + 1280 * 700 / 10'000 && difference.beyond <= edges.beyond + 1280 * 700 / 10'000,
                "the gpu's shadow differs from the cpu's");
      }
      auto const moved{std::ranges::count(std::views::iota(size_t{0}, changed[0].size()), true, [&](size_t const i){return changed[0][i] != changed[1][i];})};
      require(moved > 100, "a replacement model's shadow did not follow its shape on the gpu");
    }
  }
}

void building_shadow_checks(corncob::gpu::world_renderer &gpu) {
  /// Building shadows on the GPU's views darken what the CPU's darken; with replacement models, a building's shadow
  /// follows the model drawn
  auto const white_sands{world::load_theatre("white_sands")};
  auto const ega{render::video_mode::ega};
  auto changes{[](render::framebuffer const &off, render::framebuffer const &on){
    std::vector<bool> result(off.pixels.size());
    for(size_t i{0}; i != result.size(); ++i) result[i] = !same_colour(off.pixels[i], on.pixels[i]);
    return result;
  }};
  // The scene drawn without a cockpit, from one point towards another, both in world units.
  auto aim{[](maths::world_position const &from, maths::world_position const &to){
    auto const delta{vec3<double>{to} - vec3<double>{from}};
    auto const angle{[](double const radians){return static_cast<maths::angle>(static_cast<int32_t>(std::lround(radians * 32768.0 / std::numbers::pi)));}};
    return graphics::camera{.position{maths::world_position{from}}, .attitude{.heading{angle(std::atan2(delta.y, delta.x))}, .pitch{angle(-std::atan2(delta.z, std::hypot(delta.x, delta.y)))}},
                            .cockpit{false}};
  }};
  struct fixture {
    char const *name;
    std::vector<world::object_type> types;
    bool reshaped;                                                             // Whether its replacement's shadow has another outline.
  };
  // The tower alone, whose replacement keeps the original block's outline, its roof hatch and warning light within the
  // roof's shadow; and the radar, whose replacement dish is curved. White Sands' sun throws their shadows north.
  std::array const fixtures{
    fixture{"tower", {world::object_type::control_tower}, false},
    fixture{"radar", {world::object_type::radar_dish, world::object_type::radar_base}, true},
  };
  for(auto const &[name, types, reshaped] : fixtures) {
    auto theatre{white_sands};
    theatre.objects.clear();
    for(auto const &object : white_sands.objects) if(std::ranges::contains(types, object.type)) theatre.objects.push_back(object);
    require(!theatre.objects.empty(), "White Sands has no tower or radar");
    auto const at{theatre.objects.front().position};
    // Looking down from the south-west at the ground north of it, out to its shadow's tip: the tower's lies 320 m long.
    double const reach{reshaped ? 1.0 : 6.0};
    auto const eye{aim({at.x - static_cast<int32_t>(5'000 * reach), at.y - static_cast<int32_t>(1'000 * reach), static_cast<int32_t>(7'000 * reach)},
                       {at.x, at.y + static_cast<int32_t>(4'000 * reach), 0})};
    for(modern_look const settings : {modern_look{}, modern_look{.haze = true, .sun_lighting = true, .smooth_edges = true, .glow = true}}) {
      auto shadowed{settings};
      shadowed.buildings = true;
      auto const cpu{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu, ega, false, false, settings)};
      auto const cpu_shadows{render_with(theatre, eye, nullptr, graphics::renderer_kind::cpu, ega, false, false, shadowed)};
      auto const cpu_changed{changes(cpu.output, cpu_shadows.output)};
      auto const cpu_count{std::ranges::count(cpu_changed, true)};
      std::array<std::vector<bool>, 2> changed;
      for(bool const replacements : {false, true}) {
        auto const drawn{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu, ega, false, replacements, settings)};
        auto const shadows{render_with(theatre, eye, &gpu, graphics::renderer_kind::gpu, ega, false, replacements, shadowed)};
        require(gpu.failure().empty(), "the gpu renderer failed to draw building shadows");
        auto &shadowed_pixels{changed[replacements ? 1 : 0]};
        shadowed_pixels = changes(drawn.output, shadows.output);
        auto const count{std::ranges::count(shadowed_pixels, true)};
        std::cout << "The " << name << "'s shadow on the gpu" << (replacements ? " with replacement models" : "") << (settings.haze ? ", with every look" : "")
                  << ": " << count << " view pixels shadowed (" << cpu_count << " on the cpu)\n";
        require(count > 1000, "a building cast no shadow on the gpu");
        if(replacements) continue;
        require(std::abs(count - cpu_count) <= cpu_count / 100, "the gpu's building shadow is not the size of the cpu's");
        // The same pixels, but for the edges, where the two renderers' depths and colours part by a pixel.
        size_t elsewhere{0};
        for(size_t i{0}; i != shadowed_pixels.size(); ++i) elsewhere += shadowed_pixels[i] != cpu_changed[i] ? 1u : 0u;
        std::cout << "The " << name << "'s shadow on the gpu" << (settings.haze ? ", with every look" : "") << ": " << elsewhere
                  << " pixels shadowed on one renderer only\n";
        require(elsewhere <= static_cast<size_t>(cpu_count) / 20, "the gpu's building shadow covers other pixels than the cpu's");
      }
      size_t moved{0};
      for(size_t i{0}; i != changed[0].size(); ++i) moved += changed[0][i] != changed[1][i] ? 1u : 0u;
      std::cout << "The " << name << "'s replacement moves " << moved << " shadowed pixels\n";
      if(reshaped) require(moved > 20, "the replacement radar's shadow did not follow its shape on the gpu");
    }
  }
  // Under Dusk's sun, 7.6 degrees up, the tower's shadow would lie 2.4 km south across the desert, as the CPU draws it; on
  // the GPU it fades out along the ground and ends within 800 m of the tower.
  auto theatre{white_sands};
  theatre.objects.clear();
  for(auto const &object : white_sands.objects) if(object.type == world::object_type::control_tower) theatre.objects.push_back(object);
  require(!theatre.objects.empty(), "White Sands has no tower");
  theatre.sky.sun_angle = world::load_theatre("dusk").sky.sun_angle;
  auto const at{theatre.objects.front().position};
  // From 3 km up, above the middle of the CPU's shadow, a little to its west.
  auto const above{aim({at.x - 50'000, at.y - 120'000, 300'000}, {at.x, at.y - 120'000, 0})};
  for(modern_look const settings : {modern_look{}, modern_look{.haze = true, .sun_lighting = true, .smooth_edges = true, .glow = true}}) {
    auto shadowed{settings};
    shadowed.buildings = true;
    auto const cpu_count{std::ranges::count(changes(render_with(theatre, above, nullptr, graphics::renderer_kind::cpu, ega, false, false, settings).output,
                                                    render_with(theatre, above, nullptr, graphics::renderer_kind::cpu, ega, false, false, shadowed).output), true)};
    auto const count{std::ranges::count(changes(render_with(theatre, above, &gpu, graphics::renderer_kind::gpu, ega, false, false, settings).output,
                                                render_with(theatre, above, &gpu, graphics::renderer_kind::gpu, ega, false, false, shadowed).output), true)};
    require(gpu.failure().empty(), "the gpu renderer failed to draw a low sun's building shadows");
    std::cout << "The tower's shadow under a low sun" << (settings.haze ? ", with every look" : "") << ": " << count << " view pixels shadowed on the gpu, "
              << cpu_count << " on the cpu\n";
    require(cpu_count > 500 && count > cpu_count / 10, "the tower cast no shadow under a low sun");
    require(count * 2 < cpu_count, "the tower's long shadow under a low sun did not end on the gpu");
  }
}

void lit_ball_checks(corncob::gpu::world_renderer &gpu) {
  /// With sun lighting, a ball is lit pixel by pixel as the sphere's surface under it, ahead and in the mirror, as the
  /// CPU renderer lights it, within a level of each channel
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  graphics::colour_index constexpr ink{7};
  graphics::colour_table const palette{render::ega_palette};
  auto const effects{graphics::palette_effect_tables([](graphics::colour_table &){})};
  graphics::haze_profile const air{.horizon{200, 200, 220}, .sky{palette[11]}, .zenith{0, 0, 80}, .distance{100'000}};
  vec3<double> const towards{-0.3, 0.5, 0.8};
  graphics::sun_light const light{.direction{towards / towards.length()}, .ambient{0.7, 0.72, 0.76}, .diffuse{0.6, 0.55, 0.45}, .brightest{2}};
  for(bool const rear : {false, true}) {
    std::array<graphics::perspective_view, 1> const shown{{{
      .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
      .focal_x{100},
      .focal_y{100},
      .centre_x{100},
      .centre_y{50},
      .rear{rear},
    }}};
    double const ahead{rear ? -1.0 : 1.0};
    // Wide, just off the view's left edge, and under half a pixel across.
    std::array<std::array<double, 4>, 3> const balls{{{300, 20, 10, 60}, {300, 310, -5, 40}, {800, -100, 50, 1.5}}};
    for(auto const &[x, y, z, diameter] : balls) {
      render::framebuffer cpu_output;
      cpu_output.width = width;
      cpu_output.height = height;
      cpu_output.pixels.assign(width * height, {});
      graphics::colour_target target{cpu_output, palette, effects, false, air};
      target.haze = false;
      target.light = light;
      graphics::indexed_framebuffer cpu;
      cpu.width = width;
      cpu.height = height;
      cpu.pixels.assign(width * height, 0);
      std::vector<float> depth(width * height, 0.0f);
      graphics::random_source random;
      graphics::depth_raster raster{cpu, depth, shown[0], random, {0, static_cast<int>(height), &target}};
      raster.ball({x * ahead, y, z}, diameter, ink);
      recording batch{shown};
      batch.drawing.set_light(light);
      batch.next_pass();
      batch.drawing.in(shown[0]).ball({x * ahead, y, z}, diameter, ink);
      render::framebuffer output;
      output.width = width;
      output.height = height;
      output.pixels.assign(width * height, {});
      graphics::world_frame const frame{{width, height}, shown, maths::make_rotation({}), palette, 0, &target};
      require(gpu.draw(frame, batch.drawing, output), "the gpu renderer could not draw a lit ball");
      unsigned int lit{0};
      unsigned int exact{0};
      for(unsigned int i{0}; i != width * height; ++i) {
        if(cpu.pixels[i] != ink) continue;
        ++lit;
        auto const &p{cpu_output.pixels[i]};
        auto const &q{output.pixels[i]};
        exact += same_colour(p, q);
        require(channel_difference(p, q) <= 1, "the gpu lit a ball's pixel otherwise than the cpu");
      }
      require(lit != 0, "a lit ball check drew nothing");
      std::cout << "A lit ball " << (rear ? "in the mirror" : "ahead") << ", " << diameter << " across: " << exact << " of its " << lit << " pixels exactly the cpu's\n";
    }
  }
}

void fringe_checks(corncob::gpu::world_renderer &gpu) {
  /// With smooth edges, a face, thin and wide strokes, a disc and a lit ball, each alone over the view's ground, and a
  /// stroke hidden just behind a face, take the CPU renderer's fringe: its pixels, their coverage and their blend in
  /// linear light, ahead and in the mirror
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  graphics::colour_index constexpr ink{12};
  graphics::colour_table const palette{render::ega_palette};
  auto const effects{graphics::palette_effect_tables([](graphics::colour_table &){})};
  graphics::haze_profile const air{.horizon{200, 200, 220}, .sky{palette[11]}, .zenith{0, 0, 80}, .distance{100'000}};
  vec3<double> const towards{-0.3, 0.5, 0.8};
  graphics::sun_light const light{.direction{towards / towards.length()}, .ambient{0.7, 0.72, 0.76}, .diffuse{0.6, 0.55, 0.45}, .brightest{2}};
  struct sample {
    char const *name;
    std::function<void(graphics::depth_raster &, double ahead)> on_cpu;
    std::function<void(graphics::view_drawing::recorder, double ahead)> recorded;
  };
  // A shape drawn alike by the CPU renderer and into the GPU's recording.
  auto const both{[](char const *const name, auto const draw){
    return sample{name, [draw](graphics::depth_raster &raster, double const ahead){draw(raster, ahead);},
                  [draw](graphics::view_drawing::recorder in, double const ahead){draw(in, ahead);}};
  }};
  std::array<graphics::view_point, 3> const face{{{300, -40, -20}, {420, 45, -30}, {340, 5, 38}}};
  auto const turned{[&](double const ahead){
    std::array<graphics::view_point, 3> result{face};
    for(auto &corner : result) corner.x *= ahead;
    return result;
  }};
  std::array const samples{
    both("a face", [&](auto &shape, double const ahead){shape.polygon(turned(ahead), ink);}),
    both("a thin stroke", [&](auto &shape, double const ahead){shape.line({8000 * ahead, -3000, -1500}, {9000 * ahead, 3500, 2000}, ink);}),
    both("a wide stroke", [&](auto &shape, double const ahead){shape.line({700 * ahead, -250, -100}, {1400 * ahead, 600, 300}, ink);}),
    both("a disc", [&](auto &shape, double const ahead){shape.disc({300 * ahead, 20, 10}, 21, ink);}),
    both("a lit ball", [&](auto &shape, double const ahead){shape.ball({300 * ahead, -30, -5}, 25, ink);}),
    // Fifteen parts in a million behind the face, beyond the CPU's depth tolerance: neither the stroke nor its fringe shows.
    both("a stroke just behind a face", [&](auto &shape, double const ahead){
      shape.polygon(std::array<graphics::view_point, 4>{{{1000 * ahead, 100, 100}, {1000 * ahead, -100, 100}, {1000 * ahead, -100, -100}, {1000 * ahead, 100, -100}}}, 4);
      shape.line({1000.015 * ahead, -50, 0}, {1000.015 * ahead, 50, 0}, ink);
    }),
  };
  auto const blank{[]{
    render::framebuffer frame;
    frame.width = width;
    frame.height = height;
    frame.pixels.assign(width * height, {});
    return frame;
  }};
  for(bool const rear : {false, true}) {
    std::array<graphics::perspective_view, 1> const shown{{{
      .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
      .focal_x{100},
      .focal_y{100},
      .centre_x{100},
      .centre_y{50},
      .rear{rear},
      .pixel_scale{6},
    }}};
    double const ahead{rear ? -1.0 : 1.0};
    for(auto const &[name, on_cpu, recorded] : samples) {
      // The CPU renderer draws over the ground and sky the GPU draws with nothing on them.
      auto cpu_output{blank()};
      graphics::colour_target target{cpu_output, palette, effects, false, air, true};
      target.haze = false;
      target.light = light;
      graphics::world_frame const frame{{width, height}, shown, maths::make_rotation({}), palette, 0, &target};
      recording empty{shown};
      require(gpu.draw(frame, empty.drawing, cpu_output), "the gpu renderer could not draw an empty view with smooth edges");
      auto const ground{cpu_output.pixels};
      graphics::indexed_framebuffer cpu;
      cpu.width = width;
      cpu.height = height;
      cpu.pixels.assign(width * height, 0);
      std::vector<float> depth(width * height, 0.0f);
      graphics::random_source random;
      graphics::depth_raster raster{cpu, depth, shown[0], random, {0, static_cast<int>(height), &target}};
      on_cpu(raster, ahead);
      recording batch{shown};
      batch.drawing.set_light(light);
      batch.next_pass();
      recorded(batch.drawing.in(shown[0]), ahead);
      auto output{blank()};
      require(gpu.draw(frame, batch.drawing, output), "the gpu renderer could not draw a shape with smooth edges");
      unsigned int fringe{0};
      unsigned int exact{0};
      unsigned int differing{0};
      for(unsigned int i{0}; i != width * height; ++i) {
        auto const &p{cpu_output.pixels[i]};
        auto const &q{output.pixels[i]};
        if(cpu.pixels[i] != ink && !same_colour(p, ground[i])) {
          ++fringe;
          exact += same_colour(p, q);
        }
        if(!same_colour(p, q)) ++differing;
        require(channel_difference(p, q) <= 1, ("the gpu drew " + std::string{name} + " with smooth edges otherwise than the cpu").c_str());
      }
      require(fringe != 0, "a fringe check drew no fringe");
      std::cout << "Smooth edges on " << name << (rear ? " in the mirror" : " ahead") << ": " << exact << " of its " << fringe
                << " fringe pixels exactly the cpu's, " << differing << " pixels differ by a level\n";
    }
  }
}

void replacement_rendering_checks(corncob::gpu::world_renderer &gpu) {
  /// Replacement models change the GPU's views of White Sands, and nothing around them
  auto const theatre{world::load_theatre("white_sands")};
  for(bool const runway_detail : {false, true}) {
    auto const original{render_with(theatre, final_approach, &gpu, graphics::renderer_kind::gpu, render::video_mode::ega, runway_detail, false)};
    auto const models{render_with(theatre, final_approach, &gpu, graphics::renderer_kind::gpu, render::video_mode::ega, runway_detail, true)};
    require(gpu.failure().empty(), "the gpu renderer failed to draw replacement models");
    unsigned int view_changes{0};
    unsigned int panel_changes{0};
    for(unsigned int y{0}; y != 700; ++y) {
      for(unsigned int x{0}; x != 1280; ++x) {
        if(!same_colour(original.output.pixels[y * 1280 + x], models.output.pixels[y * 1280 + x])) ++(in_view(x, y) ? view_changes : panel_changes);
      }
    }
    std::cout << "White Sands" << (runway_detail ? " with runway detail" : "") << ": replacement models change " << view_changes << " view pixels\n";
    require(panel_changes == 0, "replacement models changed the cockpit panel");
    require(view_changes > 100, "replacement models changed nothing in the gpu's views");
  }
}

void batch_checks(corncob::gpu::world_renderer &gpu) {
  /// Depth, paint order, stippling and stars, on shapes drawn straight from a recording
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  // The second view, the mirror's, is empty: what is drawn only there must not change the first.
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
  graphics::world_frame const frame{{width, height}, views, maths::make_rotation({}), colours, 0};
  // A square facing the eye at depth x, centred on the view, `half` model units across each way.
  auto square{[](double const x, double const half){
    return std::array{graphics::view_point{x, half, half}, graphics::view_point{x, -half, half}, graphics::view_point{x, -half, -half}, graphics::view_point{x, half, -half}};
  }};
  auto draw{[&](recording const &batch){
    render::framebuffer output;
    output.width = width;
    output.height = height;
    output.pixels.assign(width * height, {});
    require(gpu.draw(frame, batch.drawing, output), "the gpu renderer could not draw a recording");
    return output;
  }};
  auto at{[&](render::framebuffer const &output, unsigned int const x, unsigned int const y){return output.pixels[y * width + x];}};
  auto colour{[&](unsigned int const index){return render::ega_palette[index];}};

  recording batch{views};
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(1000, 100));
  batch.add(shape::polygon, 1, 1, square(1000, 100));
  require(same_colour(at(draw(batch), 100, 50), colour(1)), "later coplanar artwork did not win");

  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(500, 100));
  batch.add(shape::polygon, 1, 1, square(10'000'000, 20'000'000));
  auto const occluded{draw(batch)};
  require(same_colour(at(occluded, 100, 50), colour(4)), "a farther shape drawn later covered a nearer one");
  require(same_colour(at(occluded, 100, 5), colour(1)), "a shape 10 million units away was clipped by a far plane");

  // A door on a wall seen almost edge on, as White Sands' tower has one: the wall is an earlier object's fourth face,
  // and the door, a later object's first, lies in front of it by three parts in a million.
  auto wall_side{[](double const y, double const near, double const far, double const bottom, double const top){
    return std::array{graphics::view_point{near, y, bottom}, graphics::view_point{near, y, top}, graphics::view_point{far, y, top}, graphics::view_point{far, y, bottom}};
  }};
  batch.clear();
  batch.next_pass();
  for(unsigned int i{0}; i != 3; ++i) batch.add(shape::polygon, 4, 1, square(10'000, 1));
  batch.add(shape::polygon, 4, 1, wall_side(-1000.003, 1500, 5000, -200, 200));
  batch.add(shape::polygon, 1, 1, wall_side(-1000, 2000, 4000, -50, 50));
  require(same_colour(at(draw(batch), 137, 50), colour(1)), "a door just in front of its wall was hidden by the wall");

  // Paint order counts only what a view draws: a marking a part in twenty thousand behind its surface stays hidden, as
  // on the CPU, however much drawn for the other view or off the edge came between them.
  batch.clear();
  batch.next_pass();
  auto off_edge{square(1000, 100)};
  for(auto &corner : off_edge) corner.y += 100'000;
  batch.add(shape::polygon, 4, 1, square(1000, 100));
  for(unsigned int i{0}; i != 64; ++i) {
    batch.add(shape::polygon, 2, 2, square(1000, 100));
    batch.add(shape::polygon, 2, 1, off_edge);
  }
  batch.add(shape::polygon, 1, 1, square(1000.05, 100));
  require(same_colour(at(draw(batch), 100, 50), colour(4)), "drawing for another view or off the edge let a farther marking through");

  // Nor do points and discs that light no pixel, though they lie within a pixel or two of the view: a one-pixel point
  // a pixel and a half off the left edge, a disc of radius 2 centred 2.3 pixels off it, and a disc of radius 1.5 off
  // the top left corner, whose square reaches into the view but whose circle reaches no pixel centre.
  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(1000, 100));
  for(unsigned int i{0}; i != 64; ++i) {
    batch.add(shape::point, 2, 1, std::array{graphics::view_point{1000, 1015, 0}});
    batch.add(shape::disc, 2, 1, std::array{graphics::view_point{1000, 1023, 0}}, 40);
    batch.add(shape::disc, 2, 1, std::array{graphics::view_point{1000, 1012, 512}}, 30);
  }
  batch.add(shape::polygon, 1, 1, square(1000.05, 100));
  auto const unlit{draw(batch)};
  require(same_colour(at(unlit, 100, 50), colour(4)), "points or discs that lit no pixel let a farther marking through");
  require(!same_colour(at(unlit, 0, 50), colour(2)) && !same_colour(at(unlit, 0, 0), colour(2)), "a point or disc off the edge lit a pixel");
  // Nor do polygons that light no pixel, by the CPU renderer's fill: a face seen exactly edge on, and a triangle a fifth
  // of a pixel across that misses the centre of the pixel it lies in.
  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(1000, 100));
  for(unsigned int i{0}; i != 64; ++i) {
    batch.add(shape::polygon, 2, 1, std::array{graphics::view_point{900, 0, 0}, graphics::view_point{900, 10, 0}, graphics::view_point{900, 20, 0}});
    batch.add(shape::polygon, 2, 1, std::array{graphics::view_point{900, -0.9, -0.9}, graphics::view_point{900, -2.7, -0.9}, graphics::view_point{900, -0.9, -2.7}});
  }
  batch.add(shape::polygon, 1, 1, square(1000.05, 100));
  require(same_colour(at(draw(batch), 100, 50), colour(4)), "polygons that lit no pixel let a farther marking through");
  // A triangle as small that covers its pixel's centre still lights it.
  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 2, 1, std::array{graphics::view_point{900, -1.8, -1.8}, graphics::view_point{900, -9, -1.8}, graphics::view_point{900, -1.8, -9}});
  require(same_colour(at(draw(batch), 100, 50), colour(2)), "a small triangle over a pixel's centre lost its pixel");
  // A disc of radius 1.5 centred 0.9 pixels off the left edge still lights the pixel beside it.
  batch.clear();
  batch.next_pass();
  batch.add(shape::disc, 1, 1, std::array{graphics::view_point{1000, 1009, -5}}, 30);
  require(same_colour(at(draw(batch), 0, 50), colour(1)), "a disc reaching just into the view lost its pixel");

  // Paint order starts again with each pass, whose depth starts cleared: however many ground dots came first, a marking
  // half a part in a million behind its wall still shows.
  batch.clear();
  for(unsigned int i{0}; i != 4096; ++i) {
    batch.add(shape::point, 0, 1, std::array{graphics::view_point{5000, (static_cast<double>(i % 64) - 32) * 150, -(static_cast<double>(i / 64) - 32) * 70}});
  }
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(1000, 100));
  batch.add(shape::polygon, 1, 1, square(1000.0005, 100));
  require(same_colour(at(draw(batch), 100, 50), colour(1)), "the ground's dots used up the objects' paint order");

  // A face that animation has bent is filled triangle by triangle, as the CPU fills it: a quad with one corner pushed
  // back lies behind a backdrop at (135, 80) that a single plane through all four corners would put it in front of.
  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, std::array{
    graphics::view_point{100, 40, 40}, graphics::view_point{100, -40, 40}, graphics::view_point{200, -80, -80}, graphics::view_point{100, 40, -40},
  });
  batch.add(shape::polygon, 1, 1, square(170, 200));
  require(same_colour(at(draw(batch), 135, 80), colour(1)), "a bent face was given one plane");

  // A disc smaller than a pixel takes the pixel the CPU renderer truncates its centre to, even a quarter pixel off the
  // view's left edge.
  batch.clear();
  batch.next_pass();
  batch.add(shape::disc, 1, 1, std::array{graphics::view_point{1000, 1002.5, -5}}, 0.1);
  require(same_colour(at(draw(batch), 0, 50), colour(1)), "a small disc just off the edge lost its pixel");
  // But one 0.6 pixels off the edge, whose radius doesn't reach the view, is left out, as the CPU renderer leaves it out,
  // though its centre truncates to the same pixel.
  batch.clear();
  batch.next_pass();
  batch.add(shape::disc, 1, 1, std::array{graphics::view_point{1000, 1006, 0}}, 0.1);
  require(!same_colour(at(draw(batch), 0, 50), colour(1)), "a small disc whose radius stops short of the view lit a pixel");

  // A stroke drawn along a face after it shows, as the CPU renderer's tolerance lets it.
  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(1000, 100));
  batch.add(shape::line, 1, 1, std::array{graphics::view_point{1000, 500, -5}, graphics::view_point{1000, -500, -5}});
  require(same_colour(at(draw(batch), 100, 50), colour(1)), "a stroke along a face was hidden by the face");

  // A concave outline whose first corner is off the view's left edge fills the fan from its clipped outline's first
  // corner, as the CPU renderer fills it: a C opening right, which that fan overfills into its mouth at (100, 52).
  auto on_screen{[](double const x, double const y){return graphics::view_point{100, 100 - x, 50 - y};}};
  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, std::array{
    on_screen(-40, 10), on_screen(150, 10), on_screen(150, 30), on_screen(40, 30),
    on_screen(40, 70), on_screen(150, 70), on_screen(150, 90), on_screen(-40, 90),
  });
  require(same_colour(at(draw(batch), 100, 52), colour(4)), "a concave outline was not clipped before its fan was filled");

  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(500, 100));
  batch.add(shape::polygon, 1, 1, square(1000, 100), 1.0, 500.0);
  require(same_colour(at(draw(batch), 100, 50), colour(1)), "billboard artwork did not take its anchor's depth");

  batch.clear();
  batch.next_pass();
  batch.add(shape::polygon, 16 + 4, 1, square(1000, 1000));
  auto const stippled{draw(batch)};
  unsigned int covered{0};
  for(auto const &pixel : stippled.pixels) covered += same_colour(pixel, colour(4));
  require(covered > width * height / 3 && covered < width * height * 2 / 3, "a stippled colour did not cover about half its pixels");

  batch.clear();
  batch.add(shape::star, 15, 1, std::array{graphics::view_point{20, 10, 0}});
  batch.add(shape::star, 15, 1, std::array{graphics::view_point{100, 50, 0}});
  batch.next_pass();
  batch.add(shape::polygon, 4, 1, square(1000, 10));
  auto const stars{draw(batch)};
  require(same_colour(at(stars, 20, 10), colour(15)) && same_colour(at(stars, 21, 10), colour(11)), "a star was not drawn on its pixel");
  require(same_colour(at(stars, 100, 50), colour(4)), "a star showed through a shape");

  batch.clear();
  batch.next_pass();
  batch.add(shape::line, 4, 1, std::array{graphics::view_point{100, 50, -10}, graphics::view_point{100, -50, -10}});
  batch.add(shape::disc, 1, 1, std::array{graphics::view_point{100, 0, 30}}, 20.0);
  auto const shapes{draw(batch)};
  unsigned int line{0};
  unsigned int disc{0};
  for(auto const &pixel : shapes.pixels) {
    line += same_colour(pixel, colour(4));
    disc += same_colour(pixel, colour(1));
  }
  // At depth 100 the stroke is 100 pixels long and clamped to a pixel thick; the disc is 20 pixels across.
  require(line >= 100 && line <= 104, "a stroke was not drawn a pixel thick along its length");
  require(disc > 280 && disc < 350, "a disc did not cover its area");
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

void stroke_checks(corncob::gpu::world_renderer &gpu) {
  /// Strokes light exactly the pixels the CPU renderer's strokes light, thin or wide, tapering with depth, steep, with
  /// a thin stretch, or with no length at all, at the pixel scale of a 4K screen
  unsigned int constexpr width{200};
  unsigned int constexpr height{100};
  graphics::perspective_view const view{
    .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
    .focal_x{100},
    .focal_y{100},
    .centre_x{100},
    .centre_y{50},
    .rear{false},
    .pixel_scale{6},
  };
  graphics::shown_colours const colours{render::ega_palette};
  graphics::colour_index constexpr ink{4};
  // Draws shapes with each renderer, in a fresh frame of the view's size, and requires the same pixels, or, `within` the CPU's, that the
  // GPU light none the CPU leaves.
  auto const same_pixels_in{[&](graphics::perspective_view const &in, auto const &on_cpu, auto const &recorded, std::string const &what,
                                bool const within = false){
    std::array<graphics::perspective_view, 1> const shown{in};
    auto const across{static_cast<unsigned int>(in.bounds.right)};
    auto const down{static_cast<unsigned int>(in.bounds.bottom)};
    graphics::world_frame const drawn{{across, down}, shown, maths::make_rotation({}), colours, 0};
    graphics::indexed_framebuffer cpu;
    cpu.width = across;
    cpu.height = down;
    cpu.pixels.assign(across * down, 0);
    std::vector<float> depth(across * down, 0.0f);
    graphics::random_source random;
    graphics::depth_raster raster{cpu, depth, in, random};
    on_cpu(raster);
    recording batch{shown};
    batch.next_pass();
    recorded(batch.drawing.in(shown[0]));
    render::framebuffer output;
    output.width = across;
    output.height = down;
    output.pixels.assign(across * down, {});
    require(gpu.draw(drawn, batch.drawing, output), ("the gpu renderer could not draw " + what).c_str());
    unsigned int lit{0};
    for(unsigned int i{0}; i != across * down; ++i) {
      bool const on{cpu.pixels[i] == ink};
      if(on) ++lit;
      bool const on_gpu{same_colour(output.pixels[i], render::ega_palette[ink])};
      require(within ? on || !on_gpu : on == on_gpu, (what + " lit other pixels than the CPU renderer's").c_str());
    }
    require(lit != 0, (what + " check drew nothing").c_str());
  }};
  auto const same_pixels{[&](auto const &on_cpu, auto const &recorded, std::string const &what, bool const within = false){
    same_pixels_in(view, on_cpu, recorded, what, within);
  }};
  // Thin strokes include walks landing exactly on whole pixels: one in round numbers, and one clipped at the top and
  // bottom of the view, whose every point falls on a pixel's edge.
  std::array<std::array<graphics::view_point, 2>, 9> const strokes{{
    {{{500, 30, 5}, {500, -30, 5}}},
    {{{500, 30, 20}, {500, -25, -15}}},
    {{{400, 20, -10}, {3000, -600, -300}}},
    {{{6100, 1003.7, 517.3}, {6100, -2011.9, -893.1}}},
    {{{6000, 1000, 500}, {6000, -2000, -900}}},
    {{{16299.9, 65546.6, 83259.2}, {10009.8, -24831.2, -37688.2}}},
    {{{2000, 300, 100}, {5000, -800, -100}}},
    {{{500, -4, -5.4}, {500, -4, -5.4}}},
    {{{500, 3, 40}, {500, -2, -40}}},
  }};
  for(auto const &[a, b] : strokes) {
    same_pixels([&](graphics::depth_raster &raster){raster.line({a.x, a.y, a.z}, {b.x, b.y, b.z}, ink);},
                [&](graphics::view_drawing::recorder recorder){recorder.line({a.x, a.y, a.z}, {b.x, b.y, b.z}, ink);}, "a stroke");
  }
  // Balls, which GEN-52's heads were and nothing draws now, without sun lighting light a disc's pixels: under half a pixel across, wide, and
  // just off the view's left edge.
  std::array<std::array<double, 4>, 4> const balls{{
    {500, 3.3, -2.1, 0.8},
    {500, 1.7, 4.6, 40},
    {300, 155, 10, 30},
    {800, 801.6, 6.5, 12.5},
  }};
  for(auto const &[x, y, z, diameter] : balls) {
    same_pixels([&](graphics::depth_raster &raster){raster.ball({x, y, z}, diameter, ink);},
                [&](graphics::view_drawing::recorder recorder){recorder.ball({x, y, z}, diameter, ink);}, "a ball");
  }
  // The White Sands tower's outline along the corner of two walls, one facing the eye and one seen at a slant, from
  // frame 515 of the landing at 1920x1080, in that frame's view: the whole of it, since a thin stroke's walk starts
  // where the view's edge clips it, and that decides which of its points each pixel takes. The stroke's depth
  // is its line's, the slanting wall's under it is taken at each pixel's centre, and the CPU renderer's depth
  // tolerance lets the stroke win.
  graphics::perspective_view const landing{
    .bounds{0, 0, 1920, 630},
    .focal_x{1104.3536709321695},
    .focal_y{1104.3536709321695},
    .centre_x{960},
    .centre_y{315},
    .rear{false},
    .pixel_scale{3},
  };
  graphics::view_point const low{56546.993209838867, -10999.0234375, -5698.3462219238281};
  graphics::view_point const high{57194.942428588867, -10999.0234375, 10287.005340576172};
  std::array<graphics::view_point, 4> const slanting{{
    {56546.993209838867, -10999.0234375, -5698.3462219238281}, {57194.942428588867, -10999.0234375, 10287.005340576172},
    {59193.233444213867, -10999.0234375, 10206.133758544922}, {58545.284225463867, -10999.0234375, -5779.2178039550781},
  }};
  std::array<graphics::view_point, 4> const facing{{
    {56546.993209838867, -10999.0234375, -5698.3462219238281}, {57194.942428588867, -10999.0234375, 10287.005340576172},
    {57194.942428588867, -12998.779296875, 10287.005340576172}, {56546.993209838867, -12998.779296875, -5698.3462219238281},
  }};
  graphics::colour_index constexpr wall{7};
  same_pixels_in(landing, [&](graphics::depth_raster &raster){
                   raster.polygon(slanting, wall);
                   raster.polygon(facing, wall);
                   raster.line({low.x, low.y, low.z}, {high.x, high.y, high.z}, ink);
                 },
                 [&](graphics::view_drawing::recorder recorder){
                   recorder.polygon(slanting, wall);
                   recorder.polygon(facing, wall);
                   recorder.line({low.x, low.y, low.z}, {high.x, high.y, high.z}, ink);
                 }, "the tower's outline");
  // What is drawn after a stroke wins over it as over anything else, though the stroke stands above what was drawn
  // before it: a face in its plane over a thin and over a wide stroke, and a second stroke a part in twenty million
  // farther than the first, along part of it, both drawn first in their pass. Wherever the later artwork lies, the
  // stroke must not show.
  graphics::colour_index constexpr later{7};
  for(double const distance : {10000.0, 1000.0}) {
    double const reach{distance * 0.4};
    std::array<graphics::view_point, 4> const cover{{
      {distance, -0.2 * distance, -0.3 * distance}, {distance, 0.2 * distance, -0.3 * distance},
      {distance, 0.2 * distance, 0.3 * distance}, {distance, -0.2 * distance, 0.3 * distance},
    }};
    same_pixels([&](graphics::depth_raster &raster){
                  raster.line({distance, 0, -reach}, {distance, 0, reach}, ink);
                  raster.polygon(cover, later);
                },
                [&](graphics::view_drawing::recorder recorder){
                  recorder.line({distance, 0, -reach}, {distance, 0, reach}, ink);
                  recorder.polygon(cover, later);
                }, distance > 5000 ? "a thin stroke under a later face" : "a wide stroke under a later face");
  }
  double constexpr farther{10000.005};
  same_pixels([&](graphics::depth_raster &raster){
                raster.line({10000, 0, -3456.7}, {10000, 0, 2876.3}, ink);
                raster.line({farther, 0, -1456.7 * farther / 10000}, {farther, 0, 2876.3 * farther / 10000}, later);
              },
              [&](graphics::view_drawing::recorder recorder){
                recorder.line({10000, 0, -3456.7}, {10000, 0, 2876.3}, ink);
                recorder.line({farther, 0, -1456.7 * farther / 10000}, {farther, 0, 2876.3 * farther / 10000}, later);
              }, "a stroke under a later stroke");
  // A face whose fan has a triangle of no area by the CPU renderer's measure, though not in single precision: the CPU
  // draws only its other triangle. Its long edge runs through a pixel centre, which the CPU's inclusive span takes and
  // OpenGL's edge rule may not, so the GPU must light only pixels within the CPU's.
  std::array<graphics::view_point, 4> const face{{
    {100, 55.52756, 15.47370}, {100, -26.27136, -16.54194}, {100, -20.78852, 15.51570}, {100, 17.36952, 15.49470},
  }};
  same_pixels([&](graphics::depth_raster &raster){raster.polygon(face, ink);},
              [&](graphics::view_drawing::recorder recorder){recorder.polygon(face, ink);}, "a face", true);
}

void simulation_checks(corncob::gpu::world_renderer &gpu) {
  /// Drawing every step with the GPU, with or without replacement models, leaves a White Sands approach and landing exactly
  /// as the CPU renderer does
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  auto theatre{[]{
    auto result{world::load_theatre("white_sands")};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "White Sands has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session cpu{geometry, theatre()};
  game::session drawn{geometry, theatre()};
  game::session replaced{geometry, theatre()};
  graphics::scene_settings settings;
  settings.resolution = {640, 350};
  graphics::scene_renderer cpu_renderer{geometry, cockpit};
  cpu_renderer.configure(settings);
  settings.renderer = graphics::renderer_kind::gpu;
  settings.replacement_models = false;
  graphics::scene_renderer gpu_renderer{geometry, cockpit};
  gpu_renderer.configure(settings);
  gpu_renderer.attach(&gpu);
  settings.replacement_models = true;
  graphics::scene_renderer replacement_renderer{geometry, cockpit};
  replacement_renderer.configure(settings);
  replacement_renderer.attach(&gpu);
  cpu_renderer.initialise(cpu.camera().position, cpu.random_stream());
  gpu_renderer.initialise(drawn.camera().position, drawn.random_stream());
  replacement_renderer.initialise(replaced.camera().position, replaced.random_stream());
  render::framebuffer cpu_frame;
  render::framebuffer gpu_frame;
  render::framebuffer replacement_frame;
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    renderer.render(session.world(), session.render_camera(), session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame,
                    session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr);
  }};
  auto draw_cpu{[&]{draw(cpu, cpu_renderer, cpu_frame);}};
  auto draw_gpu{[&]{draw(drawn, gpu_renderer, gpu_frame);}};
  auto draw_replacements{[&]{draw(replaced, replacement_renderer, replacement_frame);}};
  unsigned int frames{0};
  unsigned int changed{0};
  unsigned int remodelled{0};
  auto step{[&](game::input_state const &input){
    cpu.advance(input, std::function_ref<void()>{draw_cpu});
    drawn.advance(input, std::function_ref<void()>{draw_gpu});
    replaced.advance(input, std::function_ref<void()>{draw_replacements});
    require(same_simulation(cpu, drawn), "the gpu renderer changed the simulation");
    require(same_simulation(cpu, replaced), "replacement models changed the simulation");
    ++frames;
    changed += static_cast<unsigned int>(std::ranges::count_if(std::views::iota(size_t{0}, cpu_frame.pixels.size()), [&](size_t const i){
      return !same_colour(cpu_frame.pixels[i], gpu_frame.pixels[i]);
    }));
    remodelled += std::ranges::equal(gpu_frame.pixels, replacement_frame.pixels, same_colour) ? 0u : 1u;
  }};
  for(unsigned int ready{0}; ready != 8 && cpu.player() == game::player_mode::on_foot; ++ready) step({});
  require(cpu.player() == game::player_mode::in_aircraft, "the gpu fixture pilot could not board");
  world::mission_start const approach{
    .title{"White Sands approach"},
    .position{maths::world_position{-500'000, -8'000, 20'000}},
    .heading{32'768},
  };
  cpu.relocate(approach);
  drawn.relocate(approach);
  replaced.relocate(approach);
  for(unsigned int n{0}; n != 6; ++n) {
    cpu.press(game::action::throttle_down);
    drawn.press(game::action::throttle_down);
    replaced.press(game::action::throttle_down);
  }
  unsigned int grounded{0};
  for(unsigned int n{0}; n != 900 && !cpu.finished(); ++n) {
    int16_t const pitch{std::bit_cast<int16_t>(cpu.craft().attitude.pitch)};
    step({
      .stick{
        .pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))},
        .brakes{cpu.craft().on_ground},
      },
    });
    if(cpu.craft().on_ground) ++grounded;
  }
  require(gpu.failure().empty(), "the gpu renderer failed during the approach");
  std::cout << "White Sands approach: " << frames << " frames, " << grounded << " steps on the ground, "
            << changed / static_cast<double>(frames) << " pixels a frame differ from the cpu's; replacement models changed " << remodelled << " frames\n";
  require(grounded != 0, "the gpu fixture never reached the ground");
  require(remodelled != 0, "replacement models drew nothing on the approach");
  require(changed < frames * 640 * 350 / 500, "the gpu renderer's frames differ from the cpu's in more than 0.2% of pixels");
}

bool same_frame(render::framebuffer const &a, render::framebuffer const &b) {
  return a.width == b.width && a.height == b.height && std::ranges::equal(a.pixels, b.pixels, [](render::rgba_pixel const &p, render::rgba_pixel const &q){
    return p.red == q.red && p.green == q.green && p.blue == q.blue && p.alpha == q.alpha;
  });
}

void deferred_checks(corncob::gpu::world_renderer &gpu, corncob::gpu::world_renderer &other) {
  /// Drawing each frame without waiting for the GPU, and finishing it a frame late, gives each frame exactly as drawing
  /// it at once does, with every look on or off, by day and by night, across a change of size, and leaves the simulation
  /// as it was; so it does with frames drawn at once on the same GPU renderer in between, which it keeps the views from
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_settings every_look;
  every_look.renderer = graphics::renderer_kind::gpu;
  every_look.runway_detail = every_look.haze = every_look.sun_lighting = every_look.smooth_edges = every_look.glow = true;
  every_look.living_people = every_look.aircraft_shadows = every_look.building_shadows = every_look.sharp_instruments = true;
  every_look.clouds = every_look.time_of_day_skies = every_look.replacement_models = every_look.prop_vapour = every_look.dust_smoke = true;
  // Shadows and clouds in the palette's colours, whose shadows read back the indexed frame and how much the clouds veil.
  graphics::scene_settings indexed_shadows;
  indexed_shadows.renderer = graphics::renderer_kind::gpu;
  indexed_shadows.aircraft_shadows = indexed_shadows.building_shadows = indexed_shadows.clouds = true;
  graphics::scene_settings no_look;
  no_look.renderer = graphics::renderer_kind::gpu;
  no_look.replacement_models = false;
  struct configuration {
    char const *name;
    char const *theatre;
    graphics::scene_settings settings;
    bool chase{false};                                                         // From behind, where the propeller disc and vapour show.
    bool shared{false};                                                        // Drawing at once on the same GPU renderer.
  };
  for(auto const &[name, theatre_name, chosen, chase, shared] : {configuration{"every look", "white_sands", every_look},
                                                                 configuration{"every look at midnight", "other_worlds/midnight", every_look},
                                                                 configuration{"every look from the chase view", "white_sands", every_look, true},
                                                                 configuration{"shadows and clouds in the original colours", "white_sands", indexed_shadows},
                                                                 configuration{"no look", "white_sands", no_look},
                                                                 configuration{"every look, with frames drawn at once on the same GPU between", "white_sands", every_look, false, true}}) {
    auto theatre{[&]{
      auto result{world::load_theatre(theatre_name)};
      auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
      require(plane != result.objects.end(), "the deferred fixture has no parked aircraft");
      result.start = maths::world_position{plane->position};
      result.start.y += 3000;
      return result;
    }};
    game::session at_once{geometry, theatre()};
    game::session deferred{geometry, theatre()};
    auto settings{chosen};
    settings.resolution = {640, 350};
    graphics::scene_renderer at_once_renderer{geometry, cockpit};
    graphics::scene_renderer deferred_renderer{geometry, cockpit};
    for(auto *const renderer : {&at_once_renderer, &deferred_renderer}) renderer->configure(settings);
    at_once_renderer.attach(shared ? &gpu : &other);
    deferred_renderer.attach(&gpu);
    at_once_renderer.initialise(at_once.camera().position, at_once.random_stream());
    deferred_renderer.initialise(deferred.camera().position, deferred.random_stream());
    render::framebuffer at_once_frame;
    render::framebuffer previous;
    render::framebuffer deferred_frame;
    auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame, bool const late){
      graphics::instrument_telemetry const telemetry{
        .aircraft{session.craft()},
        .controls{},
      };
      auto const *const panel{session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr};
      // A fade that changes every frame, which each frame must be finished with its own of.
      auto eye{session.render_camera()};
      eye.palette_brightness = static_cast<uint8_t>(255 - session.frame_number() % 64);
      if(late) {
        renderer.render_deferred(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel);
      } else {
        renderer.render(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel);
      }
    }};
    // Each frame drawn late is the one drawn at once at the draw before.
    unsigned int frames{0};
    auto draw_at_once{[&]{
      previous = at_once_frame;
      draw(at_once, at_once_renderer, at_once_frame, false);
    }};
    auto draw_deferred{[&]{
      draw(deferred, deferred_renderer, deferred_frame, true);
      // The first frame drawn late leaves the output as it was.
      require(same_frame(deferred_frame, frames == 0 ? render::framebuffer{} : previous), "a frame drawn late differs from the same frame drawn at once");
      ++frames;
    }};
    auto step{[&](game::input_state const &input){
      at_once.advance(input, std::function_ref<void()>{draw_at_once});
      deferred.advance(input, std::function_ref<void()>{draw_deferred});
      require(same_simulation(at_once, deferred), "drawing a frame late changed the simulation");
    }};
    for(unsigned int ready{0}; ready != 8 && at_once.player() == game::player_mode::on_foot; ++ready) step({});
    require(at_once.player() == game::player_mode::in_aircraft, "the deferred fixture pilot could not board");
    world::mission_start const approach{
      .title{"Approach"},
      .position{maths::world_position{-500'000, -8'000, 20'000}},
      .heading{32'768},
    };
    at_once.relocate(approach);
    deferred.relocate(approach);
    for(unsigned int n{0}; n != 6; ++n) {
      at_once.press(game::action::throttle_down);
      deferred.press(game::action::throttle_down);
    }
    if(chase) {
      at_once.press(game::action::third_person);
      deferred.press(game::action::third_person);
    }
    for(unsigned int n{0}; n != 90 && !at_once.finished(); ++n) {
      // A frame left drawing at one size is finished at its own, while the next is drawn at another.
      if(n == 45) {
        settings.resolution = {800, 450};
        at_once_renderer.configure(settings);
        deferred_renderer.configure(settings);
      }
      int16_t const pitch{std::bit_cast<int16_t>(at_once.craft().attitude.pitch)};
      step({.stick{.pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))}}});
    }
    // Drawing at once forgets the frame left drawing.
    draw_at_once();
    draw(deferred, deferred_renderer, deferred_frame, false);
    require(same_frame(deferred_frame, at_once_frame), "a frame drawn at once after frames drawn late differs");
    require(gpu.failure().empty(), "the gpu renderer failed while drawing frames late");
    std::cout << "Frames drawn late with " << name << ": " << frames << " frames, each exactly as drawn at once\n";
  }
}

// Begins each frame on another backend, and fails to finish one of them, as a graphics card that loses a frame would.
class losing_backend final : public graphics::world_backend {
private:
  graphics::world_backend &inner;
  std::uint64_t const lost;
  std::vector<std::pair<std::uint64_t, std::uint64_t>> begun;                  // This backend's tickets, and the inner one's.

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override {
    if(!inner.draw(frame, drawing, output)) throw std::runtime_error{inner.failure()};
  }
  void submit(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output, std::uint64_t const ticket) override {
    auto const inner_ticket{inner.begin(frame, drawing, output)};
    if(!inner_ticket) throw std::runtime_error{inner.failure()};
    begun.emplace_back(ticket, *inner_ticket);
  }
  void collect(std::uint64_t const ticket) override {
    if(ticket == lost) throw std::runtime_error{"the test backend lost a frame"};
    auto const found{std::ranges::find(begun, ticket, &std::pair<std::uint64_t, std::uint64_t>::first)};
    if(found == begun.end() || !inner.finish(found->second)) throw std::runtime_error{"the test backend could not finish a frame"};
  }

public:
  losing_backend(graphics::world_backend &inner, std::uint64_t const lost) : inner{inner}, lost{lost} {}
};

void lost_frame_checks(corncob::gpu::world_renderer &gpu, corncob::gpu::world_renderer &other) {
  /// When a frame drawn late fails to come back, the next is drawn at once on the CPU, from the same state as when drawing
  /// gives up on the GPU before it, even if the ground's dots were to be chosen afresh for it; and so are the rest
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  // In the original colours, whose stippled colours take from the drawing's random stream.
  graphics::scene_settings settings;
  settings.renderer = graphics::renderer_kind::gpu;
  settings.aircraft_shadows = settings.building_shadows = true;
  settings.resolution = {640, 350};
  auto theatre{[&]{
    // By night, where the stars show where the ground's dots were chosen from the stream.
    auto result{world::load_theatre("other_worlds/midnight")};
    auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
    require(plane != result.objects.end(), "the lost frame fixture has no parked aircraft");
    result.start = maths::world_position{plane->position};
    result.start.y += 3000;
    return result;
  }};
  game::session late{geometry, theatre()};
  game::session reference{geometry, theatre()};
  std::uint64_t constexpr lost{20};
  losing_backend losing{gpu, lost};
  graphics::scene_renderer late_renderer{geometry, cockpit};
  graphics::scene_renderer reference_renderer{geometry, cockpit};
  late_renderer.configure(settings);
  reference_renderer.configure(settings);
  late_renderer.attach(&losing);
  reference_renderer.attach(&other);
  late_renderer.initialise(late.camera().position, late.random_stream());
  reference_renderer.initialise(reference.camera().position, reference.random_stream());
  render::framebuffer late_frame;
  render::framebuffer reference_frame;
  std::vector<render::framebuffer> reference_frames;                           // Those from the one after the lost one.
  unsigned int draws{0};
  unsigned int reference_draws{0};
  auto draw{[](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame, bool const late_draw){
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    auto const *const panel{session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr};
    auto const eye{session.render_camera()};
    if(late_draw) {
      renderer.render_deferred(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel);
    } else {
      renderer.render(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel);
    }
  }};
  unsigned int compared{0};
  auto draw_late{[&]{
    ++draws;
    // The frame that finishes the lost one is drawn with the ground's dots chosen afresh.
    if(draws == lost + 1) {
      settings.ground_points = 1280;
      late_renderer.configure(settings);
    }
    // And a few frames later, chosen afresh again, from where each renderer's stream has come to.
    if(draws == lost + 6) {
      settings.ground_points = 960;
      late_renderer.configure(settings);
    }
    draw(late, late_renderer, late_frame, true);
    if(draws > lost) {
      require(draws - lost - 1 < reference_frames.size() && same_frame(late_frame, reference_frames[draws - lost - 1]),
              "a frame drawn on the CPU after a frame was lost differs");
      ++compared;
    }
  }};
  auto draw_reference{[&]{
    // The reference gives up on the GPU at the same frame.
    if(++reference_draws == lost + 1) {
      reference_renderer.attach(nullptr);
      auto changed{settings};
      changed.ground_points = 1280;
      reference_renderer.configure(changed);
    }
    if(reference_draws == lost + 6) {
      auto changed{settings};
      changed.ground_points = 960;
      reference_renderer.configure(changed);
    }
    draw(reference, reference_renderer, reference_frame, false);
    if(reference_draws > lost) reference_frames.push_back(reference_frame);
  }};
  for(unsigned int ready{0}; ready != 8 && late.player() == game::player_mode::on_foot; ++ready) {
    reference.advance({}, std::function_ref<void()>{draw_reference});
    late.advance({}, std::function_ref<void()>{draw_late});
  }
  require(late.player() == game::player_mode::in_aircraft, "the lost frame fixture pilot could not board");
  world::mission_start const approach{
    .title{"Approach"},
    .position{maths::world_position{-500'000, -8'000, 20'000}},
    .heading{32'768},
  };
  late.relocate(approach);
  reference.relocate(approach);
  // The needles move as the aircraft slows.
  for(unsigned int n{0}; n != 6; ++n) {
    late.press(game::action::throttle_down);
    reference.press(game::action::throttle_down);
  }
  for(unsigned int n{0}; n != 40; ++n) {
    reference.advance({}, std::function_ref<void()>{draw_reference});
    late.advance({}, std::function_ref<void()>{draw_late});
    require(same_simulation(late, reference), "losing a frame changed the simulation");
  }
  require(compared >= 10, "too few frames were drawn after the lost one");
  require(!losing.failure().empty() && gpu.failure().empty(), "the lost frame failed the wrong backend");
  std::cout << "A frame lost while drawing late: the next " << compared << " frames, each as the CPU draws them at once\n";
}

// Forwards to another backend, but fails to finish one frame on the card, as a graphics card that loses a frame would.
class failing_finish final : public graphics::world_backend {
private:
  graphics::world_backend &inner;
  unsigned int const lost;
  unsigned int completed{0};

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) override {
    if(!inner.draw(frame, drawing, output)) throw std::runtime_error{inner.failure()};
  }
  bool finishes() const noexcept override {return inner.finishes_frames();}
  void keep(graphics::world_frame const &frame, graphics::view_drawing const &drawing) override {
    if(!inner.draw_kept(frame, drawing)) throw std::runtime_error{inner.failure()};
  }
  void complete(graphics::frame_finish const &finish) override {
    if(completed++ == lost) throw std::runtime_error{"the test backend lost a frame"};
    if(!inner.finish_kept(finish)) throw std::runtime_error{inner.failure()};
  }
  void hand_back(render::framebuffer &output) override {
    if(!inner.read_finished(output)) throw std::runtime_error{inner.failure()};
  }

public:
  failing_finish(graphics::world_backend &inner, unsigned int const lost) : inner{inner}, lost{lost} {}
};

void direct_checks(corncob::gpu::world_renderer &gpu, corncob::gpu::world_renderer &other) {
  /// Finishing each frame on the GPU, shadows, glow, cockpit and all, gives exactly the frame finishing it on the
  /// processor does, read back whole, with every look on or off, by day and by night, in the original colours with
  /// their shadows under clouds, through fades and the palette's cycling, across changes of size; and leaves the
  /// simulation as it was; so does the third-person view's HUD, which the card blends over its views. Previews drawn
  /// through render in between come out the same too. When the card fails to
  /// finish one, that frame and the rest are drawn on the processor from where it began, as if the GPU had given up
  /// before it.
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  require(gpu.finishes_frames(), "the GPU renderer cannot finish frames on the card here");
  graphics::scene_settings every_look;
  every_look.renderer = graphics::renderer_kind::gpu;
  every_look.runway_detail = every_look.haze = every_look.sun_lighting = every_look.smooth_edges = every_look.glow = true;
  every_look.living_people = every_look.aircraft_shadows = every_look.building_shadows = every_look.sharp_instruments = true;
  every_look.clouds = every_look.time_of_day_skies = every_look.replacement_models = every_look.prop_vapour = every_look.dust_smoke = true;
  every_look.ground_texture = true;
  auto glow_alone{every_look};
  glow_alone.smooth_edges = glow_alone.sun_lighting = glow_alone.haze = false;
  // The ground texture varies the palette's colours too, and shadows shade each pixel as it varies them.
  graphics::scene_settings indexed_shadows;
  indexed_shadows.renderer = graphics::renderer_kind::gpu;
  indexed_shadows.aircraft_shadows = indexed_shadows.building_shadows = indexed_shadows.clouds = indexed_shadows.ground_texture = true;
  graphics::scene_settings no_look;
  no_look.renderer = graphics::renderer_kind::gpu;
  no_look.replacement_models = false;
  // The third-person view's HUD, whose pixels the card blends over its views as the processor does.
  auto with_hud{every_look};
  with_hud.chase_hud = true;
  auto hud_alone{no_look};
  hud_alone.chase_hud = true;
  struct configuration {
    char const *name;
    char const *theatre;
    graphics::scene_settings settings;
    bool chase{false};
    bool cycling{false};                                                       // The palette's cycling, as the mindbender's, rather than a fade.
  };
  for(auto const &[name, theatre_name, chosen, chase, cycling] : {configuration{"every look", "white_sands", every_look},
                                                                  configuration{"every look at midnight", "other_worlds/midnight", every_look},
                                                                  configuration{"glow alone at dusk", "dusk", glow_alone},
                                                                  configuration{"every look from the chase view", "white_sands", every_look, true},
                                                                  configuration{"every look from the chase view with its HUD", "white_sands", with_hud, true},
                                                                  configuration{"the chase view's HUD in the original colours", "white_sands", hud_alone, true},
                                                                  configuration{"shadows, clouds and the ground texture in the original colours", "white_sands", indexed_shadows},
                                                                  configuration{"shadows, clouds and the ground texture in cycling colours", "white_sands", indexed_shadows, false, true},
                                                                  configuration{"no look", "white_sands", no_look}}) {
    auto theatre{[&]{
      auto result{world::load_theatre(theatre_name)};
      auto const plane{std::ranges::find_if(result.objects, [](auto const &object){return object.type == world::object_type::aircraft && object.position.z < 1000;})};
      require(plane != result.objects.end(), "the direct fixture has no parked aircraft");
      result.start = maths::world_position{plane->position};
      result.start.y += 3000;
      return result;
    }};
    game::session processor{geometry, theatre()};
    game::session card{geometry, theatre()};
    auto settings{chosen};
    settings.resolution = {640, 350};
    graphics::scene_renderer processor_renderer{geometry, cockpit};
    graphics::scene_renderer card_renderer{geometry, cockpit};
    for(auto *const renderer : {&processor_renderer, &card_renderer}) renderer->configure(settings);
    processor_renderer.attach(&other);
    card_renderer.attach(&gpu);
    card_renderer.finish_on_gpu(true);
    processor_renderer.initialise(processor.camera().position, processor.random_stream());
    card_renderer.initialise(card.camera().position, card.random_stream());
    render::framebuffer processor_frame;
    render::framebuffer card_frame;
    unsigned int frames{0};
    unsigned int finished{0};
    auto draw{[&](game::session &session, graphics::scene_renderer &renderer, render::framebuffer &frame, bool const on_card){
      graphics::instrument_telemetry const telemetry{
        .aircraft{session.craft()},
        .controls{},
      };
      auto const *const panel{session.player() == game::player_mode::in_aircraft ? &telemetry : nullptr};
      auto eye{session.render_camera()};
      if(cycling) {
        eye.palette_phase = {static_cast<uint16_t>(session.frame_number() * 700), static_cast<uint16_t>(session.frame_number() * 1300), static_cast<uint16_t>(session.frame_number() * 2100)};
      } else {
        eye.palette_brightness = static_cast<uint8_t>(255 - session.frame_number() % 64);
      }
      if(!on_card) {
        renderer.render(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel);
      } else if(session.frame_number() % 7 == 3) {
        // A preview, as a paused frame is drawn, finished on the card and read back by render.
        renderer.render(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel);
      } else {
        require(renderer.render_kept(session.world(), eye, session.frame_number(), static_cast<uint16_t>(session.timer()), session.random_stream(), frame, panel),
                "a frame the GPU draws was not finished on the card");
        require(renderer.read_kept(frame), "a frame finished on the card could not be read back");
        ++finished;
      }
    }};
    auto draw_processor{[&]{draw(processor, processor_renderer, processor_frame, false);}};
    auto draw_card{[&]{
      draw(card, card_renderer, card_frame, true);
      require(same_frame(card_frame, processor_frame), "a frame finished on the card differs from the same frame finished on the processor");
      ++frames;
    }};
    auto step{[&](game::input_state const &input){
      processor.advance(input, std::function_ref<void()>{draw_processor});
      card.advance(input, std::function_ref<void()>{draw_card});
      require(same_simulation(processor, card), "finishing frames on the card changed the simulation");
    }};
    for(unsigned int ready{0}; ready != 8 && processor.player() == game::player_mode::on_foot; ++ready) step({});
    require(processor.player() == game::player_mode::in_aircraft, "the direct fixture pilot could not board");
    world::mission_start const approach{
      .title{"Approach"},
      .position{maths::world_position{-500'000, -8'000, 20'000}},
      .heading{32'768},
    };
    processor.relocate(approach);
    card.relocate(approach);
    for(unsigned int n{0}; n != 6; ++n) {
      processor.press(game::action::throttle_down);
      card.press(game::action::throttle_down);
    }
    if(chase) {
      processor.press(game::action::third_person);
      card.press(game::action::third_person);
    }
    for(unsigned int n{0}; n != 90 && !processor.finished(); ++n) {
      // Each size takes the card's targets and glow's grid made again.
      if(n == 30 || n == 60) {
        settings.resolution = n == 30 ? render::video_size{1000, 562} : render::video_size{800, 450};
        processor_renderer.configure(settings);
        card_renderer.configure(settings);
      }
      int16_t const pitch{std::bit_cast<int16_t>(processor.craft().attitude.pitch)};
      step({.stick{.pitch{static_cast<int16_t>(std::clamp((pitch + 600) / 8, -256, 256))}}});
    }
    require(gpu.failure().empty() && other.failure().empty(), "a GPU renderer failed while finishing frames on the card");
    std::cout << "Frames finished on the card with " << name << ": " << frames << " frames, " << finished << " of them kept there, each exactly as finished on the processor\n";
  }
  // A frame the card fails to finish is drawn on the processor from where it began, as are the frames after it.
  {
    auto theatre{world::load_theatre("white_sands")};
    game::session processor{geometry, theatre};
    game::session card{geometry, theatre};
    auto settings{every_look};
    settings.resolution = {640, 350};
    failing_finish failing{gpu, 5};
    graphics::scene_renderer processor_renderer{geometry, cockpit};
    graphics::scene_renderer card_renderer{geometry, cockpit};
    for(auto *const renderer : {&processor_renderer, &card_renderer}) renderer->configure(settings);
    processor_renderer.attach(&other);
    card_renderer.attach(&failing);
    card_renderer.finish_on_gpu(true);
    processor_renderer.initialise(processor.camera().position, processor.random_stream());
    card_renderer.initialise(card.camera().position, card.random_stream());
    render::framebuffer processor_frame;
    render::framebuffer card_frame;
    unsigned int frames{0};
    bool lost{false};
    auto draw_processor{[&]{
      // From the frame the card loses, the processor draws, as it does once the GPU has given up.
      if(frames == 5) processor_renderer.attach(nullptr);
      processor_renderer.render(processor.world(), processor.render_camera(), processor.frame_number(), static_cast<uint16_t>(processor.timer()), processor.random_stream(), processor_frame);
    }};
    auto draw_card{[&]{
      if(card_renderer.render_kept(card.world(), card.render_camera(), card.frame_number(), static_cast<uint16_t>(card.timer()), card.random_stream(), card_frame)) {
        require(card_renderer.read_kept(card_frame), "a frame finished on the card could not be read back");
      } else {
        lost = true;
      }
      require(lost == (frames >= 5), "only the frame the card lost, and those after it, were drawn on the processor");
      require(same_frame(card_frame, processor_frame), "a frame drawn after the card lost one differs");
      ++frames;
    }};
    for(unsigned int n{0}; n != 12; ++n) {
      processor.advance({}, std::function_ref<void()>{draw_processor});
      card.advance({}, std::function_ref<void()>{draw_card});
      require(same_simulation(processor, card), "losing a frame on the card changed the simulation");
    }
    require(lost && !failing.failure().empty(), "the test backend never lost its frame");
    std::cout << "A frame the card failed to finish, and the " << frames - 6 << " after it, came out as the processor draws them\n";
  }
}

// A renderer whose context was lost is destroyed without a call of OpenGL, which has no context by then.
void lost_context_checks() {
  sampling::losable_context context{corncob::gpu::make_headless_context()};
  auto gpu{std::make_unique<corncob::gpu::world_renderer>(context)};
  sampling::lost = true;
  gpu.reset();
  if(sampling::late_calls != 0) throw std::runtime_error{std::format("a renderer whose context was lost called OpenGL {} times as it went", sampling::late_calls)};
}

#endif // CORNCOB_HEADLESS_GPU

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc != 3) throw std::invalid_argument{"usage: gpu_checks settings|rendering SCRATCH"};
  std::string_view const mode{argv[1]};
  if(mode == "settings") {
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    settings_checks(scratch);
    fallback_checks();
    replacement_settings_checks(scratch);
    replacement_drawing_checks();
    default_look_checks(scratch);
    fallback_look_checks();
    std::filesystem::remove_all(scratch);
    std::cout << "GPU renderer settings, fallback, replacement model and default look checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode != "rendering") throw std::invalid_argument{"unknown mode"};
#ifdef CORNCOB_HEADLESS_GPU
  std::unique_ptr<corncob::gpu::gl_context> context;
  // Only a missing context skips the test; once there is one, a renderer that can't be built, a shader that won't
  // compile say, fails it.
  try {
    context = std::make_unique<sampling::checked_context>(corncob::gpu::make_headless_context());
  } catch(std::exception const &error) {
    std::cout << "Skipped: no headless OpenGL context: " << error.what() << '\n';
    return 77;
  }
  auto const gpu{std::make_unique<corncob::gpu::world_renderer>(*context)};
  std::cout << "GPU renderer: " << gpu->device() << '\n';
  scene_checks(*gpu);
  look_checks(*gpu);
  snow_checks(*gpu);
  shadow_checks(*gpu);
  building_shadow_checks(*gpu);
  lit_ball_checks(*gpu);
  fringe_checks(*gpu);
  replacement_rendering_checks(*gpu);
  batch_checks(*gpu);
  stroke_checks(*gpu);
  simulation_checks(*gpu);
  // A second renderer, in a context of its own, draws the frames to compare with at once.
  sampling::check("GPU renderer scene to simulation checks");
  auto other_context{std::make_unique<sampling::checked_context>(corncob::gpu::make_headless_context())};
  auto const other{std::make_unique<corncob::gpu::world_renderer>(*other_context)};
  deferred_checks(*gpu, *other);
  lost_frame_checks(*gpu, *other);
  direct_checks(*gpu, *other);
  sampling::check("GPU renderer deferred, lost frame and direct presentation checks");
  lost_context_checks();
  std::cout << "GPU renderer scene, look, shadow, lit ball, fringe, replacement model, batch, stroke, ball, unchanged simulation, deferred readback, lost frame, direct presentation and lost context checks passed\n";
  return EXIT_SUCCESS;
#else
  std::cout << "Skipped: built without EGL\n";
  return 77;
#endif // CORNCOB_HEADLESS_GPU
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
