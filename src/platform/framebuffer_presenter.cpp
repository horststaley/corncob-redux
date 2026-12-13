#include "framebuffer_presenter.h"
#include <array>
#include <stdexcept>
#include <string>
#include <GLFW/glfw3.h>
#include "gpu/gl_api.h"
#include "render/frame_timing.h"
#ifdef _WIN32
#include <GL/glext.h>
#endif // _WIN32

namespace corncob::platform {

namespace gl = gpu::gl;

// A core profile context's way of showing a texture: a quad drawn by a shader, over the rectangle `place` gives in
// normalised device coordinates, left, top, right and bottom, with the texture's first row at its top.
struct framebuffer_presenter::core_drawing {
  gpu::gl_api api;
  gpu::GLuint program{0};
  gpu::GLuint array{0};
  gpu::GLuint overlay{0};
  gpu::GLint place{-1};

  void draw(gpu::GLuint const shown, std::array<float, 4> const &rectangle) const {
    api.BindTexture(gl::texture_2d, shown);
    api.Uniform4fv(place, 1, rectangle.data());
    api.DrawArrays(gl::triangle_strip, 0, 4);
  }
};

namespace {

char const *const vertex_source{R"(#version 330 core
uniform vec4 place;
out vec2 along;
void main() {
  vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  along = corner;
  gl_Position = vec4(mix(place.x, place.z, corner.x), mix(place.y, place.w, corner.y), 0.0, 1.0);
}
)"};

char const *const fragment_source{R"(#version 330 core
uniform sampler2D shown;
in vec2 along;
out vec4 result;
void main() {
  result = texture(shown, along);
}
)"};

gpu::GLuint compile(gpu::gl_api const &api, gpu::GLenum const kind, char const *const source) {
  gpu::GLuint const shader{api.CreateShader(kind)};
  api.ShaderSource(shader, 1, &source, nullptr);
  api.CompileShader(shader);
  gpu::GLint status{0};
  api.GetShaderiv(shader, gl::compile_status, &status);
  if(status == 0) {
    api.DeleteShader(shader);
    throw std::runtime_error{"the Corncob presentation shader did not compile"};
  }
  return shader;
}

void nearest(gpu::gl_api const &api) {
  api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<gpu::GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<gpu::GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_wrap_s, static_cast<gpu::GLint>(gl::clamp_to_edge));
  api.TexParameteri(gl::texture_2d, gl::texture_wrap_t, static_cast<gpu::GLint>(gl::clamp_to_edge));
  api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
}

std::array<float, 4> constexpr whole{-1.0f, 1.0f, 1.0f, -1.0f};

} // anonymous namespace

framebuffer_presenter::framebuffer_presenter(GLFWwindow &window, render::display_aspect const aspect) :
  window{window},
  aspect{aspect} {
  /// Allocate a nearest-filtered texture; OpenGL only presents the CPU-rendered framebuffer, or in a core profile
  /// context, a texture the GPU renderer finished in it
  if(glfwGetCurrentContext() != &window) throw std::logic_error{"Corncob presenter requires its window's current GL context"};
  if(glfwGetWindowAttrib(&window, GLFW_OPENGL_PROFILE) == GLFW_OPENGL_CORE_PROFILE) {
    auto drawing{std::make_unique<core_drawing>()};
    auto &api{drawing->api};
    api = gpu::load_gl([](char const *const name){return reinterpret_cast<gpu::gl_procedure>(glfwGetProcAddress(name));});
    gpu::GLuint const vertex{compile(api, gl::vertex_shader, vertex_source)};
    gpu::GLuint const fragment{compile(api, gl::fragment_shader, fragment_source)};
    drawing->program = api.CreateProgram();
    api.AttachShader(drawing->program, vertex);
    api.AttachShader(drawing->program, fragment);
    api.BindFragDataLocation(drawing->program, 0, "result");
    api.LinkProgram(drawing->program);
    api.DeleteShader(vertex);
    api.DeleteShader(fragment);
    gpu::GLint linked{0};
    api.GetProgramiv(drawing->program, gl::link_status, &linked);
    if(linked == 0) {
      api.DeleteProgram(drawing->program);
      throw std::runtime_error{"the Corncob presentation shader did not link"};
    }
    drawing->place = api.GetUniformLocation(drawing->program, "place");
    api.UseProgram(drawing->program);
    api.Uniform1i(api.GetUniformLocation(drawing->program, "shown"), 0);
    api.UseProgram(0);
    api.GenVertexArrays(1, &drawing->array);
    std::array<gpu::GLuint, 2> textures{};
    api.GenTextures(2, textures.data());
    texture = textures[0];
    drawing->overlay = textures[1];
    api.ActiveTexture(gl::texture0);
    for(auto const each : textures) {
      api.BindTexture(gl::texture_2d, each);
      nearest(api);
    }
    api.BindTexture(gl::texture_2d, texture);
    api.TexImage2D(gl::texture_2d, 0, static_cast<gpu::GLint>(gl::rgba8), render::screen_layout::width, render::screen_layout::height, 0, gl::rgba, gl::unsigned_byte_type, nullptr);
    if(api.GetError() != gl::no_error) throw std::runtime_error{"cannot allocate the Corncob framebuffer texture"};
    core = std::move(drawing);
    return;
  }
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, render::screen_layout::width, render::screen_layout::height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  if(glGetError() != GL_NO_ERROR) {
    glDeleteTextures(1, &texture);
    throw std::runtime_error{"cannot allocate the Corncob framebuffer texture"};
  }
  glDisable(GL_DITHER);
  glEnable(GL_TEXTURE_2D);
  glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
}

