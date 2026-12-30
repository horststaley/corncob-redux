#pragma once

#include <memory>
#include <optional>
#include <string>
#include "side_thread.h"
#include "touch_game.h"

struct ANativeWindow;

namespace corncob::android {

// Shows each frame on the app's surface with OpenGL ES: the processor's frame, uploaded, and the frame times' readout over
// it, square pixels, the rest black. All of OpenGL's work is done on a thread of its own, as the GPU and the display may
// make it wait for as long as they like: a frame is handed over as a copy, and one that comes while the last is still on
// its way is waited for a moment and then dropped, and the game goes on.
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
};

} // namespace corncob::android
