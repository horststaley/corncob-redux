#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>
#include "game/session.h"
#include "graphics/instruments.h"
#include "graphics/scene.h"
#include "graphics/world_backend.h"
#include "render/framebuffer.h"
#include "resources/assets.h"
#include "world/theatre_catalog.h"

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

void gunsight_checks() {
  /// The gunsight's strokes light exactly the pixels draw_gunsight does, at its own size and scaled, clipped by the view
  /// at each of its edges
  graphics::clip_rectangle const bounds{0, 0, 320, 165};
  unsigned int compared{0};
  for(double const scale : {1.0, 0.5, 1.5, 2.0, 0.25}) {
    for(auto const &centre : {graphics::screen_point{160, 82}, graphics::screen_point{3, 4}, graphics::screen_point{317, 160}, graphics::screen_point{150, 1},
                             graphics::screen_point{-2, 80}, graphics::screen_point{330, 170}}) {
      graphics::indexed_framebuffer drawn;
      drawn.width = 320;
      drawn.height = 240;
      drawn.pixels.assign(320 * 240, 0);
      maths::random_source random{1};
      graphics::draw_gunsight(drawn, random, bounds, centre, scale);
      std::vector<graphics::colour_index> struck(320 * 240, 0);
      for(auto const &stroke : graphics::gunsight_strokes(bounds, centre, scale)) {
        require(stroke.left >= bounds.left && stroke.top >= bounds.top && stroke.right <= bounds.right && stroke.bottom <= bounds.bottom
                && stroke.left < stroke.right && stroke.top < stroke.bottom, "a gunsight stroke was empty or left the view");
        for(int y{stroke.top}; y < stroke.bottom; ++y) {
          for(int x{stroke.left}; x < stroke.right; ++x) struck[static_cast<size_t>(y) * 320 + static_cast<size_t>(x)] = 7;
        }
      }
      require(drawn.pixels == struck, "the gunsight's strokes differ from the pixels draw_gunsight lights");
      ++compared;
    }
  }
  std::cout << "The gunsight's strokes match draw_gunsight at " << compared << " sizes and places\n";
}

// Keeps frames, drawing nothing of the views, and finishes them from what the processor hands it: as a backend that draws
// the cockpit itself, from the panel's own pixels and the gunsight's strokes, by the rules cockpit_finish gives, or with
// the processor's layer, which it keeps.
class finishing_backend final : public graphics::world_backend {
private:
  bool const cockpit;
  std::vector<graphics::clip_rectangle> views;

public:
  render::framebuffer finished;
  unsigned int cockpits{0};
  unsigned int layers{0};
  unsigned int gunsight_pixels{0};                                             // Lit by the last frame's strokes.

