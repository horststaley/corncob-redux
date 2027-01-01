#include "metal/metal_support.h"
#include <algorithm>
#include <chrono>
#include <cstring>

#if !__has_feature(objc_arc)
#error "the Metal renderer is compiled with automatic reference counting"
#endif

namespace corncob::metal {

std::string describe(NSError *const error) {
  if(!error) return "no reason given";
  return error.localizedDescription ? std::string{error.localizedDescription.UTF8String} : std::string{"no reason given"};
}

std::string failed(std::string const &step, NSError *const error) {
  return "the Metal renderer failed " + step + (error ? ", error " + std::to_string(error.code) : std::string{}) + ": " + describe(error);
}

id<MTLCommandBuffer> command_buffer(id<MTLCommandQueue> const queue) {
  /// The queue's next command buffer, or the reason there is none
  id<MTLCommandBuffer> const commands{[queue commandBuffer]};
  if(!commands) throw std::runtime_error{"the Metal renderer could not get a command buffer"};
  return commands;
}

id<MTLLibrary> compile_library(id<MTLDevice> const device, unsigned char const *const source, NSDictionary<NSString *, NSObject *> *const macros) {
  MTLCompileOptions *const options{[MTLCompileOptions new]};
  // The shaders round as the processor does, so no fast maths: no reassociation, no approximate division or roots.
  if(@available(iOS 18.0, macOS 15.0, *)) {
    options.mathMode = MTLMathModeSafe;
  } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = NO;
#pragma clang diagnostic pop
  }
  if(macros) options.preprocessorMacros = macros;
  NSError *error{nil};
  id<MTLLibrary> const library{[device newLibraryWithSource:[NSString stringWithUTF8String:reinterpret_cast<char const *>(source)] options:options error:&error]};
  if(!library) throw std::runtime_error{"the Metal renderer's shaders did not compile: " + describe(error)};
  return library;
}

id<MTLFunction> function(id<MTLLibrary> const library, char const *const name) {
  id<MTLFunction> const found{[library newFunctionWithName:[NSString stringWithUTF8String:name]]};
  if(!found) throw std::runtime_error{std::string{"the Metal renderer's shaders have no "} + name};
  return found;
}

id<MTLTexture> make_texture(id<MTLDevice> const device, MTLPixelFormat const format, render::video_size const size, MTLTextureUsage const usage) {
  MTLTextureDescriptor *const descriptor{[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:std::max(size.width, 1u) height:std::max(size.height, 1u)
                                                                                         mipmapped:NO]};
  descriptor.storageMode = MTLStorageModePrivate;
  descriptor.usage = usage;
  id<MTLTexture> const texture{[device newTextureWithDescriptor:descriptor]};
  if(!texture) throw std::runtime_error{"the Metal renderer could not make a texture"};
  return texture;
}

bool wait_for_chip(dispatch_semaphore_t const signalled, chip_watch *const watch, char const *const wait) {
  // Without a watch, as in the capture tool, which has no game to hold up, a slow Mac may take as long as it needs.
  if(!watch) return dispatch_semaphore_wait(signalled, DISPATCH_TIME_FOREVER) == 0;
  if(dispatch_semaphore_wait(signalled, DISPATCH_TIME_NOW) == 0) return true;
  double const allowed{watch->allowance()};
  if(allowed <= 0) return false;
  auto const began{std::chrono::steady_clock::now()};
  if(dispatch_semaphore_wait(signalled, dispatch_time(DISPATCH_TIME_NOW, static_cast<std::int64_t>(allowed * NSEC_PER_SEC))) == 0) return true;
  auto const now{std::chrono::steady_clock::now()};
  watch->ran_out(wait, std::chrono::duration<double>(now - began).count(), std::chrono::duration<double>(now.time_since_epoch()).count());
  return false;
}

bool commit_and_wait(id<MTLCommandBuffer> const commands, chip_watch *const watch, char const *const wait) {
  // The handler keeps the semaphore, so one that comes after the wait ran out still has it to signal.
  dispatch_semaphore_t const completed{dispatch_semaphore_create(0)};
  std::shared_ptr<chip_watch::counter> const count{watch ? watch->expect() : nullptr};
  [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
    if(count) ++*count;
    dispatch_semaphore_signal(completed);
  }];
  [commands commit];
  return wait_for_chip(completed, watch, wait);
}

upload_arena::upload_arena(id<MTLDevice> const device, chip_watch *const watch) : device{device}, watch{watch}, free{dispatch_semaphore_create(count)} {}

upload_arena::~upload_arena() {
  // Each buffer's frame done with before the semaphore goes, as it must be at least as full as when made. No limit is
  // needed: the renderer lets its arena go only once the chip has completed all it was given.
  for(unsigned int i{0}; i != count; ++i) dispatch_semaphore_wait(free, DISPATCH_TIME_FOREVER);
  for(unsigned int i{0}; i != count; ++i) dispatch_semaphore_signal(free);
}

bool upload_arena::begin() {
  if(open) throw std::logic_error{"a frame's uploads begun twice"};
  if(!wait_for_chip(free, watch, "buffers")) return false;
  current = (current + 1) % count;
  used = 0;
  open = true;
  return true;
}

std::pair<id<MTLBuffer>, NSUInteger> upload_arena::put(void const *const bytes, std::size_t const size) {
  if(!open) throw std::logic_error{"uploads outside a frame"};
  // Offsets aligned for any buffer argument.
  std::size_t constexpr alignment{256};
  std::size_t const at{(used + alignment - 1) / alignment * alignment};
  auto &buffer{buffers[current]};
  if(!buffer || at + std::max<std::size_t>(size, 1) > buffer.length) {
    // A larger buffer from here on; what was put in the old one stays alive as long as the command buffers using it.
    std::size_t const capacity{std::max<std::size_t>({std::size_t{4} << 20, size * 2, buffer ? buffer.length * 2 : 0})};
    buffer = [device newBufferWithLength:capacity options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
    if(!buffer) throw std::runtime_error{"the Metal renderer could not make an upload buffer"};
    if(size != 0) std::memcpy(buffer.contents, bytes, size);
    used = size;
    return {buffer, 0};
  }
  if(size != 0) std::memcpy(static_cast<std::byte *>(buffer.contents) + at, bytes, size);
  used = at + size;
  return {buffer, at};
}

void upload_arena::end(id<MTLCommandBuffer> const commands) {
  if(!open) return;
  open = false;
  dispatch_semaphore_t const signalled{free};
  std::shared_ptr<chip_watch::counter> const count{watch ? watch->expect() : nullptr};
  [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
    if(count) ++*count;
    dispatch_semaphore_signal(signalled);
  }];
}

void failure_note::watch(id<MTLCommandBuffer> const commands, char const *const step) {
  std::string const what{step};
  std::shared_ptr<noted> const note{shared};
  [commands addCompletedHandler:^(id<MTLCommandBuffer> const done) {
    if(done.status != MTLCommandBufferStatusError) return;
    std::scoped_lock const held{note->lock};
    if(note->reason.empty()) note->reason = failed(what, done.error);
  }];
}

void failure_note::check() {
  std::string found;
  {
    std::scoped_lock const held{shared->lock};
    found.swap(shared->reason);
  }
  if(!found.empty()) throw std::runtime_error{found};
}

} // namespace corncob::metal
