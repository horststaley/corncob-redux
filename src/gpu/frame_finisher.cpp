#include "frame_finisher.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include "graphics/full_colour.h"
#include "graphics/ground_shadow.h"

namespace corncob::gpu {

namespace {

// Glow's running sums are kept at every this many cells, and each sum reached from the nearest kept before it.
int constexpr chunk{16};

// Every shader's start: arithmetic that rounds exactly as the processor's does. A value passed through keep is opaque
// to the compiler, so that it can neither fuse a multiplication into the addition after it nor reorder a sum; a
// multiply-add fuses where glow_spread::multiply_add does.
std::string_view constexpr prelude{R"(
uniform uint zero_bits;
float keep(float v) {return uintBitsToFloat(floatBitsToUint(v) ^ zero_bits);}
vec3 keep(vec3 v) {return uintBitsToFloat(floatBitsToUint(v) ^ uvec3(zero_bits));}
float add(float a, float b) {return keep(a + b);}
vec3 add(vec3 a, vec3 b) {return keep(a + b);}
float sub(float a, float b) {return keep(a - b);}
vec3 sub(vec3 a, vec3 b) {return keep(a - b);}
float mul(float a, float b) {return keep(a * b);}
vec3 mul(vec3 a, vec3 b) {return keep(a * b);}
float madd(float a, float b, float c) {
#if FUSED
  return keep(fma(a, b, c));
#else
  return keep(keep(a * b) + c);
#endif
}
vec3 madd(vec3 a, vec3 b, vec3 c) {
#if FUSED
  return keep(fma(a, b, c));
#else
  return keep(keep(a * b) + c);
#endif
}
uint level(float v) {return uint(v * 255.0 + 0.5);}
uvec4 levels(vec4 v) {return uvec4(v * 255.0 + 0.5);}
// A pixel of the processor's layer that covers the views only in part, the third-person view's HUD, over them, as
// graphics::hud_blend blends it.
uvec3 blended(uvec3 under, uvec4 over) {return (under * (255u - over.a) + over.rgb * over.a + 127u) / 255u;}
)"};

std::string_view constexpr fullscreen{R"(
void main() {
  vec2 corner = vec2((gl_VertexID & 1) * 4 - 1, (gl_VertexID & 2) * 2 - 1);
  gl_Position = vec4(corner, 0.0, 1.0);
}
)"};

// Each pixel of a shadow, at its centre.
std::string_view constexpr shadow_vertex{R"(
in uvec2 pixel;
in float nearest;
in uint data;
uniform vec2 frame_size;
flat out float shadow_nearest;
flat out uint shadow_data;
void main() {
  gl_Position = vec4((vec2(pixel) + 0.5) / frame_size * 2.0 - 1.0, 0.0, 1.0);
  gl_PointSize = 1.0;
  shadow_nearest = nearest;
  shadow_data = data;
}
)"};

// A shadow's pixel where nothing nearer hides it: in full colour its strength, veiled by the clouds over it, or, first,
// its haze; in the palette's colours its level, where anything shows through the clouds.
std::string_view constexpr shadow_fragment{R"(
uniform sampler2D depths;
uniform sampler2D colours;
uniform bool veiled;
uniform bool first;
uniform bool palette;
flat in float shadow_nearest;
flat in uint shadow_data;
layout(location = 0) out vec4 result;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  if(texelFetch(depths, at, 0).r > shadow_nearest) discard;
  uint clear = veiled ? level(texelFetch(colours, at, 0).a) : 255u;
  if(palette) {
    if(clear == 0u) discard;
    result = vec4(float(shadow_data), 0.0, 0.0, 0.0);
  } else if(first) {
    result = vec4(float(shadow_data >> 16), 0.0, 0.0, 0.0);
  } else {
    uint strength = shadow_data & 0xffffu;
    result = vec4(float(veiled ? (strength * clear + 127u) / 255u : strength), 0.0, 0.0, 0.0);
  }
}
)"};

// The views as the processor shades them: shaded_colour and colour_target::overlay_shaded, by the tables of colours
// in rows: the floors and blacks darken shades towards by haze, then the palette as shown, then shaded by level.
std::string_view constexpr resolve_fragment{R"(
uniform sampler2D colours;
uniform sampler2D strengths;
uniform sampler2D firsts;
uniform sampler2D indices;
uniform sampler2D tones;
uniform bool shadowing;
uniform bool full_colour;
uniform bool veiled;
uniform uint kept_light;
uniform uint shadow_levels;
uniform int shade_index;
layout(location = 0) out vec4 result;
uvec4 tone(int x, int y) {return levels(texelFetch(tones, ivec2(x, y), 0));}
int brightness(uvec3 c) {return 299 * int(c.r) + 587 * int(c.g) + 114 * int(c.b);}
uvec3 blend(uvec3 from, uvec3 to, uint weight) {return (from * (256u - weight) + to * weight + 128u) >> 8u;}
uvec3 shaded(uvec3 colour, uint strength, uvec3 shade, uvec3 black) {
  uvec3 lowest = blend(black, shade, 128u);
  uvec3 towards = 2 * abs(brightness(colour) - brightness(black)) < abs(brightness(lowest) - brightness(black)) ? lowest : black;
  return blend(colour, towards, min(strength, 256u) * (256u - kept_light) / 256u);
}
uint channel(uint now, uint from, uint to, uint clear) {
  int change = (int(to) - int(from)) * int(clear);
  int rounded = change + (change < 0 ? -127 : 127);
  int moved = rounded < 0 ? -(-rounded / 255) : rounded / 255;
  return uint(clamp(int(now) + moved, 0, 255));
}
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  uvec4 pixel = levels(texelFetch(colours, at, 0));
  uint clear = veiled ? pixel.a : 255u;
  if(veiled) pixel.a = 255u;
  if(shadowing) {
    if(full_colour) {
      uint strength = uint(texelFetch(strengths, at, 0).r + 0.5);
      if(strength != 0u) {
        int veil = int(texelFetch(firsts, at, 0).r + 0.5);
        pixel.rgb = shaded(pixel.rgb, strength, tone(veil, 0).rgb, tone(veil, 1).rgb);
      }
    } else {
      uint shadow = uint(texelFetch(firsts, at, 0).r + 0.5);
      if(shadow != 0u) {
        int colour = int(level(texelFetch(indices, at, 0).r) & 15u);
        uvec4 ground = tone(colour, 2);
        uvec4 dark = tone(int(min(shadow, 15u)) * 16 + colour, 3);
        if(clear >= 255u) {
          // The pixel as drawn, its colour's but where the ground texture varies it, shaded as the processor shades it.
          pixel.rgb = shaded(pixel.rgb, min(shadow, shadow_levels) * 256u / shadow_levels, tone(shade_index, 2).rgb, tone(16, 2).rgb);
        } else {
          pixel.rgb = uvec3(channel(pixel.r, ground.r, dark.r, clear), channel(pixel.g, ground.g, dark.g, clear), channel(pixel.b, ground.b, dark.b, clear));
        }
      }
    }
  }
  result = vec4(pixel) / 255.0;
}
)"};

