#pragma once

#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include "graphics/world_backend.h"
#include "metal/chip_watch.h"
#include "render/video_mode.h"

// In place of an app's GPU renderer, for checks of the phones' app where there is no GPU: the game falls back to
// the processor, or, for a check that says one is there, takes its empty frames, and those it drops.
namespace corncob::ios {

inline bool made_up_gpu{false};                                                // Whether there is one that draws nothing,
inline unsigned int gpu_drops{0};                                              // how many of its next frames it drops,
inline std::function<void()> gpu_draws;                                        // and what to do as it draws each.

class port_renderer final : public graphics::world_backend {
private:
  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {}
  std::string const none;

public:
  port_renderer(void *, void *, metal::chip_watch *) {
    if(!made_up_gpu) throw std::runtime_error{"checks have no GPU"};
  }
  bool take_dropped() {
    if(gpu_draws) gpu_draws();
    if(gpu_drops == 0) return false;
    --gpu_drops;
    return true;
  }
  std::string const &device() const noexcept {return none;}
  std::string const &finishing_failure() const noexcept {return none;}
  void *finished_texture() const noexcept {return nullptr;}
  render::video_size finished_size() const noexcept {return {0, 0};}
};
inline std::string_view constexpr port_name{"checks"};

} // namespace corncob::ios