  explicit finishing_backend(bool const draws_cockpit) : cockpit{draws_cockpit} {}

protected:
  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {
    throw std::runtime_error{"the test backend only keeps frames"};
  }
  bool finishes() const noexcept override {return true;}
  bool draws_cockpit() const noexcept override {return cockpit;}
  void keep(graphics::world_frame const &frame, graphics::view_drawing const &) override {
    views.clear();
    for(auto const &view : frame.views) views.push_back(view.bounds);
    finished.width = frame.size.width;
    finished.height = frame.size.height;
    finished.pixels.assign(static_cast<size_t>(frame.size.width) * frame.size.height, render::rgba_pixel{0, 0, 0, 0});
  }
  void complete(graphics::frame_finish const &finish) override {
    require((finish.cockpit != nullptr) != (finish.layer != nullptr), "a frame was finished with both the cockpit and the layer, or neither");
    if(finish.layer) {
      require(finish.layer->width == finished.width && finish.layer->height == finished.height, "the layer was not the frame's size");
      finished.pixels = finish.layer->pixels;
      ++layers;
      return;
    }
    auto const &drawn{*finish.cockpit};
    auto shown{[&](unsigned int const index){
      auto const colour{drawn.colours[index]};
      return render::rgba_pixel{colour.red, colour.green, colour.blue, 255};
    }};
    for(unsigned int y{0}; y != finished.height; ++y) {
      for(unsigned int x{0}; x != finished.width; ++x) {
        bool const in_view{std::ranges::any_of(views, [&](graphics::clip_rectangle const &view){
          return static_cast<int>(x) >= view.left && static_cast<int>(x) < view.right && static_cast<int>(y) >= view.top && static_cast<int>(y) < view.bottom;
        })};
        if(in_view) continue;
        // Outside the views, the panel's pixel under the frame's pixel's top-left corner, of its rows [200, 350), or index 0.
        auto &pixel{finished.pixels[static_cast<size_t>(y) * finished.width + x]};
        pixel = shown(0);
        if(!drawn.panel) continue;
        int const px{static_cast<int>(std::floor((x - drawn.left) / drawn.scale))};
        int const py{static_cast<int>(std::floor((y - drawn.top) / drawn.scale))};
        if(px < 0 || px >= static_cast<int>(drawn.panel->width) || py < 200 || py >= static_cast<int>(drawn.panel->height)) continue;
        pixel = shown(drawn.panel->pixels[static_cast<size_t>(py) * drawn.panel->width + static_cast<size_t>(px)]);
      }
    }
    gunsight_pixels = 0;
    for(auto const &stroke : drawn.gunsight) {
      gunsight_pixels += static_cast<unsigned int>((stroke.right - stroke.left) * (stroke.bottom - stroke.top));
      for(int y{stroke.top}; y < stroke.bottom; ++y) {
        for(int x{stroke.left}; x < stroke.right; ++x) finished.pixels[static_cast<size_t>(y) * finished.width + static_cast<size_t>(x)] = shown(7);
      }
    }
    ++cockpits;
  }
  void hand_back(render::framebuffer &output) override {
    output = finished;
  }
};

// The same frame's pixels: where the processor's layer shows the views, nothing is drawn, and elsewhere the same colour.
bool same_finish(render::framebuffer const &layer, render::framebuffer const &cockpit) {
  if(layer.width != cockpit.width || layer.height != cockpit.height) return false;
  for(size_t i{0}; i != layer.pixels.size(); ++i) {
    auto const &a{layer.pixels[i]};
    auto const &b{cockpit.pixels[i]};
    if((a.alpha == 0) != (b.alpha == 0)) return false;
    if(a.alpha != 0 && (a.red != b.red || a.green != b.green || a.blue != b.blue || b.alpha != 255)) return false;
  }
  return true;
}

