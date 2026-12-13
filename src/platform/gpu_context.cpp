#include "gpu_context.h"
#include <stdexcept>
#include <string>
#include <GLFW/glfw3.h>

namespace corncob::platform {

namespace {

class window_context final : public gpu::gl_context {
private:
  GLFWwindow &presenting;
  GLFWwindow *hidden;

public:
  window_context(GLFWwindow &presenting, GLFWwindow &hidden) :
    presenting{presenting},
    hidden{&hidden} {
  }
  ~window_context() override {
    glfwDestroyWindow(hidden);
    glfwMakeContextCurrent(&presenting);
  }
  window_context(window_context const &) = delete;
  window_context &operator=(window_context const &) = delete;
  void make_current() override {glfwMakeContextCurrent(hidden);}
  void release() noexcept override {glfwMakeContextCurrent(&presenting);}
  gpu::gl_loader loader() const noexcept override {
    return [](char const *const name){return reinterpret_cast<gpu::gl_procedure>(glfwGetProcAddress(name));};
  }
};

class shared_context final : public gpu::gl_context {
private:
  GLFWwindow &window;

public:
  explicit shared_context(GLFWwindow &window) :
    window{window} {
  }
  void make_current() override {
    if(glfwGetCurrentContext() != &window) glfwMakeContextCurrent(&window);
  }
  void release() noexcept override {}
  gpu::gl_loader loader() const noexcept override {
    return [](char const *const name){return reinterpret_cast<gpu::gl_procedure>(glfwGetProcAddress(name));};
  }
};

} // anonymous namespace

std::unique_ptr<gpu::gl_context> make_window_gpu_context(GLFWwindow &window) {
  if(glfwGetWindowAttrib(&window, GLFW_OPENGL_PROFILE) != GLFW_OPENGL_CORE_PROFILE) throw std::logic_error{"the window's context is not a core profile one"};
  return std::make_unique<shared_context>(window);
}

std::unique_ptr<gpu::gl_context> make_gpu_context(GLFWwindow &presenting) {
  /// The presenting window keeps its own context and hints; this one is never shown
  glfwDefaultWindowHints();
  glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
  glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
#ifdef __APPLE__
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
  glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#else
  glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
  glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
#endif // __APPLE__
  glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
  GLFWwindow *const hidden{glfwCreateWindow(1, 1, "Corncob Redux GPU renderer", nullptr, nullptr)};
  glfwDefaultWindowHints();
  if(!hidden) {
    char const *description{nullptr};
    glfwGetError(&description);
    throw std::runtime_error{std::string{"no OpenGL core context could be made"} + (description ? std::string{": "} + description : std::string{})};
  }
  return std::make_unique<window_context>(presenting, *hidden);
}

} // namespace corncob::platform