// Each cell's light from the sources in it, in linear light, added in the order of the pixels.
std::string_view constexpr accumulate_fragment{R"(
uniform sampler2D colours;
uniform sampler2D glow;
uniform usampler2D linear_levels;
uniform ivec4 bounds;
uniform int cell;
uniform float per_pixel;
layout(location = 0) out vec4 result;
float linear(uint value) {return float(texelFetch(linear_levels, ivec2(int(value), 0), 0).r);}
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  ivec2 first = bounds.xy + at * cell;
  ivec2 last = min(first + cell, bounds.zw);
  vec3 light = vec3(0.0);
  for(int y = first.y; y < last.y; ++y) {
    for(int x = first.x; x < last.x; ++x) {
      uint strength = level(texelFetch(glow, ivec2(x, y), 0).r);
      if(strength == 0u) continue;
      float weight = mul(float(strength), per_pixel);
      uvec3 pixel = levels(texelFetch(colours, ivec2(x, y), 0)).rgb;
      light = madd(vec3(linear(pixel.r), linear(pixel.g), linear(pixel.b)), vec3(weight), light);
    }
  }
  result = vec4(light, 0.0);
}
)"};

// The wide glow's cells, each a quarter of the four cells it covers.
std::string_view constexpr downsample_fragment{R"(
uniform sampler2D tight;
uniform ivec2 cells;
layout(location = 0) out vec4 result;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  vec3 sum = vec3(0.0);
  for(int y = 0; y != 2; ++y) {
    for(int x = 0; x != 2; ++x) {
      ivec2 from = at * 2 + ivec2(x, y);
      if(from.x < cells.x && from.y < cells.y) sum = add(sum, mul(texelFetch(tight, from, 0).rgb, vec3(0.25)));
    }
  }
  result = vec4(sum, 0.0);
}
)"};

// Along each row, or down each column, the running sum at every few cells.
std::string_view constexpr prefix_fragment{R"(
uniform sampler2D values;
uniform bool down;
uniform int extent;
uniform int chunk;
layout(location = 0) out vec4 result;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  int line = down ? at.x : at.y;
  int count = min((down ? at.y : at.x) * chunk, extent);
  vec3 sum = vec3(0.0);
  for(int i = 0; i < count; ++i) sum = add(sum, texelFetch(values, down ? ivec2(line, i) : ivec2(i, line), 0).rgb);
  result = vec4(sum, 0.0);
}
)"};

// A box blur along each row, or down each column, as the difference of two running sums.
std::string_view constexpr spread_fragment{R"(
uniform sampler2D values;
uniform sampler2D prefix;
uniform bool down;
uniform int extent;
uniform int chunk;
uniform int radius;
uniform float scale;
layout(location = 0) out vec4 result;
vec3 running(int line, int end) {
  int kept = end / chunk;
  vec3 sum = texelFetch(prefix, down ? ivec2(line, kept) : ivec2(kept, line), 0).rgb;
  for(int i = kept * chunk; i < end; ++i) sum = add(sum, texelFetch(values, down ? ivec2(line, i) : ivec2(i, line), 0).rgb);
  return sum;
}
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  int line = down ? at.x : at.y;
  int place = down ? at.y : at.x;
  vec3 high = running(line, min(extent, place + radius + 1));
  vec3 low = running(line, place > radius ? place - radius : 0);
  result = vec4(mul(sub(high, low), vec3(scale)), 0.0);
}
)"};

