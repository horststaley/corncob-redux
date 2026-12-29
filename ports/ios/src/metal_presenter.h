#pragma once

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <array>
#include "render/framebuffer.h"
#include "render/video_mode.h"

namespace corncob::metal {
class chip_watch;
} // namespace corncob::metal

namespace corncob::ios {

// Where a frame of this size is shown in the area: as large as fits, square pixels, centred, in the area's units.
// One made to fill the area does, though a frame of whole pixels has its shape only to within one.
CGRect frame_placement(CGRect area, render::video_size size, bool fills = false);

// Shows each frame in the layer: the processor's frame, uploaded, or the GPU's finished frame, drawn after it on the
// same queue, fitted within the rectangle, square pixels, the rest black; and the frame times' readout over it.
class metal_presenter {
private:
  id<MTLDevice> device;
  id<MTLCommandQueue> queue;
  CAMetalLayer *layer;
  metal::chip_watch *watch;
  id<MTLRenderPipelineState> opaque;
  id<MTLRenderPipelineState> blended;
  id<MTLSamplerState> nearest;
  // The processor's frames, in turn, so that one is never written while the GPU still shows it.
  std::array<id<MTLTexture>, 3> uploads{};
  std::array<id<MTLTexture>, 3> readouts{};
  unsigned int next{0};
  // Whether a frame dropped for want of an encoder has been reported, as it is once.
  bool dropped_frame_reported{false};
  dispatch_semaphore_t in_flight;

  id<MTLTexture> upload(std::array<id<MTLTexture>, 3> &textures, render::framebuffer const &frame);

public:
  // Its wait for the GPU is the watch's to limit, which must outlive it.
  metal_presenter(id<MTLDevice> device, id<MTLCommandQueue> queue, CAMetalLayer *layer, metal::chip_watch *watch);
  // area is where the frame may go, in the drawable's pixels: the screen clear of its notch and rounded corners. Whether
  // the frame was presented: one is dropped when Metal gives no command buffer, encoder or drawable, or
  // when the wait for the GPU runs out.
  bool present(render::framebuffer const *pixels, id<MTLTexture> texture, render::video_size texture_size, render::framebuffer const *readout, CGRect area, bool fills);
};

} // namespace corncob::ios
