#include "gl_api.h"
#include <format>
#include <stdexcept>

namespace corncob::gpu {

gl_api load_gl(gl_loader const loader) {
  /// Every entry point must exist: a 3.3 core context provides them all
  gl_api api;
#define CORNCOB_GL_LOAD(result, name, ...) \
  api.name = reinterpret_cast<decltype(api.name)>(loader("gl" #name)); \
  if(!api.name) throw std::runtime_error{"the OpenGL context has no gl" #name};
  CORNCOB_GL_FUNCTIONS(CORNCOB_GL_LOAD)
#undef CORNCOB_GL_LOAD
  return api;
}

void check_gl(gl_api const &api, std::string const &step) {
  if(auto const error{api.GetError()}; error != gl::no_error) throw std::runtime_error{std::format("OpenGL error 0x{:04x} while {}", error, step)};
}

} // namespace corncob::gpu