// Each cell's glow: the tight glow and the wide one between its cells' centres, saturating smoothly by the curve. The
// square root is rounded as the processor rounds it, correcting the GPU's by comparing the squares of the points
// between it and its neighbours with the light, exactly, in 64-bit integers.
std::string_view constexpr combine_fragment{R"(
uniform sampler2D tight;
uniform sampler2D wide;
uniform sampler2D curve;
uniform ivec2 cells;
uniform ivec2 halves;
uniform int curve_size;
uniform float gain;
uniform float tight_share;
uniform float wide_share;
uniform float steps;
layout(location = 0) out vec4 result;
uvec2 multiply(uint a, uint b) {
  uint a0 = a & 0xffffu;
  uint a1 = a >> 16;
  uint b0 = b & 0xffffu;
  uint b1 = b >> 16;
  uint low = a0 * b0;
  uint first = a1 * b0;
  uint middle = first + a0 * b1;
  uint carry = middle < first ? 0x10000u : 0u;
  uint result_low = low + (middle << 16);
  return uvec2(a1 * b1 + (middle >> 16) + carry + (result_low < low ? 1u : 0u), result_low);
}
uvec2 shift(uvec2 v, int places) {
  if(places >= 64) return uvec2(0u);
  if(places >= 32) return uvec2(v.y << uint(places - 32), 0u);
  if(places == 0) return v;
  return uvec2((v.x << uint(places)) | (v.y >> uint(32 - places)), v.y << uint(places));
}
// The sign of (k * 2^e)^2 - m * 2^g.
int compare(uint k, int e, uint m, int g) {
  uvec2 square = multiply(k, k);
  uvec2 other = uvec2(0u, m);
  int places = g - 2 * e;
  if(places > 0) other = shift(other, places);
  if(places < 0) square = shift(square, -places);
  if(square.x != other.x) return square.x < other.x ? -1 : 1;
  if(square.y != other.y) return square.y < other.y ? -1 : 1;
  return 0;
}
float root(float a) {
  if(!(a >= 1.17549435e-38)) return a <= 0.0 ? a : sqrt(a);
  uint bits = floatBitsToUint(a);
  int a_exponent = int(bits >> 23) - 150;
  uint a_mantissa = (bits & 0x7fffffu) | 0x800000u;
  uint candidate = floatBitsToUint(sqrt(a));
  for(int i = 0; i != 8; ++i) {
    int exponent = int(candidate >> 23);
    uint mantissa = (candidate & 0x7fffffu) | 0x800000u;
    if(compare(2u * mantissa + 1u, exponent - 151, a_mantissa, a_exponent) < 0) {
      ++candidate;
      continue;
    }
    bool power = (candidate & 0x7fffffu) == 0u;
    if(compare(power ? 4u * mantissa - 1u : 2u * mantissa - 1u, power ? exponent - 152 : exponent - 151, a_mantissa, a_exponent) > 0) {
      --candidate;
      continue;
    }
    break;
  }
  return uintBitsToFloat(candidate);
}
float curve_at(int i) {return texelFetch(curve, ivec2(i & 1023, i >> 10), 0).r;}
float encode(float amount) {
  float place = mul(root(amount), steps);
  float encoded;
  if(place < float(curve_size - 1)) {
    int index = int(place);
    float base = curve_at(index);
    encoded = madd(sub(curve_at(index + 1), base), sub(place, float(index)), base);
  } else {
    encoded = curve_at(curve_size - 1);
  }
  return float(uint(add(encoded, 0.5)));
}
// Where a cell's centre lies between the wide glow's, as half_before and half_along do.
void between(int at, int count, out int before, out float along) {
  int half_at = at >> 1;
  if((at & 1) == 0) {
    before = max(half_at - 1, 0);
    along = half_at == 0 ? 0.0 : 0.75;
  } else if(half_at >= count - 1) {
    before = count - 1;
    along = 0.0;
  } else {
    before = half_at;
    along = 0.25;
  }
}
vec3 wide_at(int x, int y) {return texelFetch(wide, ivec2(x, y), 0).rgb;}
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  int h;
  float along;
  between(at.x, halves.x, h, along);
  int above;
  float down;
  between(at.y, halves.y, above, down);
  int next = min(h + 1, halves.x - 1);
  int below = min(above + 1, halves.y - 1);
  vec3 top = madd(sub(wide_at(next, above), wide_at(h, above)), vec3(along), wide_at(h, above));
  vec3 bottom = madd(sub(wide_at(next, below), wide_at(h, below)), vec3(along), wide_at(h, below));
  vec3 spread = madd(sub(bottom, top), vec3(down), top);
  // The shares are halves, so the products are exact, and the processor rounds this alike, fused or not.
  vec3 amount = mul(vec3(gain), add(mul(vec3(tight_share), texelFetch(tight, at, 0).rgb), mul(vec3(wide_share), spread)));
  result = vec4(encode(amount.r), encode(amount.g), encode(amount.b), 0.0) / 255.0;
}
)"};

// What the processor draws over the views, and the views elsewhere.
std::string_view constexpr compose_fragment{R"(
uniform sampler2D layer;
uniform sampler2D colours;
layout(location = 0) out vec4 result;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  vec4 over = texelFetch(layer, at, 0);
  if(over.a == 1.0) {
    result = over;
    return;
  }
  result = texelFetch(colours, at, 0);
  if(over.a != 0.0) result.rgb = vec3(blended(levels(result).rgb, levels(over))) / 255.0;
}
)"};

// A glowing view, brightened towards white by the glow between the centres of the cells around each pixel, beneath
// what the processor draws over it: each row's cells and how far down between them, and each column's cell and how
// far along to the next, out of 65536.
std::string_view constexpr apply_fragment{R"(
uniform sampler2D layer;
uniform sampler2D colours;
uniform sampler2D added;
uniform usampler2D rows;
uniform usampler2D columns;
uniform ivec4 bounds;
uniform int last_column;
layout(location = 0) out vec4 result;
uvec3 across(int k, uvec4 row) {
  uvec3 first = levels(texelFetch(added, ivec2(k, int(row.x)), 0)).rgb;
  uvec3 second = levels(texelFetch(added, ivec2(k, int(row.y)), 0)).rgb;
  return (first * (256u - row.z) + second * row.z) >> 8u;
}
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  vec4 over = texelFetch(layer, at, 0);
  if(over.a == 1.0) {
    result = over;
    return;
  }
  uvec4 pixel = levels(texelFetch(colours, at, 0));
  uvec4 row = texelFetch(rows, ivec2(at.y - bounds.y, 0), 0);
  uvec4 column = texelFetch(columns, ivec2(at.x - bounds.x, 0), 0);
  int k = int(column.x);
  ivec3 from = ivec3(across(k, row));
  ivec3 to = ivec3(across(min(k + 1, last_column), row));
  uvec3 glow = uvec3(((from << 16) + (to - from) * int(column.y)) >> 16);
  pixel.rgb += ((255u - pixel.rgb) * glow + 128u) >> 8u;
  if(over.a != 0.0) pixel.rgb = blended(pixel.rgb, levels(over));
  result = vec4(pixel) / 255.0;
}
)"};

