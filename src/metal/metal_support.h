#pragma once

// What the Metal renderer's Objective-C++ sources share; never included by C++ alone.
#import <Metal/Metal.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "graphics/raster.h"
#include "graphics/world_backend.h"
#include "metal/chip_watch.h"
#include "render/framebuffer.h"

// The shaders' sources, embedded when the game is built: UTF-8 text, ending in a null character.
extern unsigned char const corncob_metal_world_shaders[];
extern unsigned char const corncob_metal_finisher_shaders[];

namespace corncob::metal {

// Compiles a library of shaders from source, rounding exactly: no fast maths. Throws std::runtime_error saying why not.
id<MTLLibrary> compile_library(id<MTLDevice> device, unsigned char const *source, NSDictionary<NSString *, NSObject *> *macros);
id<MTLFunction> function(id<MTLLibrary> library, char const *name);
std::string describe(NSError *error);
// Why the step failed, as the chip's work for it ended in this error: its number first, which tells a time-out from the rest.
std::string failed(std::string const &step, NSError *error);
// A command buffer from the queue. Throws std::runtime_error if Metal gives none, whose messages would all do nothing.
id<MTLCommandBuffer> command_buffer(id<MTLCommandQueue> queue);
// An encoder just begun. Throws std::runtime_error if Metal began none, whose commands would all do nothing.
template<typename encoder> encoder checked_encoder(encoder const begun) {
  if(!begun) throw std::runtime_error{"the Metal renderer could not begin encoding"};
  return begun;
}

// Waits for a semaphore that a completion handler signals, for as long as the watch allows, telling it by the wait's name
// if that runs out; or for good, without a watch. Whether it was signalled: if not, nothing the chip may use is free.
bool wait_for_chip(dispatch_semaphore_t signalled, chip_watch *watch, char const *wait);
// Commits the commands and waits for them, in the same way. Whether they have completed, with or without an error.
bool commit_and_wait(id<MTLCommandBuffer> commands, chip_watch *watch, char const *wait);

// A texture made, or made again, at a size; private to the GPU, which draws into and reads it.
id<MTLTexture> make_texture(id<MTLDevice> device, MTLPixelFormat format, render::video_size size, MTLTextureUsage usage);

// The bytes a frame hands the GPU, in one of a few buffers taken in turn, each reused once the GPU is done with the
// frame that filled it.
class upload_arena {
private:
  static unsigned int constexpr count{3};
  id<MTLDevice> device;
  chip_watch *watch;
  std::array<id<MTLBuffer>, count> buffers{};
  std::size_t used{0};
  unsigned int current{0};
  dispatch_semaphore_t free;
  bool open{false};

public:
  // Its waits are the watch's to limit, or have no limit without one.
  explicit upload_arena(id<MTLDevice> device, chip_watch *watch = nullptr);
  ~upload_arena();
  upload_arena(upload_arena const &) = delete;
  upload_arena &operator=(upload_arena const &) = delete;
  // Starts a frame's uploads, waiting for the GPU to be done with the buffer it takes; false, with nothing begun or taken,
  // if that wait ran out.
  bool begin();
  // Copies the bytes in, returning where they are; the buffer stays the frame's.
  std::pair<id<MTLBuffer>, NSUInteger> put(void const *bytes, std::size_t size);
  template<typename value_type> std::pair<id<MTLBuffer>, NSUInteger> put(std::span<value_type const> values) {return put(values.data(), values.size_bytes());}
  template<typename value_type> std::pair<id<MTLBuffer>, NSUInteger> put(std::vector<value_type> const &values) {return put(values.data(), values.size() * sizeof(value_type));}
  // Ends the frame's uploads, freeing its buffer once the command buffer completes.
  void end(id<MTLCommandBuffer> commands);
};

// Why a command buffer failed, noted when it completes, for the next call to report. The note is shared with the
// completion handlers, which may run after the renderer that watched them has gone.
class failure_note {
private:
  struct noted {
    std::mutex lock;
    std::string reason;
  };
  std::shared_ptr<noted> shared{std::make_shared<noted>()};

public:
  void watch(id<MTLCommandBuffer> commands, char const *step);
  void check();
};

// Finishes a frame on the GPU from the views the world renderer kept there, as gpu::frame_finisher does.
class frame_finisher {
public:
  struct view {
    graphics::clip_rectangle bounds;
    double pixel_scale;
    bool glowing;
  };
  // What the world renderer kept of a frame's views: textures the frame's size, each nil where it kept none.
  struct kept_views {
    render::video_size size{0, 0};
    id<MTLTexture> colour{nil};                                                // RGBA8; the alpha is how much shows through the clouds, while veiled.
    id<MTLTexture> depths{nil};                                                // R32Float, the reciprocal depth.
    id<MTLTexture> indices{nil};                                               // R8, the palette index.
    id<MTLTexture> glow{nil};                                                  // R8, the glow out of 255.
    std::vector<view> views;
    bool veiled{false};
  };

  frame_finisher(id<MTLDevice> device, id<MTLBuffer> linear_levels);
  // Encodes the frame's finishing into the command buffer, with uploads from the arena.
  void finish(id<MTLCommandBuffer> commands, upload_arena &arena, kept_views const &kept, graphics::frame_finish const &finish);
  // The last frame finished, whose first row is the frame's top, and its size.
  id<MTLTexture> texture() const noexcept {return composed;}
  render::video_size size() const noexcept {return frame;}
  // Reads it back into the output, which takes its size, waiting for the queue; false, its pixels not the frame's, if that
  // wait ran out. Should it fail later still, the note has why.
  bool read(id<MTLCommandQueue> queue, render::framebuffer &output, chip_watch *watch, failure_note &failures);

private:
  enum program_kind : unsigned int {
    shadow_strength_program,
    shadow_first_program,
    resolve_program,
    accumulate_program,
    downsample_program,
    prefix_program,
    spread_program,
    combine_program,
    compose_program,
    apply_program,
    program_count,
  };
  id<MTLDevice> device;
  id<MTLBuffer> linear_levels;
  std::array<id<MTLRenderPipelineState>, program_count> programs{};
  id<MTLDepthStencilState> first_shadow{nil};
  id<MTLDepthStencilState> no_depth{nil};
  render::video_size frame{0, 0};
  id<MTLTexture> strengths{nil};
  id<MTLTexture> firsts{nil};
  id<MTLTexture> first_depth{nil};
  id<MTLTexture> lit{nil};
  id<MTLTexture> layer{nil};
  id<MTLTexture> composed{nil};
  std::vector<render::rgba_pixel> uploaded;
  render::video_size grid{0, 0};
  id<MTLTexture> tight{nil};
  id<MTLTexture> wide{nil};
  id<MTLTexture> blurred{nil};
  id<MTLTexture> prefix{nil};
  id<MTLTexture> added{nil};

  void resize(render::video_size size);
  void resize_grid(render::video_size size);
  void shadows(id<MTLCommandBuffer> commands, upload_arena &arena, kept_views const &kept, graphics::frame_finish const &finish);
  void bloom(id<MTLCommandBuffer> commands, upload_arena &arena, kept_views const &kept, view const &glowing, std::span<float const> levels);
  void upload_layer(id<MTLCommandBuffer> commands, upload_arena &arena, render::framebuffer const &source);
};

} // namespace corncob::metal
