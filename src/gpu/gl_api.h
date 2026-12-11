#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// The OpenGL 3.3 core entry points and constants the GPU renderer uses, loaded at run time from its context.
#if defined(_WIN32) && !defined(_WIN64)
#define CORNCOB_GL_CALL __stdcall
#else
#define CORNCOB_GL_CALL
#endif

namespace corncob::gpu {

using GLenum = unsigned int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLint = int;
using GLuint = unsigned int;
using GLsizei = int;
using GLfloat = float;
using GLdouble = double;
using GLchar = char;
using GLubyte = unsigned char;
using GLsizeiptr = std::ptrdiff_t;
using GLintptr = std::ptrdiff_t;
using GLuint64 = std::uint64_t;
using GLsync = struct gl_fence *;

namespace gl {
inline GLenum constexpr no_error{0};
inline GLenum constexpr vendor{0x1F00};
inline GLenum constexpr renderer{0x1F01};
inline GLenum constexpr version{0x1F02};
inline GLenum constexpr major_version{0x821B};
inline GLenum constexpr minor_version{0x821C};
inline GLenum constexpr depth_test{0x0B71};
inline GLenum constexpr scissor_test{0x0C11};
inline GLenum constexpr dither{0x0BD0};
inline GLenum constexpr gequal{0x0206};
inline GLenum constexpr always{0x0207};
inline GLbitfield constexpr depth_buffer_bit{0x00000100};
inline GLbitfield constexpr colour_buffer_bit{0x00004000};
inline GLenum constexpr triangles{0x0004};
inline GLenum constexpr points{0x0000};
inline GLenum constexpr array_buffer{0x8892};
inline GLenum constexpr stream_draw{0x88E0};
inline GLenum constexpr float_type{0x1406};
inline GLenum constexpr unsigned_int_type{0x1405};
inline GLenum constexpr unsigned_byte_type{0x1401};
inline GLenum constexpr rgba{0x1908};
inline GLenum constexpr rgba8{0x8058};
inline GLenum constexpr depth_component32f{0x8CAC};
inline GLenum constexpr framebuffer{0x8D40};
inline GLenum constexpr read_framebuffer{0x8CA8};
inline GLenum constexpr renderbuffer{0x8D41};
inline GLenum constexpr colour_attachment0{0x8CE0};
inline GLenum constexpr depth_attachment{0x8D00};
inline GLenum constexpr framebuffer_complete{0x8CD5};
inline GLenum constexpr pack_alignment{0x0D05};
inline GLenum constexpr pack_row_length{0x0D02};
inline GLenum constexpr vertex_shader{0x8B31};
inline GLenum constexpr fragment_shader{0x8B30};
inline GLenum constexpr compile_status{0x8B81};
inline GLenum constexpr link_status{0x8B82};
inline GLenum constexpr info_log_length{0x8B84};
inline GLenum constexpr max_renderbuffer_size{0x84E8};
inline GLenum constexpr texture_2d{0x0DE1};
inline GLenum constexpr texture0{0x84C0};
inline GLenum constexpr texture_min_filter{0x2801};
inline GLenum constexpr texture_mag_filter{0x2800};
inline GLenum constexpr texture_max_level{0x813D};
inline GLenum constexpr nearest{0x2600};
inline GLenum constexpr unpack_alignment{0x0CF5};
inline GLenum constexpr unsigned_short_type{0x1403};
inline GLenum constexpr r16ui{0x8234};
inline GLenum constexpr red_integer{0x8D94};
inline GLenum constexpr int_type{0x1404};
inline GLenum constexpr r32i{0x8235};
inline GLenum constexpr r8ui{0x8232};
inline GLenum constexpr r8{0x8229};
inline GLenum constexpr rgba32f{0x8814};
inline GLenum constexpr red{0x1903};
inline GLenum constexpr colour_attachment1{0x8CE1};
inline GLenum constexpr r32f{0x822E};
inline GLenum constexpr r32ui{0x8236};
inline GLenum constexpr colour{0x1800};
inline GLenum constexpr none{0};
inline GLenum constexpr blend{0x0BE2};
inline GLenum constexpr src_alpha{0x0302};
inline GLenum constexpr one_minus_src_alpha{0x0303};
inline GLenum constexpr zero{0};
inline GLenum constexpr one{1};
inline GLenum constexpr pixel_pack_buffer{0x88EB};
inline GLenum constexpr stream_read{0x88E1};
inline GLbitfield constexpr map_read_bit{0x0001};
inline GLenum constexpr sync_gpu_commands_complete{0x9117};
inline GLbitfield constexpr sync_flush_commands_bit{0x00000001};
inline GLenum constexpr already_signaled{0x911A};
inline GLenum constexpr timeout_expired{0x911B};
inline GLenum constexpr condition_satisfied{0x911C};
} // namespace gl

#define CORNCOB_GL_FUNCTIONS(X) \
  X(GLenum, GetError, void) \
  X(GLubyte const *, GetString, GLenum) \
  X(void, GetIntegerv, GLenum, GLint *) \
  X(void, Enable, GLenum) \
  X(void, Disable, GLenum) \
  X(void, Viewport, GLint, GLint, GLsizei, GLsizei) \
  X(void, Scissor, GLint, GLint, GLsizei, GLsizei) \
  X(void, ClearColor, GLfloat, GLfloat, GLfloat, GLfloat) \
  X(void, ClearDepth, GLdouble) \
  X(void, Clear, GLbitfield) \
  X(void, ClearBufferfv, GLenum, GLint, GLfloat const *) \
  X(void, ClearBufferuiv, GLenum, GLint, GLuint const *) \
  X(void, DepthFunc, GLenum) \
  X(void, BlendFunc, GLenum, GLenum) \
  X(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum) \
  X(void, ColorMask, GLboolean, GLboolean, GLboolean, GLboolean) \
  X(void, DrawBuffers, GLsizei, GLenum const *) \
  X(void, ReadBuffer, GLenum) \
  X(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint) \
  X(void, PixelStorei, GLenum, GLint) \
  X(void, ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) \
  X(void, GenFramebuffers, GLsizei, GLuint *) \
  X(void, DeleteFramebuffers, GLsizei, GLuint const *) \
  X(void, BindFramebuffer, GLenum, GLuint) \
  X(void, FramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint) \
  X(GLenum, CheckFramebufferStatus, GLenum) \
  X(void, GenRenderbuffers, GLsizei, GLuint *) \
  X(void, DeleteRenderbuffers, GLsizei, GLuint const *) \
  X(void, BindRenderbuffer, GLenum, GLuint) \
  X(void, RenderbufferStorage, GLenum, GLenum, GLsizei, GLsizei) \
  X(GLuint, CreateShader, GLenum) \
  X(void, ShaderSource, GLuint, GLsizei, GLchar const *const *, GLint const *) \
  X(void, CompileShader, GLuint) \
  X(void, GetShaderiv, GLuint, GLenum, GLint *) \
  X(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
  X(void, DeleteShader, GLuint) \
  X(GLuint, CreateProgram, void) \
  X(void, AttachShader, GLuint, GLuint) \
  X(void, BindAttribLocation, GLuint, GLuint, GLchar const *) \
  X(void, BindFragDataLocation, GLuint, GLuint, GLchar const *) \
  X(void, LinkProgram, GLuint) \
  X(void, GetProgramiv, GLuint, GLenum, GLint *) \
  X(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei *, GLchar *) \
  X(void, DeleteProgram, GLuint) \
  X(void, UseProgram, GLuint) \
  X(GLint, GetUniformLocation, GLuint, GLchar const *) \
  X(void, Uniform1i, GLint, GLint) \
  X(void, Uniform1ui, GLint, GLuint) \
  X(void, Uniform1f, GLint, GLfloat) \
  X(void, Uniform2f, GLint, GLfloat, GLfloat) \
  X(void, Uniform3f, GLint, GLfloat, GLfloat, GLfloat) \
  X(void, Uniform4fv, GLint, GLsizei, GLfloat const *) \
  X(void, UniformMatrix3fv, GLint, GLsizei, GLboolean, GLfloat const *) \
  X(void, GenTextures, GLsizei, GLuint *) \
  X(void, DeleteTextures, GLsizei, GLuint const *) \
  X(void, ActiveTexture, GLenum) \
  X(void, BindTexture, GLenum, GLuint) \
  X(void, TexParameteri, GLenum, GLenum, GLint) \
  X(void, TexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, void const *) \
  X(void, GenVertexArrays, GLsizei, GLuint *) \
  X(void, DeleteVertexArrays, GLsizei, GLuint const *) \
  X(void, BindVertexArray, GLuint) \
  X(void, GenBuffers, GLsizei, GLuint *) \
  X(void, DeleteBuffers, GLsizei, GLuint const *) \
  X(void, BindBuffer, GLenum, GLuint) \
  X(void, BufferData, GLenum, GLsizeiptr, void const *, GLenum) \
  X(void, EnableVertexAttribArray, GLuint) \
  X(void, VertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, void const *) \
  X(void, VertexAttribIPointer, GLuint, GLint, GLenum, GLsizei, void const *) \
  X(void, DrawArrays, GLenum, GLint, GLsizei) \
  X(void, Flush, void) \
  X(void *, MapBufferRange, GLenum, GLintptr, GLsizeiptr, GLbitfield) \
  X(GLboolean, UnmapBuffer, GLenum) \
  X(GLsync, FenceSync, GLenum, GLbitfield) \
  X(GLenum, ClientWaitSync, GLsync, GLbitfield, GLuint64) \
  X(void, DeleteSync, GLsync)

using gl_procedure = void (*)();
using gl_loader = gl_procedure (*)(char const *name);

struct gl_api {
#define CORNCOB_GL_MEMBER(result, name, ...) result (CORNCOB_GL_CALL *name)(__VA_ARGS__){nullptr};
  CORNCOB_GL_FUNCTIONS(CORNCOB_GL_MEMBER)
#undef CORNCOB_GL_MEMBER
};

// Load every entry point, or say which one the context lacks.
gl_api load_gl(gl_loader loader);

// An OpenGL 3.3 core context the GPU renderer draws in, made current only while it draws.
class gl_context {
public:
  virtual ~gl_context() = default;
  virtual void make_current() = 0;
  // Restore whatever context was current before make_current.
  virtual void release() noexcept = 0;
  virtual gl_loader loader() const noexcept = 0;
};

// Throws std::runtime_error naming the failure.
void check_gl(gl_api const &api, std::string const &step);

} // namespace corncob::gpu
