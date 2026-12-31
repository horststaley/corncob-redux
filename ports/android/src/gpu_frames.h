#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include "frame_queue.h"
#include "gpu/gl_api.h"
#include "render/video_mode.h"

namespace corncob::android {

// A new context of the newest OpenGL ES there is, from 3.2 down to 3.0; throws std::runtime_error if there is none.
EGLContext newest_context(EGLDisplay display, EGLConfig config, EGLContext sharing);

// A frame the GPU finished, copied for the display, whose context shares it: the display waits for the copy by the one
// fence, on the GPU, and leaves the other for when it has read it.
struct finished_picture {
  GLuint texture{0};
  render::video_size size{0, 0};
  GLsync copied{nullptr};
  GLsync read{nullptr};
};

// The context the game's GPU renderer draws in, on the thread that draws the game, beside the display's own. Nothing here
// waits for the GPU without a limit.
class gpu_frames final : public gpu::gl_context {
private:
  EGLDisplay display;
  EGLContext context{EGL_NO_CONTEXT};
  EGLSurface nowhere{EGL_NO_SURFACE};
  std::atomic<bool> used{false};                                               // Since the last frame was given; set where the renderer is made too.
  frame_queue queue;
  std::deque<GLsync> unfinished;                                               // The fence of each frame in the queue.
  // One is shown, one waits to be, and one is copied into.
  std::array<finished_picture, 3> pictures;
  std::array<GLuint, 2> framebuffers{};                                        // The copy's source and target.
  unsigned int next{0};
  unsigned int uncopied{0};                                                    // Copies failed in a row: once each picture's has, the renderer is told it can't draw.
  bool failure_reported{false};
  std::atomic<bool> lost{false};                                               // Said on the display's thread.
  std::function<void(std::string const &)> tell;
  bool let_go{false};                                                          // The lost context, by the game's thread.

  void forget() noexcept;
  // Which frames in the queue are drawn by now. A lost context is let go of here, on the game's thread.
  void ask_after(double now);

public:
  // Throws std::runtime_error if this device can't draw so.
  gpu_frames(EGLDisplay display, EGLConfig config, EGLContext sharing);
  // Not current anywhere by then.
  ~gpu_frames() override {forget();}
  gpu_frames(gpu_frames const &) = delete;
  gpu_frames &operator=(gpu_frames const &) = delete;

  void make_current() override;
  void release() noexcept override {}                                          // It stays current: nothing else draws on its thread.
  gpu::gl_loader loader() const noexcept override;
  void wait_until_drawn() override;
  // For the session's record: told on the game's thread that a frame it needed back never came, at once, as that may end the game.
  void on_giving_up(std::function<void(std::string const &)> told) {tell = std::move(told);}
  // Android has taken the graphics away, as it may when it resets the GPU: from now on the renderer is told so whenever it
  // would draw, and nothing is shown of it.
  void lose() noexcept {lost = true;}
  // Current no longer on this thread, for another to use it.
  void leave_thread() noexcept;

  // Whether the game may begin a frame, the GPU not being behind.
  bool takes(double now);
  // The frame is done here: the GPU has it to draw, if the game drew any of it there.
  void give(double now);
  // Nothing asks after the frames in the queue any more, or not until the screen is back: that time isn't the GPU's to answer for.
  void set_aside();
  // For the session's record, once each: that the GPU is late, and how late it was.
  std::optional<std::string> note(double now);
  // Copies a frame the game finished into a picture for the display, which must be done with those before; null if it
  // can't. After three such in a row make_current throws, and the processor draws from then on.
  finished_picture *copy(GLuint finished, render::video_size size);
};

} // namespace corncob::android
