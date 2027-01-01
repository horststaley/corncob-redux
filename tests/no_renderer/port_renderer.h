#pragma once

#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include "graphics/world_backend.h"
#include "metal/chip_watch.h"
#include "render/video_mode.h"

// In place of an app's GPU renderer, for checks of the phones' app where there is no GPU: it can't be made, so the game
// falls back to the processor, unless a check has it made, and then it draws nothing.
namespace corncob::ios {

class port_renderer final : public graphics::world_backend {
private:
  void render(graphics::world_frame const &, graphics::view_drawing const &, render::framebuffer &) override {
    if(fails) throw std::runtime_error{"the GPU's work was stopped: a test"};
  }
  std::string const none;

public:
  static inline bool there{false};                                             // Whether one can be made,
  static inline unsigned int made{0};                                          // how many were,
  static inline unsigned int freed{0};                                         // how many of them have gone,
  static inline void *last_queue{nullptr};                                     // and what the last was made with.
  static inline bool fails{false};                                             // Whether drawing fails,
  static inline unsigned int drops{0};                                         // how many of its next frames it drops,
  static inline std::function<void()> draws;                                   // and what to do as it draws each.

  port_renderer(void *, void *const queue, metal::chip_watch *) {
    if(!there) throw std::runtime_error{"checks have no GPU"};
    ++made;
    last_queue = queue;
  }
  ~port_renderer() {++freed;}
  bool take_dropped() {
    if(draws) draws();
    if(drops == 0) return false;
    --drops;
    return true;
  }
  std::string const &device() const noexcept {return none;}
  std::string const &finishing_failure() const noexcept {return none;}
  void *finished_texture() const noexcept {return nullptr;}
  render::video_size finished_size() const noexcept {return {0, 0};}
};
inline std::unique_ptr<port_renderer> make_port_renderer(void *const device, void *const queue, metal::chip_watch *const watch) {
  return std::make_unique<port_renderer>(device, queue, watch);
}
inline std::string_view constexpr port_name{"checks"};

} // namespace corncob::ios
