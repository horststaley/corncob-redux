#include "metal_presenter.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include "graphics/full_colour.h"
#include "metal/metal_support.h"
#include "render/frame_timing.h"

namespace corncob::ios {

namespace {

// Must match finisher_shaders.metal's present_uniforms.
struct present_uniforms {
  float rectangle[4];
  float drawable[4];
};

} // anonymous namespace

CGRect frame_placement(CGRect const area, render::video_size const size, bool const fills) {
  /// The frame is at most 1920 across, which a whole-number scale would leave small on wider screens
  if(size.width == 0 || size.height == 0) return CGRectNull;
  if(fills) return area;
  double const scale{std::min(area.size.width / size.width, area.size.height / size.height)};
  double const width{size.width * scale};
  double const height{size.height * scale};
  return CGRectMake(area.origin.x + std::floor((area.size.width - width) / 2), area.origin.y + std::floor((area.size.height - height) / 2), width, height);
}

metal_presenter::metal_presenter(id<MTLDevice> const device, id<MTLCommandQueue> const queue, CAMetalLayer *const layer, metal::chip_watch *const watch) :
  device{device},
  queue{queue},
  layer{layer},
  watch{watch},
  in_flight{dispatch_semaphore_create(3)} {
  layer.device = device;
  layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
  layer.framebufferOnly = YES;
  id<MTLLibrary> const library{metal::compile_library(device, corncob_metal_finisher_shaders, @{@"FUSED": graphics::glow_spread::fused ? @1 : @0})};
  auto make{[&](bool const blend){
    MTLRenderPipelineDescriptor *const descriptor{[MTLRenderPipelineDescriptor new]};
    descriptor.vertexFunction = metal::function(library, "present_vertex");
    descriptor.fragmentFunction = metal::function(library, blend ? "present_blended_fragment" : "present_fragment");
    descriptor.colorAttachments[0].pixelFormat = layer.pixelFormat;
    if(blend) {
      auto *const target{descriptor.colorAttachments[0]};
      target.blendingEnabled = YES;
      target.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
      target.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
      target.sourceAlphaBlendFactor = MTLBlendFactorZero;
      target.destinationAlphaBlendFactor = MTLBlendFactorOne;
    }
    NSError *error{nil};
    id<MTLRenderPipelineState> const made{[device newRenderPipelineStateWithDescriptor:descriptor error:&error]};
    if(!made) throw std::runtime_error{"the screen's pipeline could not be made: " + metal::describe(error)};
    return made;
  }};
  opaque = make(false);
  blended = make(true);
  MTLSamplerDescriptor *const sampling{[MTLSamplerDescriptor new]};
  sampling.minFilter = MTLSamplerMinMagFilterNearest;
  sampling.magFilter = MTLSamplerMinMagFilterNearest;
  sampling.sAddressMode = MTLSamplerAddressModeClampToEdge;
  sampling.tAddressMode = MTLSamplerAddressModeClampToEdge;
  nearest = [device newSamplerStateWithDescriptor:sampling];
}

id<MTLTexture> metal_presenter::upload(std::array<id<MTLTexture>, 3> &textures, render::framebuffer const &frame) {
  auto &texture{textures[next]};
  if(!texture || texture.width != frame.width || texture.height != frame.height) {
    MTLTextureDescriptor *const descriptor{[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:frame.width height:frame.height mipmapped:NO]};
    descriptor.storageMode = MTLStorageModeShared;
    descriptor.usage = MTLTextureUsageShaderRead;
    texture = [device newTextureWithDescriptor:descriptor];
  }
  [texture replaceRegion:MTLRegionMake2D(0, 0, frame.width, frame.height) mipmapLevel:0 withBytes:frame.pixels.data() bytesPerRow:frame.width * sizeof(render::rgba_pixel)];
  return texture;
}

bool metal_presenter::present(render::framebuffer const *const pixels, id<MTLTexture> const texture, render::video_size const texture_size,
                              render::framebuffer const *const readout, CGRect const area, bool const fills) {
  @autoreleasepool {
    // The textures written now were last shown three frames ago, which the GPU must be done with: if it isn't in time, they
    // are left alone and the frame is dropped.
    if(!metal::wait_for_chip(in_flight, watch, "screen")) return false;
    // The wait for the GPU counts as the swap, which on the desktop waits for it.
    render::mark_frame(render::frame_part::swap);
    id<MTLTexture> shown{texture};
    render::video_size size{texture_size};
    if(pixels && !pixels->pixels.empty()) {
      shown = upload(uploads, *pixels);
      size = {pixels->width, pixels->height};
    }
    id<MTLTexture> const over{readout && !readout->pixels.empty() ? upload(readouts, *readout) : nil};
    render::mark_frame(render::frame_part::upload);
    id<MTLCommandBuffer> const commands{[queue commandBuffer]};
    if(!commands) {
      // Nothing to wait for: the frame is dropped, and its permit given back, so that the next present doesn't hang. Its
      // textures stay the next frame's to write, as the GPU is done with them, so the permits still match the textures
      // the GPU may be reading.
      dispatch_semaphore_signal(in_flight);
      return false;
    }
    next = (next + 1) % static_cast<unsigned int>(uploads.size());
    dispatch_semaphore_t const signalled{in_flight};
    std::shared_ptr<metal::chip_watch::counter> const count{watch->completed()};
    [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
      ++*count;
      dispatch_semaphore_signal(signalled);
    }];
    id<CAMetalDrawable> const drawable{[layer nextDrawable]};
    bool const presenting{drawable && shown && size.width != 0 && size.height != 0};
    if(presenting) {
      MTLRenderPassDescriptor *const pass{[MTLRenderPassDescriptor renderPassDescriptor]};
      pass.colorAttachments[0].texture = drawable.texture;
      pass.colorAttachments[0].loadAction = MTLLoadActionClear;
      pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
      pass.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLRenderCommandEncoder> const encoder{[commands renderCommandEncoderWithDescriptor:pass]};
      if(!encoder) {
        // The frame is dropped, not shown undrawn; the commands are still committed, to give back the permit.
        if(!dropped_frame_reported) std::cerr << "WARNING: Metal began no encoder for the screen, so frames were dropped\n";
        dropped_frame_reported = true;
        [commands commit];
        return false;
      }
      CGRect const placed{frame_placement(area, size, fills)};
      double const scale{placed.size.width / size.width};
      present_uniforms uniforms{
        .rectangle{static_cast<float>(placed.origin.x), static_cast<float>(placed.origin.y), static_cast<float>(placed.size.width), static_cast<float>(placed.size.height)},
        .drawable{static_cast<float>(drawable.texture.width), static_cast<float>(drawable.texture.height), 0, 0},
      };
      [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:0];
      [encoder setFragmentSamplerState:nearest atIndex:0];
      [encoder setRenderPipelineState:opaque];
      [encoder setFragmentTexture:shown atIndex:0];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
      if(over) {
        // The readout at its own size against the frame's, from the frame's top left, as the desktop draws it.
        uniforms.rectangle[2] = static_cast<float>(readout->width * scale);
        uniforms.rectangle[3] = static_cast<float>(readout->height * scale);
        [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:0];
        [encoder setRenderPipelineState:blended];
        [encoder setFragmentTexture:over atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
      }
      [encoder endEncoding];
      [commands presentDrawable:drawable];
    }
    [commands commit];
    render::mark_frame(render::frame_part::swap);
    return presenting;
  }
}

} // namespace corncob::ios
