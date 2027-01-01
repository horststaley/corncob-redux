#include "egl_context.h"
#include <array>
#include <cstdlib>
#include <format>
#include <stdexcept>
#include <string_view>
#include <EGL/egl.h>
#include <EGL/eglext.h>

namespace corncob::gpu {

namespace {

class egl_context final : public gl_context {
private:
  EGLDisplay display{EGL_NO_DISPLAY};
  EGLContext context{EGL_NO_CONTEXT};

public:
  explicit egl_context(bool const es) {
    /// Prefer Mesa's surfaceless platform, which needs no display server; fall back to the default display
    auto initialise{[](EGLDisplay const candidate){
      EGLint major{0};
      EGLint minor{0};
      return candidate != EGL_NO_DISPLAY && eglInitialize(candidate, &major, &minor) == EGL_TRUE;
    }};
    auto const platform_display{reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"))};
    if(platform_display) display = platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if(!initialise(display)) {
      display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
      if(!initialise(display)) throw std::runtime_error{std::format("EGL has no display (error 0x{:04x})", eglGetError())};
    }
    if(!eglBindAPI(es ? EGL_OPENGL_ES_API : EGL_OPENGL_API)) {
      eglTerminate(display);
      throw std::runtime_error{es ? "EGL cannot bind OpenGL ES" : "EGL cannot bind desktop OpenGL"};
    }
    // OpenGL ES comes as the newest there is that keeps what 3.0 promises.
    std::array<EGLint, 5> constexpr phone{EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE};
    std::array<EGLint, 7> constexpr desktop{EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    // The renderer draws into its own framebuffer object, so the context needs no surface or configuration.
    context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, es ? phone.data() : desktop.data());
    if(context == EGL_NO_CONTEXT) {
      auto const error{eglGetError()};
      eglTerminate(display);
      throw std::runtime_error{std::format("EGL cannot make an {} context (error 0x{:04x})", es ? "OpenGL ES 3.0" : "OpenGL 3.3 core", error)};
    }
  }
  ~egl_context() override {
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglTerminate(display);
  }
  egl_context(egl_context const &) = delete;
  egl_context &operator=(egl_context const &) = delete;
  void make_current() override {
    if(!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context)) {
      throw std::runtime_error{std::format("EGL cannot make its context current (error 0x{:04x})", eglGetError())};
    }
  }
  void release() noexcept override {}
  gl_loader loader() const noexcept override {
    return [](char const *const name){return reinterpret_cast<gl_procedure>(eglGetProcAddress(name));};
  }
};

} // anonymous namespace

std::unique_ptr<gl_context> make_headless_context() {
#ifdef __ANDROID__
  return std::make_unique<egl_context>(true);
#else
  char const *const wanted{std::getenv("CORNCOB_HEADLESS_GL")};
  return std::make_unique<egl_context>(wanted && std::string_view{wanted} == "es");
#endif // __ANDROID__
}

} // namespace corncob::gpu
