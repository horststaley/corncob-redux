#include "world_renderer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include "gpu/view_geometry.h"
#include "graphics/full_colour.h"
#include "metal/metal_support.h"
#include "render/frame_timing.h"

#if !__has_feature(objc_arc)
#error "the Metal renderer is compiled with automatic reference counting"
#endif

namespace corncob::metal {

namespace {

// The shaders' tables, as the OpenGL renderer's static_asserts describe them.
static_assert(graphics::colour_target::elevation_steps == 4096 && graphics::colour_target::interpolation_span == 16);
static_assert(graphics::ground_frame::unit == 1.28 && graphics::ground_frame::block_shift == 17
              && graphics::ground_frame::block_size == 1024 * graphics::ground_frame::unit);

// Must match world_shaders.metal's structs of the same names.
struct alignas(16) view_uniforms {
  float frame_size[4];
  float lens[4];
  float palette[16][4];
  float base[16][4];
  float horizon[4];
  float haze_colour[4];
  float extent[4];
  float sun[4];
  float sun_glow[4];
  float sun_band[4];
  float axes[3][4];
  float rear;
  float pixel_scale;
  float haze_scale;
  float sun_low;
  float eye_height;
  uint32_t frame;
  uint32_t full_colour;
  uint32_t haze;
  uint32_t linear_light;
  uint32_t skies;
  uint32_t haze_steps;
  uint32_t padding;
};
static_assert(sizeof(view_uniforms) == 736);
struct alignas(16) ground_uniforms {
  float block[4];
  float eye[4];
  float amounts[4];
  float warm[4];
  float cool[4];
  float ripples[4];
  float light[4];
  float ambient[4];
  float diffuse[4];
  float colour[4];
  float fade[4];
  float relief;
  float brightest;
  uint32_t on;
  uint32_t padding;
};
static_assert(sizeof(ground_uniforms) == 192);
struct alignas(16) puff_uniforms {
  float light[4];
  float ambient[4];
  float diffuse[4];
  float colour[4];
  float fade[4];
  float brightest;
  float opacity;
  float clear_distance;
  float ground;
  float see_through;
  float padding[3];
};
static_assert(sizeof(puff_uniforms) == 112);
// The vertices' layouts, which the shaders read as packed structs.
static_assert(sizeof(gpu::solid_vertex) == 40 && sizeof(gpu::line_vertex) == 48 && sizeof(gpu::point_vertex) == 36 && sizeof(gpu::disc_vertex) == 80);
static_assert(sizeof(gpu::star_vertex) == 12 && sizeof(gpu::fringe_vertex) == 28 && sizeof(gpu::cloud_vertex) == 60 && sizeof(gpu::vapour_vertex) == 52);
static_assert(sizeof(gpu::smoke_vertex) == 64);

template<std::size_t size> void put3(float (&target)[size], auto const x, auto const y, auto const z) {
  target[0] = static_cast<float>(x);
  target[1] = static_cast<float>(y);
  target[2] = static_cast<float>(z);
}

// The targets drawn into: the colour, then beside it the outputs, as in the OpenGL renderer's draw buffers.
enum attachment : unsigned int {
  colour_attachment,
  glow_attachment,
  depth_attachment,
  index_attachment,
  order_attachment,
  attachment_count,
};
using attachment_set = unsigned int;                                           // A bit for each attachment.
attachment_set constexpr all_attachments{(1u << attachment_count) - 1};

enum class shader : uint8_t {
  background,
  clear,
  polygon,
  line,
  point,
  disc,
  star,
  fringe,
  resolve,
  whole_alpha,
  cloud,
  vapour,
  smoke,
  veil,
};
enum class blending : uint8_t {
  none,
  over,                                                                        // By the source's alpha, keeping the target's alpha.
  over_veiled,                                                                 // By the source's alpha, veiling the target's alpha too.
  premultiplied,                                                               // The source over the target, its colour premultiplied.
};
enum class depth_use : uint8_t {
  none,                                                                        // No depth attachment.
  ignored,                                                                     // Attached, untested and unwritten.
  tested,
  cleared,
};

// What a pipeline draws with, which picks it.
struct pipeline_key {
  shader kind;
  std::array<MTLPixelFormat, attachment_count> formats;
  attachment_set writes;
  blending blend;
  bool depth;
  bool colour_alpha_only{false};
  auto operator<=>(pipeline_key const &) const = default;
};

} // anonymous namespace

struct world_renderer::state {
  id<MTLDevice> device;
  id<MTLCommandQueue> queue;
  id<MTLLibrary> library;
  std::string description;
  bool fetch{true};                                                            // Whether a fragment may read its target: see world_shaders.metal.
  std::map<pipeline_key, id<MTLRenderPipelineState>> pipelines;
  std::array<id<MTLDepthStencilState>, 4> depth_states{};
  chip_watch *watch;
  upload_arena arena;
  bool dropped{false};                                                         // Whether a wait ran out, for take_dropped.
  // What the view being drawn draws, uploaded before the next is gathered: kept only for its room, until the size changes.
  gpu::view_geometry geometry;
  failure_note failures;
  // The static tables: haze's weights, each sRGB level in linear light, and back.
  id<MTLBuffer> haze_weights;
  NSUInteger haze_steps;
  id<MTLBuffer> linear_levels;
  id<MTLBuffer> srgb_levels;
  // The targets, sized with the frame; each output made when first needed.
  render::video_size target{0, 0};
  id<MTLTexture> colour{nil};
  id<MTLTexture> depth{nil};
  std::array<id<MTLTexture>, attachment_count> outputs{};
  id<MTLTexture> work{nil};                                                    // The blending target, in linear light, while smooth edges are on.
  id<MTLTexture> smoke_layer{nil};
  // Copies of the blending target and the glow, which fringes read where a fragment may not read its target.
  id<MTLTexture> colour_copy{nil};
  id<MTLTexture> glow_copy{nil};
  // A texel each, for the shaders' texture arguments that read nothing.
  id<MTLTexture> nothing{nil};
  std::unique_ptr<frame_finisher> finisher;
  std::string finishing_problem;
  frame_finisher::kept_views kept;
  // The commands that drew the kept views and finished them, which a frame handed back must have done without error:
  // their completion handlers, which note a failure, may run after the readback's commands are done.
  id<MTLCommandBuffer> kept_drawing{nil};
  id<MTLCommandBuffer> finishing{nil};
  // The encoder open on the frame's commands, which Metal requires ended even where drawing stops for an error.
  id<MTLCommandEncoder> encoding{nil};

  state(id<MTLDevice> device, id<MTLCommandQueue> queue, chip_watch *watch) : device{device}, queue{queue}, watch{watch}, arena{device, watch} {}