struct program_source {
  std::string_view vertex;
  std::string_view fragment;
};
std::array<program_source, 9> constexpr sources{{
  {shadow_vertex, shadow_fragment},
  {fullscreen, resolve_fragment},
  {fullscreen, accumulate_fragment},
  {fullscreen, downsample_fragment},
  {fullscreen, prefix_fragment},
  {fullscreen, spread_fragment},
  {fullscreen, combine_fragment},
  {fullscreen, compose_fragment},
  {fullscreen, apply_fragment},
}};

GLuint compile(gl_api const &api, GLenum const kind, std::string_view const version, std::string_view const body, bool const with_prelude) {
  GLuint const shader{api.CreateShader(kind)};
  std::array<GLchar const *, 3> const parts{version.data(), with_prelude ? prelude.data() : "", body.data()};
  std::array<GLint, 3> const lengths{static_cast<GLint>(version.size()), with_prelude ? static_cast<GLint>(prelude.size()) : 0, static_cast<GLint>(body.size())};
  api.ShaderSource(shader, 3, parts.data(), lengths.data());
  api.CompileShader(shader);
  GLint status{0};
  api.GetShaderiv(shader, gl::compile_status, &status);
  if(status == 0) {
    GLint length{0};
    api.GetShaderiv(shader, gl::info_log_length, &length);
    std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
    api.GetShaderInfoLog(shader, length, nullptr, log.data());
    api.DeleteShader(shader);
    throw std::runtime_error{"a GPU frame-finishing shader did not compile: " + log};
  }
  return shader;
}

void make_texture(gl_api const &api, GLuint &texture, GLenum const internal, render::video_size const size, GLenum const format, GLenum const type,
                  void const *const pixels = nullptr) {
  if(texture == 0) api.GenTextures(1, &texture);
  api.BindTexture(gl::texture_2d, texture);
  api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_wrap_s, static_cast<GLint>(gl::clamp_to_edge));
  api.TexParameteri(gl::texture_2d, gl::texture_wrap_t, static_cast<GLint>(gl::clamp_to_edge));
  api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(internal), static_cast<GLsizei>(size.width), static_cast<GLsizei>(size.height), 0, format, type, pixels);
}

} // anonymous namespace

bool frame_finisher::possible(gl_dialect const &dialect) noexcept {
  return finishes_frames(dialect, graphics::glow_spread::fused);
}

frame_finisher::frame_finisher(gl_api const &api, gl_dialect const &dialect) :
  api{api} {
  if(!possible(dialect)) throw std::runtime_error{"this OpenGL cannot finish frames as the processor does"};
  std::string const version{shader_start(dialect) + (graphics::glow_spread::fused ? "#define FUSED 1\n" : "#define FUSED 0\n")};
  try {
    for(unsigned int kind{0}; kind != program_count; ++kind) {
      GLuint const vertex{compile(api, gl::vertex_shader, version, sources[kind].vertex, false)};
      GLuint fragment{0};
      try {
        fragment = compile(api, gl::fragment_shader, version, sources[kind].fragment, true);
      } catch(...) {
        api.DeleteShader(vertex);
        throw;
      }
      GLuint const id{api.CreateProgram()};
      programs[kind] = id;
      api.AttachShader(id, vertex);
      api.AttachShader(id, fragment);
      api.BindAttribLocation(id, 0, "pixel");
      api.BindAttribLocation(id, 1, "nearest");
      api.BindAttribLocation(id, 2, "data");
      api.LinkProgram(id);
      api.DeleteShader(vertex);
      api.DeleteShader(fragment);
      GLint status{0};
      api.GetProgramiv(id, gl::link_status, &status);
      if(status == 0) {
        GLint length{0};
        api.GetProgramiv(id, gl::info_log_length, &length);
        std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
        api.GetProgramInfoLog(id, length, nullptr, log.data());
        throw std::runtime_error{"a GPU frame-finishing shader did not link: " + log};
      }
      api.UseProgram(id);
      api.Uniform1ui(api.GetUniformLocation(id, "zero_bits"), 0);
    }
    api.UseProgram(0);
    api.GenVertexArrays(1, &empty_array);
    api.GenVertexArrays(1, &shadow_array);
    api.GenBuffers(1, &shadow_buffer);
    api.BindVertexArray(shadow_array);
    api.BindBuffer(gl::array_buffer, shadow_buffer);
    api.EnableVertexAttribArray(0);
    api.VertexAttribIPointer(0, 2, gl::unsigned_short_type, sizeof(graphics::shadow_fragment), reinterpret_cast<void const *>(offsetof(graphics::shadow_fragment, x)));
    api.EnableVertexAttribArray(1);
    api.VertexAttribPointer(1, 1, gl::float_type, 0, sizeof(graphics::shadow_fragment), reinterpret_cast<void const *>(offsetof(graphics::shadow_fragment, nearest)));
    api.EnableVertexAttribArray(2);
    api.VertexAttribIPointer(2, 1, gl::unsigned_int_type, sizeof(graphics::shadow_fragment), reinterpret_cast<void const *>(offsetof(graphics::shadow_fragment, data)));
    api.BindVertexArray(0);
    api.BindBuffer(gl::array_buffer, 0);
    make_texture(api, tones, gl::rgba8, {257, 4}, gl::rgba, gl::unsigned_byte_type);
    make_texture(api, curve, gl::r32f, {1024, 8}, gl::red, gl::float_type);
    api.BindTexture(gl::texture_2d, 0);
    check_gl(api, "preparing to finish frames on the GPU");
  } catch(...) {
    release();
    throw;
  }
}

