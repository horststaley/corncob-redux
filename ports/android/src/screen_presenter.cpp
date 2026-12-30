#include "screen_presenter.h"
#include <array>
#include <exception>
#include <format>
#include <iostream>
#include <stdexcept>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/native_window.h>
#include "phone_app.h"
#include "render/frame_timing.h"
#include "render/framebuffer.h"

namespace corncob::android {

namespace {

// Seconds that the game's thread waits for the screen, at the most: to start, or else the game says that it can't; for a
// surface to be let go of, or be drawn on for the first time; and for a frame, some fifteen refreshes.
double constexpr start_limit{8};
double constexpr surface_limit{1};
double constexpr frame_limit{0.25};

// A picture on a rectangle of the screen, both with their first row at the top.
char constexpr vertex_source[]{R"(#version 300 es
uniform vec4 rectangle;
out vec2 place;
void main() {
  vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
  place = corner;
  gl_Position = vec4(rectangle.xy + corner * rectangle.zw, 0.0, 1.0);
}
)"};
char constexpr fragment_source[]{R"(#version 300 es
precision mediump float;
uniform sampler2D picture;
in highp vec2 place;
out vec4 colour;
void main() {
  colour = texture(picture, place);
}
)"};

[[noreturn]] void fail(std::string const &what) {
  throw std::runtime_error{std::format("{} (EGL error {:#x})", what, eglGetError())};
}

GLuint compiled(GLenum const kind, char const *const source) {
  GLuint const shader{glCreateShader(kind)};
  glShaderSource(shader, 1, &source, nullptr);
  glCompileShader(shader);
  GLint good{0};
  glGetShaderiv(shader, GL_COMPILE_STATUS, &good);
  if(good) return shader;
  std::array<char, 1024> why{};
  glGetShaderInfoLog(shader, static_cast<GLsizei>(why.size()), nullptr, why.data());
  glDeleteShader(shader);
  throw std::runtime_error{std::string{"the screen's shader does not compile: "} + why.data()};
}

} // anonymous namespace

// All that is OpenGL's, and the frame to draw with it.
struct screen_presenter::drawing {
  EGLDisplay display{EGL_NO_DISPLAY};
  EGLConfig config{nullptr};
  EGLContext context{EGL_NO_CONTEXT};
  EGLSurface surface{EGL_NO_SURFACE};
  EGLSurface nowhere{EGL_NO_SURFACE};                                          // Current while there is no screen to draw on.
  GLuint program{0};
  GLint rectangle{-1};                                                         // The uniform of where a picture goes.
  struct picture {
    GLuint texture{0};
    render::video_size size{0, 0};
    render::framebuffer pixels;
  };
  picture frame;
  picture readout;
  bool reads{false};                                                           // The readout shows.
  ios::frame_area place{};                                                     // Where the frame goes, in the surface's pixels.
  bool failure_reported{false};
  bool shown{false};                                                           // The last frame was put on the screen.
  std::string described;
  std::exception_ptr problem;                                                  // Why nothing can be drawn.