  id<MTLRenderPipelineState> pipeline(pipeline_key const &key);
  id<MTLRenderPipelineState> pipeline(shader kind, std::array<MTLPixelFormat, attachment_count> const &formats, attachment_set writes, blending blend, bool depth) {
    return pipeline({kind, formats, writes, blend, depth});
  }
  void resize(render::video_size size);
  id<MTLTexture> output(attachment kind);
  void draw_layered_fringes(id<MTLCommandBuffer> commands, std::span<unsigned int const> fringed, graphics::clip_rectangle const &bounds,
                            id<MTLTexture> drawn, bool glow,
                            std::function_ref<void(id<MTLRenderCommandEncoder>)> prepare);
  std::vector<bool> draw_views(id<MTLCommandBuffer> commands, graphics::world_frame const &frame, graphics::view_drawing const &drawing);
  template<typename encoder> encoder opened(encoder const begun) {
    /// The encoder just begun, kept as the one open
    encoding = checked_encoder(begun);
    return begun;
  }
  void ended(id<MTLCommandEncoder> const encoder) {
    /// The encoder ended, and none open
    [encoder endEncoding];
    encoding = nil;
  }
  void abandon_encoding() {
    /// Whatever encoder drawing left open when it stopped for an error, ended
    if(encoding) [encoding endEncoding];
    encoding = nil;
  }
};

namespace {

char const *vertex_name(shader const kind) {
  switch(kind) {
  case shader::polygon:
    return "polygon_vertex";
  case shader::line:
    return "line_vertex_main";
  case shader::point:
    return "point_vertex_main";
  case shader::disc:
    return "disc_vertex_main";
  case shader::star:
    return "star_vertex_main";
  case shader::fringe:
    return "fringe_vertex_main";
  case shader::cloud:
    return "cloud_vertex_main";
  case shader::smoke:
    return "smoke_vertex_main";
  case shader::vapour:
    return "vapour_vertex_main";
  default:
    return "fullscreen_vertex";
  }
}
char const *fragment_name(shader const kind) {
  switch(kind) {
  case shader::background:
    return "background_fragment";
  case shader::clear:
    return "clear_fragment";
  case shader::polygon:
    return "polygon_fragment";
  case shader::line:
    return "line_fragment";
  case shader::point:
    return "point_fragment";
  case shader::disc:
    return "disc_fragment";
  case shader::star:
    return "star_fragment";
  case shader::fringe:
    return "fringe_fragment";
  case shader::resolve:
    return "resolve_fragment";
  case shader::whole_alpha:
    return "whole_alpha_fragment";
  case shader::cloud:
    return "cloud_fragment";
  case shader::vapour:
    return "vapour_fragment";
  case shader::smoke:
    return "smoke_fragment";
  default:
    return "veil_fragment";
  }
}

} // anonymous namespace

id<MTLRenderPipelineState> world_renderer::state::pipeline(pipeline_key const &key) {
  if(auto const found{pipelines.find(key)}; found != pipelines.end()) return found->second;
  MTLRenderPipelineDescriptor *const descriptor{[MTLRenderPipelineDescriptor new]};
  descriptor.vertexFunction = function(library, vertex_name(key.kind));
  descriptor.fragmentFunction = function(library, fragment_name(key.kind));
  // Stars and fringes are drawn as points, as the frame finisher's shadows are.
  if(key.kind == shader::star || key.kind == shader::fringe) descriptor.inputPrimitiveTopology = MTLPrimitiveTopologyClassPoint;
  for(unsigned int index{0}; index != attachment_count; ++index) {
    auto *const target{descriptor.colorAttachments[index]};
    target.pixelFormat = key.formats[index];
    if(key.formats[index] == MTLPixelFormatInvalid) continue;
    target.writeMask = (key.writes & (1u << index)) == 0 ? MTLColorWriteMaskNone : MTLColorWriteMaskAll;
    if(index == colour_attachment && key.colour_alpha_only) target.writeMask = MTLColorWriteMaskAlpha;
    if(key.blend == blending::none || index > glow_attachment) continue;
    target.blendingEnabled = YES;
    target.rgbBlendOperation = MTLBlendOperationAdd;
    target.alphaBlendOperation = MTLBlendOperationAdd;
    if(key.blend == blending::premultiplied) {
      target.sourceRGBBlendFactor = MTLBlendFactorOne;
      target.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
      target.sourceAlphaBlendFactor = MTLBlendFactorOne;
      target.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    } else if(index == colour_attachment) {
      target.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
      target.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
      target.sourceAlphaBlendFactor = MTLBlendFactorZero;
      target.destinationAlphaBlendFactor = key.blend == blending::over_veiled ? MTLBlendFactorOneMinusSourceAlpha : MTLBlendFactorOne;
    } else {
      // The glow is veiled by the source's red, which carries its alpha.
      target.sourceRGBBlendFactor = MTLBlendFactorZero;
      target.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceColor;
      target.sourceAlphaBlendFactor = MTLBlendFactorZero;
      target.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
    }
  }
  if(key.depth) descriptor.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
  NSError *error{nil};
  id<MTLRenderPipelineState> const made{[device newRenderPipelineStateWithDescriptor:descriptor error:&error]};
  if(!made) throw std::runtime_error{std::string{"a Metal renderer pipeline could not be made for "} + fragment_name(key.kind) + ": " + describe(error)};
  pipelines.emplace(key, made);
  return made;
}

void world_renderer::state::resize(render::video_size const size) {
  if(size.width == target.width && size.height == target.height) return;
  NSUInteger const limit{16384};
  if(std::max(size.width, size.height) > limit) {
    throw std::runtime_error{std::format("the Metal renderer cannot draw {}x{}: {} allows at most {} pixels across", size.width, size.height, description, limit)};
  }
  target = size;
  geometry = {};
  colour = make_texture(device, MTLPixelFormatRGBA8Unorm, size, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
  depth = make_texture(device, MTLPixelFormatDepth32Float, size, MTLTextureUsageRenderTarget);
  // The outputs are made again at the new size when next needed.
  outputs = {};
  work = nil;
  smoke_layer = nil;
  colour_copy = nil;
  glow_copy = nil;
}

id<MTLTexture> world_renderer::state::output(attachment const kind) {
  auto &texture{outputs[kind]};
  if(texture) return texture;
  MTLPixelFormat const format{kind == depth_attachment ? MTLPixelFormatR32Float : kind == order_attachment ? MTLPixelFormatR32Uint : MTLPixelFormatR8Unorm};
  texture = make_texture(device, format, target, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
  return texture;
}

namespace {

// Where a frame's views go when they are read back: a rectangle of a texture into the frame's layout.
struct pixel_read {
  id<MTLTexture> texture;
  unsigned int bytes;                                                          // Each pixel's.
  graphics::clip_rectangle bounds;
  std::byte *destination;                                                      // The frame's first pixel.
  NSUInteger staged;                                                           // Where in the readback buffer.
};
struct frame_reads {
  render::video_size size{0, 0};
  std::vector<pixel_read> reads;
  render::framebuffer *output{nullptr};
  std::vector<graphics::clip_rectangle> views;
  std::span<uint8_t> clearness;
  bool veiled{false};
  graphics::glow_sources *glow{nullptr};
  std::vector<graphics::clip_rectangle> glowing;
};

// How much of each pixel shows through its clouds, from the views' alpha, and where glow was read.
void settle(frame_reads const &plan) {
  if(!plan.clearness.empty()) {
    std::ranges::fill(plan.clearness, uint8_t{255});
    if(plan.veiled) {
      auto &pixels{plan.output->pixels};
      for(auto const &bounds : plan.views) {
        for(int y{bounds.top}; y < bounds.bottom; ++y) {
          for(int x{bounds.left}; x < bounds.right; ++x) {
            auto const index{static_cast<std::size_t>(y) * plan.size.width + static_cast<unsigned int>(x)};
            plan.clearness[index] = pixels[index].alpha;
            pixels[index].alpha = 255;
          }
        }
      }
    }
  }
  if(plan.glow) {
    auto &marked{plan.glow->marked};
    for(auto const &bounds : plan.glowing) {
      marked = {std::min(marked.left, bounds.left), std::min(marked.top, bounds.top), std::max(marked.right, bounds.right), std::max(marked.bottom, bounds.bottom)};
    }
  }
}

bool empty(graphics::clip_rectangle const &bounds) noexcept {
  return bounds.right <= bounds.left || bounds.bottom <= bounds.top;
}

MTLScissorRect scissor(graphics::clip_rectangle const &bounds) {
  return {static_cast<NSUInteger>(bounds.left), static_cast<NSUInteger>(bounds.top), static_cast<NSUInteger>(bounds.right - bounds.left),
          static_cast<NSUInteger>(bounds.bottom - bounds.top)};
}

} // anonymous namespace

void world_renderer::state::draw_layered_fringes(id<MTLCommandBuffer> const commands, std::span<unsigned int const> const fringed,
                                                  graphics::clip_rectangle const &bounds, id<MTLTexture> const drawn, bool const glow,
                                                  std::function_ref<void(id<MTLRenderCommandEncoder>)> const prepare) {
  /// A pass's fringes where a fragment may not read its target: in layers, a fringe's layer being how many of the pass's
  /// fringes before it fell on its pixel, so that each pixel's fringes blend in their order, each layer over copies of
  /// the target and the glow taken after the layer before
  std::unordered_map<uint64_t, uint32_t> fallen;
  std::vector<std::vector<gpu::fringe_vertex>> layers;
  std::vector<std::vector<uint32_t>> orders;
  for(auto const run_index : fringed) {
    auto const &run{geometry.runs[run_index]};
    for(auto i{run.first}; i != run.first + run.count; ++i) {
      auto const &fringe{geometry.fringes[static_cast<std::size_t>(i)]};
      auto const x{static_cast<uint64_t>(static_cast<uint32_t>(std::lround(std::floor(fringe.pixel[0]))))};
      auto const y{static_cast<uint64_t>(static_cast<uint32_t>(std::lround(std::floor(fringe.pixel[1]))))};
      auto const layer{fallen[y << 32 | x]++};
      if(layer == layers.size()) {
        layers.emplace_back();
        orders.emplace_back();
      }
      layers[layer].push_back(fringe);
      orders[layer].push_back(run_index);
    }
  }
  std::array<MTLPixelFormat, attachment_count> const formats{MTLPixelFormatRGBA32Float, glow ? MTLPixelFormatR8Unorm : MTLPixelFormatInvalid, MTLPixelFormatInvalid,
                                                             MTLPixelFormatInvalid, MTLPixelFormatInvalid};
  MTLOrigin const origin{static_cast<NSUInteger>(bounds.left), static_cast<NSUInteger>(bounds.top), 0};
  MTLSize const extent{static_cast<NSUInteger>(bounds.right - bounds.left), static_cast<NSUInteger>(bounds.bottom - bounds.top), 1};
  for(std::size_t layer{0}; layer != layers.size(); ++layer) {
    id<MTLBlitCommandEncoder> const copier{opened([commands blitCommandEncoder])};
    [copier copyFromTexture:drawn sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:extent toTexture:colour_copy destinationSlice:0 destinationLevel:0
          destinationOrigin:origin];
    if(glow) {
      [copier copyFromTexture:outputs[glow_attachment] sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:extent toTexture:glow_copy destinationSlice:0
             destinationLevel:0 destinationOrigin:origin];
    }
    ended(copier);
    MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
    pass.colorAttachments[colour_attachment].texture = drawn;
    pass.colorAttachments[colour_attachment].loadAction = MTLLoadActionLoad;
    pass.colorAttachments[colour_attachment].storeAction = MTLStoreActionStore;
    if(glow) {
      pass.colorAttachments[glow_attachment].texture = outputs[glow_attachment];
      pass.colorAttachments[glow_attachment].loadAction = MTLLoadActionLoad;
      pass.colorAttachments[glow_attachment].storeAction = MTLStoreActionStore;
    }
    id<MTLRenderCommandEncoder> const encoder{opened([commands renderCommandEncoderWithDescriptor:pass])};
    prepare(encoder);
    [encoder setRenderPipelineState:pipeline(shader::fringe, formats, (1u << colour_attachment) | (1u << glow_attachment), blending::none, false)];
    auto const vertices{arena.put(layers[layer])};
    auto const runs{arena.put(orders[layer])};
    [encoder setVertexBuffer:vertices.first offset:vertices.second atIndex:10];
    [encoder setVertexBuffer:runs.first offset:runs.second atIndex:11];
    [encoder setFragmentTexture:outputs[depth_attachment] atIndex:1];
    [encoder setFragmentTexture:colour_copy atIndex:3];
    [encoder setFragmentTexture:glow ? glow_copy : nothing atIndex:4];
    [encoder setFragmentTexture:outputs[order_attachment] atIndex:5];
    [encoder drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:layers[layer].size()];
    ended(encoder);
  }
}

std::vector<bool> world_renderer::state::draw_views(id<MTLCommandBuffer> const commands, graphics::world_frame const &frame, graphics::view_drawing const &drawing) {
  resize(frame.size);
  auto const *const look{frame.full_colour};
  bool const smooth{look && look->smooth_edges};
  bool const shadows{!frame.surface_depths.empty() || frame.keep_depths};
  auto const *const clouds{frame.clouds && !frame.clouds->puffs.empty() ? frame.clouds : nullptr};
  auto const *const details{frame.prop_vapour && !frame.prop_vapour->triangles.empty() ? frame.prop_vapour : nullptr};
  auto const *const smoke{frame.dust_smoke && !frame.dust_smoke->puffs.empty() ? frame.dust_smoke : nullptr};
  bool const veiled{(clouds || details || smoke) && (!frame.cloud_clearness.empty() || frame.keep_clearness)};
  bool const depths{smooth || shadows || clouds || details || smoke};
  bool const indices{!frame.surface_colours.empty() || frame.keep_indices};
  // The outputs drawn this frame, and their formats.
  attachment_set present{1u << colour_attachment};
  // Fringes read the glow where they read their target, so with FETCH it is drawn for them even where no glow is kept.
  if(frame.glow || (smooth && fetch)) present |= 1u << glow_attachment;
  if(depths) present |= 1u << depth_attachment;
  if(indices) present |= 1u << index_attachment;
  if(smooth) present |= 1u << order_attachment;
  std::array<MTLPixelFormat, attachment_count> main_formats{smooth ? MTLPixelFormatRGBA32Float : MTLPixelFormatRGBA8Unorm, MTLPixelFormatR8Unorm,
                                                            MTLPixelFormatR32Float, MTLPixelFormatR8Unorm, MTLPixelFormatR32Uint};
  for(unsigned int index{glow_attachment}; index != attachment_count; ++index) {
    if((present & (1u << index)) == 0) main_formats[index] = MTLPixelFormatInvalid;
    else output(static_cast<attachment>(index));
  }
  if(smooth && !work) work = make_texture(device, MTLPixelFormatRGBA32Float, target, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
  // Without FETCH, the smoke layer is blended by the pipeline, in floats that every Apple GPU blends.
  MTLPixelFormat const smoke_format{fetch ? MTLPixelFormatRGBA32Float : MTLPixelFormatRGBA16Float};
  if(smoke && !smoke_layer) smoke_layer = make_texture(device, smoke_format, target, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
  if(smooth && !fetch && !colour_copy) {
    colour_copy = make_texture(device, MTLPixelFormatRGBA32Float, target, MTLTextureUsageShaderRead);
    glow_copy = make_texture(device, MTLPixelFormatR8Unorm, target, MTLTextureUsageShaderRead);
  }
  std::array<MTLPixelFormat, attachment_count> const over_formats{MTLPixelFormatRGBA8Unorm, frame.glow ? MTLPixelFormatR8Unorm : MTLPixelFormatInvalid, MTLPixelFormatInvalid,
                                                                  MTLPixelFormatInvalid, MTLPixelFormatInvalid};
  std::array<MTLPixelFormat, attachment_count> const resolve_formats{MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, MTLPixelFormatInvalid, MTLPixelFormatInvalid,
                                                                     MTLPixelFormatInvalid};
  std::array<MTLPixelFormat, attachment_count> const smoke_formats{smoke_format, MTLPixelFormatInvalid, MTLPixelFormatInvalid, MTLPixelFormatInvalid,
                                                                   MTLPixelFormatInvalid};
  view_uniforms uniforms{};
  put3(uniforms.frame_size, frame.size.width, frame.size.height, 0);
  for(unsigned int i{0}; i != frame.colours.size(); ++i) {
    auto const &shown{frame.colours[i]};
    uniforms.palette[i][0] = shown.red / 255.0f;
    uniforms.palette[i][1] = shown.green / 255.0f;
    uniforms.palette[i][2] = shown.blue / 255.0f;
    uniforms.palette[i][3] = 1.0f;
  }
  uniforms.frame = frame.frame;
  put3(uniforms.horizon, frame.rotation.rows[0].z / 32768.0f, frame.rotation.rows[1].z / 32768.0f, frame.rotation.rows[2].z / 32768.0f);
  for(unsigned int row{0}; row != 3; ++row) put3(uniforms.axes[row], frame.rotation.rows[row].x / 32768.0f, frame.rotation.rows[row].y / 32768.0f, frame.rotation.rows[row].z / 32768.0f);
  uniforms.full_colour = look ? 1 : 0;
  uniforms.linear_light = smooth ? 1 : 0;
  uniforms.haze_steps = static_cast<uint32_t>(haze_steps);
  bool const hazy{look && look->haze};
  auto const *const skies{hazy ? frame.skies : nullptr};
  // The palette's effects, which the full-colour look, the clouds, dust and smoke and the ground texture show through.
  std::array<uint8_t, 256 * 4> levels{};
  if(look || clouds || details || smoke || frame.ground) {
    auto const &effects{look ? look->effect_tables() : clouds ? clouds->effects : details ? details->effects : smoke ? smoke->effects : frame.ground->effects};
    for(unsigned int level{0}; level != 256; ++level) {
      for(unsigned int channel{0}; channel != 3; ++channel) levels[level * 4 + channel] = effects[channel][level];
      levels[level * 4 + 3] = 255;
    }
  }
  auto const effects_table{arena.put(levels.data(), levels.size())};
  std::vector<render::rgba_pixel> sky(1);
  if(look) {
    for(unsigned int i{0}; i != 16; ++i) {
      auto const &base{look->colour(static_cast<uint8_t>(i))};
      uniforms.base[i][0] = base.red;
      uniforms.base[i][1] = base.green;
      uniforms.base[i][2] = base.blue;
      uniforms.base[i][3] = 255.0f;
    }
    auto const &air{look->profile()};
    uniforms.haze = hazy ? 1 : 0;
    put3(uniforms.haze_colour, air.horizon.red, air.horizon.green, air.horizon.blue);
    uniforms.haze_scale = static_cast<float>(look->haze_scale());
    if(hazy && !frame.sky.empty()) sky.assign(frame.sky.begin(), frame.sky.end());
  }
  auto const sky_table{arena.put(sky)};
  uniforms.skies = skies ? 1 : 0;
  if(skies) {
    auto const &tones{skies->tones};
    put3(uniforms.sun, skies->sun.x, skies->sun.y, skies->sun.z);
    uniforms.sun_low = static_cast<float>(tones.low);
    put3(uniforms.sun_glow, tones.glow.red, tones.glow.green, tones.glow.blue);
    put3(uniforms.sun_band, tones.band.red, tones.band.green, tones.band.blue);
    uniforms.eye_height = static_cast<float>(skies->eye_height);
  }
  ground_uniforms ground{};
  if(frame.ground) {
    auto const &g{*frame.ground};
    ground.on = 1;
    put3(ground.block, g.block[0], g.block[1], 0);
    put3(ground.eye, g.eye[0], g.eye[1], g.eye[2]);
    put3(ground.amounts, g.amounts[0], g.amounts[1], g.amounts[2]);
    put3(ground.warm, g.warm[0], g.warm[1], g.warm[2]);
    put3(ground.cool, g.cool[0], g.cool[1], g.cool[2]);
    put3(ground.ripples, g.ripple_direction[0], g.ripple_direction[1], g.ripple_length);
    ground.ripples[3] = static_cast<float>(g.ripple_phase);
    ground.relief = static_cast<float>(g.relief);
    put3(ground.light, g.light[0], g.light[1], g.light[2]);
    put3(ground.ambient, g.ambient[0], g.ambient[1], g.ambient[2]);
    put3(ground.diffuse, g.diffuse[0], g.diffuse[1], g.diffuse[2]);
    ground.brightest = static_cast<float>(g.brightest);
    put3(ground.fade, g.fade_start, g.fade_end, 0);
    put3(ground.colour, g.ground.red, g.ground.green, g.ground.blue);
  }
  std::vector<gpu::vapour_vertex> vapour;
  std::optional<std::pair<id<MTLBuffer>, NSUInteger>> vapour_buffer;
  if(details) {
    render::mark_frame(render::frame_part::draw);
    gpu::gather_vapour(*details, vapour);
    render::mark_frame(render::frame_part::geometry);
    vapour_buffer = arena.put(vapour);
  }
  auto puffs_of{[](auto const &source, double const opacity, double const clear_distance, double const ground_height){
    puff_uniforms result{};
    put3(result.light, source.light.x, source.light.y, source.light.z);
    put3(result.ambient, source.ambient[0], source.ambient[1], source.ambient[2]);
    put3(result.diffuse, source.diffuse[0], source.diffuse[1], source.diffuse[2]);
    put3(result.fade, source.fade_start, source.fade_end, 0);
    result.brightest = static_cast<float>(source.brightest);
    result.opacity = static_cast<float>(opacity);
    result.clear_distance = static_cast<float>(clear_distance);
    result.ground = static_cast<float>(ground_height);
    return result;
  }};
  std::vector<gpu::cloud_vertex> puffs;
  std::vector<gpu::smoke_vertex> motes;
  std::vector<bool> glowing(frame.views.size());
  auto attach{[&](MTLRenderPassDescriptor *const pass, unsigned int const index, id<MTLTexture> const texture){
    pass.colorAttachments[index].texture = texture;
    pass.colorAttachments[index].loadAction = MTLLoadActionLoad;
    pass.colorAttachments[index].storeAction = MTLStoreActionStore;
  }};
  auto bind_tables{[&](id<MTLRenderCommandEncoder> const encoder, view_uniforms const &values, std::pair<id<MTLBuffer>, NSUInteger> const &splits){
    [encoder setVertexBytes:&values length:sizeof(values) atIndex:0];
    [encoder setFragmentBytes:&values length:sizeof(values) atIndex:0];
    [encoder setFragmentBuffer:effects_table.first offset:effects_table.second atIndex:1];
    [encoder setFragmentBuffer:haze_weights offset:0 atIndex:2];
    [encoder setFragmentBuffer:sky_table.first offset:sky_table.second atIndex:3];
    [encoder setFragmentBuffer:splits.first offset:splits.second atIndex:4];
    [encoder setFragmentBuffer:linear_levels offset:0 atIndex:5];
    [encoder setFragmentBuffer:srgb_levels offset:0 atIndex:6];
    MTLViewport const viewport{0, 0, static_cast<double>(frame.size.width), static_cast<double>(frame.size.height), 0, 1};
    [encoder setViewport:viewport];
  }};
  auto over_pass{[&](bool const glow){
    MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
    attach(pass, colour_attachment, colour);
    if(glow) attach(pass, glow_attachment, outputs[glow_attachment]);
    return pass;
  }};
  for(unsigned int index{0}; index != frame.views.size(); ++index) {
    auto const &view{frame.views[index]};
    auto const &bounds{view.bounds};
    if(empty(bounds)) continue;
    render::mark_frame(render::frame_part::draw);
    gpu::gather(drawing, index, view, {.smooth = smooth, .glowing = frame.glow != nullptr, .frame = frame.frame, .sun_disc = skies ? &skies->tones.sun_disc : nullptr},
                geometry);
    render::mark_frame(render::frame_part::geometry);
    glowing[index] = geometry.glows;
    std::vector<int32_t> splits(1);
    if(look) {
      // Where the horizon splits each row, worked out as the CPU works it out, in doubles.
      splits.assign(static_cast<std::size_t>(bounds.bottom - bounds.top), 0);
      for(int y{bounds.top}; y != bounds.bottom; ++y) {
        auto const [boundary, sky_first]{graphics::colour_target::split_row(view, frame.rotation, y)};
        splits[static_cast<std::size_t>(y - bounds.top)] = boundary * 2 + (sky_first ? 1 : 0);
      }
    }
    auto const split_table{arena.put(splits)};
    view_uniforms values{uniforms};
    put3(values.lens, view.centre_x, view.centre_y, view.focal_x);
    values.lens[3] = static_cast<float>(view.focal_y);
    values.rear = view.rear ? -1.0f : 1.0f;
    values.pixel_scale = static_cast<float>(view.pixel_scale);
    put3(values.extent, bounds.left, bounds.right, bounds.top);
    // Each shape's vertices, in one upload each.
    std::array<std::pair<id<MTLBuffer>, NSUInteger>, 6> shapes{
      arena.put(geometry.polygons), arena.put(geometry.lines), arena.put(geometry.points), arena.put(geometry.discs), arena.put(geometry.stars), arena.put(geometry.fringes),
    };
    // The view, pass by pass, into the target, or the blending target while smooth edges are on.
    {
      id<MTLTexture> const drawn{smooth ? work : colour};
      // The target and its outputs, and depth: cleared at the start, and kept where fringes are drawn in layers between.
      auto begin{[&](bool const first){
        MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
        attach(pass, colour_attachment, drawn);
        for(unsigned int output_index{glow_attachment}; output_index != attachment_count; ++output_index) {
          if((present & (1u << output_index)) != 0) attach(pass, output_index, outputs[output_index]);
        }
        pass.depthAttachment.texture = depth;
        pass.depthAttachment.loadAction = first ? MTLLoadActionClear : MTLLoadActionLoad;
        pass.depthAttachment.clearDepth = 0.0;
        pass.depthAttachment.storeAction = fetch ? MTLStoreActionDontCare : MTLStoreActionStore;
        id<MTLRenderCommandEncoder> const begun{opened([commands renderCommandEncoderWithDescriptor:pass])};
        bind_tables(begun, values, split_table);
        [begun setScissorRect:scissor(bounds)];
        [begun setFragmentBytes:&ground length:sizeof(ground) atIndex:7];
        return begun;
      }};
      id<MTLRenderCommandEncoder> encoder{begin(true)};
      [encoder setRenderPipelineState:pipeline(shader::background, main_formats, all_attachments, blending::none, true)];
      [encoder setDepthStencilState:depth_states[static_cast<unsigned int>(depth_use::ignored)]];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      for(unsigned int pass_index{0}; pass_index != geometry.passes; ++pass_index) {
        // Each pass starts with cleared depth, as the CPU renderer clears its depth buffer, and the depth and order
        // outputs with it, within the view.
        [encoder setRenderPipelineState:pipeline(shader::clear, main_formats, (1u << depth_attachment) | (1u << order_attachment), blending::none, true)];
        [encoder setDepthStencilState:depth_states[static_cast<unsigned int>(depth_use::cleared)]];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        std::vector<unsigned int> fringed;
        for(unsigned int run_index{0}; run_index != geometry.runs.size(); ++run_index) {
          auto const &run{geometry.runs[run_index]};
          if(run.pass != pass_index) continue;
          if(run.shape == gpu::drawn_shape::fringe) {
            fringed.push_back(run_index);
            continue;
          }
          auto const kind{run.shape == gpu::drawn_shape::polygon ? shader::polygon
            : run.shape == gpu::drawn_shape::line ? shader::line
            : run.shape == gpu::drawn_shape::point ? shader::point
            : run.shape == gpu::drawn_shape::disc ? shader::disc : shader::star};
          bool const star{kind == shader::star};
          // A star draws no depth, nor the depth output.
          [encoder setRenderPipelineState:pipeline(kind, main_formats, star ? all_attachments & ~(1u << depth_attachment) : all_attachments, blending::none, true)];
          [encoder setDepthStencilState:depth_states[static_cast<unsigned int>(star ? depth_use::ignored : depth_use::tested)]];
          auto const &buffer{shapes[static_cast<unsigned int>(run.shape)]};
          [encoder setVertexBuffer:buffer.first offset:buffer.second atIndex:10];
          uint32_t const order{run_index};
          [encoder setFragmentBytes:&order length:sizeof(order) atIndex:8];
          [encoder drawPrimitives:star ? MTLPrimitiveTypePoint : MTLPrimitiveTypeTriangle vertexStart:static_cast<NSUInteger>(run.first)
                      vertexCount:static_cast<NSUInteger>(run.count)];
        }
        // The pass's fringes, each blended over what is there, tested against the depth output, in order.
        if(!fringed.empty() && !fetch) {
          ended(encoder);
          draw_layered_fringes(commands, fringed, bounds, drawn, frame.glow != nullptr, [&](id<MTLRenderCommandEncoder> const layer){
            bind_tables(layer, values, split_table);
            [layer setScissorRect:scissor(bounds)];
          });
          encoder = begin(false);
        } else if(!fringed.empty()) {
          [encoder setRenderPipelineState:pipeline(shader::fringe, main_formats, (1u << colour_attachment) | (1u << glow_attachment), blending::none, true)];
          [encoder setDepthStencilState:depth_states[static_cast<unsigned int>(depth_use::ignored)]];
          auto const &buffer{shapes[static_cast<unsigned int>(gpu::drawn_shape::fringe)]};
          [encoder setVertexBuffer:buffer.first offset:buffer.second atIndex:10];
          for(auto const run_index : fringed) {
            auto const &run{geometry.runs[run_index]};
            uint32_t const order{run_index};
            [encoder setFragmentBytes:&order length:sizeof(order) atIndex:8];
            [encoder drawPrimitives:MTLPrimitiveTypePoint vertexStart:static_cast<NSUInteger>(run.first) vertexCount:static_cast<NSUInteger>(run.count)];
          }
        }
      }
      ended(encoder);
    }
    if(smooth) {
      // The view back in sRGB levels, in the target read back.
      MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
      attach(pass, colour_attachment, colour);
      id<MTLRenderCommandEncoder> const encoder{opened([commands renderCommandEncoderWithDescriptor:pass])};
      bind_tables(encoder, values, split_table);
      [encoder setScissorRect:scissor(bounds)];
      [encoder setRenderPipelineState:pipeline(shader::resolve, resolve_formats, 1u << colour_attachment, blending::none, false)];
      [encoder setFragmentTexture:work atIndex:0];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      ended(encoder);
    }
    auto const over_writes{(1u << colour_attachment) | (frame.glow ? 1u << glow_attachment : 0u)};
    auto const over_blend{veiled ? blending::over_veiled : blending::over};
    // Veiled, the views' alpha starts whole, to keep how much of each pixel shows through what goes over them.
    auto whole_alpha{[&](id<MTLRenderCommandEncoder> const encoder){
      [encoder setRenderPipelineState:pipeline({shader::whole_alpha, over_formats, 1u << colour_attachment, blending::none, false, true})];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    }};
    auto const depth_output{depths ? outputs[depth_attachment] : nothing};
    if(clouds || smoke) {
      render::mark_frame(render::frame_part::draw);
      if(clouds) gpu::gather_clouds(*clouds, view, frame.rotation, puffs);
      if(smoke) gpu::gather_smoke(*smoke, view, frame.rotation, motes);
      render::mark_frame(render::frame_part::geometry);
      if(veiled || !puffs.empty()) {
        id<MTLRenderCommandEncoder> const encoder{opened([commands renderCommandEncoderWithDescriptor:over_pass(frame.glow != nullptr)])};
        bind_tables(encoder, values, split_table);
        [encoder setScissorRect:scissor(bounds)];
        if(veiled) whole_alpha(encoder);
        if(!puffs.empty()) {
          auto const buffer{arena.put(puffs)};
          auto const settings{puffs_of(*clouds, clouds->opacity, clouds->clear_distance, 0.0)};
          puff_uniforms coloured{settings};
          put3(coloured.colour, clouds->colour.red, clouds->colour.green, clouds->colour.blue);
          [encoder setFragmentBytes:&coloured length:sizeof(coloured) atIndex:7];
          [encoder setFragmentTexture:depth_output atIndex:1];
          [encoder setVertexBuffer:buffer.first offset:buffer.second atIndex:10];
          [encoder setRenderPipelineState:pipeline(shader::cloud, over_formats, over_writes, over_blend, false)];
          [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:puffs.size()];
        }
        ended(encoder);
      }
      if(!motes.empty()) {
        // The view's puffs, farthest first, blended premultiplied into its smoke layer, cleared first; ...
        auto const settings{puffs_of(*smoke, 1.0, graphics::smoke_frame::clear_distance, smoke->ground)};
        {
          MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
          pass.colorAttachments[0].texture = smoke_layer;
          pass.colorAttachments[0].loadAction = MTLLoadActionClear;
          pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
          pass.colorAttachments[0].storeAction = MTLStoreActionStore;
          id<MTLRenderCommandEncoder> const encoder{opened([commands renderCommandEncoderWithDescriptor:pass])};
          bind_tables(encoder, values, split_table);
          [encoder setScissorRect:scissor(bounds)];
          auto const buffer{arena.put(motes)};
          [encoder setFragmentBytes:&settings length:sizeof(settings) atIndex:7];
          [encoder setFragmentTexture:depth_output atIndex:1];
          [encoder setVertexBuffer:buffer.first offset:buffer.second atIndex:10];
          [encoder setRenderPipelineState:pipeline(shader::smoke, smoke_formats, 1u << colour_attachment, fetch ? blending::none : blending::premultiplied, false)];
          [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:motes.size()];
          ended(encoder);
        }
        // ... then laid over the view, its colour and glow, and its alpha where veiled.
        id<MTLRenderCommandEncoder> const encoder{opened([commands renderCommandEncoderWithDescriptor:over_pass(frame.glow != nullptr)])};
        bind_tables(encoder, values, split_table);
        [encoder setScissorRect:scissor(bounds)];
        puff_uniforms veil{settings};
        veil.see_through = static_cast<float>(graphics::smoke_frame::see_through);
        [encoder setFragmentBytes:&veil length:sizeof(veil) atIndex:7];
        [encoder setFragmentTexture:depth_output atIndex:1];
        [encoder setFragmentTexture:smoke_layer atIndex:2];
        [encoder setRenderPipelineState:pipeline(shader::veil, over_formats, over_writes, over_blend, false)];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        ended(encoder);
      }
    }
    if(details) {
      // Over the finished view and its clouds, dust and smoke, blended as the clouds are.
      id<MTLRenderCommandEncoder> const encoder{opened([commands renderCommandEncoderWithDescriptor:over_pass(frame.glow != nullptr)])};
      bind_tables(encoder, values, split_table);
      [encoder setScissorRect:scissor(bounds)];
      if(veiled && !clouds && !smoke) whole_alpha(encoder);
      [encoder setFragmentTexture:depth_output atIndex:1];
      [encoder setVertexBuffer:vapour_buffer->first offset:vapour_buffer->second atIndex:10];
      [encoder setRenderPipelineState:pipeline(shader::vapour, over_formats, over_writes, over_blend, false)];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:vapour.size()];
      ended(encoder);
    }
  }
  return glowing;
}

world_renderer::world_renderer(void *const device, void *const queue, chip_watch *const watch) {
  id<MTLDevice> chosen{device ? (__bridge id<MTLDevice>)device : MTLCreateSystemDefaultDevice()};
  if(!chosen) throw std::runtime_error{"the Metal renderer has no Metal device"};
  id<MTLCommandQueue> commands{queue ? (__bridge id<MTLCommandQueue>)queue : [chosen newCommandQueue]};
  if(!commands) throw std::runtime_error{"the Metal renderer cannot make a command queue"};
  self = std::make_unique<state>(chosen, commands, watch);
  auto &s{*self};
  s.description = std::string{chosen.name.UTF8String} + ", Metal";
  // The fringes, and the smoke's puffs, blend over what is there in their shaders, reading the target, where the GPU
  // allows it: every Apple GPU does, but the iOS Simulator's does not, nor does a Mac's that is not Apple's.
#if TARGET_OS_SIMULATOR
  s.fetch = false;
#else
  s.fetch = [chosen supportsFamily:MTLGPUFamilyApple2];
#endif
  if(!s.fetch) s.description += ", reading copies of its targets";
  s.library = compile_library(chosen, corncob_metal_world_shaders, @{@"FETCH": s.fetch ? @"1" : @"0"});
  auto depth_state{[&](depth_use const use){
    MTLDepthStencilDescriptor *const descriptor{[MTLDepthStencilDescriptor new]};
    descriptor.depthCompareFunction = use == depth_use::tested ? MTLCompareFunctionGreaterEqual : MTLCompareFunctionAlways;
    descriptor.depthWriteEnabled = use == depth_use::tested || use == depth_use::cleared;
    return [chosen newDepthStencilStateWithDescriptor:descriptor];
  }};
  for(auto const use : {depth_use::none, depth_use::ignored, depth_use::tested, depth_use::cleared}) s.depth_states[static_cast<unsigned int>(use)] = depth_state(use);
  auto const weights{graphics::colour_target::haze_weight_table()};
  s.haze_weights = [chosen newBufferWithBytes:weights.data() length:weights.size_bytes() options:MTLResourceStorageModeShared];
  s.haze_steps = weights.size();
  auto const linear{graphics::colour_target::linear_level_table()};
  s.linear_levels = [chosen newBufferWithBytes:linear.data() length:linear.size_bytes() options:MTLResourceStorageModeShared];
  auto const srgb{graphics::colour_target::srgb_level_table()};
  s.srgb_levels = [chosen newBufferWithBytes:srgb.data() length:srgb.size_bytes() options:MTLResourceStorageModeShared];
  s.nothing = make_texture(chosen, MTLPixelFormatR32Float, {1, 1}, MTLTextureUsageShaderRead);
  try {
    s.finisher = std::make_unique<frame_finisher>(chosen, s.linear_levels);
  } catch(std::exception const &error) {
    s.finishing_problem = error.what();
  }
}

world_renderer::~world_renderer() {
  // Nothing is destroyed while the GPU may still use it: if it doesn't finish in time, or there is no command buffer to
  // tell by, all of it is left as it is, for good.
  if(self && self->queue) {
    id<MTLCommandBuffer> const last{[self->queue commandBuffer]};
    if(!last || !commit_and_wait(last, self->watch, "closing")) static_cast<void>(self.release());
  }
}

bool world_renderer::take_dropped() noexcept {
  return std::exchange(self->dropped, false);
}

std::string const &world_renderer::device() const noexcept {
  return self->description;
}

std::string const &world_renderer::finishing_failure() const noexcept {
  return self->finishing_problem;
}

void *world_renderer::finished_texture() const noexcept {
  return self->finisher ? (__bridge void *)self->finisher->texture() : nullptr;
}

render::video_size world_renderer::finished_size() const noexcept {
  return self->finisher ? self->finisher->size() : render::video_size{0, 0};
}

void world_renderer::render(graphics::world_frame const &frame, graphics::view_drawing const &drawing, render::framebuffer &output) {
  /// Draws the views and reads them back, waiting for the GPU: each view of the colour, then the depth and palette indices
  /// where the scene casts the frame's shadows, then the glow of the views where anything glows
  @autoreleasepool {
    auto &s{*self};
    s.failures.check();
    auto const pixels{static_cast<std::size_t>(frame.size.width) * frame.size.height};
    if(output.pixels.size() != pixels) throw std::runtime_error{"the output does not match the frame"};
    id<MTLCommandBuffer> const commands{command_buffer(s.queue)};
    if(!s.arena.begin()) {
      s.dropped = true;
      return;
    }
    frame_reads plan;
    id<MTLBuffer> readback{nil};
    // Whatever stops the frame, its uploads are given back and its commands go, any encoder ended.
    try {
      std::vector<bool> const glowing{s.draw_views(commands, frame, drawing)};
      render::mark_frame(render::frame_part::draw);
      plan.size = frame.size;
      plan.output = &output;
      NSUInteger staged{0};
      auto add{[&](id<MTLTexture> const texture, unsigned int const bytes, std::byte *const destination, graphics::clip_rectangle const &bounds){
        plan.reads.push_back({texture, bytes, bounds, destination, staged});
        staged += static_cast<NSUInteger>(bounds.right - bounds.left) * static_cast<NSUInteger>(bounds.bottom - bounds.top) * bytes;
        staged = (staged + 15) / 16 * 16;
      }};
      auto each_view{[&](id<MTLTexture> const texture, unsigned int const bytes, void *const destination){
        for(auto const &view : frame.views) {
          if(!empty(view.bounds)) add(texture, bytes, static_cast<std::byte *>(destination), view.bounds);
        }
      }};
      each_view(s.colour, 4, output.pixels.data());
      for(auto const &view : frame.views) plan.views.push_back(view.bounds);
      if(!frame.cloud_clearness.empty()) {
        if(frame.cloud_clearness.size() != pixels) throw std::runtime_error{"the cloud clearness does not match the frame"};
        plan.clearness = frame.cloud_clearness;
        plan.veiled = (frame.clouds && !frame.clouds->puffs.empty()) || (frame.prop_vapour && !frame.prop_vapour->triangles.empty()) ||
                      (frame.dust_smoke && !frame.dust_smoke->puffs.empty());
      }
      if(!frame.surface_depths.empty()) {
        if(frame.surface_depths.size() != pixels) throw std::runtime_error{"the depth buffer does not match the frame"};
        each_view(s.outputs[depth_attachment], 4, frame.surface_depths.data());
      }
      if(!frame.surface_colours.empty()) {
        if(frame.surface_colours.size() != pixels) throw std::runtime_error{"the indexed frame does not match the frame"};
        each_view(s.outputs[index_attachment], 1, frame.surface_colours.data());
      }
      if(frame.glow) {
        auto &sources{*frame.glow};
        if(sources.width != frame.size.width || sources.strengths.size() != pixels) throw std::runtime_error{"the glow sources do not match the frame"};
        plan.glow = &sources;
        for(unsigned int index{0}; index != frame.views.size(); ++index) {
          if(!glowing[index] || empty(frame.views[index].bounds)) continue;
          add(s.outputs[glow_attachment], 1, reinterpret_cast<std::byte *>(sources.strengths.data()), frame.views[index].bounds);
          plan.glowing.push_back(frame.views[index].bounds);
        }
      }
      if(staged != 0) {
        readback = [s.device newBufferWithLength:staged options:MTLResourceStorageModeShared];
        if(!readback) throw std::runtime_error{"the Metal renderer could not make a buffer to read the views back into"};
        id<MTLBlitCommandEncoder> const blit{s.opened([commands blitCommandEncoder])};
        for(auto const &read : plan.reads) {
          auto const &bounds{read.bounds};
          auto const width{static_cast<NSUInteger>(bounds.right - bounds.left)};
          auto const height{static_cast<NSUInteger>(bounds.bottom - bounds.top)};
          [blit copyFromTexture:read.texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(bounds.left), static_cast<NSUInteger>(bounds.top), 0)
                     sourceSize:MTLSizeMake(width, height, 1) toBuffer:readback destinationOffset:read.staged destinationBytesPerRow:width * read.bytes
        destinationBytesPerImage:width * height * read.bytes];
        }
        s.ended(blit);
      }
    } catch(...) {
      s.abandon_encoding();
      s.arena.end(commands);
      [commands commit];
      throw;
    }
    s.arena.end(commands);
    // Should they fail once the wait has run out, the next call says so.
    s.failures.watch(commands, "drawing the 3D views");
    if(!commit_and_wait(commands, s.watch, "views")) {
      s.dropped = true;
      return;
    }
    if(commands.status == MTLCommandBufferStatusError) throw std::runtime_error{"the Metal renderer failed drawing the 3D views: " + describe(commands.error)};
    render::mark_frame(render::frame_part::readback);
    if(readback) {
      auto const *const staging{static_cast<std::byte const *>(readback.contents)};
      for(auto const &read : plan.reads) {
        auto const &bounds{read.bounds};
        auto const width{static_cast<std::size_t>(bounds.right - bounds.left) * read.bytes};
        for(int y{bounds.top}; y != bounds.bottom; ++y) {
          auto const at{(static_cast<std::size_t>(y) * frame.size.width + static_cast<unsigned int>(bounds.left)) * read.bytes};
          std::memcpy(read.destination + at, staging + read.staged + static_cast<std::size_t>(y - bounds.top) * width, width);
        }
      }
    }
    settle(plan);
  }
}

bool world_renderer::finishes() const noexcept {
  return self->finisher != nullptr;
}

void world_renderer::keep(graphics::world_frame const &frame, graphics::view_drawing const &drawing) {
  /// Draws the views and keeps them, and what finishing them needs, on the GPU, reading nothing back; the finishing
  /// follows on the same queue
  @autoreleasepool {
    auto &s{*self};
    s.failures.check();
    s.dropped = false;
    id<MTLCommandBuffer> const commands{command_buffer(s.queue)};
    if(!s.arena.begin()) {
      s.dropped = true;
      return;
    }
    std::vector<bool> glowing;
    try {
      glowing = s.draw_views(commands, frame, drawing);
    } catch(...) {
      s.abandon_encoding();
      s.arena.end(commands);
      [commands commit];
      throw;
    }
    s.arena.end(commands);
    s.failures.watch(commands, "drawing the 3D views");
    [commands commit];
    s.kept_drawing = commands;
    s.finishing = nil;
    auto &kept{s.kept};
    kept.size = frame.size;
    kept.colour = s.colour;
    kept.depths = frame.keep_depths ? s.outputs[depth_attachment] : nil;
    kept.indices = frame.keep_indices ? s.outputs[index_attachment] : nil;
    kept.glow = frame.glow ? s.outputs[glow_attachment] : nil;
    kept.views.clear();
    for(std::size_t index{0}; index != frame.views.size(); ++index) {
      auto const &view{frame.views[index]};
      kept.views.push_back({view.bounds, view.pixel_scale, index < glowing.size() && glowing[index]});
    }
    kept.veiled = frame.keep_clearness && ((frame.clouds && !frame.clouds->puffs.empty()) || (frame.prop_vapour && !frame.prop_vapour->triangles.empty()) ||
                                           (frame.dust_smoke && !frame.dust_smoke->puffs.empty()));
  }
}

void world_renderer::complete(graphics::frame_finish const &finish) {
  @autoreleasepool {
    auto &s{*self};
    s.failures.check();
    // Dropped as its views were to be drawn, the frame has none to finish.
    if(s.dropped) return;
    if(!s.kept.colour || !s.finisher) throw std::runtime_error{"the Metal renderer has no views kept to finish"};
    id<MTLCommandBuffer> const commands{command_buffer(s.queue)};
    if(!s.arena.begin()) {
      s.dropped = true;
      return;
    }
    try {
      s.finisher->finish(commands, s.arena, s.kept, finish);
    } catch(...) {
      s.arena.end(commands);
      [commands commit];
      throw;
    }
    s.arena.end(commands);
    s.failures.watch(commands, "finishing the frame");
    [commands commit];
    s.finishing = commands;
  }
}

void world_renderer::hand_back(render::framebuffer &output) {
  @autoreleasepool {
    auto &s{*self};
    // Dropped as it was to be drawn or finished, the frame isn't there to read.
    if(s.dropped) return;
    if(!s.finisher || !s.finishing) throw std::runtime_error{"the Metal renderer has finished no frame"};
    if(!s.finisher->read(s.queue, output, s.watch, s.failures)) {
      s.dropped = true;
      return;
    }
    // No limit is needed: the GPU was done with these before it read the frame they drew, and only their handlers may still
    // be to run.
    for(auto const &[sent, doing] : {std::pair{s.kept_drawing, "drawing the 3D views"}, std::pair{s.finishing, "finishing the frame"}}) {
      [sent waitUntilCompleted];
      if(sent.status == MTLCommandBufferStatusError) throw std::runtime_error{std::string{"the Metal renderer failed "} + doing + ": " + describe(sent.error)};
    }
    s.failures.check();
  }
}

} // namespace corncob::metal
