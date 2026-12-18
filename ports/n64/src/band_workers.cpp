#include "graphics/band_workers.h"
#include <libdragon.h>

// The N64 has one processor and no threads to share drawing with, so the renderer always draws on the game's one thread
// (one drawing thread makes no pool) and no pool is ever made. These definitions stand in for the PC's only so that the
// game links.
namespace corncob::graphics {

band_workers::band_workers(unsigned int const threads) {
  assertf(false, "The N64 build has no threads to draw %u bands with", threads);
}

band_workers::~band_workers() = default;

void band_workers::stop() noexcept {}

void band_workers::serve() noexcept {}

void band_workers::run(unsigned int /*jobs*/, std::function_ref<void(unsigned int)> /*work*/, std::function_ref<void()> /*alongside*/) noexcept {}

void band_workers::run(unsigned int /*jobs*/, std::function_ref<void(unsigned int)> /*work*/) noexcept {}

} // namespace corncob::graphics