frame_finisher::~frame_finisher() {
  if(!abandoned) release();
}

void frame_finisher::release() noexcept {
  for(auto &program : programs) {
    if(program != 0) api.DeleteProgram(program);
    program = 0;
  }
  for(auto const &[texture, framebuffer] : targets) api.DeleteFramebuffers(1, &framebuffer);
  targets.clear();
  for(GLuint *const texture : {&strengths, &firsts, &lit, &layer, &composed, &tight, &wide, &blurred, &prefix, &added, &rows, &columns, &curve, &tones}) {
    if(*texture != 0) api.DeleteTextures(1, texture);
    *texture = 0;
  }
  if(first_depth != 0) api.DeleteRenderbuffers(1, &first_depth);
  first_depth = 0;
  if(empty_array != 0) api.DeleteVertexArrays(1, &empty_array);
  if(shadow_array != 0) api.DeleteVertexArrays(1, &shadow_array);
  if(shadow_buffer != 0) api.DeleteBuffers(1, &shadow_buffer);
  empty_array = shadow_array = shadow_buffer = 0;
}

GLuint frame_finisher::target(GLuint const texture) {
  /// A framebuffer drawing into the texture alone, made the first time it is drawn into
  auto const found{std::ranges::find(targets, texture, &std::pair<GLuint, GLuint>::first)};
  if(found != targets.end()) return found->second;
  GLuint framebuffer{0};
  api.GenFramebuffers(1, &framebuffer);
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, texture, 0);
  if(texture == firsts) api.FramebufferRenderbuffer(gl::framebuffer, gl::depth_attachment, gl::renderbuffer, first_depth);
  // Kept even if incomplete, so that release deletes it.
  targets.emplace_back(texture, framebuffer);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"a GPU frame-finishing target is incomplete"};
  return framebuffer;
}

void frame_finisher::resize(render::video_size const size) {
  if(size.width == frame.width && size.height == frame.height) return;
  // Textures keep their names, and so their framebuffers, when they are made again at another size.
  make_texture(api, strengths, gl::r16f, size, gl::red, gl::float_type);
  make_texture(api, firsts, gl::r16f, size, gl::red, gl::float_type);
  make_texture(api, lit, gl::rgba8, size, gl::rgba, gl::unsigned_byte_type);
  make_texture(api, layer, gl::rgba8, size, gl::rgba, gl::unsigned_byte_type);
  make_texture(api, composed, gl::rgba8, size, gl::rgba, gl::unsigned_byte_type);
  api.BindTexture(gl::texture_2d, 0);
  if(first_depth == 0) api.GenRenderbuffers(1, &first_depth);
  api.BindRenderbuffer(gl::renderbuffer, first_depth);
  api.RenderbufferStorage(gl::renderbuffer, gl::depth_component16, static_cast<GLsizei>(size.width), static_cast<GLsizei>(size.height));
  api.BindRenderbuffer(gl::renderbuffer, 0);
  uploaded.clear();
  frame = size;
  check_gl(api, "sizing the GPU's finished frame");
}

void frame_finisher::resize_grid(render::video_size const size) {
  if(size.width <= grid.width && size.height <= grid.height) return;
  grid = {std::max(size.width, grid.width), std::max(size.height, grid.height)};
  for(GLuint *const texture : {&tight, &wide, &blurred, &prefix}) make_texture(api, *texture, gl::rgba32f, grid, gl::rgba, gl::float_type);
  make_texture(api, added, gl::rgba8, grid, gl::rgba, gl::unsigned_byte_type);
  api.BindTexture(gl::texture_2d, 0);
  check_gl(api, "sizing the GPU's glow");
}

GLint frame_finisher::uniform(program_kind const kind, char const *const name) const {
  return api.GetUniformLocation(programs[kind], name);
}

void frame_finisher::bind(unsigned int const unit, GLuint const texture) {
  api.ActiveTexture(gl::texture0 + unit);
  api.BindTexture(gl::texture_2d, texture);
}

void frame_finisher::draw(program_kind const kind, render::video_size const size) {
  /// Every pixel of the target, from its first, as wide and high as size; the program's uniforms are set already
  api.Viewport(0, 0, static_cast<GLsizei>(size.width), static_cast<GLsizei>(size.height));
  api.UseProgram(programs[kind]);
  api.BindVertexArray(empty_array);
  api.DrawArrays(gl::triangles, 0, 3);
}

