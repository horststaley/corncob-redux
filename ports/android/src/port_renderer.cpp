#include "port_renderer.h"
#include <utility>
#include "screen_presenter.h"

namespace corncob::ios {

std::unique_ptr<port_renderer> make_port_renderer(void *const device, void *, metal::chip_watch *) {
  // Should it be ready too late, the thread that made it lets it go.
  auto const made{std::make_shared<std::unique_ptr<port_renderer>>()};
  static_cast<android::screen_presenter *>(device)->prepare([made](gpu::gl_context &context){*made = std::make_unique<port_renderer>(context);});
  return std::move(*made);
}

} // namespace corncob::ios
