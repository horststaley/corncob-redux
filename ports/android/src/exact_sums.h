#pragma once

namespace corncob::android {

// A sum of two doubles as the double nearest it and what that leaves out, itself a double: together the sum exactly, where
// each step towards it stays finite (Knuth's two-sum). Near the largest double a step may not, though the sum itself does,
// and then two sums may be compared wrongly. Built without contracting floating-point operations.
struct exact_sum {
  double nearest;
  double rest;

  constexpr exact_sum(double const a, double const b) : nearest{a + b} {
    double const of_b{nearest - a};
    rest = (a - (nearest - of_b)) + (b - of_b);
  }
  // Of the exact sums. Rounding never puts two out of order, so only where they round alike does the rest decide.
  constexpr bool operator>(exact_sum const &other) const {return nearest > other.nearest || (nearest == other.nearest && rest > other.rest);}
};

} // namespace corncob::android
