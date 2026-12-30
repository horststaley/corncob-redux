#include "weapon_outline.h"

namespace corncob::ios {

std::vector<outline_step> weapon_outline(weapon_drawing const drawing) {
  using enum outline_step::kind;
  switch(drawing) {
  case weapon_drawing::guns: {
    // A sight: a ring, and a line across it at each quarter.
    std::vector<outline_step> steps{{circle, {{0, 0}, {0.15, 0}}}};
    for(outline_step::point const way : {outline_step::point{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
      steps.push_back({move, {{way.x * 0.09, way.y * 0.09}}});
      steps.push_back({line, {{way.x * 0.23, way.y * 0.23}}});
    }
    return steps;
  }
  case weapon_drawing::missile:
    // Pointing up to the right, with fins at its tail.
    return {{move, {{0.2, -0.2}}}, {line, {{0.17, -0.1}}}, {line, {{-0.07, 0.14}}}, {line, {{-0.07, 0.22}}}, {line, {{-0.13, 0.17}}}, {line, {{-0.2, 0.2}}},
            {line, {{-0.17, 0.13}}}, {line, {{-0.22, 0.07}}}, {line, {{-0.14, 0.07}}}, {line, {{0.1, -0.17}}}};
  case weapon_drawing::cannon:
    // A shell on end.
    return {{move, {{-0.09, 0.2}}}, {line, {{-0.09, -0.04}}}, {quadratic, {{-0.08, -0.17}, {0, -0.24}}}, {quadratic, {{0.08, -0.17}, {0.09, -0.04}}}, {line, {{0.09, 0.2}}}};
  case weapon_drawing::bomb:
    // Nose down, its fins above.
    return {{move, {{-0.13, -0.24}}}, {line, {{0.13, -0.24}}}, {line, {{0.04, -0.1}}}, {cubic, {{0.14, 0.0}, {0.12, 0.17}, {0, 0.22}}},
            {cubic, {{-0.12, 0.17}, {-0.14, 0.0}, {-0.04, -0.1}}}};
  }
  return {};
}

} // namespace corncob::ios
