#pragma once

#include <memory>
#include "gpu/gl_api.h"

namespace corncob::gpu {

// A headless OpenGL 3.3 core context through EGL, without a window or display server, for captures and tests; or an
// OpenGL ES 3.0 one, on a phone, or where the environment's CORNCOB_HEADLESS_GL is es.
// Throws std::runtime_error saying why none can be made.
std::unique_ptr<gl_context> make_headless_context();

} // namespace corncob::gpu
