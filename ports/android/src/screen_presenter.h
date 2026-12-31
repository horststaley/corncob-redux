#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include "gpu/gl_api.h"
#include "side_thread.h"
#include "touch_game.h"

struct ANativeWindow;

namespace corncob::android {

// Shows each frame on the app's surface with OpenGL ES: the processor's frame, uploaded, or the one the GPU finished, and the
// frame times' readout over it, square pixels, the rest black. All of OpenGL's work is done on a thread of its own, as the
// GPU and the display may make it wait for as long as they like: a frame is handed over as a copy, and one that comes while
// the last is still on its way is waited for a moment and then dropped, and the game goes on.
class screen_presenter {
private:
  struct drawing;
  std::shared_ptr<drawing> drawn;                                              // The side thread's, and this one's while that is done.
  side_thread side;
  bool has_window{false};
  bool first{true};                                                            // The next frame is the first on its surface.

public:
  // Throws std::runtime_error saying why nothing can be drawn.
  screen_presenter();
  ~screen_presenter();
  screen_presenter(screen_presenter const &) = delete;
  screen_presenter &operator=(screen_presenter const &) = delete;

  // The window to draw on from now on, or null as it goes: Android takes it away while the app is left.
  void show_on(ANativeWindow *window);
  bool shows() const noexcept {return has_window;}
  // The area is in the surface's pixels. Whether the frame is on its way to the screen, the one before it having got there;
  // the first on a surface is waited for.
  bool present(ios::shown_frame const &shown, ios::frame_area const &area);
  // The GPU's name, for reports.
  std::string const &device() const noexcept;
  // That the screen is late, and how late it was, once each.
  std::optional<std::string> note() {return side.note();}

  // The game's own OpenGL ES, for its GPU renderer, on the thread that draws the game. Work that takes long, as compiling
  // shaders does, is done by it on the thread beside, and waited for with a limit: what it throws is thrown here, and
  // std::runtime_error once the limit runs out, when the work may still be going on.
  void prepare(std::function<void(gpu::gl_context &)> work);
  // Whether the GPU is not too far behind for the game to begin another frame.
  bool takes(double now);
  // The game has given the GPU all of a frame.
  void give(double now);
  // That the GPU is late, and how late it was, once each.
  std::optional<std::string> gpu_note(double now);
  // Told at once that the game waited for a frame it needed back from the GPU, and that it never came.
  void on_giving_up(std::function<void(std::string const &)> told);
};

} // namespace corncob::android
