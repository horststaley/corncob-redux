#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#include "maths/fixed.h"
#include "maths/random.h"

namespace corncob::graphics {

void regenerate_ground_point(maths::world_position &point, maths::world_position const &observer, maths::random_source &random, double range_multiplier = 1.0) noexcept;
maths::world_position generate_star_point(maths::random_source &random) noexcept;

class ground_field {
private:
  unsigned int budget{80};                                                     // The dots an even share for each doubling of distance would show.
  std::vector<maths::world_position> ground = std::vector<maths::world_position>(80);
  std::array<maths::world_position, 80> sky{};
  bool ready{false};
  double range_multiplier{1.0};
  std::optional<maths::world_position> placed;                                 // Where the dots were last chosen around; none while the native bank stands in for them.
  // What update() works out for a cell from its hash alone, kept while the cells around the observer stay the same: each
  // grid's cells near it, by their row and column wrapped to 16. Each cell is found by its key and its dot's place within
  // it, read together; then, for a dot near enough, its growth; and its size only where a bound on its reach can't decide:
  // apart, so that a cell's visit reads as little memory as it needs.
  struct alignas(16) cell_place {
    uint64_t key{~uint64_t{0}};                                                // The cell's row and column but for the bits wrapped, and grid; or none.
    float x{0};                                                                // The dot's place in its cell, a fraction of 21 bits, which a float keeps exactly.
    float y{0};
  };
  // A cell's dot is the same whichever field holds it, so a copy of the field, as the renderer makes each frame, keeps its
  // own rather than copying them.
  struct cell_dots {
    std::vector<cell_place> places;
    std::vector<float> growths;                                                // The size to the power of reach_growth, to bound a dot's reach (update()'s reach_per_growth gives the bounds their margin).
    std::vector<double> sizes;

    cell_dots() = default;
    cell_dots(cell_dots const &) noexcept {}
    cell_dots &operator=(cell_dots const &) noexcept { return *this; }
  };
  cell_dots cells;

public:
  void density(unsigned int count);
  void range(double multiplier);
  void initialise(maths::world_position const &observer, maths::random_source &random);
  // Chooses the dots around the observer, unless they are not shown: then only the banks are made, as they would have been.
  void update(maths::world_position const &observer, maths::random_source &random, bool shown = true);
  std::span<maths::world_position> points() noexcept;
  std::span<maths::world_position const> stars() const noexcept;
};

} // namespace corncob::graphics