framebuffer_presenter::~framebuffer_presenter() {
  /// Delete the presentation texture before the window's context is destroyed
  if(core) {
    auto const &api{core->api};
    std::array<gpu::GLuint, 2> const textures{texture, core->overlay};
    api.DeleteTextures(2, textures.data());
    api.DeleteVertexArrays(1, &core->array);
    api.DeleteProgram(core->program);
    return;
  }
  glDeleteTextures(1, &texture);
}

bool framebuffer_presenter::begin(unsigned int const width, unsigned int const height) {
  /// Use the active video mode, keeping enlarged pixels uniform unless CRT aspect correction was requested.
  int window_width{0};
  int window_height{0};
  glfwGetFramebufferSize(&window, &window_width, &window_height);
  if(window_width == 0 || window_height == 0) return false;
  auto const viewport{render::fit_viewport(window_width, window_height, static_cast<int>(width), static_cast<int>(height), aspect)};
  if(core) {
    // The GPU renderer draws in this context too, so whatever it leaves set is set again.
    auto const &api{core->api};
    api.BindFramebuffer(gl::framebuffer, 0);
    api.Disable(gl::scissor_test);
    api.Disable(gl::depth_test);
    api.Disable(gl::blend);
    api.Disable(gl::cull_face);
    api.Disable(gl::dither);
    api.ColorMask(1, 1, 1, 1);
    api.Viewport(0, 0, window_width, window_height);
    api.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    api.Clear(gl::colour_buffer_bit);
    api.Viewport(viewport.x, viewport.y, viewport.width, viewport.height);
    api.UseProgram(core->program);
    api.BindVertexArray(core->array);
    api.ActiveTexture(gl::texture0);
    api.PixelStorei(gl::unpack_alignment, 4);
    api.PixelStorei(gl::unpack_row_length, 0);
    return true;
  }
  glViewport(0, 0, window_width, window_height);
  glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glViewport(viewport.x, viewport.y, viewport.width, viewport.height);
  return true;
}

void framebuffer_presenter::finish() {
  if(core) {
    auto const &api{core->api};
    api.BindVertexArray(0);
    api.UseProgram(0);
    api.BindTexture(gl::texture_2d, 0);
    if(api.GetError() != gl::no_error) throw std::runtime_error{"Corncob framebuffer presentation failed"};
  } else if(glGetError() != GL_NO_ERROR) {
    throw std::runtime_error{"Corncob framebuffer presentation failed"};
  }
  render::mark_frame(render::frame_part::upload);
  glfwSwapBuffers(&window);
  render::mark_frame(render::frame_part::swap);
}

void framebuffer_presenter::present(render::framebuffer const &source) {
  if(!begin(source.width, source.height)) return;
  bool const resized{source.width != texture_width || source.height != texture_height};
  texture_width = source.width;
  texture_height = source.height;
  if(core) {
    auto const &api{core->api};
    api.BindTexture(gl::texture_2d, texture);
    if(resized) {
      api.TexImage2D(gl::texture_2d, 0, static_cast<gpu::GLint>(gl::rgba8), static_cast<gpu::GLsizei>(texture_width), static_cast<gpu::GLsizei>(texture_height), 0, gl::rgba,
                     gl::unsigned_byte_type, source.pixels.data());
    } else {
      api.TexSubImage2D(gl::texture_2d, 0, 0, 0, static_cast<gpu::GLsizei>(source.width), static_cast<gpu::GLsizei>(source.height), gl::rgba, gl::unsigned_byte_type,
                        source.pixels.data());
    }
    core->draw(texture, whole);
    finish();
    return;
  }
  glBindTexture(GL_TEXTURE_2D, texture);
  if(resized) {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<int>(texture_width), static_cast<int>(texture_height), 0, GL_RGBA, GL_UNSIGNED_BYTE, source.pixels.data());
  } else {
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<int>(source.width), static_cast<int>(source.height), GL_RGBA, GL_UNSIGNED_BYTE, source.pixels.data());
  }
  glBegin(GL_TRIANGLE_STRIP);
  glTexCoord2f(0.0f, 0.0f);
  glVertex2f(-1.0f, 1.0f);
  glTexCoord2f(0.0f, 1.0f);
  glVertex2f(-1.0f, -1.0f);
  glTexCoord2f(1.0f, 0.0f);
  glVertex2f(1.0f, 1.0f);
  glTexCoord2f(1.0f, 1.0f);
  glVertex2f(1.0f, -1.0f);
  glEnd();
  finish();
}

void framebuffer_presenter::present(unsigned int const frame_texture, render::video_size const size, render::framebuffer const *const overlay) {
  if(!core) throw std::logic_error{"only a core profile context shows a texture of its own"};
  if(size.width == 0 || size.height == 0 || !begin(size.width, size.height)) return;
  core->draw(frame_texture, whole);
  if(overlay && overlay->width != 0 && overlay->height != 0) {
    auto const &api{core->api};
    api.BindTexture(gl::texture_2d, core->overlay);
    api.TexImage2D(gl::texture_2d, 0, static_cast<gpu::GLint>(gl::rgba8), static_cast<gpu::GLsizei>(overlay->width), static_cast<gpu::GLsizei>(overlay->height), 0, gl::rgba,
                   gl::unsigned_byte_type, overlay->pixels.data());
    float const right{-1.0f + 2.0f * static_cast<float>(overlay->width) / static_cast<float>(size.width)};
    float const bottom{1.0f - 2.0f * static_cast<float>(overlay->height) / static_cast<float>(size.height)};
    core->draw(core->overlay, {-1.0f, 1.0f, right, bottom});
  }
  finish();
}

} // namespace corncob::platform
