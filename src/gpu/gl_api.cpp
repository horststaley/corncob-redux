#include "gl_api.h"
#include <format>
#include <stdexcept>
#include <string_view>

namespace corncob::gpu {

gl_api load_gl(gl_loader const loader) {
  /// Every entry point must exist: a 3.3 core context provides them all, and so does an OpenGL ES 3.0 one
  gl_api api;
#define CORNCOB_GL_LOAD(result, name, ...) \
  api.name = reinterpret_cast<decltype(api.name)>(loader("gl" #name)); \
  if(!api.name) throw std::runtime_error{"the OpenGL context has no gl" #name};
  CORNCOB_GL_FUNCTIONS(CORNCOB_GL_LOAD)
#undef CORNCOB_GL_LOAD
  return api;
}

namespace {

char const *text_of(gl_api const &api, GLenum const name) {
  return reinterpret_cast<char const *>(api.GetString(name));
}

} // anonymous namespace

std::string describe_context(gl_api const &api) {
  auto known{[](char const *const text){return std::string_view{text ? text : "unknown"};}};
  auto const version{known(text_of(api, gl::version))};
  return std::format("{}, {}{}", known(text_of(api, gl::renderer)), version.starts_with("OpenGL") ? "" : "OpenGL ", version);
}

gl_dialect dialect_of(gl_api const &api) {
  context_facts said{.version{text_of(api, gl::version)}};
  api.GetIntegerv(gl::major_version, &said.major);
  api.GetIntegerv(gl::minor_version, &said.minor);
  api.GetIntegerv(gl::max_draw_buffers, &said.targets);
  GLint count{0};
  api.GetIntegerv(gl::extension_count, &count);
  for(GLint index{0}; index < count; ++index) {
    auto const *const name{reinterpret_cast<char const *>(api.GetStringi(gl::extensions, static_cast<GLuint>(index)))};
    if(!name) continue;
    said.draws_floats |= std::string_view{name} == "GL_EXT_color_buffer_float";
    said.blends_floats |= std::string_view{name} == "GL_EXT_float_blend";
  }
  auto const dialect{classify_context(said)};
  if(!dialect) throw std::runtime_error{std::format("the GPU renderer can't use {}, which {}", describe_context(api), dialect.error())};
  return *dialect;
}

std::string shader_start(gl_dialect const &dialect) {
  std::string start{dialect.version_line() + "\n"};
  if(dialect.es) {
    for(std::string_view const type : {"float", "int", "sampler2D", "isampler2D", "usampler2D"}) start += std::format("precision highp {};\n", type);
  }
  return start;
}

void check_gl(gl_api const &api, std::string const &step) {
  if(auto const error{api.GetError()}; error != gl::no_error) throw std::runtime_error{std::format("OpenGL error 0x{:04x} while {}", error, step)};
}

} // namespace corncob::gpu
