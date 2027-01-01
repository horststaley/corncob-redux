#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include "menu_settings.h"
#include "pad.h"
#include "round_buttons.h"
#include "weapon_outline.h"

namespace corncob::android {

// A colour as Android has it: alpha, red, green and blue, from the top.
using argb = std::uint32_t;

// What the pad is drawn on, in points: Android's Canvas in the app.
class pad_canvas {
public:
  virtual ~pad_canvas() = default;
  // A rectangle with round corners, filled, and with an edge if that is any width.
  virtual void box(ios::menu_place const &at, double corner, argb fill, argb edge, double edge_width) = 0;
  // Bold words in the middle of a place, of a size but smaller, down to the least, where they are too wide for it; in
  // letters that are all as wide if even.
  virtual void words(std::string const &text, ios::menu_place const &at, double size, double least, argb colour, bool even = false) = 0;
  // A shape of steps in points, filled, or drawn as lines if those are any width.
  virtual void shape(std::span<ios::outline_step const> steps, argb colour, double line_width) = 0;
};

// The pad's buttons, sliders and stick, as the iPhone's app draws them.
class pad_drawing {
private:
  // What a drawing showed besides the buttons, whose changes the pad tells of itself.
  struct showing {
    unsigned int throttle{0};
    unsigned int most{0};
    double pulled{0};
    double steered{0};
    bool braking{false};
    bool throttle_held{false};
    bool rudder_held{false};
    std::array<bool, ios::round_buttons.size()> held{};
    std::array<std::optional<unsigned int>, ios::round_buttons.size()> ready{};
    std::optional<ios::thumb_stick::offset> stick;                             // Where the thumb landed, and the knob from there.
    ios::thumb_stick::offset knob{};
    std::string hint;

    bool operator==(showing const &) const = default;
  };
  showing last;

  static showing now(ios::pad const &pad);

public:
  // Whether the pad has changed since this was last asked, so that it needs drawing again.
  bool changed(ios::pad &pad);
  static void draw(ios::pad const &pad, pad_canvas &canvas);
};

} // namespace corncob::android