void frame_finisher::shadows(kept_views const &kept, graphics::frame_finish const &finish) {
  /// The strongest shadow on each pixel, by blending each at most, then the first, by its depth alone
  api.BindVertexArray(shadow_array);
  api.BindBuffer(gl::array_buffer, shadow_buffer);
  api.BufferData(gl::array_buffer, static_cast<GLsizeiptr>(finish.shadows.size_bytes()), finish.shadows.data(), gl::stream_draw);
  api.BindBuffer(gl::array_buffer, 0);
  auto const program{programs[shadow_program]};
  api.UseProgram(program);
  bind(0, kept.depths);
  bind(1, kept.colour);
  api.Uniform1i(uniform(shadow_program, "depths"), 0);
  api.Uniform1i(uniform(shadow_program, "colours"), 1);
  api.Uniform1i(uniform(shadow_program, "veiled"), kept.veiled ? 1 : 0);
  api.Uniform1i(uniform(shadow_program, "palette"), finish.full_colour ? 0 : 1);
  api.Uniform2f(uniform(shadow_program, "frame_size"), static_cast<GLfloat>(kept.size.width), static_cast<GLfloat>(kept.size.height));
  api.Viewport(0, 0, static_cast<GLsizei>(kept.size.width), static_cast<GLsizei>(kept.size.height));
  auto const count{static_cast<GLsizei>(finish.shadows.size())};
  std::array<GLfloat, 4> constexpr nothing{0, 0, 0, 0};
  if(finish.full_colour) {
    api.BindFramebuffer(gl::framebuffer, target(strengths));
    api.ClearBufferfv(gl::colour, 0, nothing.data());
    api.Uniform1i(uniform(shadow_program, "first"), 0);
    api.Enable(gl::blend);
    api.BlendEquation(gl::max);
    api.BlendFunc(gl::one, gl::one);
    api.DrawArrays(gl::points, 0, count);
    api.BlendEquation(gl::func_add);
    api.BlendFunc(gl::src_alpha, gl::one_minus_src_alpha);
    api.Disable(gl::blend);
  }
  api.BindFramebuffer(gl::framebuffer, target(firsts));
  api.ClearBufferfv(gl::colour, 0, nothing.data());
  GLfloat const farthest{1};
  api.ClearBufferfv(gl::depth, 0, &farthest);
  api.Uniform1i(uniform(shadow_program, "first"), 1);
  api.Enable(gl::depth_test);
  api.DepthFunc(gl::less);
  api.DepthMask(1);
  api.DrawArrays(gl::points, 0, count);
  api.Disable(gl::depth_test);
  api.BindVertexArray(0);
}