void cockpit_checks() {
  /// A backend drawing the cockpit itself, from the panel's own pixels, finishes every frame as the processor's layer
  /// shows it, panel, instruments and gunsight, at the N64's size and the PC's, through fades and the palette's cycling,
  /// frame after frame, in the cockpit and on foot; and is handed the layer instead when sharp instruments draw over the
  /// panel
  resources::geometry_bank geometry{resources::engine_data_asset()};
  auto const mask{resources::decode_cockpit_mask(resources::cockpit_asset())};
  struct configuration {
    render::video_size size;
    render::video_mode video;
  };
  auto const theatre{world::load_theatre("white_sands")};
  for(auto const &[size, video] : {configuration{{320, 240}, render::video_mode::ega_low}, configuration{{640, 350}, render::video_mode::ega},
                                   configuration{{1280, 700}, render::video_mode::ega}, configuration{{800, 600}, render::video_mode::ega}}) {
    for(bool const in_cockpit : {true, false}) {
      game::session session{geometry, world::load_theatre("white_sands")};
      graphics::instrument_telemetry const telemetry{
        .aircraft{session.craft()},
        .controls{},
      };
      graphics::scene_settings settings;
      settings.resolution = size;
      settings.renderer = graphics::renderer_kind::gpu;
      finishing_backend layer{false};
      finishing_backend cockpit{true};
      graphics::scene_renderer by_layer{geometry, mask, video};
      graphics::scene_renderer by_cockpit{geometry, mask, video};
      graphics::camera eye{
        .position{-510'000, -8'000, 5'000},
        .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
      };
      eye.cockpit = eye.rear_view = in_cockpit;
      eye.gunsight = true;
      maths::random_source layer_random{7};
      maths::random_source cockpit_random{7};
      for(auto *const renderer : {&by_layer, &by_cockpit}) {
        renderer->configure(settings);
        renderer->finish_on_gpu(true);
      }
      by_layer.attach(&layer);
      by_cockpit.attach(&cockpit);
      by_layer.initialise(eye.position, layer_random);
      by_cockpit.initialise(eye.position, cockpit_random);
      auto const *const panel{in_cockpit ? &telemetry : nullptr};
      render::framebuffer layer_frame;
      render::framebuffer cockpit_frame;
      unsigned int view_pixels{0};
      for(unsigned int frame{0}; frame != 4; ++frame) {
        // Two frames fading, then two in the palette's cycling, which colours index 0 too.
        eye.palette_brightness = static_cast<uint8_t>(frame < 2 ? 255 - frame * 100 : 255);
        eye.palette_phase = {static_cast<uint16_t>(frame < 2 ? 0 : 0x8000), static_cast<uint16_t>(frame < 2 ? 0 : 0x3000 * frame), 0};
        eye.position.x -= 2'000;
        require(by_layer.render_kept(theatre, eye, frame, static_cast<uint16_t>(frame * 30), layer_random, layer_frame, panel),
                "a frame the layer's backend keeps was drawn at once");
        require(by_cockpit.render_kept(theatre, eye, frame, static_cast<uint16_t>(frame * 30), cockpit_random, cockpit_frame, panel),
                "a frame the cockpit's backend keeps was drawn at once");
        require(by_layer.read_kept(layer_frame) && by_cockpit.read_kept(cockpit_frame), "a kept frame could not be read back");
        require(same_finish(layer_frame, cockpit_frame), "the cockpit a backend drew itself differs from the processor's layer");
        require(layer_random.seed() == cockpit_random.seed(), "drawing the cockpit on the backend changed the simulation's numbers");
        require(cockpit.gunsight_pixels > 0, "the gunsight was not drawn");
        view_pixels = static_cast<unsigned int>(std::ranges::count_if(cockpit_frame.pixels, [](render::rgba_pixel const &pixel){return pixel.alpha == 0;}));
      }
      require(layer.layers == 4 && layer.cockpits == 0, "a backend that does not draw the cockpit was handed it");
      require(cockpit.cockpits == 4 && cockpit.layers == 0, "a backend that draws the cockpit was handed the layer");
      std::cout << size.width << 'x' << size.height << (in_cockpit ? " in the cockpit" : " on foot") << ": four frames finished as the layer shows them, the gunsight "
                << cockpit.gunsight_pixels << " pixels, the views " << view_pixels << '\n';
    }
  }
  // Sharp instruments draw the needles over the panel at the frame's resolution: the layer then shows them.
  game::session session{geometry, world::load_theatre("white_sands")};
  graphics::instrument_telemetry const telemetry{
    .aircraft{session.craft()},
    .controls{},
  };
  graphics::scene_settings sharp;
  sharp.resolution = {640, 350};
  sharp.renderer = graphics::renderer_kind::gpu;
  sharp.sharp_instruments = true;
  finishing_backend cockpit{true};
  graphics::scene_renderer renderer{geometry, mask};
  renderer.configure(sharp);
  renderer.finish_on_gpu(true);
  renderer.attach(&cockpit);
  graphics::camera const eye{
    .position{-510'000, -8'000, 5'000},
    .attitude{.heading{32'768}, .pitch{0}, .roll{0}},
  };
  maths::random_source random{7};
  renderer.initialise(eye.position, random);
  render::framebuffer frame;
  require(renderer.render_kept(theatre, eye, 0, 0, random, frame, &telemetry), "a frame with sharp instruments was drawn at once");
  require(cockpit.layers == 1 && cockpit.cockpits == 0, "a backend was handed the cockpit to draw under sharp instruments");
  std::cout << "With sharp instruments, the backend is handed the layer\n";
}

} // anonymous namespace

int main() try {
  gunsight_checks();
  cockpit_checks();
  std::cout << "Backend cockpit checks passed\n";
  return EXIT_SUCCESS;
} catch(std::exception const &error) {
  std::cerr << error.what() << '\n';
  return EXIT_FAILURE;
}
