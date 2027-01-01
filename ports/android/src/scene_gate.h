#pragma once

#include <optional>
#include <string>
#include "pad.h"

namespace corncob::android {

// Keeps the game's picture and the buttons over it to one scene. They are two surfaces, and Android draws the buttons and
// shows each when it is ready, the buttons at times much later: so the frames of a new scene are held back until its
// buttons are on their way to the screen, though never for longer than the limit. Times are seconds of one steady clock.
class scene_gate {
private:
  std::optional<ios::pad_context> scene;                                       // None before the first.
  int asked{0};                                                                // The drawings of new scenes' buttons, by number: the last asked for,
  int drawn{0};                                                                // and the last on its way to the screen.
  double since{0};                                                             // When frames began to be held back.
  bool told{false};
  std::optional<double> took;

public:
  static double constexpr limit{2};                                            // A busy emulator has taken 2.6 s over the first buttons of all.

  // The buttons are about to be drawn for a scene. If it is a new one, the drawing's number.
  std::optional<int> draws(ios::pad_context next, double now);
  // The drawing of that number is on its way to the screen.
  void shown(int number, double now);
  // Whether the game's frames may be shown.
  bool open(double now) const {return drawn == asked || now - since >= limit;}
  // Before the first scene there are no buttons to draw.
  bool begun() const {return scene.has_value();}
  // For the session's record, once each: that the buttons are late, and how long they took in the end.
  std::optional<std::string> note(double now);
};

} // namespace corncob::android
