#pragma once

#include <memory>
#include "gpu/gl_api.h"

struct GLFWwindow;

namespace corncob::platform {

// The GPU renderer's context: a hidden window's OpenGL 3.3 core context (4.1 core on macOS), separate from the one that
// presents the frame, which it restores after drawing. Throws std::runtime_error saying why none can be made.
std::unique_ptr<gpu::gl_context> make_gpu_context(GLFWwindow &presenting);

} // namespace corncob::platform
