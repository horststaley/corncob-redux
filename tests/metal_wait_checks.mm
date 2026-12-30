// The Metal renderer's and the iOS screen's waits on a real graphics chip that doesn't finish: work on their queue waits
// for an event that the check signals only when it is done, so that completions really don't come until then.
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include "game/session.h"
#include "graphics/scene.h"
#include "metal/chip_watch.h"
#include "metal/metal_support.h"
#include "metal/world_renderer.h"
#include "metal_presenter.h"
#include "phone_app.h"
#include "resources/assets.h"
#include "resources/cockpit_mask.h"
#include "world/theatre_catalog.h"

// In place of phone_app.cpp's, which would bring the whole app with it: the frame on all of the area.
std::optional<corncob::ios::frame_area> corncob::ios::place_frame(frame_area const &area, render::video_size, bool) {
  return area;
}

namespace {

namespace graphics = corncob::graphics;
namespace metal = corncob::metal;
namespace render = corncob::render;
namespace resources = corncob::resources;
namespace world = corncob::world;

// The limit of the waits that are to run out, while the chip is stalled.
double constexpr limit{1};
// That of all others, which no Mac is too slow for: one that runs out, runs out for a fault.
double constexpr patience{60};
// How often a call that is to wait for nothing is made: if each did wait, they would take this many limits.
unsigned int constexpr times{20};

void require(bool const value, std::string const &message) {
  if(!value) throw std::runtime_error{message};
}

double now() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double seconds_of(auto const &work) {
  double const began{now()};
  work();
  return now() - began;
}

// Keeps the queue from finishing anything given to it from now on, until let go.
class stall {
private:
  id<MTLSharedEvent> event;

public:
  explicit stall(id<MTLCommandQueue> const queue) : event{[queue.device newSharedEvent]} {
    id<MTLCommandBuffer> const commands{metal::command_buffer(queue)};
    require(event != nil, "no event to stall the chip with");
    [commands encodeWaitForEvent:event value:1];
    [commands commit];
  }
  ~stall() {
    let_go();
  }
  stall(stall const &) = delete;
  stall &operator=(stall const &) = delete;
  void let_go() {
    event.signaledValue = 1;
  }
};

void ran_out_once(metal::chip_watch &watch, std::string const &wait) {
  auto const notes{watch.take_notes()};
  require(notes.size() == 1 && notes.front().starts_with("state=late wait=" + wait + " waited="), "not one note of the wait for " + wait + " that ran out");
  require(watch.behind(now()), "the chip isn't behind once the wait for " + wait + " ran out");
}

void comes_back(metal::chip_watch &watch) {
  double const until{now() + patience};
  while(watch.behind(now())) {
    require(now() < until, "the chip, let go, didn't come back");
    std::this_thread::sleep_for(std::chrono::milliseconds{1});
  }
  auto const notes{watch.take_notes()};
  require(notes.size() == 1 && notes.front().starts_with("state=back after="), "not one note of the chip's return");
}

void set_limit(metal::chip_watch &watch, double const seconds) {
  /// The watch made anew with this limit, once the chip has completed all that it expects, so that none of that is still to
  /// be waited for. A copy, which shares the count, tells: made to be behind, it stays so while anything is left, but for a
  /// completion just as it is asked. There are fewer of those to come than the answers in a row that are asked for
  double const until{now() + patience};
  for(unsigned int done{0}; done != 20;) {
    metal::chip_watch asked{watch};
    asked.ran_out("all", 0, now());
    if(asked.behind(now())) {
      done = 0;
      require(now() < until, "the chip didn't complete all it was given");
      std::this_thread::sleep_for(std::chrono::milliseconds{1});
    } else {
      ++done;
    }
  }
  require(watch.take_notes().empty(), "a wait ran out with the chip not stalled");
  watch = metal::chip_watch{seconds};
}

void waits_for_nothing(auto const &work, std::string const &message) {
  /// Work that gives whether the chip took it, which one that is behind doesn't, nor is it waited for
  bool taken{false};
  double const took{seconds_of([&]{for(unsigned int i{0}; i != times; ++i) taken = work() || taken;})};
  require(!taken && took < times * limit / 2, message);
}

void finish(id<MTLCommandQueue> const queue) {
  id<MTLCommandBuffer> const last{metal::command_buffer(queue)};
  [last commit];
  [last waitUntilCompleted];
}

void arena_checks(id<MTLDevice> const device) {
  /// With each buffer in use, a frame's uploads take none, and what is in them reaches the chip as it was put
  id<MTLCommandQueue> const queue{[device newCommandQueue]};
  metal::chip_watch watch{limit};
  metal::upload_arena arena{device, &watch};
  std::size_t constexpr size{4096};
  std::array<id<MTLBuffer>, 3> taken{};
  std::array<id<MTLBuffer>, 3> results{};
  stall stuck{queue};
  auto pattern{[](unsigned int const frame){return std::vector<std::byte>(size, static_cast<std::byte>(frame + 1));}};
  for(unsigned int frame{0}; frame != taken.size(); ++frame) {
    require(arena.begin(), "a free buffer wasn't taken");
    auto const put{arena.put(pattern(frame))};
    taken[frame] = put.first;
    results[frame] = [device newBufferWithLength:size options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> const commands{metal::command_buffer(queue)};
    id<MTLBlitCommandEncoder> const blit{[commands blitCommandEncoder]};
    [blit copyFromBuffer:put.first sourceOffset:put.second toBuffer:results[frame] destinationOffset:0 size:size];
    [blit endEncoding];
    arena.end(commands);
    [commands commit];
  }
  require(taken[0] != taken[1] && taken[1] != taken[2] && taken[0] != taken[2], "a buffer in use was taken");
  bool begun{true};
  double const waited{seconds_of([&]{begun = arena.begin();})};
  require(!begun && waited >= limit * 0.9, "uploads began with every buffer in use, or didn't wait for one");
  ran_out_once(watch, "buffers");
  waits_for_nothing([&]{return arena.begin();}, "a chip already behind is waited for");
  bool refused{false};
  try {
    arena.put(pattern(9));
  } catch(std::logic_error const &) {
    refused = true;
  }
  require(refused, "uploads were taken after the wait for a buffer ran out");
  stuck.let_go();
  finish(queue);
  comes_back(watch);
  set_limit(watch, patience);
  for(unsigned int frame{0}; frame != results.size(); ++frame) {
    require(std::memcmp(results[frame].contents, pattern(frame).data(), size) == 0, "a buffer in use was written");
  }
  require(arena.begin() && arena.put(pattern(3)).first == taken[0], "the buffers aren't taken in turn after a wait that ran out");
  id<MTLCommandBuffer> const commands{metal::command_buffer(queue)};
  arena.end(commands);
  [commands commit];
}

void late_completion_checks(id<MTLDevice> const device) {
  /// A completion that comes once the wait, and the watch, have gone touches neither
  id<MTLCommandQueue> const queue{[device newCommandQueue]};
  stall stuck{queue};
  {
    metal::chip_watch watch{limit};
    require(!metal::commit_and_wait(metal::command_buffer(queue), &watch, "views"), "stalled commands completed");
    ran_out_once(watch, "views");
  }
  stuck.let_go();
  finish(queue);
}

// White Sands on short final from the cockpit, drawn and finished on the chip a frame at a time.
class flight {
private:
  resources::geometry_bank geometry{resources::engine_data_asset()};
  resources::cockpit_mask cockpit{resources::decode_cockpit_mask(resources::cockpit_asset())};
  graphics::scene_renderer scene{geometry, cockpit, render::video_mode::ega};
  corncob::game::session session{geometry, world::load_theatre("white_sands")};
  corncob::maths::random_source random{7};
  graphics::camera eye{.position{-510'000, -8'000, 5'000}, .attitude{.heading{32'768}, .pitch{0}, .roll{0}}};
  unsigned int frame{0};

public:
  std::unique_ptr<metal::world_renderer> renderer;
  render::framebuffer output;

  flight(id<MTLDevice> const device, id<MTLCommandQueue> const queue, metal::chip_watch *const watch) :
    renderer{std::make_unique<metal::world_renderer>((__bridge void *)device, (__bridge void *)queue, watch)} {
    graphics::scene_settings settings;
    settings.resolution = {640, 350};
    settings.renderer = graphics::renderer_kind::gpu;
    settings.haze = settings.glow = settings.smooth_edges = settings.aircraft_shadows = true;
    scene.configure(settings);
    scene.attach(renderer.get());
    scene.finish_on_gpu(true);
    scene.initialise(eye.position, random);
  }
  // Whether the chip took the next frame, rather than dropped it.
  bool draw() {
    graphics::instrument_telemetry const telemetry{.aircraft{session.craft()}, .controls{}};
    require(scene.render_kept(session.world(), eye, frame, static_cast<uint16_t>(frame * 30), random, output, &telemetry), "the processor drew the frame: " + renderer->failure());
    ++frame;
    return !renderer->take_dropped();
  }
  // Whether it was drawn, read back at once: finished on the chip, or only its views.
  bool draw_and_read(bool const finished) {
    scene.finish_on_gpu(finished);
    graphics::instrument_telemetry const telemetry{.aircraft{session.craft()}, .controls{}};
    scene.render(session.world(), eye, frame, static_cast<uint16_t>(frame * 30), random, output, &telemetry);
    scene.finish_on_gpu(true);
    require(renderer->failure().empty(), "the renderer failed: " + renderer->failure());
    ++frame;
    return !renderer->take_dropped();
  }
  bool read() {
    require(scene.read_kept(output), "the frame couldn't be read back: " + renderer->failure());
    return !renderer->take_dropped();
  }
  void close() {
    scene.attach(nullptr);
    renderer.reset();
  }
};

void renderer_checks(id<MTLDevice> const device) {
  /// Beside a flight whose chip is never stalled: frames are dropped without the renderer failing, and once the chip is
  /// back the pictures are the same again
  id<MTLCommandQueue> const queue{[device newCommandQueue]};
  metal::chip_watch watch{patience};
  flight stalled{device, queue, &watch};
  flight free{device, [device newCommandQueue], nullptr};
  auto same{[&](std::string const &when){
    require(stalled.read() && free.read(), "a frame wasn't read back " + when);
    require(std::memcmp(stalled.output.pixels.data(), free.output.pixels.data(), free.output.pixels.size() * sizeof(render::rgba_pixel)) == 0, "the pictures differ " + when);
  }};
  // The first frame may take long: the chip's first use of the shaders.
  bool first{false};
  double const taken_by_first{seconds_of([&]{first = stalled.draw() && stalled.read();})};
  std::cout << "The first frame took " << taken_by_first << " s" << std::endl;
  require(first && free.draw(), "a frame was dropped before the chip was stalled");
  same("before the stall");
  set_limit(watch, limit);
  {
    stall stuck{queue};
    unsigned int drawn{0};
    bool dropped{false};
    double longest{0};
    while(!dropped) {
      require(++drawn < 5, "a stuck chip took every frame");
      longest = std::max(longest, seconds_of([&]{dropped = !stalled.draw();}));
      free.draw();
    }
    require(longest >= limit * 0.9, "the frame was dropped without waiting for the chip");
    ran_out_once(watch, "buffers");
    waits_for_nothing([&]{return stalled.draw();}, "a chip already behind is waited for to draw");
    for(unsigned int i{0}; i != times; ++i) free.draw();
    stuck.let_go();
    comes_back(watch);
  }
  set_limit(watch, patience);
  require(stalled.draw() && free.draw(), "a frame was dropped after the chip came back");
  same("after the stall");
  set_limit(watch, limit);
  {
    stall stuck{queue};
    require(!stalled.read(), "a stuck chip read the frame back");
    ran_out_once(watch, "readback");
    stuck.let_go();
    comes_back(watch);
  }
  set_limit(watch, patience);
  same("after a readback that ran out");
  set_limit(watch, limit);
  {
    stall stuck{queue};
    require(!stalled.draw_and_read(false), "a stuck chip drew the views");
    free.draw_and_read(false);
    ran_out_once(watch, "views");
    stuck.let_go();
    comes_back(watch);
  }
  set_limit(watch, patience);
  require(stalled.draw() && free.draw(), "a frame was dropped after views that ran out");
  same("after views that ran out");
  set_limit(watch, limit);
  {
    // One buffer left: the frame's views are taken, its finishing is dropped, and there is then no frame to read back.
    stall stuck{queue};
    require(stalled.draw(), "a frame was dropped with buffers free");
    free.draw();
    require(!stalled.draw_and_read(true), "a stuck chip finished a frame");
    free.draw_and_read(true);
    ran_out_once(watch, "buffers");
    stuck.let_go();
    comes_back(watch);
  }
  set_limit(watch, patience);
  require(stalled.draw() && free.draw(), "a frame was dropped after a finishing that ran out");
  same("after a finishing that ran out");
  set_limit(watch, limit);
  // Closed while the chip is stuck, with a frame of its own on it.
  stall stuck{queue};
  stalled.draw();
  double const closing{seconds_of([&]{stalled.close();})};
  // That it ended at all, the chip still being stuck, shows that it doesn't wait for good.
  require(closing >= limit * 0.9, "closing with the chip stuck didn't wait for it");
  ran_out_once(watch, "closing");
  stuck.let_go();
  finish(queue);
}

void presenter_checks(id<MTLDevice> const device) {
  /// The screen's textures go round once while the chip is stuck, and no further
  id<MTLCommandQueue> const queue{[device newCommandQueue]};
  metal::chip_watch watch{limit};
  CAMetalLayer *const layer{[CAMetalLayer layer]};
  layer.drawableSize = CGSizeMake(64, 64);
  corncob::ios::metal_presenter presenter{device, queue, layer, &watch};
  render::framebuffer const picture{.width{64}, .height{64}, .pixels{std::vector<render::rgba_pixel>(64 * 64)}};
  auto present{[&]{return presenter.present(&picture, nil, {0, 0}, nullptr, {0, 0, 64, 64}, false);}};
  stall stuck{queue};
  for(unsigned int frame{0}; frame != 3; ++frame) present();
  require(watch.take_notes().empty(), "a texture free to show was waited for");
  bool shown{true};
  double const waited{seconds_of([&]{shown = present();})};
  require(!shown && waited >= limit * 0.9, "a frame was shown with every texture in use, or didn't wait for one");
  ran_out_once(watch, "screen");
  waits_for_nothing(present, "a chip already behind is waited for to show a frame");
  stuck.let_go();
  finish(queue);
  comes_back(watch);
  set_limit(watch, patience);
  for(unsigned int frame{0}; frame != 6; ++frame) present();
  require(!watch.behind(now()) && watch.take_notes().empty(), "the screen's textures aren't all free again");
  finish(queue);
}

} // anonymous namespace

int main() {
  @autoreleasepool {
    try {
      id<MTLDevice> const device{MTLCreateSystemDefaultDevice()};
      require(device != nil, "this Mac has no Metal device");
      std::cout << "Metal device: " << device.name.UTF8String << std::endl;
      arena_checks(device);
      late_completion_checks(device);
      renderer_checks(device);
      presenter_checks(device);
      std::cout << "The waits ran out, nothing in use was taken, and the pictures are the same after" << std::endl;
    } catch(std::exception const &error) {
      std::cerr << error.what() << std::endl;
      return EXIT_FAILURE;
    }
  }
  return EXIT_SUCCESS;
}
