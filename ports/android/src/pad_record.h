#pragma once

#include <string>
#include <variant>
#include <vector>
#include "pad_drawing.h"

namespace corncob::android {

// A drawing of the pad kept to be drawn later: the game draws it on its own thread, and Android has it drawn on another.
class pad_record final : public pad_canvas {
public:
  struct a_box {
    ios::menu_place at;
    double corner;
    argb fill;
    argb edge;
    double edge_width;
  };
  struct some_words {
    std::string text;
    ios::menu_place at;
    double size;
    double least;
    argb colour;
    bool even;
  };
  struct a_shape {
    std::vector<ios::outline_step> steps;
    argb colour;
    double line_width;
  };

private:
  std::vector<std::variant<a_box, some_words, a_shape>> drawn;

public:
  void box(ios::menu_place const &at, double const corner, argb const fill, argb const edge, double const edge_width) override {
    drawn.emplace_back(a_box{at, corner, fill, edge, edge_width});
  }
  void words(std::string const &text, ios::menu_place const &at, double const size, double const least, argb const colour, bool const even) override {
    drawn.emplace_back(some_words{text, at, size, least, colour, even});
  }
  void shape(std::span<ios::outline_step const> const steps, argb const colour, double const line_width) override {
    drawn.emplace_back(a_shape{{steps.begin(), steps.end()}, colour, line_width});
  }

  // Draws all of it, in the order it was drawn.
  void play(pad_canvas &canvas) const;
};

} // namespace corncob::android