  void start();
  void show_on(ANativeWindow *window);
  void upload(picture &into);
  void draw(picture const &shown, ios::frame_area const &at, int across, int down);
  bool dropped(char const *what);
  bool present();
  void forget();
};

void screen_presenter::drawing::start() {
  display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if(display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) fail("this device gives no EGL display");
  std::array<EGLint, 15> constexpr wanted{EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                                          EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_DEPTH_SIZE, 0, EGL_NONE};
  EGLint found{0};
  if(!eglChooseConfig(display, wanted.data(), &config, 1, &found) || found == 0) fail("this device has no OpenGL ES 3 to draw with");
  std::array<EGLint, 3> constexpr version{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  context = eglCreateContext(display, config, EGL_NO_CONTEXT, version.data());
  std::array<EGLint, 5> constexpr smallest{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
  nowhere = eglCreatePbufferSurface(display, config, smallest.data());
  try {
    if(context == EGL_NO_CONTEXT || nowhere == EGL_NO_SURFACE || !eglMakeCurrent(display, nowhere, nowhere, context)) fail("OpenGL ES 3 cannot be used");
    GLuint const vertex{compiled(GL_VERTEX_SHADER, vertex_source)};
    GLuint const fragment{compiled(GL_FRAGMENT_SHADER, fragment_source)};
    program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint good{0};
    glGetProgramiv(program, GL_LINK_STATUS, &good);
    if(!good) throw std::runtime_error{"the screen's shaders do not link"};
    rectangle = glGetUniformLocation(program, "rectangle");
    auto text{[](GLenum const which){
      auto const *const given{glGetString(which)};
      return std::string{given ? reinterpret_cast<char const *>(given) : "unknown"};
    }};
    described = text(GL_RENDERER) + ", " + text(GL_VERSION);
    glDisable(GL_DITHER);
    for(picture *const each : {&frame, &readout}) {
      glGenTextures(1, &each->texture);
      glBindTexture(GL_TEXTURE_2D, each->texture);
      for(GLint const filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, static_cast<GLenum>(filter), GL_NEAREST);
      for(GLint const wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, static_cast<GLenum>(wrap), GL_CLAMP_TO_EDGE);
    }
  } catch(...) {
    forget();
    throw;
  }
}

void screen_presenter::drawing::forget() {
  // The context takes its textures and program with it.
  if(display == EGL_NO_DISPLAY) return;
  eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if(surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
  if(nowhere != EGL_NO_SURFACE) eglDestroySurface(display, nowhere);
  if(context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
  surface = nowhere = EGL_NO_SURFACE;
  context = EGL_NO_CONTEXT;
}

void screen_presenter::drawing::show_on(ANativeWindow *const window) {
  eglMakeCurrent(display, nowhere, nowhere, context);
  if(surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
  surface = EGL_NO_SURFACE;
  if(!window) return;
  EGLint format{0};
  eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format);
  ANativeWindow_setBuffersGeometry(window, 0, 0, format);
  surface = eglCreateWindowSurface(display, config, window, nullptr);
  if(surface == EGL_NO_SURFACE || !eglMakeCurrent(display, surface, surface, context)) {
    dropped("the screen's surface could not be drawn on");
    return;
  }
  // One frame at each refresh the app asks for, and none waited for beyond that.
  eglSwapInterval(display, 1);
}

bool screen_presenter::drawing::dropped(char const *const what) {
  if(!failure_reported) std::cerr << std::format("WARNING: {} (EGL error {:#x}), so frames were dropped\n", what, eglGetError()) << std::flush;
  failure_reported = true;
  return false;
}

void screen_presenter::drawing::upload(picture &into) {
  auto const &pixels{into.pixels};
  glBindTexture(GL_TEXTURE_2D, into.texture);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  auto const width{static_cast<GLsizei>(pixels.width)};
  auto const height{static_cast<GLsizei>(pixels.height)};
  if(into.size.width != pixels.width || into.size.height != pixels.height) {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.pixels.data());
    into.size = {pixels.width, pixels.height};
  } else {
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.pixels.data());
  }
}

void screen_presenter::drawing::draw(picture const &shown, ios::frame_area const &at, int const across, int const down) {
  // From the surface's pixels, down from its top left, to OpenGL's -1 to 1, up from its bottom left.
  glUniform4f(rectangle, static_cast<GLfloat>(at.left * 2 / across - 1), static_cast<GLfloat>(1 - at.top * 2 / down), static_cast<GLfloat>(at.width * 2 / across),
              static_cast<GLfloat>(-at.height * 2 / down));
  glBindTexture(GL_TEXTURE_2D, shown.texture);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

bool screen_presenter::drawing::present() {
  if(surface == EGL_NO_SURFACE) return false;
  upload(frame);
  if(reads) upload(readout);
  EGLint across{0};
  EGLint down{0};
  eglQuerySurface(display, surface, EGL_WIDTH, &across);
  eglQuerySurface(display, surface, EGL_HEIGHT, &down);
  if(across <= 0 || down <= 0) return dropped("the screen's surface has no size");
  glViewport(0, 0, across, down);
  glDisable(GL_BLEND);
  glClearColor(0, 0, 0, 1);
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  glClear(GL_COLOR_BUFFER_BIT);
  // The screen stays opaque, whatever a picture's own alpha is.
  glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
  glUseProgram(program);
  draw(frame, place, across, down);
  if(reads) {
    // The readout at its own size against the frame's, from the frame's top left, as the desktop draws it.
    double const scale{place.width / frame.pixels.width};
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    draw(readout, {place.left, place.top, readout.pixels.width * scale, readout.pixels.height * scale}, across, down);
  }
  return eglSwapBuffers(display, surface) == EGL_TRUE || dropped("the screen took no frame");
}

screen_presenter::screen_presenter() :
  drawn{std::make_shared<drawing>()},
  side{"screen"} {
  side.give(start_limit, [drawn = drawn]{
    try {
      drawn->start();
    } catch(...) {
      drawn->problem = std::current_exception();
    }
  });
  if(!side.wait(start_limit)) throw std::runtime_error{std::format("the screen's graphics did not start in {:.0f} seconds", start_limit)};
  if(drawn->problem) std::rethrow_exception(drawn->problem);
}

screen_presenter::~screen_presenter() {
  side.give(surface_limit, [drawn = drawn]{drawn->forget();});
}

std::string const &screen_presenter::device() const noexcept {
  return drawn->described;
}

void screen_presenter::show_on(ANativeWindow *const window) {
  has_window = window != nullptr;
  first = true;
  // Kept for as long as it takes, whatever Android does with it.
  if(window) ANativeWindow_acquire(window);
  side.give(surface_limit, [drawn = drawn, window]{
    drawn->show_on(window);
    if(window) ANativeWindow_release(window);
  });
  // Android wants nothing drawn on a surface once it has been told that this is so.
  if(!window) side.wait(surface_limit);
}

bool screen_presenter::present(ios::shown_frame const &shown, ios::frame_area const &area) {
  if(!shows() || !shown.pixels || shown.pixels->pixels.empty()) return false;
  auto const placed{ios::place_frame(area, {shown.pixels->width, shown.pixels->height}, shown.fills)};
  if(!placed) return false;
  // Late already, it is waited for no more.
  bool const ready{side.done() || (!side.late() && side.wait(frame_limit))};
  render::mark_frame(render::frame_part::swap);
  if(!ready) return false;
  drawn->frame.pixels = *shown.pixels;
  drawn->place = *placed;
  drawn->reads = shown.readout && !shown.readout->pixels.empty();
  if(drawn->reads) drawn->readout.pixels = *shown.readout;
  bool const before{drawn->shown};
  side.give(first ? surface_limit : frame_limit, [drawn = drawn]{drawn->shown = drawn->present();});
  render::mark_frame(render::frame_part::upload);
  if(!first) return before;
  if(!side.wait(surface_limit)) return false;
  first = false;
  return drawn->shown;
}

} // namespace corncob::android
