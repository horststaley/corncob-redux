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
  // A page, and which of those it shows one after another.
  struct view {
    interface_page page;
    unsigned int part{0};

    bool operator==(view const &) const = default;
  };

  front_end &front;
  menu_pointer pointer;
  std::optional<view> shown;                                                   // As last seen, whose drawing the player touches; none before the first.
  unsigned int acts{0};                                                        // The front end's, but for what else acts while something is held.
  int scrolled{0};
  double pressed_at{0};
  double seen_at{0};                                                           // The latest frame.
  double ends_from{0};                                                         // When a press on what can't be undone begins to count,
  bool may_end{false};                                                         // and whether the one held did.

  view current() const;
  // Lets go of what is held, if the page has changed; whether it is the one last seen.
  bool follow();

public:
  static double constexpr ending_waits{0.6};                                   // How long a page shows before an answer that can't be undone counts.

  explicit menu_touch(front_end &front);
  // Once each frame is on the screen, in flight too, so that a page counts as shown from when it can be seen. Until then
  // it takes no press.
  void frame(double now);
  void press(render::frame_point at, double now);
  void move(render::frame_point at);
  // None if nothing was held, or it was a tap on a page that came too lately for one to be meant. A drag may begin at once,
  // as it chooses nothing. Told when it lifted, it knows a press held too long for one even where no frame has shown since.
  std::optional<menu_gesture> release(render::frame_point at, double now = 0);
  void cancel();
  // Whether the page is the one last seen, so that a button beside it, tapped before this frame, was meant for it.
  bool seen() const;
  // The frame just drawn never reached the screen: nothing it has can be meant, until it has shown long enough.
  void unseen();
  // The screen changed its shape, as when a phone unfolds: what the page shown has stands elsewhere, and settles as long.
  void resized();
};

} // namespace corncob::game
