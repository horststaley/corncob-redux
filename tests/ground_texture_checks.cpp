#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>
#include "game/front_end.h"
#include "game/preferences.h"
#include "game/session.h"
#include "graphics/ground_texture.h"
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

// White Sands on short final, 50 m up, from the cockpit with its rear-view mirror.
graphics::camera const final_approach{
  .position{-510'000, -8'000, 5'000},
  .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
};

// A tile's palette as the scene sets it: the EGA colours with the tile's own ground and sky, if it has any.
graphics::colour_table tile_palette(world::world_tile const &tile) {
  graphics::colour_table palette{render::ega_palette};
  uint64_t packed{0};
  for(auto const byte : tile.packed_colours) packed = (packed << 8) | byte;
  if(packed == 0) return palette;
  auto component{[packed](unsigned int const shift){
    unsigned int const value{static_cast<unsigned int>((packed >> shift) & 63u)};
    return static_cast<uint8_t>((value << 2) | (value >> 4));
  }};
  palette[2] = {component(14), component(8), component(2)};
  palette[11] = {component(32), component(26), component(20)};
  return palette;
}

vec3<double> const sunward{0, -0.5, std::sqrt(0.75)};
// No palette effects, and the effects that show every colour inverted.
graphics::channel_tables const no_effects{graphics::palette_effect_tables([](graphics::colour_table &){})};
graphics::channel_tables const inverting{graphics::palette_effect_tables([](graphics::colour_table &colours){
  for(auto &colour : colours) colour = {static_cast<uint8_t>(255 - colour.red), static_cast<uint8_t>(255 - colour.green), static_cast<uint8_t>(255 - colour.blue)};
})};

// Towards a theatre's sun, as the scene places it: (0, -sin a, cos a).
vec3<double> sun_of(world::theatre const &theatre) {
  double const angle{theatre.sky.sun_angle * 2 * std::numbers::pi / 65536};
  return {0, -std::sin(angle), std::cos(angle)};
}

void settings_checks(std::filesystem::path const &scratch) {
  /// The ground texture is a modern look of its own: off while the CPU draws, on while the GPU does unless chosen off, as
  /// every look is; saved, flagged as --ground-texture, and a row in Options after Dust and smoke
  using game::look_id;
  auto const &entry{game::modern_looks[std::to_underlying(look_id::ground_texture)]};
  require(entry.id == look_id::ground_texture && entry.value == &graphics::scene_settings::ground_texture && !entry.cpu_default,
          "the ground texture look entry is wrong");
  require(game::look_flag(entry) == "ground-texture", "the ground texture flag is not --ground-texture");
  require(!game::preferences{}.scene.ground_texture && !graphics::scene_settings{}.ground_texture, "the ground texture is not off by default with the cpu");
  {
    std::ofstream legacy{scratch / "legacy.cfg"};
    legacy << "ground_points 640\nhaze 1\nclouds on\n";
  }
  auto old{game::preferences::load(scratch / "legacy.cfg")};
  require(!old.scene.ground_texture && !old.chosen(look_id::ground_texture), "an older settings file chose the ground texture");
  old.scene.renderer = graphics::renderer_kind::gpu;
  old.gpu_drawing = true;
  old.resolve_looks();
  require(old.scene.ground_texture && old.scene.clouds && old.scene.haze && !old.chosen(look_id::ground_texture),
          "the ground texture was not on by default while the gpu draws");
  old.choose(look_id::ground_texture, true);
  old.resolve_looks();
  require(old.scene.ground_texture, "the ground texture chosen on was not drawn by the gpu");
  old.save(scratch / "on.cfg");
  require(file_text(scratch / "on.cfg").contains("\nground_texture on\n"), "the ground texture chosen on was not saved");
  auto const chosen_on{game::preferences::load(scratch / "on.cfg")};
  require(chosen_on.chosen(look_id::ground_texture) && chosen_on.scene.ground_texture, "the ground texture chosen on was not read back");
  old.choose(look_id::ground_texture, false);
  old.resolve_looks();
  require(!old.scene.ground_texture, "the ground texture chosen off was drawn by the gpu");
  old.save(scratch / "off.cfg");
  require(file_text(scratch / "off.cfg").contains("\nground_texture off\n"), "the ground texture chosen off was not saved");
  auto reloaded{game::preferences::load(scratch / "off.cfg")};
  reloaded.gpu_drawing = true;
  reloaded.resolve_looks();
  require(reloaded.chosen(look_id::ground_texture) && !reloaded.scene.ground_texture, "the ground texture chosen off was not read back");

  resources::collection assets{resources::front_end_asset()};
  game::campaign_store career{scratch};
  game::front_end front{assets, career, true};
  front.options().classic_menus = true;
  front.character('o');
  require(front.current_page() == game::interface_page::control_setup, "options shortcut did not open the options");
  front.command(game::interface_command::home);
  for(unsigned int n{0}; n != 21; ++n) front.command(game::interface_command::down);
  front.command(game::interface_command::next);
  require(front.options().scene.ground_texture && front.options().chosen(look_id::ground_texture)
          && game::preferences::load(scratch / "redux.cfg").scene.ground_texture,
          "Options did not turn the ground texture on and save it");
  auto const &scene{front.options().scene};
  require(!scene.clouds && !scene.time_of_day_skies && !scene.prop_vapour && !scene.dust_smoke && !scene.building_shadows && !scene.sharp_instruments
          && !scene.living_people && !scene.haze && !scene.glow && !scene.aircraft_shadows && scene.renderer == graphics::renderer_kind::cpu,
          "the ground texture option changed another setting");
  front.command(game::interface_command::accept);
  require(!front.options().scene.ground_texture && !game::preferences::load(scratch / "redux.cfg").scene.ground_texture,
          "Options did not turn the ground texture off again");
  front.command(game::interface_command::end);
  front.command(game::interface_command::accept);
  require(front.current_page() == game::interface_page::menu, "options Back item moved");
}

void kind_checks() {
  /// Each theatre's ground takes the texture its colour calls for: sand at White Sands, grass in Atkinsville and Dusk,
  /// earth in Wasteland, and none on Midnight's dark ground; a frame's texture is the same for the same eye, splits the
  /// eye exactly into its block and the rest, moves its ripples on with the eye even where the world's positions wrap,
  /// and keeps level ground's colour, lit or not
  auto kinds{[](std::string_view const name){
    auto const theatre{world::load_theatre(name)};
    std::map<std::string, int> seen;
    for(auto const &tile : theatre.tiles) {
      auto const ground{tile_palette(tile)[2]};
      auto const label{std::string{graphics::ground_kind_name(graphics::ground_kind_of(ground))} + " (" + std::to_string(ground.red) + ", "
                       + std::to_string(ground.green) + ", " + std::to_string(ground.blue) + ")"};
      ++seen[label];
    }
    std::cout << std::left << std::setw(24) << name << std::right;
    for(auto const &[label, tiles] : seen) std::cout << ' ' << label << " on " << tiles << " tiles";
    std::cout << '\n';
    return graphics::ground_kind_of(tile_palette(theatre.tiles[27])[2]);
  }};
  std::map<std::string_view, graphics::ground_kind> found;
  for(auto const &definition : world::theatre_catalog) found[definition.name] = kinds(definition.name);
  for(auto const &definition : world::other_worlds_catalog) found[definition.name] = kinds(definition.name);
  for(auto const &definition : world::practice_catalog) found[definition.name] = kinds(definition.name);
  require(found["white_sands"] == graphics::ground_kind::sand, "White Sands is not sand");
  require(found["morning"] == graphics::ground_kind::grass && found["dusk"] == graphics::ground_kind::grass, "Atkinsville and Dusk are not grass");
  require(found["wasteland"] == graphics::ground_kind::wasteland, "Wasteland is not wasteland");
  require(found["other_worlds/midnight"] == graphics::ground_kind::none, "Midnight's dark ground took a texture");
  require(found["other_worlds/flatland"] == graphics::ground_kind::grass && found["other_worlds/milkrun"] == graphics::ground_kind::grass,
          "Flatland's and the Milk Runs' green ground is not grass");

  auto const white_sands{world::load_theatre("white_sands")};
  auto const palette{tile_palette(white_sands.tiles[27])};
  auto const one{graphics::frame_ground(white_sands, palette, no_effects, final_approach.position, sunward, false)};
  auto const two{graphics::frame_ground(white_sands, palette, no_effects, final_approach.position, sunward, false)};
  require(one && two && one->kind == graphics::ground_kind::sand, "White Sands' frame has no sand");
  require(one->block == two->block && one->eye == two->eye && one->ripple_phase == two->ripple_phase && one->light == two->light, "the same eye gave another texture");
  std::array<maths::world_position, 3> const positions{maths::world_position{final_approach.position}, maths::world_position{-131'072, 262'143, 250},
                                                       maths::world_position{8'000'001, -8'388'607, 300'000}};
  for(auto const &position : positions) {
    auto const frame{graphics::frame_ground(white_sands, palette, no_effects, position, sunward, false)};
    require(frame.has_value(), "a frame lost its texture");
    double constexpr size{graphics::ground_frame::block_size};
    require(frame->eye.x >= 0 && frame->eye.x < size && frame->eye.y >= 0 && frame->eye.y < size, "the eye is not within its block");
    require(std::abs(frame->block[0] * size + frame->eye.x - position.x / 100.0) < 1e-9 && std::abs(frame->block[1] * size + frame->eye.y - position.y / 100.0) < 1e-9
            && frame->eye.z == position.z / 100.0, "the eye's block and the rest are not where it is");
    require(frame->ripple_phase >= 0 && frame->ripple_phase < 2 * std::numbers::pi, "the ripples' phase is not an angle");
  }
  // A centimetre's move along x, within the world or where its positions wrap, moves the ripples on by as much.
  for(int32_t const from : {-510'000, std::numeric_limits<int32_t>::max()}) {
    maths::world_position a{from, -8'000, 3'000};
    maths::world_position b{a};
    b.x = static_cast<int32_t>(static_cast<uint32_t>(from) + 1u);
    auto const first{graphics::frame_ground(white_sands, palette, no_effects, a, sunward, false)};
    auto const second{graphics::frame_ground(white_sands, palette, no_effects, b, sunward, false)};
    require(first && second && first->ripple_direction == second->ripple_direction && first->ripple_length == second->ripple_length,
            "the ripples turned with the eye");
    require(std::abs(first->ripple_length - 3) < 1e-6 && std::abs(std::hypot(first->ripple_direction[0], first->ripple_direction[1]) - 1) < 1e-12,
            "the ripples are not about 3 metres apart");
    double const expected{2 * std::numbers::pi * 0.01 * first->ripple_direction[0] / first->ripple_length};
    double const moved{std::remainder(second->ripple_phase - first->ripple_phase - expected, 2 * std::numbers::pi)};
    require(std::abs(moved) < 1e-6, "a centimetre's move did not move the ripples on by a centimetre");
  }
  auto const last{graphics::frame_ground(white_sands, palette, no_effects, {std::numeric_limits<int32_t>::max(), 0, 3'000}, sunward, false)};
  auto const first{graphics::frame_ground(white_sands, palette, no_effects, {std::numeric_limits<int32_t>::min(), 0, 3'000}, sunward, false)};
  require(last && first && last->block[0] == 16'383 && first->block[0] == -16'384 && std::abs(last->eye.x - 1310.71) < 1e-9 && first->eye.x == 0,
          "the eye's block does not wrap with the world");
  for(bool const lit : {false, true}) {
    for(auto const name : {"white_sands", "dusk", "wasteland"}) {
      auto const theatre{world::load_theatre(name)};
      auto const frame{graphics::frame_ground(theatre, tile_palette(theatre.tiles[27]), no_effects, final_approach.position, sun_of(theatre), lit)};
      require(frame.has_value(), "a theatre's ground has no texture");
      require(std::abs(frame->light.length() - 1) < 1e-9 && frame->light.z > 0, "the undulation's light is not a direction from above");
      for(unsigned int channel{0}; channel != 3; ++channel) {
        double const level{frame->ambient[channel] + frame->diffuse[channel] * (frame->light.z + 1) / 2};
        require(std::abs(level - 1) < 0.01, "level ground does not keep its colour");
        require(frame->diffuse[channel] > 0, "the undulation is unlit");
      }
    }
  }
  for(bool const lit : {false, true}) {
    auto const white_sands_frame{graphics::frame_ground(white_sands, palette, no_effects, final_approach.position, sun_of(white_sands), lit)};
    auto const new_atkinsville{world::load_theatre("other_worlds/newatkin")};
    auto const night{graphics::frame_ground(new_atkinsville, tile_palette(new_atkinsville.tiles[27]), no_effects, final_approach.position, sun_of(new_atkinsville), lit)};
    require(white_sands_frame && white_sands_frame->brightest == 2, "White Sands' daylight texture may not brighten its ground");
    require(night && night->brightest == 1, "New Atkinsville's night texture may brighten its ground");
  }
  auto const midnight{world::load_theatre("other_worlds/midnight")};
  require(!graphics::frame_ground(midnight, tile_palette(midnight.tiles[27]), no_effects, final_approach.position, sunward, true), "Midnight's dark ground took a texture");
}

struct drawn {
  render::framebuffer output;
  graphics::render_statistics statistics;
  uint32_t random{0};
};

drawn render_with(world::theatre const &theatre, graphics::camera const &eye, graphics::world_backend *const backend, bool const ground, bool const looks = false,
                  bool const building_shadows = false, bool const skies = false) {
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
  graphics::scene_settings settings;
  settings.resolution = {1280, 700};
  settings.renderer = backend ? graphics::renderer_kind::gpu : graphics::renderer_kind::cpu;
  settings.ground_texture = ground;
  settings.haze = looks;
  settings.sun_lighting = looks;
  settings.building_shadows = building_shadows;
  settings.time_of_day_skies = skies;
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

// Notes the ground texture handed to it, drawing nothing.
class noting_backend final : public graphics::world_backend {
public:
  unsigned int frames{0};
  unsigned int textured{0};

protected:
  void render(graphics::world_frame const &frame, graphics::view_drawing const &, render::framebuffer &) override {
    ++frames;
    if(frame.ground) ++textured;
  }
};

void cpu_checks() {
  /// The CPU renderer never draws the ground texture: its frames, what it counts and the simulation's random numbers
  /// are the same with it on; the GPU is handed it only when it is on and the ground can show it
  graphics::camera const high{.position{-150'000, -8'000, 80'000}, .attitude{.heading{32'768}, .pitch{2'000}, .roll{3'000}}};
  for(auto const &[name, theatre_name, shows] : {std::tuple{"White Sands", "white_sands", true}, std::tuple{"Dusk", "dusk", true},
                                                 std::tuple{"Midnight", "other_worlds/midnight", false}}) {
    auto const theatre{world::load_theatre(theatre_name)};
    for(auto const &eye : {final_approach, high}) {
      for(bool const looks : {false, true}) {
        auto const off{render_with(theatre, eye, nullptr, false, looks)};
        auto const on{render_with(theatre, eye, nullptr, true, looks)};
        require(std::ranges::equal(off.output.pixels, on.output.pixels, same_colour), "the cpu renderer drew the ground texture");
        require(same_counts(off.statistics, on.statistics) && off.random == on.random, "the ground texture changed what the cpu renderer drew or the simulation's numbers");
        noting_backend without;
        noting_backend with;
        auto const gpu_off{render_with(theatre, eye, &without, false, looks)};
        auto const gpu_on{render_with(theatre, eye, &with, true, looks)};
        require(without.frames == 1 && without.textured == 0, "the gpu was handed the ground texture while it was off");
        require(with.frames == 1 && with.textured == (shows ? 1u : 0u), shows ? "the gpu was not handed the ground texture while it was on"
                                                                              : "the gpu was handed a texture for ground too dark to show it");
        require(same_counts(gpu_off.statistics, gpu_on.statistics) && gpu_off.random == gpu_on.random,
                "the ground texture changed what the scene recorded or the simulation's numbers");
      }
    }
    std::cout << name << ": the cpu draws the same with the ground texture on\n";
  }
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

struct changes {
  unsigned int view{0};                                                        // Pixels changed in the views.
  unsigned int panel{0};                                                       // Around them.
  unsigned int above{0};                                                       // In the views above their horizon row, level flight's.
  unsigned int below{0};
};
changes compare(drawn const &a, drawn const &b, std::span<graphics::perspective_view const> const views) {
  changes result;
  for(unsigned int y{0}; y != 700; ++y) {
    for(unsigned int x{0}; x != 1280; ++x) {
      if(same_colour(a.output.pixels[y * 1280 + x], b.output.pixels[y * 1280 + x])) continue;
      if(!in_view(x, y)) {
        ++result.panel;
        continue;
      }
      ++result.view;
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

void drawing_checks(corncob::gpu::world_renderer &gpu) {
  /// Drawn straight from a recording: the texture changes the ground and nothing else, neither the sky nor what is
  /// drawn over the ground; it is the same every time, fixed to the world without a seam at a block's edge or where the
  /// world's positions wrap, fades with
  /// distance, and goes with the palette's fade to black
  unsigned int constexpr width{320};
  unsigned int constexpr height{200};
  std::array<graphics::perspective_view, 2> const views{{{
    .bounds{0, 0, static_cast<int>(width), static_cast<int>(height)},
    .focal_x{200},
    .focal_y{200},
    .centre_x{160},
    .centre_y{100},
    .rear{false},
  }, {
    .bounds{0, 0, 0, 0},
    .focal_x{200},
    .focal_y{200},
    .centre_x{160},
    .centre_y{100},
    .rear{true},
  }}};
  auto const white_sands{world::load_theatre("white_sands")};
  auto const palette{tile_palette(white_sands.tiles[27])};
  // Level, the horizon across the middle of the view.
  auto const rotation{maths::make_rotation({})};
  auto texture{[&](maths::world_position const &eye){
    auto const frame{graphics::frame_ground(white_sands, palette, no_effects, eye, sunward, false)};
    require(frame.has_value(), "White Sands has no texture");
    return *frame;
  }};
  maths::world_position const eye{-510'000, -8'000, 3'000};
  auto draw_in{[&](graphics::ground_frame const *const ground, bool const wall, graphics::shown_colours const &colours){
    graphics::view_drawing drawing;
    drawing.begin(views);
    drawing.clear_depth_buffer();
    if(wall) {
      // A square 20 m ahead and below the eye, over the ground at the foot of the view.
      std::array const square{graphics::view_point{1'000, 200, -400}, graphics::view_point{1'000, -200, -400}, graphics::view_point{1'000, -200, -800},
                              graphics::view_point{1'000, 200, -800}};
      drawing.in(views[0]).polygon(square, 4);
    }
    graphics::world_frame const frame{{width, height}, views, rotation, colours, 0, nullptr, {}, nullptr, {}, {}, nullptr, {}, nullptr, nullptr, nullptr, ground};
    render::framebuffer output;
    output.width = width;
    output.height = height;
    output.pixels.assign(width * height, {});
    require(gpu.draw(frame, drawing, output), "the gpu renderer could not draw the ground texture");
    return output;
  }};
  auto draw{[&](graphics::ground_frame const *const ground, bool const wall){return draw_in(ground, wall, palette);}};
  auto const ground{texture(eye)};
  auto const plain{draw(nullptr, false)};
  auto const textured{draw(&ground, false)};
  unsigned int sky{0};
  unsigned int earth{0};
  unsigned int changed{0};
  // The mean change of the ground in each row, out of 765.
  std::vector<double> rows(height, 0.0);
  std::vector<unsigned int> counts(height, 0);
  for(unsigned int i{0}; i != width * height; ++i) {
    auto const &before{plain.pixels[i]};
    auto const &after{textured.pixels[i]};
    if(same_colour(before, palette[11])) {
      ++sky;
      require(same_colour(before, after), "the ground texture changed the sky");
      continue;
    }
    require(same_colour(before, palette[2]), "the plain view is neither sky nor ground");
    ++earth;
    if(!same_colour(before, after)) ++changed;
    rows[i / width] += std::abs(before.red - after.red) + std::abs(before.green - after.green) + std::abs(before.blue - after.blue);
    ++counts[i / width];
  }
  std::cout << "Drawn straight: of " << earth << " ground pixels the texture changes " << changed << ", and none of " << sky << " sky pixels\n";
  require(sky > width * 10 && earth > width * height / 3, "the view does not show both sky and ground");
  require(changed > earth / 2, "the ground texture changed too little of the ground");
  require(std::ranges::equal(textured.pixels, draw(&ground, false).pixels, same_colour), "the same eye drew another texture");
  // Near ground changes more than far ground just below the horizon.
  auto mean{[&](unsigned int const first, unsigned int const last){
    double sum{0};
    unsigned int count{0};
    for(unsigned int row{first}; row != last; ++row) {
      sum += rows[row];
      count += counts[row];
    }
    return count == 0 ? 0.0 : sum / count;
  }};
  unsigned int const horizon{static_cast<unsigned int>(std::ranges::find_if(counts, [](unsigned int const count){return count > 0;}) - counts.begin())};
  double const far{mean(horizon, horizon + 4)};
  double const near{mean(height - 40, height)};
  std::cout << "Drawn straight: the ground's mean change is " << far << " just below the horizon and " << near << " at the foot of the view\n";
  require(near > 2 && far < near / 2, "the ground texture does not fade with distance");
  // What is drawn over the ground is not changed.
  auto const walled{draw(nullptr, true)};
  auto const walled_textured{draw(&ground, true)};
  unsigned int covered{0};
  for(unsigned int i{0}; i != width * height; ++i) {
    if(!same_colour(walled.pixels[i], palette[4])) continue;
    ++covered;
    require(same_colour(walled.pixels[i], walled_textured.pixels[i]), "the ground texture changed a shape drawn over the ground");
  }
  require(covered > 1000, "the square covers too little of the ground");
  // Fixed to the world: a centimetre's move across a block's edge changes the view no more than one within the block.
  auto moved{[&](int32_t const from, int32_t const to){
    auto a{eye};
    auto b{eye};
    a.x = from;
    b.x = to;
    auto const first{texture(a)};
    auto const second{texture(b)};
    auto const one{draw(&first, false)};
    auto const two{draw(&second, false)};
    unsigned int largest{0};
    for(unsigned int i{0}; i != width * height; ++i) {
      auto const &p{one.pixels[i]};
      auto const &q{two.pixels[i]};
      largest = std::max({largest, static_cast<unsigned int>(std::abs(p.red - q.red)), static_cast<unsigned int>(std::abs(p.green - q.green)),
                          static_cast<unsigned int>(std::abs(p.blue - q.blue))});
    }
    return std::pair{first.block[0], largest};
  }};
  auto const [inside_block, within]{moved(-524'288 + 50, -524'288 + 51)};
  auto const [left_block, across]{moved(-524'288 - 1, -524'288)};
  require(texture({-524'288 - 1, -8'000, 3'000}).block[0] == -5 && texture({-524'288, -8'000, 3'000}).block[0] == -4, "the move does not cross a block's edge");
  auto const [last_block, wrapped]{moved(std::numeric_limits<int32_t>::max(), std::numeric_limits<int32_t>::min())};
  std::cout << "Drawn straight: a centimetre's move changes a channel by up to " << within << " within a block, " << across << " across its edge and "
            << wrapped << " where the world's positions wrap\n";
  require(across <= within + 2, "the texture has a seam at a block's edge");
  require(last_block == 16'383 && wrapped <= within + 2, "the texture has a seam where the world's positions wrap");
  static_cast<void>(inside_block);
  static_cast<void>(left_block);
  // Another place has another texture.
  auto const elsewhere{texture({-100'000, 300'000, 3'000})};
  require(!std::ranges::equal(textured.pixels, draw(&elsewhere, false).pixels, same_colour), "the texture is the same everywhere");
  // Under the ground, none.
  auto buried{ground};
  buried.eye.z = -1;
  require(std::ranges::equal(plain.pixels, draw(&buried, false).pixels, same_colour), "the texture showed from below the ground");
  // Shown through the palette's effects: with every colour inverted, the texture's change is inverted too.
  graphics::shown_colours inverted{};
  for(unsigned int i{0}; i != inverted.size(); ++i) {
    inverted[i] = {static_cast<uint8_t>(255 - palette[i].red), static_cast<uint8_t>(255 - palette[i].green), static_cast<uint8_t>(255 - palette[i].blue)};
  }
  auto inverted_ground{ground};
  inverted_ground.effects = inverting;
  auto const inverted_plain{draw_in(nullptr, false, inverted)};
  auto const inverted_textured{draw_in(&inverted_ground, false, inverted)};
  unsigned int opposed{0};
  for(unsigned int i{0}; i != width * height; ++i) {
    if(!same_colour(plain.pixels[i], palette[2])) continue;
    auto const &a{plain.pixels[i]};
    auto const &b{textured.pixels[i]};
    auto const &c{inverted_plain.pixels[i]};
    auto const &d{inverted_textured.pixels[i]};
    for(auto const [before, after, inverted_before, inverted_after] : {std::tuple{a.red, b.red, c.red, d.red}, std::tuple{a.green, b.green, c.green, d.green},
                                                                       std::tuple{a.blue, b.blue, c.blue, d.blue}}) {
      int const change{after - before};
      int const inverted_change{inverted_after - inverted_before};
      require(std::abs(change + inverted_change) <= 2, "the texture's change was not shown through the palette's effects");
      if(change != 0) ++opposed;
    }
  }
  require(opposed > earth / 2, "too little of the texture's change was shown through the palette's effects");
  // A fade to black: every colour shown black, the palette's effects taking every level to black, and the texture with it.
  graphics::shown_colours black{};
  auto faded_ground{ground};
  faded_ground.effects = graphics::palette_effect_tables([](graphics::colour_table &colours){colours.fill({0, 0, 0});});
  require(std::ranges::all_of(draw_in(&faded_ground, false, black).pixels, [](auto const &p){return p.red == 0 && p.green == 0 && p.blue == 0;}),
          "a fade to black left the ground texture showing");
}

void scene_checks(corncob::gpu::world_renderer &gpu) {
  /// In the scene, the texture changes only the ground below the horizon, never the panel, under time-of-day skies too;
  /// the same eye draws the same; Midnight's dark ground stays as it was; shadows still darken the textured ground; and
  /// a fade to black hides it
  auto const white_sands{world::load_theatre("white_sands")};
  watching_backend backend{gpu};
  for(auto const &[name, theatre_name] : {std::pair{"White Sands", "white_sands"}, std::pair{"Atkinsville", "morning"}, std::pair{"Dusk", "dusk"},
                                          std::pair{"Wasteland", "wasteland"}}) {
    auto const theatre{world::load_theatre(theatre_name)};
    for(bool const looks : {false, true}) {
      auto const off{render_with(theatre, final_approach, &backend, false, looks)};
      auto const on{render_with(theatre, final_approach, &backend, true, looks)};
      auto const change{compare(off, on, backend.views)};
      std::cout << name << " on short final" << (looks ? " with haze and sun lighting" : "") << ": the ground texture changes " << change.view
                << " view pixels, " << change.above << " above the horizon\n";
      require(change.panel == 0, "the ground texture changed the cockpit panel");
      require(change.above == 0, "the ground texture changed the view above the horizon");
      require(change.below > 50'000, "the ground texture changed too little of the ground");
      require(std::ranges::equal(on.output.pixels, render_with(theatre, final_approach, &backend, true, looks).output.pixels, same_colour),
              "the same eye drew another texture");
    }
  }
  // With time-of-day skies, towards Dusk's low sun, whose band and glow warm the haze over the ground: the texture still
  // changes only the ground, warmed with it.
  {
    auto const dusk{world::load_theatre("dusk")};
    auto const sun{sun_of(dusk)};
    graphics::camera sunward{final_approach};
    double best{-2};
    for(unsigned int heading{0}; heading < 65536; heading += 512) {
      auto const rotation{maths::make_rotation({.heading{static_cast<maths::angle>(heading)}})};
      double const ahead{rotation.rows[0].x * sun.x + rotation.rows[0].y * sun.y + rotation.rows[0].z * sun.z};
      if(ahead > best) {
        best = ahead;
        sunward.attitude.heading = static_cast<maths::angle>(heading);
      }
    }
    auto const plain{render_with(dusk, sunward, &backend, false, true)};
    auto const skies{render_with(dusk, sunward, &backend, false, true, false, true)};
    auto const textured{render_with(dusk, sunward, &backend, true, true, false, true)};
    auto const warmed{compare(plain, skies, backend.views)};
    auto const change{compare(skies, textured, backend.views)};
    std::cout << "Dusk towards the sun with haze, sun lighting and time-of-day skies, which change " << warmed.below
              << " pixels below the horizon: the ground texture changes " << change.view << " view pixels, " << change.above << " above the horizon\n";
    require(warmed.below > 1'000, "time-of-day skies did not warm the haze over Dusk's ground");
    require(change.panel == 0 && change.above == 0, "with time-of-day skies the ground texture changed more than the ground");
    require(change.below > 50'000, "with time-of-day skies the ground texture changed too little of the ground");
    require(std::ranges::equal(textured.output.pixels, render_with(dusk, sunward, &backend, true, true, false, true).output.pixels, same_colour),
            "with time-of-day skies the same eye drew another texture");
  }
  auto const midnight{world::load_theatre("other_worlds/midnight")};
  for(bool const looks : {false, true}) {
    auto const night{compare(render_with(midnight, final_approach, &backend, false, looks), render_with(midnight, final_approach, &backend, true, looks), backend.views)};
    require(night.view == 0 && night.panel == 0, "the ground texture changed Midnight's dark ground");
  }
  // By night it shows but brightens nothing.
  auto const new_atkinsville{world::load_theatre("other_worlds/newatkin")};
  for(bool const looks : {false, true}) {
    auto const off{render_with(new_atkinsville, final_approach, &backend, false, looks)};
    auto const on{render_with(new_atkinsville, final_approach, &backend, true, looks)};
    unsigned int changed{0};
    for(unsigned int i{0}; i != 1280u * 700u; ++i) {
      auto const &before{off.output.pixels[i]};
      auto const &after{on.output.pixels[i]};
      require(after.red <= before.red && after.green <= before.green && after.blue <= before.blue, "the ground texture brightened New Atkinsville's night");
      if(!same_colour(before, after)) ++changed;
    }
    std::cout << "New Atkinsville by night" << (looks ? " with haze and sun lighting" : "") << ": the ground texture darkens " << changed << " pixels\n";
    require(changed > 10'000, "the ground texture did not show by night");
  }
  // Building shadows darken the textured ground as they do the plain ground, which keeps its texture in shade: from 2.3 km
  // up onto the airfield 3.7 km away.
  graphics::camera overview{final_approach};
  overview.position = {-822'200, 280'000, 230'000};
  overview.attitude = {.heading{49'152}, .pitch{7'029}, .roll{0}};
  for(bool const looks : {false, true}) {
    auto const textured{render_with(white_sands, overview, &backend, true, looks)};
    auto const shadowed{render_with(white_sands, overview, &backend, true, looks, true)};
    auto const plain{render_with(white_sands, overview, &backend, false, looks)};
    auto const plain_shadowed{render_with(white_sands, overview, &backend, false, looks, true)};
    unsigned int in_shade{0};
    unsigned int textured_in_shade{0};
    for(unsigned int i{0}; i != 1280u * 700u; ++i) {
      if(!in_view(i % 1280, i / 1280) || same_colour(plain.output.pixels[i], plain_shadowed.output.pixels[i])) continue;
      ++in_shade;
      if(!same_colour(shadowed.output.pixels[i], plain_shadowed.output.pixels[i])) ++textured_in_shade;
    }
    std::cout << "White Sands' airfield" << (looks ? " with haze and sun lighting" : "") << ": of " << in_shade << " shaded view pixels, the ground texture shows in "
              << textured_in_shade << '\n';
    require(textured_in_shade > 20, "building shadows hid the ground texture");
    auto brightness{[](render::rgba_pixel const &p){return 299 * p.red + 587 * p.green + 114 * p.blue;}};
    unsigned int shaded{0};
    long long darkened{0};
    for(unsigned int i{0}; i != 1280u * 700u; ++i) {
      if(!in_view(i % 1280, i / 1280) || same_colour(textured.output.pixels[i], shadowed.output.pixels[i])) continue;
      ++shaded;
      darkened += brightness(textured.output.pixels[i]) - brightness(shadowed.output.pixels[i]);
    }
    std::cout << "White Sands' airfield with the ground texture" << (looks ? " with haze and sun lighting" : "") << ": building shadows shade " << shaded
              << " view pixels, darkening them by " << darkened / 1000 << '\n';
    require(shaded > 100 && darkened > 0, "building shadows did not darken the textured ground");
  }
  for(bool const looks : {false, true}) {
    graphics::camera dark{final_approach};
    dark.palette_brightness = 0;
    auto const faded{render_with(white_sands, dark, &backend, true, looks)};
    require(std::ranges::all_of(std::views::iota(0u, 1280u * 700u), [&](unsigned int const i){
      auto const &p{faded.output.pixels[i]};
      return !in_view(i % 1280, i / 1280) || (p.red == 0 && p.green == 0 && p.blue == 0);
    }), "a fade to black left the ground texture showing");
  }
}

#endif // CORNCOB_HEADLESS_GPU

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc < 2) throw std::invalid_argument{"usage: ground_texture_checks settings SCRATCH|kinds|cpu|gpu"};
  std::string_view const mode{argv[1]};
  if(mode == "settings") {
    if(argc != 3) throw std::invalid_argument{"usage: ground_texture_checks settings SCRATCH"};
    std::filesystem::path const scratch{argv[2]};
    std::filesystem::remove_all(scratch);
    std::filesystem::create_directories(scratch);
    settings_checks(scratch);
    std::filesystem::remove_all(scratch);
    std::cout << "Ground texture settings checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "kinds") {
    kind_checks();
    std::cout << "Ground texture kind checks passed\n";
    return EXIT_SUCCESS;
  }
  if(mode == "cpu") {
    cpu_checks();
    std::cout << "Ground texture cpu renderer checks passed\n";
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
  drawing_checks(*gpu);
  scene_checks(*gpu);
  std::cout << "Ground texture gpu renderer checks passed\n";
  return EXIT_SUCCESS;
#else
  std::cout << "Skipped: built without EGL\n";
  return 77;
#endif // CORNCOB_HEADLESS_GPU
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
