#pragma once

#include <optional>
#include <string>
#include "game/front_end.h"
#include "game/menu_pointer.h"
#include "render/framebuffer.h"

namespace corncob::game {

// What a finger or the mouse's button did on a menu's page, for the session's record.
struct menu_gesture {
  interface_page page;
  std::optional<std::string> item;                                             // A tap's, as front_end::tap names it, or "none" beside everything.
  int rows{0};                                                                 // How far a drag scrolled in all, up and down alike.
};

// Works the front end's menus with one finger or the mouse, on every platform. Places are the menu's own pixels, and
// times seconds of one steady clock.
class menu_touch {
private:
  front_end &front;
  menu_pointer pointer;
  std::optional<interface_page> shown;                                         // As last seen, whose drawing the player touches; none before the first.
  unsigned int acts{0};                                                        // The front end's, but for what else acts while something is held.
  int scrolled{0};

  void follow(double now);

public:
  explicit menu_touch(front_end &front);
  // Each frame, so that a page counts as shown from when it came.
  void frame(double now);
  void press(render::frame_point at, double now);
  void move(render::frame_point at, double now);
  // None if nothing was held, or it was a tap on a page that came too lately for one to be meant. A drag may begin at once,
  // as it chooses nothing.
  std::optional<menu_gesture> release(render::frame_point at, double now);
  void cancel();
  // The frame just drawn never reached the screen: nothing it has can be meant, until it has shown long enough.
  void unseen();
};

} // namespace corncob::game
