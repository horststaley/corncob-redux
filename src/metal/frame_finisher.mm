#include <algorithm>
#include <cmath>
#include <cstring>
#include "graphics/full_colour.h"
#include "graphics/ground_shadow.h"
#include "metal/metal_support.h"

#if !__has_feature(objc_arc)
#error "the Metal renderer is compiled with automatic reference counting"
#endif

namespace corncob::metal {

namespace {

// Glow's running sums are kept at every this many cells, as gpu::frame_finisher keeps them.
int constexpr chunk{16};

// Must match finisher_shaders.metal's.
struct alignas(16) finish_uniforms {
  int32_t bounds[4];
  int32_t cells[4];
  float frame_size[4];
  uint32_t zero_bits;
  uint32_t veiled;
  uint32_t first;
  uint32_t palette;
  uint32_t shadowing;
  uint32_t full_colour;
  uint32_t kept_light;
  uint32_t shadow_levels;
  int32_t shade_index;
  int32_t cell;
  float per_pixel;
  uint32_t down;
  int32_t extent;
  int32_t chunk;
  int32_t radius;
  float scale;
  int32_t curve_size;
  float gain;
  float tight_share;
  float wide_share;
  float steps;
  int32_t last_column;
  int32_t padding[2];
};
static_assert(sizeof(finish_uniforms) == 144);
static_assert(sizeof(graphics::shadow_fragment) == 12 && offsetof(graphics::shadow_fragment, nearest) == 4 && offsetof(graphics::shadow_fragment, data) == 8);

struct program_source {
  char const *vertex;
  char const *fragment;
  MTLPixelFormat format;
};

// A pass drawing into a texture alone, from its first pixel, size wide and high; the encoder is returned to bind and draw.
id<MTLRenderCommandEncoder> pass_into(id<MTLCommandBuffer> const commands, id<MTLTexture> const target, render::video_size const size, bool const keep_contents) {
  MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
  pass.colorAttachments[0].texture = target;
  pass.colorAttachments[0].loadAction = keep_contents ? MTLLoadActionLoad : MTLLoadActionDontCare;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  id<MTLRenderCommandEncoder> const encoder{checked_encoder([commands renderCommandEncoderWithDescriptor:pass])};
  MTLViewport const viewport{0, 0, static_cast<double>(size.width), static_cast<double>(size.height), 0, 1};
  [encoder setViewport:viewport];
  return encoder;
}

void fullscreen(id<MTLRenderCommandEncoder> const encoder) {
  [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  [encoder endEncoding];
}

} // anonymous namespace

frame_finisher::frame_finisher(id<MTLDevice> const device, id<MTLBuffer> const linear_levels) : device{device}, linear_levels{linear_levels} {
  /// Rounds exactly as the processor does, fusing multiply-adds where it fuses them
  id<MTLLibrary> const library{compile_library(device, corncob_metal_finisher_shaders, @{@"FUSED": graphics::glow_spread::fused ? @1 : @0})};
  std::array<program_source, program_count> const sources{{
    {"shadow_vertex", "shadow_fragment_main", MTLPixelFormatR16Float},
    {"shadow_vertex", "shadow_fragment_main", MTLPixelFormatR16Float},
    {"finish_fullscreen", "resolve_shadows", MTLPixelFormatRGBA8Unorm},
    {"finish_fullscreen", "accumulate_glow", MTLPixelFormatRGBA32Float},
    {"finish_fullscreen", "downsample_glow", MTLPixelFormatRGBA32Float},
    {"finish_fullscreen", "prefix_sums", MTLPixelFormatRGBA32Float},
    {"finish_fullscreen", "spread_glow", MTLPixelFormatRGBA32Float},
    {"finish_fullscreen", "combine_glow", MTLPixelFormatRGBA8Unorm},
    {"finish_fullscreen", "compose_layer", MTLPixelFormatRGBA8Unorm},
    {"finish_fullscreen", "apply_glow", MTLPixelFormatRGBA8Unorm},
  }};
  for(unsigned int kind{0}; kind != program_count; ++kind) {
    MTLRenderPipelineDescriptor *const descriptor{[MTLRenderPipelineDescriptor new]};
    descriptor.vertexFunction = function(library, sources[kind].vertex);
    descriptor.fragmentFunction = function(library, sources[kind].fragment);
    descriptor.colorAttachments[0].pixelFormat = sources[kind].format;
    if(kind == shadow_strength_program) {
      // The strongest shadow on each pixel.
      auto *const target{descriptor.colorAttachments[0]};
      target.blendingEnabled = YES;
      target.rgbBlendOperation = MTLBlendOperationMax;
      target.alphaBlendOperation = MTLBlendOperationMax;
      target.sourceRGBBlendFactor = target.destinationRGBBlendFactor = MTLBlendFactorOne;
      target.sourceAlphaBlendFactor = target.destinationAlphaBlendFactor = MTLBlendFactorOne;
    }
    if(kind == shadow_first_program) descriptor.depthAttachmentPixelFormat = MTLPixelFormatDepth16Unorm;
    if(kind == shadow_strength_program || kind == shadow_first_program) descriptor.inputPrimitiveTopology = MTLPrimitiveTopologyClassPoint;
    NSError *error{nil};
    programs[kind] = [device newRenderPipelineStateWithDescriptor:descriptor error:&error];
    if(!programs[kind]) throw std::runtime_error{std::string{"a Metal frame-finishing pipeline could not be made for "} + sources[kind].fragment + ": " + describe(error)};
  }
  // The first shadow on each pixel, by depth alone: every one at the same depth, so the first drawn stays.
  MTLDepthStencilDescriptor *const first{[MTLDepthStencilDescriptor new]};
  first.depthCompareFunction = MTLCompareFunctionLess;
  first.depthWriteEnabled = YES;
  first_shadow = [device newDepthStencilStateWithDescriptor:first];
  no_depth = [device newDepthStencilStateWithDescriptor:[MTLDepthStencilDescriptor new]];
}

void frame_finisher::resize(render::video_size const size) {
  if(size.width == frame.width && size.height == frame.height) return;
  auto const drawn{MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead};
  strengths = make_texture(device, MTLPixelFormatR16Float, size, drawn);
  firsts = make_texture(device, MTLPixelFormatR16Float, size, drawn);
  first_depth = make_texture(device, MTLPixelFormatDepth16Unorm, size, MTLTextureUsageRenderTarget);
  lit = make_texture(device, MTLPixelFormatRGBA8Unorm, size, drawn);
  layer = make_texture(device, MTLPixelFormatRGBA8Unorm, size, MTLTextureUsageShaderRead);
  composed = make_texture(device, MTLPixelFormatRGBA8Unorm, size, drawn);
  uploaded.clear();
  frame = size;
}

void frame_finisher::resize_grid(render::video_size const size) {
  if(size.width <= grid.width && size.height <= grid.height) return;
  grid = {std::max(size.width, grid.width), std::max(size.height, grid.height)};
  auto const drawn{MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead};
  for(id<MTLTexture> __strong *const texture : {&tight, &wide, &blurred, &prefix}) *texture = make_texture(device, MTLPixelFormatRGBA32Float, grid, drawn);
  added = make_texture(device, MTLPixelFormatRGBA8Unorm, grid, drawn);
}

void frame_finisher::shadows(id<MTLCommandBuffer> const commands, upload_arena &arena, kept_views const &kept, graphics::frame_finish const &finish) {
  /// The strongest shadow on each pixel, by blending each at most, then the first, by its depth alone
  auto const shadows{arena.put(finish.shadows)};
  finish_uniforms uniforms{};
  uniforms.veiled = kept.veiled ? 1 : 0;
  uniforms.palette = finish.full_colour ? 0 : 1;
  uniforms.frame_size[0] = static_cast<float>(kept.size.width);
  uniforms.frame_size[1] = static_cast<float>(kept.size.height);
  auto const count{static_cast<NSUInteger>(finish.shadows.size())};
  auto draw{[&](id<MTLRenderCommandEncoder> const encoder, program_kind const kind){
    MTLViewport const viewport{0, 0, static_cast<double>(kept.size.width), static_cast<double>(kept.size.height), 0, 1};
    [encoder setViewport:viewport];
    [encoder setRenderPipelineState:programs[kind]];
    [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    [encoder setVertexBuffer:shadows.first offset:shadows.second atIndex:1];
    [encoder setFragmentTexture:kept.depths atIndex:0];
    [encoder setFragmentTexture:kept.colour atIndex:1];
    if(count != 0) [encoder drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:count];
    [encoder endEncoding];
  }};
  if(finish.full_colour) {
    MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
    pass.colorAttachments[0].texture = strengths;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    uniforms.first = 0;
    draw(checked_encoder([commands renderCommandEncoderWithDescriptor:pass]), shadow_strength_program);
  }
  MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
  pass.colorAttachments[0].texture = firsts;
  pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  pass.depthAttachment.texture = first_depth;
  pass.depthAttachment.loadAction = MTLLoadActionClear;
  pass.depthAttachment.clearDepth = 1.0;
  pass.depthAttachment.storeAction = MTLStoreActionDontCare;
  uniforms.first = 1;
  id<MTLRenderCommandEncoder> const encoder{checked_encoder([commands renderCommandEncoderWithDescriptor:pass])};
  [encoder setDepthStencilState:first_shadow];
  draw(encoder, shadow_first_program);
}

void frame_finisher::bloom(id<MTLCommandBuffer> const commands, upload_arena &arena, kept_views const &kept, view const &glowing, std::span<float const> const levels) {
  /// colour_target::bloom over the whole view, whose grid of cells starts at its corner, as gpu::frame_finisher::bloom
  /// spreads it
  auto const &bounds{glowing.bounds};
  int const cell{std::max(1, static_cast<int>(std::lround(glowing.pixel_scale)))};
  int const width{bounds.right - bounds.left};
  int const height{bounds.bottom - bounds.top};
  int const cells_across{(width + cell - 1) / cell};
  int const cells_down{(height + cell - 1) / cell};
  int const halves_across{(cells_across + 1) / 2};
  int const halves_down{(cells_down + 1) / 2};
  resize_grid({static_cast<unsigned int>(cells_across + 1), static_cast<unsigned int>(cells_down + 1)});
  render::video_size const cells{static_cast<unsigned int>(cells_across), static_cast<unsigned int>(cells_down)};
  render::video_size const halves{static_cast<unsigned int>(halves_across), static_cast<unsigned int>(halves_down)};
  finish_uniforms uniforms{};
  uniforms.bounds[0] = bounds.left;
  uniforms.bounds[1] = bounds.top;
  uniforms.bounds[2] = bounds.right;
  uniforms.bounds[3] = bounds.bottom;
  uniforms.cells[0] = cells_across;
  uniforms.cells[1] = cells_down;
  uniforms.cells[2] = halves_across;
  uniforms.cells[3] = halves_down;
  uniforms.cell = cell;
  uniforms.per_pixel = 1.0f / (255.0f * 65535.0f * static_cast<float>(cell * cell));
  auto start{[&](id<MTLTexture> const target, render::video_size const size, program_kind const kind){
    id<MTLRenderCommandEncoder> const encoder{pass_into(commands, target, size, false)};
    [encoder setRenderPipelineState:programs[kind]];
    [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    return encoder;
  }};
  // Each cell's light, then the wide glow's from it.
  {
    id<MTLRenderCommandEncoder> const encoder{start(tight, cells, accumulate_program)};
    [encoder setFragmentTexture:lit atIndex:0];
    [encoder setFragmentTexture:kept.glow atIndex:1];
    [encoder setFragmentBuffer:linear_levels offset:0 atIndex:2];
    fullscreen(encoder);
  }
  {
    id<MTLRenderCommandEncoder> const encoder{start(wide, halves, downsample_program)};
    [encoder setFragmentTexture:tight atIndex:0];
    fullscreen(encoder);
  }
  // Three box blurs of each, along the rows and then down the columns, each pass from the texture into the spare one
  // and back.
  auto blur{[&](id<MTLTexture> const values, render::video_size const size, int const radius){
    uniforms.scale = 1.0f / static_cast<float>(2 * radius + 1);
    uniforms.radius = radius;
    uniforms.chunk = chunk;
    for(unsigned int repeat{0}; repeat != 3; ++repeat) {
      for(bool const down : {false, true}) {
        id<MTLTexture> const from{down ? blurred : values};
        id<MTLTexture> const to{down ? values : blurred};
        int const length{static_cast<int>(down ? size.height : size.width)};
        int const kept_sums{length / chunk + 1};
        uniforms.down = down ? 1 : 0;
        uniforms.extent = length;
        {
          id<MTLRenderCommandEncoder> const encoder{start(prefix, down ? render::video_size{size.width, static_cast<unsigned int>(kept_sums)}
                                                                      : render::video_size{static_cast<unsigned int>(kept_sums), size.height}, prefix_program)};
          [encoder setFragmentTexture:from atIndex:0];
          fullscreen(encoder);
        }
        id<MTLRenderCommandEncoder> const encoder{start(to, size, spread_program)};
        [encoder setFragmentTexture:from atIndex:0];
        [encoder setFragmentTexture:prefix atIndex:1];
        fullscreen(encoder);
      }
    }
  }};
  blur(tight, cells, graphics::glow_spread::tight_radius);
  blur(wide, halves, graphics::glow_spread::wide_radius / 2);
  // Each cell's glow, by the curve.
  std::vector<float> curve_levels(1024 * 8, levels.empty() ? 0.0f : levels.back());
  std::copy_n(levels.begin(), std::min(levels.size(), curve_levels.size()), curve_levels.begin());
  auto const curve{arena.put(curve_levels)};
  uniforms.curve_size = static_cast<int32_t>(levels.size());
  uniforms.gain = static_cast<float>(graphics::glow_spread::gain);
  uniforms.tight_share = static_cast<float>(graphics::glow_spread::tight_share);
  uniforms.wide_share = static_cast<float>(1.0 - graphics::glow_spread::tight_share);
  uniforms.steps = static_cast<float>(graphics::glow_spread::curve_steps_per_root);
  {
    id<MTLRenderCommandEncoder> const encoder{start(added, cells, combine_program)};
    [encoder setFragmentTexture:tight atIndex:0];
    [encoder setFragmentTexture:wide atIndex:1];
    [encoder setFragmentBuffer:curve.first offset:curve.second atIndex:2];
    fullscreen(encoder);
  }
  // Where each pixel lies between the cells' centres, as bloom places it: each row's cells above and below it and how
  // far down, out of 256, and each column's cell and how far along to the next, out of 65536.
  std::vector<std::array<uint32_t, 4>> row_places(static_cast<size_t>(height));
  for(int y{0}; y != height; ++y) {
    double const v{std::clamp((y + 0.5) / cell - 0.5, 0.0, static_cast<double>(cells_down - 1))};
    auto const above{static_cast<uint32_t>(v)};
    uint32_t const below{std::min(above + 1, static_cast<uint32_t>(cells_down - 1))};
    row_places[static_cast<size_t>(y)] = {above, below, static_cast<uint32_t>(std::lround((v - above) * 256)), 0};
  }
  std::vector<std::array<uint32_t, 4>> column_places(static_cast<size_t>(width), {static_cast<uint32_t>(cells_across - 1), 0, 0, 0});
  auto const step{static_cast<uint32_t>(65536 / cell)};
  int flat_until{width};
  for(int k{0}; k + 1 < cells_across; ++k) {
    double const from{bounds.left + (k + 0.5) * cell};
    int const first{std::max(bounds.left, static_cast<int>(std::ceil(from - 0.5)))};
    int const last{std::min(bounds.right, static_cast<int>(std::ceil(from + cell - 0.5)))};
    auto const start_at{static_cast<uint32_t>(std::lround((first + 0.5 - from) / cell * 65536))};
    if(k == 0) flat_until = first - bounds.left;
    for(int x{first}; x < last; ++x) column_places[static_cast<size_t>(x - bounds.left)] = {static_cast<uint32_t>(k), start_at + static_cast<uint32_t>(x - first) * step, 0, 0};
  }
  for(int x{0}; x < std::min(flat_until, width); ++x) column_places[static_cast<size_t>(x)] = {0, 0, 0, 0};
  auto const rows{arena.put(row_places)};
  auto const columns{arena.put(column_places)};
  uniforms.last_column = cells_across - 1;
  // Over the view, beneath what the processor draws.
  id<MTLRenderCommandEncoder> const encoder{pass_into(commands, composed, frame, true)};
  [encoder setRenderPipelineState:programs[apply_program]];
  [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
  [encoder setFragmentBuffer:rows.first offset:rows.second atIndex:2];
  [encoder setFragmentBuffer:columns.first offset:columns.second atIndex:3];
  [encoder setFragmentTexture:layer atIndex:0];
  [encoder setFragmentTexture:lit atIndex:1];
  [encoder setFragmentTexture:added atIndex:2];
  MTLScissorRect const within{static_cast<NSUInteger>(bounds.left), static_cast<NSUInteger>(bounds.top), static_cast<NSUInteger>(width), static_cast<NSUInteger>(height)};
  [encoder setScissorRect:within];
  fullscreen(encoder);
}

void frame_finisher::upload_layer(id<MTLCommandBuffer> const commands, upload_arena &arena, render::framebuffer const &source) {
  /// Only the rows that changed since the last upload: the panel's needles and the gunsight, mostly
  if(source.width != frame.width || source.height != frame.height || source.pixels.size() != static_cast<size_t>(frame.width) * frame.height) {
    throw std::runtime_error{"what the processor drew does not match the frame"};
  }
  auto const row_bytes{static_cast<size_t>(frame.width) * sizeof(render::rgba_pixel)};
  id<MTLBlitCommandEncoder> blit{nil};
  auto copy{[&](unsigned int const first, unsigned int const end){
    auto const offset{static_cast<size_t>(first) * frame.width};
    auto const staged{arena.put(source.pixels.data() + offset, row_bytes * (end - first))};
    if(!blit) blit = checked_encoder([commands blitCommandEncoder]);
    [blit copyFromBuffer:staged.first sourceOffset:staged.second sourceBytesPerRow:row_bytes sourceBytesPerImage:row_bytes * (end - first)
              sourceSize:MTLSizeMake(frame.width, end - first, 1) toTexture:layer destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, first, 0)];
  }};
  try {
    if(uploaded.size() != source.pixels.size()) {
      copy(0, frame.height);
      uploaded = source.pixels;
    } else {
      unsigned int y{0};
      while(y != frame.height) {
        auto changed{[&](unsigned int const row){
          auto const offset{static_cast<size_t>(row) * frame.width};
          return std::memcmp(source.pixels.data() + offset, uploaded.data() + offset, row_bytes) != 0;
        }};
        if(!changed(y)) {
          ++y;
          continue;
        }
        unsigned int end{y + 1};
        while(end != frame.height && changed(end)) ++end;
        copy(y, end);
        auto const offset{static_cast<size_t>(y) * frame.width};
        std::copy(source.pixels.begin() + static_cast<ptrdiff_t>(offset), source.pixels.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(end) * frame.width),
                  uploaded.begin() + static_cast<ptrdiff_t>(offset));
        y = end;
      }
    }
  } catch(...) {
    // Metal requires the copies' encoder ended, though the frame stops here; what was uploaded is unknown, so the next
    // upload is whole.
    if(blit) [blit endEncoding];
    uploaded.clear();
    throw;
  }
  if(blit) [blit endEncoding];
}

void frame_finisher::finish(id<MTLCommandBuffer> const commands, upload_arena &arena, kept_views const &kept, graphics::frame_finish const &finish) {
  if(!finish.layer) throw std::runtime_error{"a frame to finish on the GPU has nothing drawn by the processor"};
  resize(kept.size);
  bool const shadowing{!finish.shadows.empty()};
  if(shadowing) {
    if(!kept.depths || (!finish.full_colour && !kept.indices)) throw std::runtime_error{"the GPU kept no depth for the frame's shadows"};
    shadows(commands, arena, kept, finish);
  }
  // The shadows' colours, as the processor works them out.
  std::array<render::rgba_pixel, 257 * 4> tone_rows{};
  std::ranges::copy(finish.shadow_floors, tone_rows.begin());
  std::ranges::copy(finish.shadow_blacks, tone_rows.begin() + 257);
  std::ranges::copy(finish.shown, tone_rows.begin() + 2 * 257);
  std::ranges::copy(finish.shaded, tone_rows.begin() + 3 * 257);
  auto const tones{arena.put(tone_rows.data(), sizeof(tone_rows))};
  finish_uniforms uniforms{};
  uniforms.shadowing = shadowing ? 1 : 0;
  uniforms.full_colour = finish.full_colour ? 1 : 0;
  uniforms.veiled = kept.veiled ? 1 : 0;
  uniforms.kept_light = graphics::ground_shadow::kept_light;
  uniforms.shadow_levels = graphics::ground_shadow::levels;
  uniforms.shade_index = graphics::ground_shadow::shade;
  {
    id<MTLRenderCommandEncoder> const encoder{pass_into(commands, lit, frame, false)};
    [encoder setRenderPipelineState:programs[resolve_program]];
    [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    [encoder setFragmentBuffer:tones.first offset:tones.second atIndex:2];
    [encoder setFragmentTexture:kept.colour atIndex:0];
    // Without shadows, these are never read, but each argument must still be bound.
    [encoder setFragmentTexture:shadowing ? strengths : kept.colour atIndex:1];
    [encoder setFragmentTexture:shadowing ? firsts : kept.colour atIndex:2];
    [encoder setFragmentTexture:kept.indices ? kept.indices : kept.colour atIndex:3];
    fullscreen(encoder);
  }
  upload_layer(commands, arena, *finish.layer);
  {
    id<MTLRenderCommandEncoder> const encoder{pass_into(commands, composed, frame, false)};
    [encoder setRenderPipelineState:programs[compose_program]];
    [encoder setFragmentTexture:layer atIndex:0];
    [encoder setFragmentTexture:lit atIndex:1];
    fullscreen(encoder);
  }
  if(!finish.glow_levels.empty() && kept.glow) {
    for(auto const &each : kept.views) {
      if(each.glowing && each.bounds.right > each.bounds.left && each.bounds.bottom > each.bounds.top) bloom(commands, arena, kept, each, finish.glow_levels);
    }
  }
}

bool frame_finisher::read(id<MTLCommandQueue> const queue, render::framebuffer &output, chip_watch *const watch, failure_note &failures) {
  if(frame.width == 0 || frame.height == 0) throw std::runtime_error{"the GPU has no finished frame to read back"};
  output.width = frame.width;
  output.height = frame.height;
  output.pixels.resize(static_cast<size_t>(frame.width) * frame.height);
  auto const row_bytes{static_cast<NSUInteger>(frame.width) * sizeof(render::rgba_pixel)};
  id<MTLBuffer> const staging{[device newBufferWithLength:row_bytes * frame.height options:MTLResourceStorageModeShared]};
  if(!staging) throw std::runtime_error{"the Metal renderer could not make a buffer to read the frame back into"};
  id<MTLCommandBuffer> const commands{command_buffer(queue)};
  id<MTLBlitCommandEncoder> const blit{checked_encoder([commands blitCommandEncoder])};
  [blit copyFromTexture:composed sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(frame.width, frame.height, 1) toBuffer:staging
      destinationOffset:0 destinationBytesPerRow:row_bytes destinationBytesPerImage:row_bytes * frame.height];
  [blit endEncoding];
  failures.watch(commands, "reading the finished frame back");
  if(!commit_and_wait(commands, watch, "readback")) return false;
  if(commands.status == MTLCommandBufferStatusError) throw std::runtime_error{"the Metal renderer failed reading the finished frame back: " + describe(commands.error)};
  std::memcpy(output.pixels.data(), staging.contents, row_bytes * frame.height);
  return true;
}

} // namespace corncob::metal
