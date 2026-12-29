#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include "graphics/world_backend.h"
#include "metal/chip_watch.h"
#include "render/video_mode.h"

// In place of an app's GPU renderer, for checks of the phones' app where there is no GPU: it can never draw, so the game
// falls back to the processor.
namespace corncob::ios {

class port_renderer final : public graphics::world_backend {
private:
  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {}
  std::string const none;

public:
  bool take_dropped() noexcept {return false;}
  std::string const &device() const noexcept {return none;}
  std::string const &finishing_failure() const noexcept {return none;}
  void *finished_texture() const noexcept {return nullptr;}
  render::video_size finished_size() const noexcept {return {0, 0};}
};
[[noreturn]] inline std::unique_ptr<port_renderer> make_port_renderer(void *, void *, metal::chip_watch *) {throw std::runtime_error{"checks have no GPU"};}
inline std::string_view constexpr port_name{"checks"};

} // namespace corncob::ios
