// Fixed scenes as the GPU renderer draws them with every modern look on, each saved as a PPM picture: the same on every
// machine up to rounding, so that a phone's or an emulator's OpenGL ES can be held to the desktop's. They are drawn one
// after another, and all of them twice, for a picture may be right until another has been drawn; the second ones are saved.
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <numbers>
#include <set>
#include <stdexcept>
#include <string>
#include "game/preferences.h"
#include "game/session.h"
#include "gpu/egl_context.h"
#include "gpu/world_renderer.h"
#include "graphics/scene.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

namespace {

using namespace corncob;

struct picture {
  char const *name;
  std::array<int, 3> eye;                                                      // In metres.
  std::array<int, 3> at;
  double bank;                                                                 // In degrees.
  bool cockpit;
};
std::array<picture, 5> constexpr pictures{{
  {"runway", {-9'000, 300, 300}, {-5'500, -300, 0}, 0, true},
  {"approach", {-5'100, -80, 50}, {-9'400, -80, 0}, 0, true},
  {"buildings", {-7'100, -420, 60}, {-6'770, -221, 15}, 0, false},
  {"departure", {-8'650, 20, 289}, {-7'943, -687, 315}, -3.4, true},
  {"horizon", {-9'600, -900, 400}, {-6'000, 0, 0}, 25, false},
}};

maths::world_position metres(std::array<int, 3> const &place) {
  return {place[0] * 100, place[1] * 100, place[2] * 100};
}

maths::angle turned(double const radians) {
  return static_cast<maths::angle>(static_cast<int64_t>(std::llround(radians * 32'768 / std::numbers::pi)));
}

graphics::camera camera_of(picture const &each) {
  double const x{static_cast<double>(each.at[0] - each.eye[0])};
  double const y{static_cast<double>(each.at[1] - each.eye[1])};
  double const z{static_cast<double>(each.at[2] - each.eye[2])};
  graphics::camera eye{
    .position{metres(each.eye)},
    .attitude{.heading{turned(std::atan2(y, x))}, .pitch{turned(-std::atan2(z, std::hypot(x, y)))}, .roll{turned(each.bank * std::numbers::pi / 180)}},
  };
  eye.cockpit = each.cockpit;
  return eye;
}

void save(std::filesystem::path const &file, render::framebuffer const &frame) {
  std::ofstream out{file, std::ios::binary};
  out << std::format("P6\n{} {}\n255\n", frame.width, frame.height);
  std::string levels;
  for(auto const &pixel : frame.pixels) {
    for(auto const level : {pixel.red, pixel.green, pixel.blue}) levels.push_back(static_cast<char>(level));
  }
  out << levels << std::flush;
  if(!out) throw std::runtime_error{"can't write " + file.string()};
}

} // anonymous namespace

int main(int argc, char const *const argv[]) try {
  if(argc < 2) throw std::invalid_argument{"usage: gpu_pictures FOLDER [LOOK_LEFT_OUT]..."};
  std::filesystem::path const folder{argv[1]};
  std::filesystem::create_directories(folder);
  std::set<std::string> left_out(argv + 2, argv + argc);

  graphics::scene_settings settings;
  settings.resolution = {1920, 1200};
  settings.renderer = graphics::renderer_kind::gpu;
  for(auto const &look : game::modern_looks) settings.*look.value = left_out.erase(look.name) == 0;
  if(!left_out.empty()) throw std::invalid_argument{"no look is named " + *left_out.begin()};

  auto const context{gpu::make_headless_context()};
  gpu::world_renderer gpu{*context};
  std::cout << "GPU renderer: " << gpu.device() << '\n';
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  for(std::size_t drawn{0}; drawn != 2 * pictures.size(); ++drawn) {
    auto const &each{pictures[drawn % pictures.size()]};
    graphics::scene_renderer renderer{geometry, cockpit, render::video_mode::ega};
    renderer.configure(settings);
    renderer.attach(&gpu);
    maths::random_source random{7};
    auto const eye{camera_of(each)};
    renderer.initialise(eye.position, random);
    game::session session{geometry, world::load_theatre("white_sands")};
    graphics::instrument_telemetry const telemetry{
      .aircraft{session.craft()},
      .controls{},
    };
    render::framebuffer output;
    renderer.render(world::load_theatre("white_sands"), eye, 0, 0, random, output, eye.cockpit ? &telemetry : nullptr);
    if(!gpu.failure().empty()) throw std::runtime_error{"the GPU renderer failed: " + gpu.failure()};
    if(drawn >= pictures.size()) save(folder / (std::string{each.name} + ".ppm"), output);
  }
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
