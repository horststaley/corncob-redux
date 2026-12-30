#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include "graphics/world_backend.h"
#include "metal/chip_watch.h"
#include "render/video_mode.h"

// The GPU renderer that touch_game draws with, and what its logs call the app: this app has none yet, so the game says so
// where it is asked for one, and draws on the processor.
namespace corncob::ios {

class port_renderer final : public graphics::world_backend {
private:
  std::string const none;

  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {}

public:
  port_renderer(void *, void *, metal::chip_watch *) {throw std::runtime_error{"the Android app draws on the processor so far"};}
  bool take_dropped() noexcept {return false;}
  std::string const &device() const noexcept {return none;}
  std::string const &finishing_failure() const noexcept {return none;}
  void *finished_texture() const noexcept {return nullptr;}
  render::video_size finished_size() const noexcept {return {0, 0};}
};
inline std::string_view constexpr port_name{"Android"};

} // namespace corncob::ios