void frame_finisher::bloom(kept_views const &kept, view const &glowing, std::span<float const> const levels) {
  /// colour_target::bloom over the whole view, whose grid of cells starts at its corner: beyond a source's reach the glow
  /// is exactly none, so that it comes out as bloom's grid around the sources gives it
  auto const &bounds{glowing.bounds};
  int const cell{std::max(1, static_cast<int>(std::lround(glowing.pixel_scale)))};
  int const width{bounds.right - bounds.left};
  int const height{bounds.bottom - bounds.top};
  int const cells_across{(width + cell - 1) / cell};
  int const cells_down{(height + cell - 1) / cell};
  int const halves_across{(cells_across + 1) / 2};
  int const halves_down{(cells_down + 1) / 2};
  resize_grid({static_cast<unsigned int>(cells_across + 1), static_cast<unsigned int>(cells_down + 1)});
  render::video_size const cells{static_cast<unsigned int>(cells_across), static_cast<unsigned int>(cells_down)};
  render::video_size const halves{static_cast<unsigned int>(halves_across), static_cast<unsigned int>(halves_down)};
  // Each cell's light, then the wide glow's from it.
  api.BindFramebuffer(gl::framebuffer, target(tight));
  api.UseProgram(programs[accumulate_program]);
  bind(0, lit);
  bind(1, kept.glow);
  bind(2, kept.linear_levels);
  api.Uniform1i(uniform(accumulate_program, "colours"), 0);
  api.Uniform1i(uniform(accumulate_program, "glow"), 1);
  api.Uniform1i(uniform(accumulate_program, "linear_levels"), 2);
  api.Uniform4i(uniform(accumulate_program, "bounds"), bounds.left, bounds.top, bounds.right, bounds.bottom);
  api.Uniform1i(uniform(accumulate_program, "cell"), cell);
  api.Uniform1f(uniform(accumulate_program, "per_pixel"), 1.0f / (255.0f * 65535.0f * static_cast<float>(cell * cell)));
  draw(accumulate_program, cells);
  api.BindFramebuffer(gl::framebuffer, target(wide));
  api.UseProgram(programs[downsample_program]);
  bind(0, tight);
  api.Uniform1i(uniform(downsample_program, "tight"), 0);
  api.Uniform2i(uniform(downsample_program, "cells"), cells_across, cells_down);
  draw(downsample_program, halves);
  // Three box blurs of each, along the rows and then down the columns, each pass from the texture into the spare one
  // and back.
  auto blur{[&](GLuint const values, render::video_size const size, int const radius){
    float const scale{1.0f / static_cast<float>(2 * radius + 1)};
    for(unsigned int repeat{0}; repeat != 3; ++repeat) {
      for(bool const down : {false, true}) {
        GLuint const from{down ? blurred : values};
        GLuint const to{down ? values : blurred};
        int const length{static_cast<int>(down ? size.height : size.width)};
        int const kept_sums{length / chunk + 1};
        api.BindFramebuffer(gl::framebuffer, target(prefix));
        api.UseProgram(programs[prefix_program]);
        bind(0, from);
        api.Uniform1i(uniform(prefix_program, "values"), 0);
        api.Uniform1i(uniform(prefix_program, "down"), down ? 1 : 0);
        api.Uniform1i(uniform(prefix_program, "extent"), length);
        api.Uniform1i(uniform(prefix_program, "chunk"), chunk);
        draw(prefix_program, down ? render::video_size{size.width, static_cast<unsigned int>(kept_sums)} : render::video_size{static_cast<unsigned int>(kept_sums), size.height});
        api.BindFramebuffer(gl::framebuffer, target(to));
        api.UseProgram(programs[spread_program]);
        bind(1, prefix);
        api.Uniform1i(uniform(spread_program, "values"), 0);
        api.Uniform1i(uniform(spread_program, "prefix"), 1);
        api.Uniform1i(uniform(spread_program, "down"), down ? 1 : 0);
        api.Uniform1i(uniform(spread_program, "extent"), length);
        api.Uniform1i(uniform(spread_program, "chunk"), chunk);
        api.Uniform1i(uniform(spread_program, "radius"), radius);
        api.Uniform1f(uniform(spread_program, "scale"), scale);
        draw(spread_program, size);
      }
    }
  }};
  blur(tight, cells, graphics::glow_spread::tight_radius);
  blur(wide, halves, graphics::glow_spread::wide_radius / 2);
  // Each cell's glow, by the curve.
  std::vector<float> curve_levels(1024 * 8, levels.empty() ? 0.0f : levels.back());
  std::ranges::copy(levels, curve_levels.begin());
  bind(0, curve);
  api.PixelStorei(gl::unpack_alignment, 4);
  api.TexSubImage2D(gl::texture_2d, 0, 0, 0, 1024, 8, gl::red, gl::float_type, curve_levels.data());
  api.BindFramebuffer(gl::framebuffer, target(added));
  api.UseProgram(programs[combine_program]);
  bind(0, tight);
  bind(1, wide);
  bind(2, curve);
  api.Uniform1i(uniform(combine_program, "tight"), 0);
  api.Uniform1i(uniform(combine_program, "wide"), 1);
  api.Uniform1i(uniform(combine_program, "curve"), 2);
  api.Uniform2i(uniform(combine_program, "cells"), cells_across, cells_down);
  api.Uniform2i(uniform(combine_program, "halves"), halves_across, halves_down);
  api.Uniform1i(uniform(combine_program, "curve_size"), static_cast<GLint>(levels.size()));
  api.Uniform1f(uniform(combine_program, "gain"), static_cast<float>(graphics::glow_spread::gain));
  api.Uniform1f(uniform(combine_program, "tight_share"), static_cast<float>(graphics::glow_spread::tight_share));
  api.Uniform1f(uniform(combine_program, "wide_share"), static_cast<float>(1.0 - graphics::glow_spread::tight_share));
  api.Uniform1f(uniform(combine_program, "steps"), static_cast<float>(graphics::glow_spread::curve_steps_per_root));
  draw(combine_program, cells);
  // Where each pixel lies between the cells' centres, as bloom places it: each row's cells above and below it and how
  // far down, out of 256, and each column's cell and how far along to the next, out of 65536.
  std::vector<std::array<uint32_t, 4>> row_places(static_cast<size_t>(height));
  for(int y{0}; y != height; ++y) {
    double const v{std::clamp((y + 0.5) / cell - 0.5, 0.0, static_cast<double>(cells_down - 1))};
    auto const above{static_cast<uint32_t>(v)};
    uint32_t const below{std::min(above + 1, static_cast<uint32_t>(cells_down - 1))};
    row_places[static_cast<size_t>(y)] = {above, below, static_cast<uint32_t>(std::lround((v - above) * 256)), 0};
  }
  std::vector<std::array<uint32_t, 4>> column_places(static_cast<size_t>(width), {static_cast<uint32_t>(cells_across - 1), 0, 0, 0});
  auto const step{static_cast<uint32_t>(65536 / cell)};
  int flat_until{width};
  for(int k{0}; k + 1 < cells_across; ++k) {
    double const from{bounds.left + (k + 0.5) * cell};
    int const first{std::max(bounds.left, static_cast<int>(std::ceil(from - 0.5)))};
    int const last{std::min(bounds.right, static_cast<int>(std::ceil(from + cell - 0.5)))};
    auto const start{static_cast<uint32_t>(std::lround((first + 0.5 - from) / cell * 65536))};
    if(k == 0) flat_until = first - bounds.left;
    for(int x{first}; x < last; ++x) column_places[static_cast<size_t>(x - bounds.left)] = {static_cast<uint32_t>(k), start + static_cast<uint32_t>(x - first) * step, 0, 0};
  }
  for(int x{0}; x < std::min(flat_until, width); ++x) column_places[static_cast<size_t>(x)] = {0, 0, 0, 0};
  bind(3, rows);
  make_texture(api, rows, gl::rgba32ui, {static_cast<unsigned int>(height), 1}, gl::rgba_integer, gl::unsigned_int_type, row_places.data());
  bind(4, columns);
  make_texture(api, columns, gl::rgba32ui, {static_cast<unsigned int>(width), 1}, gl::rgba_integer, gl::unsigned_int_type, column_places.data());
  // Over the view, beneath what the processor draws.
  api.BindFramebuffer(gl::framebuffer, target(composed));
  api.UseProgram(programs[apply_program]);
  bind(0, layer);
  bind(1, lit);
  bind(2, added);
  bind(3, rows);
  bind(4, columns);
  api.Uniform1i(uniform(apply_program, "layer"), 0);
  api.Uniform1i(uniform(apply_program, "colours"), 1);
  api.Uniform1i(uniform(apply_program, "added"), 2);
  api.Uniform1i(uniform(apply_program, "rows"), 3);
  api.Uniform1i(uniform(apply_program, "columns"), 4);
  api.Uniform4i(uniform(apply_program, "bounds"), bounds.left, bounds.top, bounds.right, bounds.bottom);
  api.Uniform1i(uniform(apply_program, "last_column"), cells_across - 1);
  api.Enable(gl::scissor_test);
  api.Scissor(bounds.left, bounds.top, width, height);
  draw(apply_program, frame);
  api.Disable(gl::scissor_test);
}

