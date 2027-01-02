#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>
#include "graphics/depth_raster.h"

namespace corncob::gpu {

// What a pass's faces surely hide, by tiles of the view: for each tile, a reciprocal depth that whatever the pass leaves
// in every one of its pixels is nearer than. A smooth edge's fringe that reaches no nearer than that fails the shaders'
// depth test, whatever else is drawn, so it need not be found. It errs only towards hiding nothing.
class covered_tiles {
private:
  static int constexpr tile{8};
  graphics::clip_rectangle bounds{};
  int across{0};
  int down{0};
  std::vector<float> nearest;                                                  // 0 where a tile isn't wholly covered.
  std::vector<float> row;

public:
  // What is covered so far, for looking up pixel by pixel; until the next clear() or cover().
  class lookup {
  private:
    float const *nearest;
    std::size_t across;
    int left;
    int top;

  public:
    lookup(float const *const tiles, int const width, int const view_left, int const view_top) : nearest{tiles}, across{static_cast<std::size_t>(width)}, left{view_left}, top{view_top} {}
    // The tile that holds a pixel of the view.
    float const *at(int const x, int const y) const noexcept {
      return nearest + static_cast<std::size_t>(static_cast<unsigned int>(y - top) / tile) * across + static_cast<unsigned int>(x - left) / tile;
    }
    // Whether a fringe that passes the depth test up to `reach` is hidden at a pixel of the view.
    bool hides(int const x, int const y, float const reach) const noexcept {return reach < *at(x, y);}
  };
  lookup look() const noexcept {return {nearest.data(), across, bounds.left, bounds.top};}
  // Starts a pass of this view, in which nothing is covered.
  void clear(graphics::clip_rectangle const &view_bounds);
  // Takes a face that the shaders fill solidly as the fan of `corners`, clipped and projected, at the reciprocal depth
  // `anchor` or, where that is 0, at its triangles' `planes`, as solid_vertex has them.
  void cover(graphics::perspective_view const &view, std::span<graphics::projected_point const> corners, std::span<std::array<float, 3> const> planes, float anchor);
  // Whether such a fringe is hidden at every pixel of a rectangle within the view.
  bool hides(graphics::clip_rectangle const &pixels, float reach) const noexcept;
};

} // namespace corncob::gpu
