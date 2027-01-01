#include "gpu_frames.h"
#include <format>
#include <iostream>
#include <stdexcept>

namespace corncob::android {

namespace {

// How long the game waits, at the most, for frames it needs back from the GPU, as for the page behind a radio message.
GLuint64 constexpr read_limit{2'000'000'000};                                  // Nanoseconds.

} // anonymous namespace

EGLContext newest_context(EGLDisplay const display, EGLConfig const config, EGLContext const sharing) {
  for(EGLint const minor : {2, 1, 0}) {
    std::array<EGLint, 5> const version{EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, minor, EGL_NONE};
    if(EGLContext const made{eglCreateContext(display, config, sharing, version.data())}; made != EGL_NO_CONTEXT) return made;
  }
  throw std::runtime_error{std::format("this device makes no OpenGL ES 3 context (EGL error {:#x})", eglGetError())};
}

gpu_frames::gpu_frames(EGLDisplay const display, EGLConfig const config, EGLContext const sharing) :
  display{display},
  context{newest_context(display, config, sharing)} {
  std::array<EGLint, 5> constexpr smallest{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
  nowhere = eglCreatePbufferSurface(display, config, smallest.data());
  if(nowhere != EGL_NO_SURFACE) return;
  auto const error{eglGetError()};
  forget();
  throw std::runtime_error{std::format("this device gives the game's OpenGL ES nothing to draw on (EGL error {:#x})", error)};
}

void gpu_frames::forget() noexcept {
  // The context takes with it all that isn't the display's too.
  if(nowhere != EGL_NO_SURFACE) eglDestroySurface(display, nowhere);
  if(context != EGL_NO_CONTEXT && !let_go) eglDestroyContext(display, context);
  nowhere = EGL_NO_SURFACE;
  context = EGL_NO_CONTEXT;
}

void gpu_frames::make_current() {
  if(lost) throw std::runtime_error{"Android took the game's graphics away"};
  if(uncopied == pictures.size()) throw std::runtime_error{"the frames it finished could not be copied for the screen"};
  used = true;
  if(eglGetCurrentContext() == context) return;
  if(!eglMakeCurrent(display, nowhere, nowhere, context)) throw std::runtime_error{std::format("the game's OpenGL ES cannot be used (EGL error {:#x})", eglGetError())};
}

void gpu_frames::leave_thread() noexcept {
  if(eglGetCurrentContext() == context) eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}

gpu::gl_loader gpu_frames::loader() const noexcept {
  return [](char const *const name){return reinterpret_cast<gpu::gl_procedure>(eglGetProcAddress(name));};
}

void gpu_frames::wait_until_drawn() {
  GLsync const fence{glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0)};
  GLenum const waited{fence ? glClientWaitSync(fence, GL_SYNC_FLUSH_COMMANDS_BIT, read_limit) : static_cast<GLenum>(GL_WAIT_FAILED)};
  if(fence) glDeleteSync(fence);
  if(waited == GL_TIMEOUT_EXPIRED) {
    if(tell) tell(std::format("what=readback late={:.2f}", static_cast<double>(read_limit) / 1e9));
    throw std::runtime_error{std::format("the GPU had not drawn a frame after {} seconds", read_limit / 1'000'000'000)};
  }
  if(waited == GL_WAIT_FAILED) throw std::runtime_error{"the GPU can't be waited for"};
}

void gpu_frames::ask_after(double const now) {
  if(lost) {
    if(let_go) return;
    // It holds on to what it had on the GPU until it is current nowhere and destroyed.
    leave_thread();
    eglDestroyContext(display, context);
    set_aside();
    let_go = true;
    return;
  }
  while(!unfinished.empty()) {
    // One that can't be asked after counts as drawn, rather than stop the game for good.
    if(glClientWaitSync(unfinished.front(), 0, 0) == GL_TIMEOUT_EXPIRED) return;
    glDeleteSync(unfinished.front());
    unfinished.pop_front();
    queue.drawn(now);
  }
}

bool gpu_frames::takes(double const now) {
  ask_after(now);
  return queue.takes();
}

void gpu_frames::give(double const now) {
  if(!used || lost || eglGetCurrentContext() != context) return;
  used = false;
  GLsync const fence{glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0)};
  glFlush();
  if(!fence) return;
  unfinished.push_back(fence);
  queue.give(now);
}

void gpu_frames::set_aside() {
  if(!lost) for(GLsync const fence : unfinished) glDeleteSync(fence);
  unfinished.clear();
  queue = {};
}

std::optional<std::string> gpu_frames::note(double const now) {
  ask_after(now);
  return queue.note(now);
}

finished_picture *gpu_frames::copy(GLuint const finished, render::video_size const size) {
  if(lost) return nullptr;
  auto &into{pictures[next]};
  next = (next + 1) % static_cast<unsigned int>(pictures.size());
  if(into.read) {
    glWaitSync(into.read, 0, GL_TIMEOUT_IGNORED);
    glDeleteSync(into.read);
    into.read = nullptr;
  }
  // Left where the display gave up before it came to the picture.
  if(into.copied) glDeleteSync(into.copied);
  into.copied = nullptr;
  auto const width{static_cast<GLsizei>(size.width)};
  auto const height{static_cast<GLsizei>(size.height)};
  if(into.texture == 0) glGenTextures(1, &into.texture);
  if(framebuffers[0] == 0) glGenFramebuffers(static_cast<GLsizei>(framebuffers.size()), framebuffers.data());
  if(into.size.width != size.width || into.size.height != size.height) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, into.texture);
    for(GLint const filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, static_cast<GLenum>(filter), GL_NEAREST);
    for(GLint const wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, static_cast<GLenum>(wrap), GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    into.size = size;
  }
  glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffers[0]);
  glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, finished, 0);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffers[1]);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, into.texture, 0);
  glDisable(GL_SCISSOR_TEST);
  glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  // Not seen by the display before it is flushed.
  into.copied = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  glFlush();
  GLenum const error{glGetError()};
  if(error == GL_NO_ERROR && into.copied) {
    uncopied = 0;
    return &into;
  }
  if(!failure_reported) std::cerr << std::format("WARNING: a frame could not be copied for the screen (OpenGL error {:#x}), so frames were dropped\n", error) << std::flush;
  failure_reported = true;
  if(into.copied) glDeleteSync(into.copied);
  into.copied = nullptr;
  // Its texture may be what could not be made, so it is made again.
  into.size = {0, 0};
  if(uncopied != pictures.size()) ++uncopied;
  return nullptr;
}

} // namespace corncob::android