void frame_finisher::upload_layer(render::framebuffer const &source) {
  /// Only the rows that changed since the last upload: the panel's needles and the gunsight, mostly
  if(source.width != frame.width || source.height != frame.height || source.pixels.size() != static_cast<size_t>(frame.width) * frame.height) {
    throw std::runtime_error{"what the processor drew does not match the frame"};
  }
  bind(0, layer);
  api.PixelStorei(gl::unpack_alignment, 4);
  auto const row_bytes{static_cast<size_t>(frame.width) * sizeof(render::rgba_pixel)};
  if(uploaded.size() != source.pixels.size()) {
    api.TexSubImage2D(gl::texture_2d, 0, 0, 0, static_cast<GLsizei>(frame.width), static_cast<GLsizei>(frame.height), gl::rgba, gl::unsigned_byte_type, source.pixels.data());
    uploaded = source.pixels;
    return;
  }
  unsigned int y{0};
  while(y != frame.height) {
    auto changed{[&](unsigned int const row){
      auto const offset{static_cast<size_t>(row) * frame.width};
      return std::memcmp(source.pixels.data() + offset, uploaded.data() + offset, row_bytes) != 0;
    }};
    if(!changed(y)) {
      ++y;
      continue;
    }
    unsigned int end{y + 1};
    while(end != frame.height && changed(end)) ++end;
    auto const offset{static_cast<size_t>(y) * frame.width};
    api.TexSubImage2D(gl::texture_2d, 0, 0, static_cast<GLint>(y), static_cast<GLsizei>(frame.width), static_cast<GLsizei>(end - y), gl::rgba, gl::unsigned_byte_type,
                      source.pixels.data() + offset);
    std::copy(source.pixels.begin() + static_cast<ptrdiff_t>(offset), source.pixels.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(end) * frame.width),
              uploaded.begin() + static_cast<ptrdiff_t>(offset));
    y = end;
  }
}

void frame_finisher::finish(kept_views const &kept, graphics::frame_finish const &finish) {
  if(!finish.layer) throw std::runtime_error{"a frame to finish on the GPU has nothing drawn by the processor"};
  resize(kept.size);
  api.Disable(gl::scissor_test);
  api.Disable(gl::depth_test);
  api.Disable(gl::blend);
  api.ColorMask(1, 1, 1, 1);
  bool const shadowing{!finish.shadows.empty()};
  if(shadowing) {
    if(kept.depths == 0 || (!finish.full_colour && kept.indices == 0)) throw std::runtime_error{"the GPU kept no depth for the frame's shadows"};
    shadows(kept, finish);
  }
  // The shadows' colours, as the processor works them out.
  std::array<render::rgba_pixel, 257 * 4> tone_rows{};
  std::ranges::copy(finish.shadow_floors, tone_rows.begin());
  std::ranges::copy(finish.shadow_blacks, tone_rows.begin() + 257);
  std::ranges::copy(finish.shown, tone_rows.begin() + 2 * 257);
  std::ranges::copy(finish.shaded, tone_rows.begin() + 3 * 257);
  bind(4, tones);
  api.PixelStorei(gl::unpack_alignment, 4);
  api.TexSubImage2D(gl::texture_2d, 0, 0, 0, 257, 4, gl::rgba, gl::unsigned_byte_type, tone_rows.data());
  api.BindFramebuffer(gl::framebuffer, target(lit));
  api.UseProgram(programs[resolve_program]);
  bind(0, kept.colour);
  bind(1, strengths);
  bind(2, firsts);
  // Full colour, or a frame without shadows, keeps no indices and reads none; but the sampler must still find
  // something it can read on its unit, or macOS logs the texture as unloadable.
  bind(3, kept.indices != 0 ? kept.indices : kept.colour);
  api.Uniform1i(uniform(resolve_program, "colours"), 0);
  api.Uniform1i(uniform(resolve_program, "strengths"), 1);
  api.Uniform1i(uniform(resolve_program, "firsts"), 2);
  api.Uniform1i(uniform(resolve_program, "indices"), 3);
  api.Uniform1i(uniform(resolve_program, "tones"), 4);
  api.Uniform1i(uniform(resolve_program, "shadowing"), shadowing ? 1 : 0);
  api.Uniform1i(uniform(resolve_program, "full_colour"), finish.full_colour ? 1 : 0);
  api.Uniform1i(uniform(resolve_program, "veiled"), kept.veiled ? 1 : 0);
  api.Uniform1ui(uniform(resolve_program, "kept_light"), graphics::ground_shadow::kept_light);
  api.Uniform1ui(uniform(resolve_program, "shadow_levels"), graphics::ground_shadow::levels);
  api.Uniform1i(uniform(resolve_program, "shade_index"), graphics::ground_shadow::shade);
  draw(resolve_program, frame);
  upload_layer(*finish.layer);
  api.BindFramebuffer(gl::framebuffer, target(composed));
  api.UseProgram(programs[compose_program]);
  bind(0, layer);
  bind(1, lit);
  api.Uniform1i(uniform(compose_program, "layer"), 0);
  api.Uniform1i(uniform(compose_program, "colours"), 1);
  draw(compose_program, frame);
  if(!finish.glow_levels.empty() && kept.glow != 0) {
    for(auto const &each : kept.views) {
      if(each.glowing && each.bounds.right > each.bounds.left && each.bounds.bottom > each.bounds.top) bloom(kept, each, finish.glow_levels);
    }
  }
  for(unsigned int unit{0}; unit != 5; ++unit) bind(unit, 0);
  api.ActiveTexture(gl::texture0);
  api.BindVertexArray(0);
  api.UseProgram(0);
  api.BindFramebuffer(gl::framebuffer, 0);
  check_gl(api, "finishing the frame on the GPU");
}

void frame_finisher::read(render::framebuffer &output) {
  if(frame.width == 0 || frame.height == 0) throw std::runtime_error{"the GPU has no finished frame to read back"};
  output.width = frame.width;
  output.height = frame.height;
  output.pixels.resize(static_cast<size_t>(frame.width) * frame.height);
  api.BindFramebuffer(gl::framebuffer, target(composed));
  api.ReadBuffer(gl::colour_attachment0);
  api.PixelStorei(gl::pack_alignment, 4);
  api.PixelStorei(gl::pack_row_length, 0);
  api.ReadPixels(0, 0, static_cast<GLsizei>(frame.width), static_cast<GLsizei>(frame.height), gl::rgba, gl::unsigned_byte_type, output.pixels.data());
  api.BindFramebuffer(gl::framebuffer, 0);
  check_gl(api, "reading the finished frame back");
}

} // namespace corncob::gpu
