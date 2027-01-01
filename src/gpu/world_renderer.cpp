#include "world_renderer.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>
#include "render/frame_timing.h"
#include "gpu/view_geometry.h"

namespace corncob::gpu {

namespace {

using graphics::view_drawing;
using graphics::perspective_view;
using graphics::view_point;

// The background shader's sky writes colour_target's steps of elevation and span of interpolation out as numbers.
static_assert(graphics::colour_target::elevation_steps == 4096 && graphics::colour_target::interpolation_span == 16);
// The background shader's ground texture counts lattice points of 2^level units of 1.28 metres from the eye's block of
// 1024 units, and wraps them as the world's 2^32 centimetres, 2^25 units, wrap.
static_assert(graphics::ground_frame::unit == 1.28 && graphics::ground_frame::block_shift == 17
              && graphics::ground_frame::block_size == 1024 * graphics::ground_frame::unit);

// Whole numbers mixed as the CPU renderer mixes them, by multiplying by odd ones. Those over 0x7fffffff are given as half
// of them, rounded down: the shader compiler of Android's emulator takes a constant over that for 0x7fffffff.
std::string_view constexpr mixing_source{R"(
uint times_odd(uint x, uint half_of_it) {
  return ((x * half_of_it) << 1u) + x;
}
// By 0x8da6b343, 0xd8163841 and 0xcb1ab31f.
uint place_hash(uvec3 place) {
  return times_odd(place.x, 0x46d359a1u) ^ times_odd(place.y, 0x6c0b1c20u) ^ times_odd(place.z, 0x658d598fu);
}
)"};
std::string_view constexpr common_source{R"(
uniform vec2 frame_size;
uniform vec4 lens;
uniform float rear;
uniform float pixel_scale;
// Camera space has x ahead, y left and z up; the mirror reverses depth only.
vec3 orient(vec3 p) {return vec3(p.x * rear, p.y, p.z);}
vec2 screen(vec3 p) {return vec2(lens.x - p.y * lens.z / p.x, lens.y - p.z * lens.w / p.x);}
// A pixel position at depth x, as clip coordinates whose w is that depth. Rows run downwards from the first in memory.
vec4 place(vec2 s, float x) {return vec4((2.0 * s.x / frame_size.x - 1.0) * x, (2.0 * s.y / frame_size.y - 1.0) * x, 2.0 - x, x);}
// The CPU renderer's width for a detail point or stroke at a reciprocal depth.
float detail_width(float reciprocal, float footprint) {return clamp(50.0 * footprint * lens.z * reciprocal, 1.0, max(1.0, pixel_scale));}
)"};

std::string_view constexpr fragment_common{R"(
uniform vec4 lens;
uniform vec4 palette[16];
uniform uint frame;
// The full-colour look, as colour_target draws it: the palette before effects, in levels of 255; the effects' tables,
// a channel each; haze's weights out of 256 by steps of distance, haze_scale steps a unit; and the air's colour.
uniform bool full_colour;
uniform vec4 base[16];
uniform sampler2D effects;
uniform usampler2D haze_weights;
uniform bool haze;
uniform vec3 haze_colour;
uniform float haze_scale;
// While smooth edges are on, each pixel is written in linear light, by these levels for each sRGB level, as
// colour_target blends, with its coverage as alpha. Its glow, out of 255, goes beside it while glow is on.
uniform bool linear_light;
uniform usampler2D linear_levels;
// One array, by the renderer's places, rather than an output each: the Android emulator's driver gives separate outputs
// their places by the order they are first written in, whatever their own layout says.
layout(location = 0) out vec4 outputs[4];
#define result outputs[0]
#define glow_result outputs[1]
// The pixel's reciprocal depth, and its palette index, as the CPU renderer's depth buffer and indexed frame keep them:
// for smooth edges' fringes to be tested against, and for the shadows the scene casts on them. While smooth edges are on,
// which have no use for the index, where the shape that drew the pixel comes in its pass's paint order is there instead, for
// the pass's fringes to leave out what was drawn over them: its run's part, and the rest from its colour's top 16 bits. A
// 32-bit float holds every place up to 16,777,216.
#define surface_depth outputs[2].r
#define surface_mark outputs[3].r
uniform uint draw_order;
void surface(float reciprocal, uint colour) {
  surface_depth = reciprocal;
  surface_mark = linear_light ? float(draw_order + (colour >> 16u)) : float(colour & 15u) / 255.0;
}
const uint hazed = 1u << 30;
// A shape's colour is its palette index, 16 more when stippled, with its glow out of 255 above them, and its place in
// paint order above that.
// Stippled colours cover about half their pixels, as the CPU renderer's random test does.
bool stippled(uint colour) {
  if((colour & 255u) < 16u) return false;
  uvec2 p = uvec2(gl_FragCoord.xy);
  uint h = place_hash(uvec3(p, frame));
  h ^= h >> 15u;
  h *= 0x2c1b3c6du;
  h ^= h >> 12u;
  return (h & 1u) == 0u;
}
// Haze's weight out of 256 along the pixel's ray, as colour_target::haze_at measures it.
uint haze_weight(float reciprocal) {
  vec2 ray = (gl_FragCoord.xy - lens.xy) / lens.zw;
  float step = sqrt(1.0 + dot(ray, ray)) / reciprocal * haze_scale;
  return step < float(textureSize(haze_weights, 0).x) ? texelFetch(haze_weights, ivec2(int(step), 0), 0).r : 256u;
}
// Lit as `shading` says, then veiled by haze along the pixel's ray, then shown through the palette's effects.
vec4 coloured(uint colour, float reciprocal, uint shading) {
  if(!full_colour) return palette[colour & 15u];
  uvec3 value = uvec3(base[colour & 15u].rgb);
  uvec3 scale = uvec3(shading, shading >> 10u, shading >> 20u) & 1023u;
  value = min((value * scale + 128u) >> 8u, uvec3(255u));
  if(haze && (shading & hazed) != 0u) {
    uint weight = haze_weight(reciprocal);
    value = (value * (256u - weight) + uvec3(haze_colour) * weight + 128u) >> 8u;
  }
  ivec3 at = ivec3(value);
  return vec4(texelFetch(effects, ivec2(at.r, 0), 0).r, texelFetch(effects, ivec2(at.g, 0), 0).g, texelFetch(effects, ivec2(at.b, 0), 0).b, 1.0);
}
// How strongly the pixel glows, out of 255, as colour_target::mark_glow measures it: its shape's glow, fading into haze.
float glow(uint colour, float reciprocal, uint shading) {
  uint strength = (colour >> 8u) & 255u;
  if(strength == 0u) return 0.0;
  uint weight = full_colour && haze && (shading & hazed) != 0u ? haze_weight(reciprocal) : 0u;
  return float((strength * (256u - weight)) >> 8u);
}
// Write the pixel's colour and glow, blending by `coverage` where a fringe blends.
void present(vec4 colour, float strength, float coverage) {
  glow_result = vec4(strength / 255.0, 0.0, 0.0, coverage);
  if(!linear_light) {
    result = colour;
    return;
  }
  ivec3 level = ivec3(colour.rgb * 255.0 + 0.5);
  result = vec4(vec3(float(texelFetch(linear_levels, ivec2(level.r, 0), 0).r), float(texelFetch(linear_levels, ivec2(level.g, 0), 0).r),
                     float(texelFetch(linear_levels, ivec2(level.b, 0), 0).r)) / BLENDED_WHOLE, coverage);
}
void shade(uint colour, float reciprocal, float bias, uint shading) {
  if(stippled(colour)) discard;
  gl_FragDepth = min(reciprocal * bias, 1.0);
  present(coloured(colour, reciprocal, shading), glow(colour, reciprocal, shading), 1.0);
  surface(reciprocal, colour);
}
)"};

// One triangle over the whole frame, which the scissor limits to a view.
std::string_view constexpr fullscreen{R"(
void main() {
  vec2 corner = vec2((gl_VertexID & 1) * 4 - 1, (gl_VertexID & 2) * 2 - 1);
  gl_Position = vec4(corner, 0.0, 1.0);
}
)"};

struct shader_source {
  std::string_view vertex;
  std::string_view fragment;
  std::array<char const *, 10> attributes;
  bool sky{false};                                                             // Whether its fragment shader draws the sky too.
};

// The sky behind a pixel, which the background draws, and a star with time-of-day skies shows over.
std::string_view constexpr sky_source{R"(
// The horizon divides the view as the CPU renderer's background() divides each row.
uniform vec3 horizon;
uniform float rear;
// In full colour, colour_target's sky and ground colours by the sine of the ray's elevation, in 2 * 4096 + 1 steps; each
// of the view's rows from its top, as colour_target::split_row splits it at the horizon: twice the first column of its
// second part, plus one when its first part is sky; and the view's first column, the one past its last, and its top row.
uniform sampler2D sky;
uniform isampler2D splits;
uniform vec3 extent;
// Time-of-day skies, over haze's sky gradient: the sun's direction in camera space, how low it stands, 0 for none, the
// glow around it and the band along the horizon beneath it, in levels before the palette's effects, and the eye's height
// in model units, which hazes the ground below the band.
uniform bool skies;
uniform vec3 sun;
uniform float sun_low;
uniform vec3 sun_glow;
uniform vec3 sun_band;
uniform float eye_height;
float height(float x, float y) {return horizon.x * rear - horizon.z * (y - lens.y) / lens.w - horizon.y * (x - lens.x) / lens.z;}
// The ray's elevation at a pixel's corner, as its step in the sky's colours, in 1/65536ths, within the horizon's side.
int elevation(float x, float y, ivec2 side) {
  vec2 ray = (vec2(x, y) - lens.xy) / lens.zw;
  return clamp(int((height(x, y) / sqrt(1.0 + dot(ray, ray)) + 1.0) * 4096.0 * 65536.0 + 32768.0), side.x, side.y);
}
// Levels shown through the palette's effects, as coloured() shows them.
vec4 shown(vec3 value) {
  ivec3 at = ivec3(clamp(floor(value + 0.5), 0.0, 255.0));
  return vec4(texelFetch(effects, ivec2(at.r, 0), 0).r, texelFetch(effects, ivec2(at.g, 0), 0).g, texelFetch(effects, ivec2(at.b, 0), 0).b, 1.0);
}
// The camera-space ray through the centre of the pixel whose corner is p, as height() measures it.
vec3 ray_through(vec2 p) {return normalize(vec3(rear, (lens.x - p.x - 0.5) / lens.z, (lens.y - p.y - 0.5) / lens.w));}
// How far a low sun warms the sky along a ray towards the band along the horizon beneath it, and towards its glow.
// Below the horizon only the haze over the ground takes the warmth, as much as it veils the ground, so that the two
// meet at the horizon.
vec2 warmth(vec3 ray, bool above) {
  float rise = dot(ray, horizon);
  vec3 level_ray = ray - rise * horizon;
  vec3 level_sun = sun - dot(sun, horizon) * horizon;
  // Clamped, since rounding can take the cosine just past -1 and pow() is undefined for a negative base.
  float across = clamp(dot(level_ray, level_sun) / max(length(level_ray) * length(level_sun), 1e-6), -1.0, 1.0);
  float band = 0.7 * exp(-max(rise, 0.0) / 0.15) * (0.2 + 0.8 * pow(0.5 + 0.5 * across, 3.0));
  float towards = dot(ray, sun);
  float aureole = 0.6 * exp((towards - 1.0) * 20.0) + 0.3 * exp((towards - 1.0) * 4.0);
  float share = 1.0;
  if(!above) {
    float step = eye_height / max(-rise, 1e-6) * haze_scale;
    share = step < float(textureSize(haze_weights, 0).x) ? float(texelFetch(haze_weights, ivec2(int(step), 0), 0).r) / 256.0 : 1.0;
  }
  return clamp(vec2(band, aureole) * sun_low * share, 0.0, 1.0);
}
// Levels before the palette's effects warmed by warmth()'s band and glow. They warm in linear light, as light adds, so
// that between the glow and a blue sky the sky brightens rather than greys.
vec3 warmed(vec3 value, vec2 warm) {
  if(warm.x > 0.0 || warm.y > 0.0) {
    vec3 light = mix(pow(value / 255.0, vec3(2.2)), pow(sun_band / 255.0, vec3(2.2)), warm.x);
    value = pow(mix(light, pow(sun_glow / 255.0, vec3(2.2)), warm.y), vec3(1.0 / 2.2)) * 255.0;
  }
  return value;
}
// The palette's sky or ground, as the indexed frame keeps it.
uint side_colour;
vec4 background() {
  vec2 p = floor(gl_FragCoord.xy);
  if(!full_colour) {
    side_colour = height(p.x, p.y) >= 0.0 ? 11u : 2u;
    return palette[side_colour];
  }
  // As colour_target::sky_and_ground fills a row: split at the horizon where the CPU split it, and along each side the
  // elevation measured every 16 pixels from the side's first and interpolated between.
  int x = int(p.x);
  int row = int(p.y) - int(extent.z);
  int split = texelFetch(splits, ivec2(row & 1023, row >> 10), 0).r;
  int boundary = split >> 1;
  bool before = x < boundary;
  bool above = before == ((split & 1) != 0);
  side_colour = above ? 11u : 2u;
  if(!haze) {
    return palette[side_colour];
  }
  int first = before ? int(extent.x) : boundary;
  int last = before ? boundary : int(extent.y);
  ivec2 side = above ? ivec2(4096 << 16, 8192 << 16) : ivec2(0, (4096 << 16) - 1);
  int start = first + (x - first) / 16 * 16;
  int end = min(last, start + 16);
  int from = elevation(float(start), p.y, side);
  int change = elevation(float(end), p.y, side) - from;
  int step = (change < 0 ? -1 : 1) * (abs(change) / (end - start));
  int at = (from + step * (x - start)) >> 16;
  vec4 colour = texelFetch(sky, ivec2(at & 1023, at >> 10), 0);
  if(!skies) return colour;
  // Time-of-day skies' colours are given before the palette's effects: warm them, then show them.
  return shown(warmed(floor(colour.rgb * 255.0 + 0.5), warmth(ray_through(p), above)));
}
)"};

std::array<shader_source, 12> constexpr sources{{
  {
    fullscreen,
    R"(
// The ground texture, as graphics::ground_frame describes it: the camera's axes in the world; the eye's block, the
// eye within it and its height, in metres; mottling's, grain's and ripples' amounts; the warmest and coolest patches'
// scales; the ripples' direction, length and phase at the eye; the undulation's relief and light; the most it may
// brighten the ground; the distances it fades out between; and the ground's colour before the palette's effects, in levels.
uniform bool ground_texture;
uniform mat3 axes;
uniform vec2 ground_block;
uniform vec3 ground_eye;
uniform vec3 ground_amounts;
uniform vec3 ground_warm;
uniform vec3 ground_cool;
uniform vec4 ground_ripples;
uniform float ground_relief;
uniform vec3 ground_light;
uniform vec3 ground_ambient;
uniform vec3 ground_diffuse;
uniform float ground_brightest;
uniform vec2 ground_fade;
uniform vec3 ground_colour;
// A lattice point's value, -1 to 1, the same for the same point of the world in every frame: its place, wrapped to
// the world's `wrap` points.
float lattice(ivec2 point, uint wrap, uint seed) {
  uvec2 u = uvec2(point) & uvec2(wrap - 1u);
  uint h = place_hash(uvec3(u, seed));
  h ^= h >> 16u;
  h *= 0x7feb352du;
  h ^= h >> 15u;
  h = times_odd(h, 0x42365345u);
  h ^= h >> 16u;
  return float(h >> 8u) / 8388607.5 - 1.0;
}
// A lattice of 2^level units' cell in metres.
float cell_size(int level) {
  return 1.28 * exp2(float(level));
}
// Smooth value noise on a lattice of 2^level units, -2 to 10, at `local` metres into the eye's block: its value, and
// its slope along the world's x and y a metre. Lattice points are counted from the world's origin, exactly, and wrap
// as it does.
vec3 noise(int level, vec2 local, uint seed) {
  float cell = cell_size(level);
  ivec2 block = ivec2(ground_block);
  ivec2 origin = level >= 0 ? block * (1024 >> level) : block * (1024 << -level);
  uint wrap = 1u << uint(25 - level);
  vec2 q = local / cell;
  vec2 f = floor(q);
  ivec2 c = origin + ivec2(f);
  vec2 t = q - f;
  vec2 s = t * t * t * (t * (t * 6.0 - 15.0) + 10.0);
  vec2 ds = 30.0 * t * t * (t * (t - 2.0) + 1.0);
  float a = lattice(c, wrap, seed);
  float b = lattice(c + ivec2(1, 0), wrap, seed);
  float d = lattice(c + ivec2(0, 1), wrap, seed);
  float e = lattice(c + ivec2(1, 1), wrap, seed);
  float k = a - b - d + e;
  return vec3(a + (b - a) * s.x + (d - a) * s.y + k * s.x * s.y, ds * vec2(b - a + k * s.y, d - a + k * s.x) / cell);
}
// How much of a lattice of 2^level units shows where a pixel covers `footprint` metres of ground: all of it while a
// cell spans five pixels or more, none once it spans two.
float shows(int level, float footprint) {
  return 1.0 - smoothstep(0.2, 0.5, footprint / cell_size(level));
}
// Noise summed from a lattice of 2^high units down to one of 2^low, each half the last one's weight and faded as it
// shrinks under the pixel: its value and slope.
vec3 octaves(int high, int low, vec2 local, float footprint, uint seed) {
  vec3 sum = vec3(0.0);
  float weight = 1.0;
  float total = 0.0;
  for(int level = high; level >= low; --level) {
    float amount = weight * shows(level, footprint);
    if(amount > 0.0) sum += amount * noise(level, local, seed + uint(level + 16));
    total += weight;
    weight *= 0.5;
  }
  return sum / total;
}
// How much the ground seen along `ray`, in camera space at depth 1, scales each channel of its colour; and in `along`
// its depth in metres, or 0 where the ray misses the ground.
vec3 ground_scale(vec3 ray, out float along) {
  along = 0.0;
  vec3 world = axes * ray;
  float above = ground_eye.z;
  if(world.z >= 0.0 || above <= 0.0) return vec3(1.0);
  along = above / -world.z;
  float reach = along * length(ray);
  float fade = 1.0 - smoothstep(ground_fade.x, ground_fade.y, reach);
  if(fade <= 0.0) return vec3(1.0);
  // A pixel's footprint: distance / focal across the ray, and that over the sine of the angle it meets the ground at,
  // distance / height, along it; between the two, so that a slanting view keeps some detail without shimmering.
  float footprint = reach / lens.z * sqrt(reach / above);
  vec2 offset = world.xy * along;
  vec2 local = ground_eye.xy + offset;
  // Broad patches of warmer and cooler colour, mottling within them, a fine grain, and where the patches allow, ripples.
  float patches = octaves(8, 6, local, footprint, 1u).x * 1.6;
  float mottling = octaves(4, 2, local, footprint, 2u).x * 1.6;
  float grain = octaves(0, -2, local, footprint, 3u).x * 1.6;
  float ripples = 0.0;
  if(ground_amounts.z > 0.0) {
    float showing = 1.0 - smoothstep(0.1, 0.25, footprint / ground_ripples.z);
    if(showing > 0.0) {
      float warp = noise(4, local, 4u).x * 3.0;
      float area = smoothstep(0.0, 0.5, noise(6, local, 5u).x);
      ripples = sin(ground_ripples.w + 6.2831853 / ground_ripples.z * dot(offset, ground_ripples.xy) + warp) * area * showing;
    }
  }
  vec3 tint = patches >= 0.0 ? mix(vec3(1.0), ground_warm, min(patches, 1.0)) : mix(vec3(1.0), ground_cool, min(-patches, 1.0));
  float grained = 1.0 + ground_amounts.x * mottling + ground_amounts.y * grain + ground_amounts.z * ripples;
  // The undulation, lit as level ground keeps its colour.
  vec2 slope = octaves(7, 4, local, footprint, 6u).yz * ground_relief;
  vec3 normal = normalize(vec3(-slope, 1.0));
  vec3 lit = ground_ambient + ground_diffuse * (dot(normal, ground_light) + 1.0) * 0.5;
  return mix(vec3(1.0), min(tint * grained * lit, vec3(ground_brightest)), fade);
}
// A colour in levels shown through the palette's effects, out of 1.
vec3 effected(vec3 level) {
  ivec3 at = ivec3(clamp(level + 0.5, 0.0, 255.0));
  return vec3(texelFetch(effects, ivec2(at.r, 0), 0).r, texelFetch(effects, ivec2(at.g, 0), 0).g, texelFetch(effects, ivec2(at.b, 0), 0).b);
}
// The background never glows, and lies at no depth. With the ground texture on, the ground's colour before the
// palette's effects is scaled by it, as much of it as shows through haze, and what that changes is shown through the
// effects, warmed first as background() warms the ground with time-of-day skies, so that where the texture fades out
// the ground is drawn exactly as without it.
void main() {
  vec4 colour = background();
  if(ground_texture && side_colour == 2u) {
    vec2 p = gl_FragCoord.xy;
    float along;
    vec3 scale = ground_scale(vec3(rear, (lens.x - p.x) / lens.z, (lens.y - p.y) / lens.w), along);
    if(along > 0.0) {
      float veil = full_colour && haze ? float(haze_weight(1.0 / (along * 50.0))) / 256.0 : 0.0;
      vec3 hazed = mix(ground_colour, haze_colour, veil);
      vec3 textured = hazed + ground_colour * (scale - 1.0) * (1.0 - veil);
      if(full_colour && haze && skies) {
        vec2 warm = warmth(ray_through(floor(p)), false);
        hazed = warmed(hazed, warm);
        textured = warmed(textured, warm);
      }
      colour.rgb = clamp(colour.rgb + effected(textured) - effected(hazed), 0.0, 1.0);
    }
  }
  present(colour, 0.0, 1.0);
  surface(0.0, side_colour);
}
)",
    {},
    true,
  },
  {
    R"(
in vec3 position;
in vec3 plane;
in float anchor;
in float bias;
in uint colour;
in uint shading;
flat out vec3 face_plane;
flat out float face_anchor;
flat out float face_bias;
flat out uint face_colour;
flat out uint face_shading;
void main() {
  vec3 p = orient(position);
  face_plane = plane;
  gl_Position = vec4((2.0 * (lens.x * p.x - p.y * lens.z) / frame_size.x - p.x), (2.0 * (lens.y * p.x - p.z * lens.w) / frame_size.y - p.x), 2.0 - p.x, p.x);
  face_anchor = anchor;
  face_bias = bias;
  face_colour = colour;
  face_shading = shading;
}
)",
    R"(
flat in vec3 face_plane;
flat in float face_anchor;
flat in float face_bias;
flat in uint face_colour;
flat in uint face_shading;
// A triangle's reciprocal depth from its plane, at the pixel's centre, rather than interpolated by the hardware from
// its corners: triangles in one plane then agree to the last bit or nearly, wherever a face was split.
float face_depth() {
  if(face_plane == vec3(0.0)) return gl_FragCoord.w;
  return face_plane.x + face_plane.y * (lens.x - gl_FragCoord.x) + face_plane.z * (lens.y - gl_FragCoord.y);
}
void main() {shade(face_colour, face_anchor > 0.0 ? face_anchor : face_depth(), face_bias, face_shading);}
)",
    {"position", "plane", "anchor", "bias", "colour", "shading"},
  },
  {
    // A wide stroke is a quad around its centre line, a pixel wider all round than the CPU renderer's stroke; its
    // fragments keep only the pixels that stroke lights, at the depths it gives them. A wide stroke with no length is a
    // detail point, placed on whole pixels. Thin strokes are walked on the CPU, as gather() says.
    R"(
in vec3 position;
in vec3 other;
in vec2 corner;
in float anchor;
in float bias;
in uint colour;
in uint shading;
flat out vec4 stroke_ends;
flat out vec2 stroke_depths;
flat out float stroke_bias;
flat out uint stroke_colour;
flat out uint stroke_shading;
void main() {
  vec3 p = orient(position);
  vec3 o = orient(other);
  vec2 a = screen(p);
  vec2 d = screen(o) - a;
  float near = anchor > 0.0 ? anchor : 1.0 / p.x;
  float far = anchor > 0.0 ? anchor : 1.0 / o.x;
  float widest = max(detail_width(near, 1.0), detail_width(far, 1.0));
  if(widest > 1.0 && abs(d.x) + abs(d.y) < 1e-8) {
    float size = floor(detail_width(max(near, far), 1.0) + 0.5);
    gl_Position = place(floor(a) - floor(size * 0.5) + (corner * 0.5 + 0.5) * size, p.x);
  } else {
    float radius = widest * 0.5;
    bool steep = abs(d.y) > abs(d.x);
    float major = steep ? d.y : d.x;
    float minor = steep ? d.x : d.y;
    float slope = major != 0.0 ? minor / major : 0.0;
    // A stroke's width is at least a pixel, so its radius is at least half of one.
    float ribbon = radius * sqrt(1.0 + slope * slope) + 1.0;
    float reach = radius + 1.0;
    vec2 along = major != 0.0 ? -d * (reach / abs(major)) : vec2(corner.x * reach, 0.0);
    vec2 across = steep ? vec2(corner.y * ribbon, 0.0) : vec2(0.0, corner.y * ribbon);
    gl_Position = place(a + along + across, p.x);
  }
  // Each end of the quad has its own end first; the fragments treat both orders alike.
  stroke_ends = vec4(a, a + d);
  stroke_depths = vec2(near, far);
  stroke_bias = bias;
  stroke_colour = colour;
  stroke_shading = shading;
}
)",
    R"(
uniform float pixel_scale;
flat in vec4 stroke_ends;
flat in vec2 stroke_depths;
flat in float stroke_bias;
flat in uint stroke_colour;
flat in uint stroke_shading;
float detail_width(float reciprocal) {return clamp(50.0 * lens.z * reciprocal, 1.0, max(1.0, pixel_scale));}
// Whether the CPU renderer's stroke lights this pixel, and the depth it gives it.
bool covers(out float depth) {
  vec2 p = gl_FragCoord.xy;
  vec2 a = stroke_ends.xy;
  vec2 d = stroke_ends.zw - a;
  float widest = max(detail_width(stroke_depths.x), detail_width(stroke_depths.y));
  if(abs(d.x) + abs(d.y) < 1e-8) {
    depth = max(stroke_depths.x, stroke_depths.y);
    return true;
  }
  // A wide stroke runs along its major axis, first end first.
  bool steep = abs(d.y) > abs(d.x);
  vec2 first = steep ? a.yx : a;
  vec2 last = steep ? stroke_ends.wz : stroke_ends.zw;
  vec2 depths = stroke_depths;
  if(first.x > last.x) {
    vec2 swapped = first;
    first = last;
    last = swapped;
    depths = depths.yx;
  }
  vec2 q = steep ? p.yx : p;
  float dx = last.x - first.x;
  float dy = last.y - first.y;
  float radius = widest * 0.5;
  float major = q.x - 0.5;
  if(major < floor(first.x - radius) || major >= ceil(last.x + radius)) return false;
  float t = clamp((q.x - first.x) / dx, 0.0, 1.0);
  float centre = first.y + dy * t;
  float reciprocal = mix(depths.x, depths.y, t);
  // Where it is under a pixel and a half wide, one pixel a column.
  if(detail_width(reciprocal) < 1.5) {
    if(major + 1.0 < first.x || major > last.x || q.y - 0.5 != floor(centre)) return false;
    depth = reciprocal;
    return true;
  }
  float ribbon = radius * sqrt(1.0 + dy * dy / (dx * dx));
  if(q.y - 0.5 < floor(centre - ribbon) || q.y - 0.5 >= ceil(centre + ribbon)) return false;
  float along = clamp(((q.x - first.x) * dx + (q.y - first.y) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
  depth = mix(depths.x, depths.y, along);
  float width = detail_width(depth);
  float x = q.x - first.x - dx * along;
  float y = q.y - first.y - dy * along;
  float distance = x * x + y * y;
  float limit = width * width * 0.25;
  return distance < limit || (distance == limit && y < 0.0);
}
void main() {
  float depth;
  if(!covers(depth)) discard;
  shade(stroke_colour, depth, stroke_bias, stroke_shading);
}
)",
    {"position", "other", "corner", "anchor", "bias", "colour", "shading"},
  },
  {
    // A square footprint placed on whole pixels, as the CPU renderer's detail_point places it. It is a quad rather than
    // a sized point, since core profiles need only support points a pixel across.
    R"(
in vec3 position;
in vec2 corner;
in float footprint;
in float bias;
in uint colour;
in uint shading;
flat out float point_bias;
flat out uint point_colour;
flat out uint point_shading;
void main() {
  vec3 p = orient(position);
  if(p.x < 1.0) {
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
  } else {
    vec2 s = screen(p);
    float size = floor(detail_width(1.0 / p.x, footprint) + 0.5);
    vec2 first = floor(s) - floor(size * 0.5);
    gl_Position = place(first + corner * size, p.x);
  }
  point_bias = bias;
  point_colour = colour;
  point_shading = shading;
}
)",
    R"(
flat in float point_bias;
flat in uint point_colour;
flat in uint point_shading;
void main() {shade(point_colour, gl_FragCoord.w, point_bias, point_shading);}
)",
    {"position", "corner", "footprint", "bias", "colour", "shading"},
  },
  {
    // The pixels whose centres the disc covers, or the one under its centre while it is smaller than a pixel.
    R"(
in vec3 position;
in vec2 corner;
in float diameter;
in float anchor;
in float bias;
in uint colour;
in uint shading;
in vec4 light;
in vec3 ambient;
in vec3 diffuse;
flat out vec2 disc_centre;
flat out float disc_radius;
flat out float disc_depth;
flat out float disc_bias;
flat out uint disc_colour;
flat out uint disc_shading;
flat out vec4 disc_light;
flat out vec3 disc_ambient;
flat out vec3 disc_diffuse;
void main() {
  vec3 p = orient(position);
  if(p.x < 1.0) {
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0);
  } else {
    disc_centre = screen(p);
    disc_radius = max(0.5, diameter * lens.z / p.x * 0.5);
    gl_Position = place(disc_centre + corner * (disc_radius + 1.0), p.x);
  }
  disc_depth = anchor > 0.0 ? anchor : 1.0 / p.x;
  disc_bias = bias;
  disc_colour = colour;
  disc_shading = shading;
  disc_light = light;
  disc_ambient = ambient;
  disc_diffuse = diffuse;
}
)",
    R"(
uniform float rear;
flat in vec2 disc_centre;
flat in float disc_radius;
flat in float disc_depth;
flat in float disc_bias;
flat in uint disc_colour;
flat in uint disc_shading;
flat in vec4 disc_light;
flat in vec3 disc_ambient;
flat in vec3 disc_diffuse;
void main() {
  vec2 offset = gl_FragCoord.xy - disc_centre;
  bool tiny = disc_radius <= 0.5;
  if(tiny ? floor(gl_FragCoord.xy) != trunc(disc_centre) : dot(offset, offset) > disc_radius * disc_radius) discard;
  uint shading = disc_shading;
  if(disc_light.w > 0.0) {
    // A ball is lit as the sphere's surface under the pixel, its normal turned towards the eye in unmirrored camera space.
    vec2 across = tiny ? vec2(0.0) : offset / disc_radius;
    float toward = sqrt(max(0.0, 1.0 - dot(across, across)));
    vec3 normal = vec3(rear < 0.0 ? toward : -toward, -across.x, -across.y);
    float facing = (dot(normal, disc_light.xyz) + 1.0) * 0.5;
    uvec3 scale = uvec3(clamp(floor((disc_ambient + disc_diffuse * facing) * 256.0 + 0.5), 0.0, floor(disc_light.w * 256.0 + 0.5)));
    shading = (shading & hazed) | scale.r | scale.g << 10u | scale.b << 20u;
  }
  shade(disc_colour, disc_depth, disc_bias, shading);
}
)",
    {"position", "corner", "diameter", "anchor", "bias", "colour", "shading", "light", "ambient", "diffuse"},
  },
  {
    R"(
in vec2 pixel;
in uint colour;
flat out uint star_colour;
void main() {
  gl_Position = vec4(2.0 * (pixel + 0.5) / frame_size - 1.0, 0.0, 1.0);
  star_colour = colour;
}
)",
    R"(
flat in uint star_colour;
// A star is an overlay, which never glows and hides any light under it. With time-of-day skies it shows over the sky
// behind it only where it is brighter, and fades out towards the horizon and in a low sun's light.
void main() {
  vec4 colour = palette[star_colour & 15u];
  if(skies) {
    vec3 behind = background().rgb;
    float clear = clamp(dot(ray_through(floor(gl_FragCoord.xy)), horizon) / 0.17, 0.0, 1.0) * (1.0 - 0.75 * sun_low);
    colour = vec4(max(behind, mix(behind, colour.rgb, clear)), 1.0);
  }
  present(colour, 0.0, 1.0);
  surface(0.0, star_colour);
}
)",
    {"pixel", "colour"},
    true,
  },
  {
    // A fringe pixel, as colour_target::cover blends it: depth tested as the CPU renderer tests it, against the depth
    // output, and leaving depth as it was. Fringes are drawn at the end of their pass, so a pixel that a later shape drew
    // over, whose order is greater than the fringe's own, is left out, as the shape would have covered it.
    R"(
in vec2 pixel;
in float depth;
in float nearest;
in float weight;
in uint colour;
in uint shading;
flat out float fringe_depth;
flat out float fringe_nearest;
flat out float fringe_weight;
flat out uint fringe_colour;
flat out uint fringe_shading;
void main() {
  gl_Position = vec4(2.0 * (pixel + 0.5) / frame_size - 1.0, 0.0, 1.0);
  fringe_depth = depth;
  fringe_nearest = nearest;
  fringe_weight = weight;
  fringe_colour = colour;
  fringe_shading = shading;
}
)",
    R"(
uniform sampler2D surface_depths;
uniform sampler2D draw_orders;
flat in float fringe_depth;
flat in float fringe_nearest;
flat in float fringe_weight;
flat in uint fringe_colour;
flat in uint fringe_shading;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  if(texelFetch(draw_orders, at, 0).r > float(draw_order + (fringe_colour >> 16u)) || fringe_nearest < texelFetch(surface_depths, at, 0).r) discard;
  present(coloured(fringe_colour, fringe_depth, fringe_shading), glow(fringe_colour, fringe_depth, fringe_shading), fringe_weight);
}
)",
    {"pixel", "depth", "nearest", "weight", "colour", "shading"},
  },
  {
    // A cloud's puff: an ellipsoid upright in the world, traced along each pixel's ray, so that it is seen alike from
    // below, beside, above and within. Its thickness along the ray, cut short by anything nearer, sets how much it veils.
    R"(
in vec4 rect;
in vec2 corner;
in vec3 offset;
in vec4 shape;
in vec2 layer;
flat out vec3 puff_offset;
flat out vec4 puff_shape;
flat out vec2 puff_layer;
void main() {
  gl_Position = vec4(2.0 * mix(rect.xy, rect.zw, corner) / frame_size - 1.0, 0.0, 1.0);
  puff_offset = offset;
  puff_shape = shape;
  puff_layer = layer;
}
)",
    R"(
uniform float rear;
uniform mat3 axes;
uniform vec3 light;
uniform vec3 ambient;
uniform vec3 diffuse;
uniform float brightest;
uniform vec3 cloud_colour;
uniform float opacity;
uniform float clear_distance;
uniform vec2 fade;
uniform sampler2D surface_depths;
flat in vec3 puff_offset;
flat in vec4 puff_shape;
flat in vec2 puff_layer;
uint scramble(uint h) {
  h ^= h >> 16u;
  h *= 0x7feb352du;
  h ^= h >> 15u;
  h = times_odd(h, 0x42365345u);
  h ^= h >> 16u;
  return h;
}
float lattice(vec3 p) {
  uvec3 q = uvec3(ivec3(p) + 4096);
  return float(scramble(place_hash(q)) & 0xffffu) / 65535.0;
}
float value_noise(vec3 p) {
  vec3 i = floor(p);
  vec3 f = p - i;
  f = f * f * (3.0 - 2.0 * f);
  float lower = mix(mix(lattice(i), lattice(i + vec3(1.0, 0.0, 0.0)), f.x), mix(lattice(i + vec3(0.0, 1.0, 0.0)), lattice(i + vec3(1.0, 1.0, 0.0)), f.x), f.y);
  float upper = mix(mix(lattice(i + vec3(0.0, 0.0, 1.0)), lattice(i + vec3(1.0, 0.0, 1.0)), f.x), mix(lattice(i + vec3(0.0, 1.0, 1.0)), lattice(i + vec3(1.0, 1.0, 1.0)), f.x), f.y);
  return mix(lower, upper, f.z);
}
void main() {
  float radius = puff_shape.x;
  float squash = puff_shape.y;
  // The pixel's ray, a unit of depth a step, and the puff, along the world's axes, with heights unsquashed.
  vec3 ray = axes * vec3(rear, (lens.x - gl_FragCoord.x) / lens.z, (lens.y - gl_FragCoord.y) / lens.w);
  vec3 scale = vec3(1.0, 1.0, 1.0 / squash);
  vec3 along = ray * scale;
  vec3 centre = puff_offset * scale;
  float a = dot(along, along);
  float b = dot(along, centre);
  float c = dot(centre, centre) - radius * radius;
  float crossing = b * b - a * c;
  if(crossing <= 0.0) discard;
  float root = sqrt(crossing);
  float enter = (b - root) / a;
  float leave = (b + root) / a;
  // Anything drawn nearer cuts the puff short; the sky, the sun and the stars lie at no depth, behind it.
  float scene = texelFetch(surface_depths, ivec2(gl_FragCoord.xy), 0).r;
  float limit = scene > 0.0 ? 1.0 / scene : 3.0e38;
  float first = max(enter, 0.0);
  float last = min(leave, limit);
  if(last <= first) discard;
  float unit = length(ray);
  vec3 entry = ray * first;
  vec3 local = (entry - puff_offset) * scale / radius;
  float billows = 0.62 * value_noise(local * 1.7 + puff_shape.w) + 0.38 * value_noise(local * 3.9 + puff_shape.w * 1.7);
  float thickness = (last - first) * unit / radius;
  // Billows thin the rims more than the cores, so the edges break up softly.
  float density = puff_shape.z * smoothstep(0.2, 0.8, billows + 0.3 * thickness);
  float alpha = (1.0 - exp(-pow(thickness, 1.7) * 1.6 * density)) * opacity;
  // Distant clouds fade out before the field's edge; a building, vehicle or aircraft nearer than clear_distance shows
  // through unless the eye is inside the puff.
  float reach = first * unit;
  alpha *= 1.0 - smoothstep(fade.x, fade.y, reach);
  if(enter > 0.0 && scene > 0.0) alpha *= smoothstep(clear_distance * 0.8, clear_distance, limit * unit);
  if(alpha < 1.0 / 512.0) discard;
  // Lit where it faces the light, its billows lifting the surface, and darker towards its cloud's flat base.
  vec3 normal = normalize(normalize(enter > 0.0 ? local * scale : -ray) + vec3(0.0, 0.0, (billows - 0.5) * 0.6));
  float facing = (dot(normal, light) + 1.0) * 0.5;
  float height = clamp((entry.z - puff_layer.x) / max(puff_layer.y - puff_layer.x, 1.0), 0.0, 1.0);
  vec3 levels = min(cloud_colour * min(ambient * mix(0.78, 1.0, height) + diffuse * facing, vec3(brightest)), vec3(255.0));
  // In full colour hazed along the pixel's ray, as a face is; then, in either colours, shown through the palette's
  // effects, a fade or colour cycling.
  uvec3 value = uvec3(levels + 0.5);
  if(full_colour && haze && enter > 0.0) {
    uint weight = haze_weight(1.0 / enter);
    value = (value * (256u - weight) + uvec3(haze_colour) * weight + 128u) >> 8u;
  }
  ivec3 at = ivec3(value);
  vec3 colour = vec3(texelFetch(effects, ivec2(at.r, 0), 0).r, texelFetch(effects, ivec2(at.g, 0), 0).g, texelFetch(effects, ivec2(at.b, 0), 0).b);
  // It veils the glow of what is behind it as it veils its colour.
  result = vec4(colour, alpha);
  glow_result = vec4(0.0, 0.0, 0.0, alpha);
}
)",
    {"rect", "corner", "offset", "shape", "layer"},
  },
  {
    // A propeller's disc or a stretch of wingtip vapour, translucent over the finished view and its clouds, behind
    // anything nearer, hazed as a face is and shown through the palette's effects.
    R"(
in vec3 position;
in vec2 local;
in float alpha;
in vec3 colour;
in vec3 rim;
in float kind;
out vec2 detail_local;
out float detail_alpha;
flat out vec3 detail_colour;
flat out vec3 detail_rim;
flat out float detail_kind;
void main() {
  vec3 p = orient(position);
  gl_Position = vec4((2.0 * (lens.x * p.x - p.y * lens.z) / frame_size.x - p.x), (2.0 * (lens.y * p.x - p.z * lens.w) / frame_size.y - p.x), 2.0 - p.x, p.x);
  detail_local = local;
  detail_alpha = alpha;
  detail_colour = colour;
  detail_rim = rim;
  detail_kind = kind;
}
)",
    R"(
uniform sampler2D surface_depths;
in vec2 detail_local;
in float detail_alpha;
flat in vec3 detail_colour;
flat in vec3 detail_rim;
flat in float detail_kind;
void main() {
  // Anything drawn nearer hides it; the sky, the sun and the stars lie at no depth, behind it.
  float reciprocal = gl_FragCoord.w;
  if(reciprocal < texelFetch(surface_depths, ivec2(gl_FragCoord.xy), 0).r) discard;
  float alpha = detail_alpha;
  vec3 levels = detail_colour;
  if(detail_kind < 0.5) {
    // The blades' blur, thinner towards the hub, soft at its rim, and ringed by the blades' painted tips.
    float r = length(detail_local);
    if(r >= 1.0) discard;
    alpha *= mix(0.55, 1.0, smoothstep(0.15, 0.8, r)) * (1.0 - smoothstep(0.95, 1.0, r));
    float ring = smoothstep(0.84, 0.88, r) * (1.0 - smoothstep(0.93, 0.96, r));
    levels = mix(levels, detail_rim, ring);
    alpha = mix(alpha, min(1.0, alpha * 1.6), ring);
  } else {
    // Vapour, densest along the trail's middle and fading out to its sides.
    float side = 1.0 - detail_local.x * detail_local.x;
    alpha *= side * side;
  }
  if(alpha < 1.0 / 512.0) discard;
  uvec3 value = uvec3(clamp(levels, 0.0, 255.0) + 0.5);
  if(full_colour && haze) {
    uint weight = haze_weight(reciprocal);
    value = (value * (256u - weight) + uvec3(haze_colour) * weight + 128u) >> 8u;
  }
  ivec3 at = ivec3(value);
  vec3 shown = vec3(texelFetch(effects, ivec2(at.r, 0), 0).r, texelFetch(effects, ivec2(at.g, 0), 0).g, texelFetch(effects, ivec2(at.b, 0), 0).b);
  // It veils the glow of what is behind it as it veils its colour.
  result = vec4(shown, alpha);
  glow_result = vec4(0.0, 0.0, 0.0, alpha);
}
)",
    {"position", "local", "alpha", "colour", "rim", "kind"},
  },
  {
    // A puff of dust or smoke, traced along each pixel's ray as a cloud's puff is and cut short by anything nearer and by
    // the ground, which draws no depth, into the smoke layer: its colour premultiplied by how much it veils.
    R"(
in vec4 rect;
in vec2 corner;
in vec3 offset;
in vec4 shape;
in vec3 colour;
flat out vec3 puff_offset;
flat out vec4 puff_shape;
flat out vec3 puff_colour;
void main() {
  gl_Position = vec4(2.0 * mix(rect.xy, rect.zw, corner) / frame_size - 1.0, 0.0, 1.0);
  puff_offset = offset;
  puff_shape = shape;
  puff_colour = colour;
}
)",
    R"(
uniform float rear;
uniform mat3 axes;
uniform vec3 light;
uniform vec3 ambient;
uniform vec3 diffuse;
uniform float brightest;
uniform vec2 fade;
uniform float ground;
uniform sampler2D surface_depths;
flat in vec3 puff_offset;
flat in vec4 puff_shape;
flat in vec3 puff_colour;
uint scramble(uint h) {
  h ^= h >> 16u;
  h *= 0x7feb352du;
  h ^= h >> 15u;
  h = times_odd(h, 0x42365345u);
  h ^= h >> 16u;
  return h;
}
float lattice(vec3 p) {
  uvec3 q = uvec3(ivec3(p) + 4096);
  return float(scramble(place_hash(q)) & 0xffffu) / 65535.0;
}
float value_noise(vec3 p) {
  vec3 i = floor(p);
  vec3 f = p - i;
  f = f * f * (3.0 - 2.0 * f);
  float lower = mix(mix(lattice(i), lattice(i + vec3(1.0, 0.0, 0.0)), f.x), mix(lattice(i + vec3(0.0, 1.0, 0.0)), lattice(i + vec3(1.0, 1.0, 0.0)), f.x), f.y);
  float upper = mix(mix(lattice(i + vec3(0.0, 0.0, 1.0)), lattice(i + vec3(1.0, 0.0, 1.0)), f.x), mix(lattice(i + vec3(0.0, 1.0, 1.0)), lattice(i + vec3(1.0, 1.0, 1.0)), f.x), f.y);
  return mix(lower, upper, f.z);
}
void main() {
  float radius = puff_shape.x;
  float squash = puff_shape.y;
  vec3 ray = axes * vec3(rear, (lens.x - gl_FragCoord.x) / lens.z, (lens.y - gl_FragCoord.y) / lens.w);
  vec3 scale = vec3(1.0, 1.0, 1.0 / squash);
  vec3 along = ray * scale;
  vec3 centre = puff_offset * scale;
  float a = dot(along, along);
  float b = dot(along, centre);
  float c = dot(centre, centre) - radius * radius;
  float crossing = b * b - a * c;
  if(crossing <= 0.0) discard;
  float root = sqrt(crossing);
  float enter = (b - root) / a;
  float leave = (b + root) / a;
  float scene = texelFetch(surface_depths, ivec2(gl_FragCoord.xy), 0).r;
  float limit = scene > 0.0 ? 1.0 / scene : 3.0e38;
  if(ray.z < 0.0) limit = min(limit, ground / ray.z);
  float first = max(enter, 0.0);
  float last = min(leave, limit);
  if(last <= first) discard;
  float unit = length(ray);
  vec3 entry = ray * first;
  vec3 local = (entry - puff_offset) * scale / radius;
  float billows = 0.6 * value_noise(local * 1.9 + puff_shape.w) + 0.4 * value_noise(local * 4.3 + puff_shape.w * 1.3);
  // How deep the ray runs through it, 1 through its middle, thinning softly to its rim, where billows break it up so
  // that a puff is soft and ragged rather than a ball.
  float depth = 0.5 * (last - first) * unit / radius;
  float edge = smoothstep(0.0, 0.75, depth + (billows - 0.5) * 0.7);
  float alpha = (1.0 - exp(-2.2 * puff_shape.z * mix(0.45, 1.0, billows) * depth * depth)) * edge;
  alpha *= 1.0 - smoothstep(fade.x, fade.y, first * unit);
  if(alpha < 1.0 / 512.0) discard;
  vec3 normal = normalize(normalize(enter > 0.0 ? local * scale : -ray) + vec3(0.0, 0.0, (billows - 0.5) * 0.6));
  float facing = (dot(normal, light) + 1.0) * 0.5;
  vec3 levels = min(puff_colour * min(ambient + diffuse * facing, vec3(brightest)), vec3(255.0));
  // In full colour hazed along the pixel's ray, as a face is; then, in either colours, shown through the palette's
  // effects, a fade or colour cycling.
  uvec3 value = uvec3(levels + 0.5);
  if(full_colour && haze) {
    uint weight = haze_weight(1.0 / max(first, 1.0));
    value = (value * (256u - weight) + uvec3(haze_colour) * weight + 128u) >> 8u;
  }
  ivec3 at = ivec3(value);
  vec3 shown = vec3(texelFetch(effects, ivec2(at.r, 0), 0).r, texelFetch(effects, ivec2(at.g, 0), 0).g, texelFetch(effects, ivec2(at.b, 0), 0).b);
  result = vec4(shown * alpha, alpha);
}
)",
    {"rect", "corner", "offset", "shape", "colour"},
  },
  {
    // The smoke layer over the finished view: it blends its colour and veils the glow, but over a building, vehicle or
    // aircraft within four fifths of clear_distance it veils no more than see_through of it, easing to full by
    // clear_distance.
    fullscreen,
    R"(
uniform sampler2D smoke_layer;
uniform sampler2D surface_depths;
uniform float clear_distance;
uniform float see_through;
void main() {
  vec4 smoke = texelFetch(smoke_layer, ivec2(gl_FragCoord.xy), 0);
  if(smoke.a < 1.0 / 512.0) discard;
  float alpha = min(smoke.a, 1.0);
  float scene = texelFetch(surface_depths, ivec2(gl_FragCoord.xy), 0).r;
  // The distance along the pixel's ray to what it shows, as the clouds measure it: its depth ahead times the ray's length.
  float unit = length(vec3(1.0, (lens.x - gl_FragCoord.x) / lens.z, (lens.y - gl_FragCoord.y) / lens.w));
  if(scene > 0.0) alpha = min(alpha, mix(see_through, 1.0, smoothstep(clear_distance * 0.8, clear_distance, unit / scene)));
  result = vec4(smoke.rgb / smoke.a, alpha);
  glow_result = vec4(0.0, 0.0, 0.0, alpha);
}
)",
    {},
  },
  {
    // The blended view back in sRGB levels: each linear level, rounded down as colour_target's blend rounds it, as the
    // sRGB level nearest it.
    fullscreen,
    R"(
uniform sampler2D work_colour;
uniform usampler2D srgb_levels;
float srgb(float linear) {
  int level = int(clamp(linear * BLENDED_WHOLE + BLENDED_HALF, 0.0, 65535.0));
  return float(texelFetch(srgb_levels, ivec2(level & 255, level >> 8), 0).r);
}
void main() {
  vec3 linear = texelFetch(work_colour, ivec2(gl_FragCoord.xy), 0).rgb;
  result = vec4(srgb(linear.r), srgb(linear.g), srgb(linear.b), 255.0) / 255.0;
}
)",
    {},
  },
}};

GLuint compile(gl_api const &api, std::string_view const start, GLenum const kind, std::string_view const prelude, std::string_view const body, std::string_view const shared = "") {
  GLuint const shader{api.CreateShader(kind)};
  std::array<GLchar const *, 4> const parts{start.data(), prelude.data(), shared.data(), body.data()};
  std::array<GLint, 4> const lengths{static_cast<GLint>(start.size()), static_cast<GLint>(prelude.size()), static_cast<GLint>(shared.size()), static_cast<GLint>(body.size())};
  api.ShaderSource(shader, 4, parts.data(), lengths.data());
  api.CompileShader(shader);
  GLint status{0};
  api.GetShaderiv(shader, gl::compile_status, &status);
  if(status == 0) {
    GLint length{0};
    api.GetShaderiv(shader, gl::info_log_length, &length);
    std::string log(static_cast<size_t>(std::max(length, 1)), '\0');
    api.GetShaderInfoLog(shader, length, nullptr, log.data());
    api.DeleteShader(shader);
    throw std::runtime_error{"a GPU renderer shader did not compile: " + log};
  }
  return shader;
}

template<typename vertex_type> void attribute(gl_api const &api, GLuint const index, GLint const size, std::size_t const offset, bool const integer = false) {
  api.EnableVertexAttribArray(index);
  auto const *const pointer{reinterpret_cast<void const *>(offset)};
  if(integer) {
    api.VertexAttribIPointer(index, size, gl::unsigned_int_type, sizeof(vertex_type), pointer);
  } else {
    api.VertexAttribPointer(index, size, gl::float_type, 0, sizeof(vertex_type), pointer);
  }
}

// Makes a context current for its lifetime.
struct current {
  gl_context &context;
  explicit current(gl_context &context) : context{context} {context.make_current();}
  ~current() {context.release();}
  current(current const &) = delete;
  current &operator=(current const &) = delete;
};

// An output's place among the targets, which is the same whatever else is chosen.
unsigned int place_of(output_kind const kind) {
  return output_places(1u << kind).value()[kind];
}
GLenum attachment_of(output_kind const kind) {
  return gl::colour_attachment0 + place_of(kind);
}

} // anonymous namespace

world_renderer::world_renderer(gl_context &context) :
  context{context} {
  current const made_current{context};
  api = load_gl(context.loader());
  description = describe_context(api);
  dialect = dialect_of(api);
  // Linear light is blended in levels, exactly as colour_target blends it, or, where 32-bit numbers can't be blended, in
  // shares of the brightest, which 16-bit ones keep to within a small part of an sRGB level.
  auto const start{shader_start(dialect) + (dialect.blends_floats ? "#define BLENDED_WHOLE 1.0\n#define BLENDED_HALF 0.0\n" : "#define BLENDED_WHOLE 65535.0\n#define BLENDED_HALF 0.5\n") + std::string{mixing_source}};
  try {
    for(unsigned int kind{0}; kind != shader_count; ++kind) {
      auto const &source{sources[kind]};
      GLuint const vertex{compile(api, start, gl::vertex_shader, common_source, source.vertex)};
      GLuint const fragment{compile(api, start, gl::fragment_shader, fragment_common, source.fragment, source.sky ? sky_source : std::string_view{""})};
      GLuint const id{api.CreateProgram()};
      programs[kind].id = id;
      api.AttachShader(id, vertex);
      api.AttachShader(id, fragment);
      for(unsigned int index{0}; index != source.attributes.size() && source.attributes[index]; ++index) api.BindAttribLocation(id, index, source.attributes[index]);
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
        throw std::runtime_error{"a GPU renderer shader did not link: " + log};
      }
      auto &uniforms{programs[kind]};
      uniforms.frame_size = api.GetUniformLocation(id, "frame_size");
      uniforms.lens = api.GetUniformLocation(id, "lens");
      uniforms.rear = api.GetUniformLocation(id, "rear");
      uniforms.pixel_scale = api.GetUniformLocation(id, "pixel_scale");
      uniforms.palette = api.GetUniformLocation(id, "palette");
      uniforms.frame = api.GetUniformLocation(id, "frame");
      uniforms.horizon = api.GetUniformLocation(id, "horizon");
      uniforms.full_colour = api.GetUniformLocation(id, "full_colour");
      uniforms.base = api.GetUniformLocation(id, "base");
      uniforms.haze = api.GetUniformLocation(id, "haze");
      uniforms.haze_colour = api.GetUniformLocation(id, "haze_colour");
      uniforms.haze_scale = api.GetUniformLocation(id, "haze_scale");
      uniforms.extent = api.GetUniformLocation(id, "extent");
      uniforms.linear_light = api.GetUniformLocation(id, "linear_light");
      uniforms.order = api.GetUniformLocation(id, "draw_order");
      uniforms.axes = api.GetUniformLocation(id, "axes");
      uniforms.light = api.GetUniformLocation(id, "light");
      uniforms.ambient = api.GetUniformLocation(id, "ambient");
      uniforms.diffuse = api.GetUniformLocation(id, "diffuse");
      uniforms.brightest = api.GetUniformLocation(id, "brightest");
      uniforms.cloud_colour = api.GetUniformLocation(id, "cloud_colour");
      uniforms.opacity = api.GetUniformLocation(id, "opacity");
      uniforms.clear_distance = api.GetUniformLocation(id, "clear_distance");
      uniforms.fade = api.GetUniformLocation(id, "fade");
      uniforms.skies = api.GetUniformLocation(id, "skies");
      uniforms.sun = api.GetUniformLocation(id, "sun");
      uniforms.sun_low = api.GetUniformLocation(id, "sun_low");
      uniforms.sun_glow = api.GetUniformLocation(id, "sun_glow");
      uniforms.sun_band = api.GetUniformLocation(id, "sun_band");
      uniforms.eye_height = api.GetUniformLocation(id, "eye_height");
      uniforms.ground = api.GetUniformLocation(id, "ground");
      uniforms.see_through = api.GetUniformLocation(id, "see_through");
      uniforms.ground_texture = api.GetUniformLocation(id, "ground_texture");
      uniforms.ground_block = api.GetUniformLocation(id, "ground_block");
      uniforms.ground_eye = api.GetUniformLocation(id, "ground_eye");
      uniforms.ground_amounts = api.GetUniformLocation(id, "ground_amounts");
      uniforms.ground_warm = api.GetUniformLocation(id, "ground_warm");
      uniforms.ground_cool = api.GetUniformLocation(id, "ground_cool");
      uniforms.ground_ripples = api.GetUniformLocation(id, "ground_ripples");
      uniforms.ground_relief = api.GetUniformLocation(id, "ground_relief");
      uniforms.ground_light = api.GetUniformLocation(id, "ground_light");
      uniforms.ground_ambient = api.GetUniformLocation(id, "ground_ambient");
      uniforms.ground_diffuse = api.GetUniformLocation(id, "ground_diffuse");
      uniforms.ground_brightest = api.GetUniformLocation(id, "ground_brightest");
      uniforms.ground_fade = api.GetUniformLocation(id, "ground_fade");
      uniforms.ground_colour = api.GetUniformLocation(id, "ground_colour");
      // Each table has its own texture unit, kept bound while drawing.
      api.UseProgram(id);
      api.Uniform1i(api.GetUniformLocation(id, "effects"), static_cast<GLint>(effects_table));
      api.Uniform1i(api.GetUniformLocation(id, "haze_weights"), static_cast<GLint>(haze_table));
      api.Uniform1i(api.GetUniformLocation(id, "sky"), static_cast<GLint>(sky_table));
      api.Uniform1i(api.GetUniformLocation(id, "splits"), static_cast<GLint>(split_table));
      api.Uniform1i(api.GetUniformLocation(id, "linear_levels"), static_cast<GLint>(linear_table));
      api.Uniform1i(api.GetUniformLocation(id, "srgb_levels"), static_cast<GLint>(srgb_table));
      api.Uniform1i(api.GetUniformLocation(id, "work_colour"), static_cast<GLint>(work_unit));
      api.Uniform1i(api.GetUniformLocation(id, "surface_depths"), static_cast<GLint>(depth_unit));
      api.Uniform1i(api.GetUniformLocation(id, "draw_orders"), static_cast<GLint>(order_unit));
      api.Uniform1i(api.GetUniformLocation(id, "smoke_layer"), static_cast<GLint>(smoke_unit));
    }
    api.UseProgram(0);
    api.GenVertexArrays(static_cast<GLsizei>(arrays.size()), arrays.data());
    api.GenBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
    auto layout{[&](shader_kind const kind, auto &&describe){
      api.BindVertexArray(arrays[kind]);
      api.BindBuffer(gl::array_buffer, buffers[kind]);
      describe();
    }};
    layout(polygon_shader, [&]{
      attribute<solid_vertex>(api, 0, 3, offsetof(solid_vertex, position));
      attribute<solid_vertex>(api, 1, 3, offsetof(solid_vertex, plane));
      attribute<solid_vertex>(api, 2, 1, offsetof(solid_vertex, anchor));
      attribute<solid_vertex>(api, 3, 1, offsetof(solid_vertex, bias));
      attribute<solid_vertex>(api, 4, 1, offsetof(solid_vertex, colour), true);
      attribute<solid_vertex>(api, 5, 1, offsetof(solid_vertex, shading), true);
    });
    layout(line_shader, [&]{
      attribute<line_vertex>(api, 0, 3, offsetof(line_vertex, position));
      attribute<line_vertex>(api, 1, 3, offsetof(line_vertex, other));
      attribute<line_vertex>(api, 2, 2, offsetof(line_vertex, corner));
      attribute<line_vertex>(api, 3, 1, offsetof(line_vertex, anchor));
      attribute<line_vertex>(api, 4, 1, offsetof(line_vertex, bias));
      attribute<line_vertex>(api, 5, 1, offsetof(line_vertex, colour), true);
      attribute<line_vertex>(api, 6, 1, offsetof(line_vertex, shading), true);
    });
    layout(point_shader, [&]{
      attribute<point_vertex>(api, 0, 3, offsetof(point_vertex, position));
      attribute<point_vertex>(api, 1, 2, offsetof(point_vertex, corner));
      attribute<point_vertex>(api, 2, 1, offsetof(point_vertex, footprint));
      attribute<point_vertex>(api, 3, 1, offsetof(point_vertex, bias));
      attribute<point_vertex>(api, 4, 1, offsetof(point_vertex, colour), true);
      attribute<point_vertex>(api, 5, 1, offsetof(point_vertex, shading), true);
    });
    layout(disc_shader, [&]{
      attribute<disc_vertex>(api, 0, 3, offsetof(disc_vertex, position));
      attribute<disc_vertex>(api, 1, 2, offsetof(disc_vertex, corner));
      attribute<disc_vertex>(api, 2, 1, offsetof(disc_vertex, diameter));
      attribute<disc_vertex>(api, 3, 1, offsetof(disc_vertex, anchor));
      attribute<disc_vertex>(api, 4, 1, offsetof(disc_vertex, bias));
      attribute<disc_vertex>(api, 5, 1, offsetof(disc_vertex, colour), true);
      attribute<disc_vertex>(api, 6, 1, offsetof(disc_vertex, shading), true);
      attribute<disc_vertex>(api, 7, 4, offsetof(disc_vertex, light));
      attribute<disc_vertex>(api, 8, 3, offsetof(disc_vertex, ambient));
      attribute<disc_vertex>(api, 9, 3, offsetof(disc_vertex, diffuse));
    });
    layout(star_shader, [&]{
      attribute<star_vertex>(api, 0, 2, offsetof(star_vertex, pixel));
      attribute<star_vertex>(api, 1, 1, offsetof(star_vertex, colour), true);
    });
    layout(fringe_shader, [&]{
      attribute<fringe_vertex>(api, 0, 2, offsetof(fringe_vertex, pixel));
      attribute<fringe_vertex>(api, 1, 1, offsetof(fringe_vertex, depth));
      attribute<fringe_vertex>(api, 2, 1, offsetof(fringe_vertex, nearest));
      attribute<fringe_vertex>(api, 3, 1, offsetof(fringe_vertex, weight));
      attribute<fringe_vertex>(api, 4, 1, offsetof(fringe_vertex, colour), true);
      attribute<fringe_vertex>(api, 5, 1, offsetof(fringe_vertex, shading), true);
    });
    layout(cloud_shader, [&]{
      attribute<cloud_vertex>(api, 0, 4, offsetof(cloud_vertex, rect));
      attribute<cloud_vertex>(api, 1, 2, offsetof(cloud_vertex, corner));
      attribute<cloud_vertex>(api, 2, 3, offsetof(cloud_vertex, offset));
      attribute<cloud_vertex>(api, 3, 4, offsetof(cloud_vertex, shape));
      attribute<cloud_vertex>(api, 4, 2, offsetof(cloud_vertex, layer));
    });
    layout(vapour_shader, [&]{
      attribute<vapour_vertex>(api, 0, 3, offsetof(vapour_vertex, position));
      attribute<vapour_vertex>(api, 1, 2, offsetof(vapour_vertex, local));
      attribute<vapour_vertex>(api, 2, 1, offsetof(vapour_vertex, alpha));
      attribute<vapour_vertex>(api, 3, 3, offsetof(vapour_vertex, colour));
      attribute<vapour_vertex>(api, 4, 3, offsetof(vapour_vertex, rim));
      attribute<vapour_vertex>(api, 5, 1, offsetof(vapour_vertex, kind));
    });
    layout(smoke_shader, [&]{
      attribute<smoke_vertex>(api, 0, 4, offsetof(smoke_vertex, rect));
      attribute<smoke_vertex>(api, 1, 2, offsetof(smoke_vertex, corner));
      attribute<smoke_vertex>(api, 2, 3, offsetof(smoke_vertex, offset));
      attribute<smoke_vertex>(api, 3, 4, offsetof(smoke_vertex, shape));
      attribute<smoke_vertex>(api, 4, 3, offsetof(smoke_vertex, colour));
    });
    api.BindVertexArray(0);
    api.BindBuffer(gl::array_buffer, 0);
    api.GenFramebuffers(1, &framebuffer);
    api.GenTextures(1, &colour);
    api.GenRenderbuffers(1, &depth);
    // Tables are read by texel, one level each. Haze's weights and the levels never change; the others are filled each frame.
    api.GenTextures(static_cast<GLsizei>(tables.size()), tables.data());
    api.PixelStorei(gl::unpack_alignment, 1);
    for(unsigned int table{0}; table != table_count; ++table) {
      api.ActiveTexture(gl::texture0 + table);
      api.BindTexture(gl::texture_2d, tables[table]);
      api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<GLint>(gl::nearest));
      api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<GLint>(gl::nearest));
      api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
    }
    auto const weights{graphics::colour_target::haze_weight_table()};
    api.ActiveTexture(gl::texture0 + haze_table);
    api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::r16ui), static_cast<GLsizei>(weights.size()), 1, 0, gl::red_integer, gl::unsigned_short_type, weights.data());
    auto const linear{graphics::colour_target::linear_level_table()};
    api.ActiveTexture(gl::texture0 + linear_table);
    api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::r16ui), static_cast<GLsizei>(linear.size()), 1, 0, gl::red_integer, gl::unsigned_short_type, linear.data());
    // The 65536 sRGB levels, 256 to a row.
    auto const srgb{graphics::colour_target::srgb_level_table()};
    api.ActiveTexture(gl::texture0 + srgb_table);
    api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::r8ui), 256, 256, 0, gl::red_integer, gl::unsigned_byte_type, srgb.data());
    // The others are filled only for the frames that read them. Till then a texel each: every sampler a program has
    // must find something it can read on its unit, read or not, or macOS logs the texture as unloadable.
    std::array<uint8_t, 4> const nothing{};
    for(unsigned int const table : {effects_table, sky_table, split_table}) {
      api.ActiveTexture(gl::texture0 + table);
      if(table == split_table) {
        api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::r32i), 1, 1, 0, gl::red_integer, gl::int_type, nothing.data());
      } else {
        api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::rgba8), 1, 1, 0, gl::rgba, gl::unsigned_byte_type, nothing.data());
      }
    }
    api.ActiveTexture(gl::texture0);
    check_gl(api, "preparing the GPU renderer");
    // Where frames can't be finished on the card, they are read back for the processor to finish, as before.
    if(frame_finisher::possible(dialect)) {
      try {
        finisher = std::make_unique<frame_finisher>(api, dialect);
      } catch(std::exception const &error) {
        finishing_problem = error.what();
        static_cast<void>(api.GetError());
      }
    } else {
      finishing_problem = std::format("finishing frames on the GPU needs OpenGL {} here, but {} is older", dialect.es ? "ES 3.2" : "4.0", description);
    }
  } catch(...) {
    release();
    throw;
  }
}

world_renderer::~world_renderer() {
  /// Should the context be lost, destroying it frees what was made in it
  try {
    context.make_current();
  } catch(...) {
    if(finisher) finisher->abandon();
    return;
  }
  release();
  context.release();
}

void world_renderer::release() noexcept {
  /// Delete what was made; zero names are ignored
  for(auto &program : programs) {
    if(program.id != 0) api.DeleteProgram(program.id);
    program.id = 0;
  }
  if(api.DeleteVertexArrays) api.DeleteVertexArrays(static_cast<GLsizei>(arrays.size()), arrays.data());
  if(api.DeleteBuffers) api.DeleteBuffers(static_cast<GLsizei>(buffers.size()), buffers.data());
  if(api.DeleteTextures) api.DeleteTextures(static_cast<GLsizei>(tables.size()), tables.data());
  tables = {};
  if(api.DeleteFramebuffers) {
    api.DeleteFramebuffers(1, &framebuffer);
    api.DeleteFramebuffers(1, &work_framebuffer);
    api.DeleteFramebuffers(1, &fringe_framebuffer);
    api.DeleteFramebuffers(1, &cloud_framebuffer);
    api.DeleteFramebuffers(1, &smoke_framebuffer);
    api.DeleteFramebuffers(1, &reading_framebuffer);
  }
  finisher.reset();
  kept = {};
  if(api.DeleteRenderbuffers) api.DeleteRenderbuffers(1, &depth);
  if(api.DeleteTextures) {
    api.DeleteTextures(1, &colour);
    api.DeleteTextures(1, &work_colour);
    api.DeleteTextures(1, &smoke_layer);
    api.DeleteTextures(static_cast<GLsizei>(outputs.size()), outputs.data());
  }
  arrays = {};
  buffers = {};
  framebuffer = colour = depth = 0;
  outputs = {};
  work_framebuffer = fringe_framebuffer = work_colour = 0;
  work_size = {0, 0};
  cloud_framebuffer = reading_framebuffer = 0;
  smoke_framebuffer = smoke_layer = 0;
  smoke_size = {0, 0};
  for(auto &slot : readbacks) forget(slot);
  unread = 0;
}

void world_renderer::resize(render::video_size const size) {
  if(size.width == target.width && size.height == target.height) return;
  GLint limit{0};
  api.GetIntegerv(gl::max_renderbuffer_size, &limit);
  if(static_cast<GLint>(std::max(size.width, size.height)) > limit) {
    throw std::runtime_error{std::format("the GPU renderer cannot draw {}x{}: {} allows at most {} pixels across", size.width, size.height, description, limit)};
  }
  auto const width{static_cast<GLsizei>(size.width)};
  auto const height{static_cast<GLsizei>(size.height)};
  // The colour is a texture, which keeps its name when resized, so that finishing a frame on the GPU can read it.
  api.ActiveTexture(gl::texture0);
  api.BindTexture(gl::texture_2d, colour);
  api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::rgba8), width, height, 0, gl::rgba, gl::unsigned_byte_type, nullptr);
  api.BindTexture(gl::texture_2d, 0);
  api.BindRenderbuffer(gl::renderbuffer, depth);
  api.RenderbufferStorage(gl::renderbuffer, gl::depth_component32f, width, height);
  api.BindRenderbuffer(gl::renderbuffer, 0);
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, colour, 0);
  api.FramebufferRenderbuffer(gl::framebuffer, gl::depth_attachment, gl::renderbuffer, depth);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's offscreen target is incomplete on " + description};
  check_gl(api, "sizing the GPU renderer's target");
  target = size;
  geometry = {};
  // A target whose attachments differ in size draws only where they all reach, so the outputs made size with it.
  for(unsigned int kind{glow_output}; kind != output_count; ++kind) {
    if(outputs[kind] != 0) prepare_output(static_cast<output_kind>(kind));
  }
}

void world_renderer::prepare_output(output_kind const kind) {
  /// Made when first needed, and again at each size of the target, as its output `kind`; the depth and order outputs
  /// stay bound on their units, where only the fringe shader reads them
  auto &texture{outputs[kind]};
  if(texture == 0) api.GenTextures(1, &texture);
  bool const depths{kind == depth_output};
  bool const orders{kind == order_output};
  api.ActiveTexture(gl::texture0 + (orders ? order_unit : depth_unit));
  api.BindTexture(gl::texture_2d, texture);
  api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(depths || orders ? gl::r32f : gl::r8), static_cast<GLsizei>(target.width), static_cast<GLsizei>(target.height), 0, gl::red,
                 depths || orders ? gl::float_type : gl::unsigned_byte_type, nullptr);
  if(!orders) api.BindTexture(gl::texture_2d, outputs[depth_output]);
  api.ActiveTexture(gl::texture0);
  attach_output(kind);
  check_gl(api, "sizing the GPU renderer's extra outputs");
}

void world_renderer::attach_output(output_kind const kind) {
  /// Beside the colour of the target and the blending target, and glow beside the fringe and cloud targets' too; the
  /// order output beside the blending target's alone, and the palette index, in the same place, beside the target's
  for(GLuint const drawn : {framebuffer, work_framebuffer, fringe_framebuffer, cloud_framebuffer}) {
    if(drawn == 0 || ((drawn == fringe_framebuffer || drawn == cloud_framebuffer) && kind != glow_output)) continue;
    if((kind == order_output && drawn != work_framebuffer) || (kind == index_output && drawn == work_framebuffer)) continue;
    api.BindFramebuffer(gl::framebuffer, drawn);
    api.FramebufferTexture2D(gl::framebuffer, attachment_of(kind), gl::texture_2d, outputs[kind], 0);
    if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's extra outputs are incomplete on " + description};
  }
}

void world_renderer::prepare_work() {
  /// Made when first needed, and sized with the target; it shares the target's depth and the outputs beside its colour,
  /// and the fringe target its colour and glow
  if(work_size.width == target.width && work_size.height == target.height) return;
  if(work_framebuffer == 0) {
    api.GenFramebuffers(1, &work_framebuffer);
    api.GenFramebuffers(1, &fringe_framebuffer);
    api.GenTextures(1, &work_colour);
  }
  auto const width{static_cast<GLsizei>(target.width)};
  auto const height{static_cast<GLsizei>(target.height)};
  api.ActiveTexture(gl::texture0 + work_unit);
  api.BindTexture(gl::texture_2d, work_colour);
  api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(dialect.blends_floats ? gl::rgba32f : gl::rgba16f), width, height, 0, gl::rgba, gl::float_type, nullptr);
  api.BindTexture(gl::texture_2d, 0);
  api.ActiveTexture(gl::texture0);
  api.BindFramebuffer(gl::framebuffer, work_framebuffer);
  api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, work_colour, 0);
  api.FramebufferRenderbuffer(gl::framebuffer, gl::depth_attachment, gl::renderbuffer, depth);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's blending target is incomplete on " + description};
  api.BindFramebuffer(gl::framebuffer, fringe_framebuffer);
  api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, work_colour, 0);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's fringe target is incomplete on " + description};
  for(unsigned int kind{glow_output}; kind != output_count; ++kind) {
    if(outputs[kind] != 0) attach_output(static_cast<output_kind>(kind));
  }
  check_gl(api, "sizing the GPU renderer's blending target");
  work_size = target;
}

void world_renderer::prepare_smoke() {
  /// Made when first needed, and sized with the target: a colour in floating point, which puffs blend into premultiplied
  if(smoke_size.width == target.width && smoke_size.height == target.height) return;
  if(smoke_framebuffer == 0) {
    api.GenFramebuffers(1, &smoke_framebuffer);
    api.GenTextures(1, &smoke_layer);
  }
  api.ActiveTexture(gl::texture0 + smoke_unit);
  api.BindTexture(gl::texture_2d, smoke_layer);
  api.TexParameteri(gl::texture_2d, gl::texture_min_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_mag_filter, static_cast<GLint>(gl::nearest));
  api.TexParameteri(gl::texture_2d, gl::texture_max_level, 0);
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(dialect.blends_floats ? gl::rgba32f : gl::rgba16f), static_cast<GLsizei>(target.width), static_cast<GLsizei>(target.height), 0,
                 gl::rgba, gl::float_type, nullptr);
  api.BindTexture(gl::texture_2d, 0);
  api.ActiveTexture(gl::texture0);
  api.BindFramebuffer(gl::framebuffer, smoke_framebuffer);
  api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, smoke_layer, 0);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's smoke layer is incomplete on " + description};
  check_gl(api, "sizing the GPU renderer's smoke layer");
  smoke_size = target;
}

void world_renderer::prepare_clouds() {
  /// Made when first needed: the target's colour texture, which keeps its name when resized, and the glow output
  if(cloud_framebuffer != 0) return;
  api.GenFramebuffers(1, &cloud_framebuffer);
  api.BindFramebuffer(gl::framebuffer, cloud_framebuffer);
  api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, colour, 0);
  if(api.CheckFramebufferStatus(gl::framebuffer) != gl::framebuffer_complete) throw std::runtime_error{"the GPU renderer's cloud target is incomplete on " + description};
  if(outputs[glow_output] != 0) attach_output(glow_output);
  check_gl(api, "preparing the GPU renderer's cloud target");
}

void world_renderer::set_ground(program const &uniforms, graphics::world_frame const &frame) {
  api.Uniform1i(uniforms.ground_texture, frame.ground ? 1 : 0);
  if(!frame.ground) return;
  auto const &ground{*frame.ground};
  auto vector{[&](GLint const location, auto const &value){
    api.Uniform3f(location, static_cast<GLfloat>(value[0]), static_cast<GLfloat>(value[1]), static_cast<GLfloat>(value[2]));
  }};
  // The camera's rows are its axes along the world's; as columns they take a camera direction into the world.
  std::array<GLfloat, 9> axes{};
  for(unsigned int row{0}; row != 3; ++row) {
    for(unsigned int column{0}; column != 3; ++column) axes[row * 3 + column] = frame.rotation.rows[row][column] / 32768.0f;
  }
  api.UniformMatrix3fv(uniforms.axes, 1, 0, axes.data());
  api.Uniform2f(uniforms.ground_block, static_cast<GLfloat>(ground.block[0]), static_cast<GLfloat>(ground.block[1]));
  vector(uniforms.ground_eye, ground.eye);
  vector(uniforms.ground_amounts, ground.amounts);
  vector(uniforms.ground_warm, ground.warm);
  vector(uniforms.ground_cool, ground.cool);
  api.Uniform4fv(uniforms.ground_ripples, 1, std::array{static_cast<GLfloat>(ground.ripple_direction[0]), static_cast<GLfloat>(ground.ripple_direction[1]),
                                                        static_cast<GLfloat>(ground.ripple_length), static_cast<GLfloat>(ground.ripple_phase)}.data());
  api.Uniform1f(uniforms.ground_relief, static_cast<GLfloat>(ground.relief));
  vector(uniforms.ground_light, ground.light);
  vector(uniforms.ground_ambient, ground.ambient);
  vector(uniforms.ground_diffuse, ground.diffuse);
  api.Uniform1f(uniforms.ground_brightest, static_cast<GLfloat>(ground.brightest));
  api.Uniform2f(uniforms.ground_fade, static_cast<GLfloat>(ground.fade_start), static_cast<GLfloat>(ground.fade_end));
  api.Uniform3f(uniforms.ground_colour, ground.ground.red, ground.ground.green, ground.ground.blue);
}

std::vector<bool> world_renderer::draw_views(graphics::world_frame const &frame, view_drawing const &drawing) {
  resize(frame.size);
  auto const *const look{frame.full_colour};
  bool const smooth{look && look->smooth_edges};
  // Kept to be finished on the GPU, the frame keeps there what its shadows need, rather than handing it back.
  bool const shadows{!frame.surface_depths.empty() || frame.keep_depths};
  auto const *const clouds{frame.clouds && !frame.clouds->puffs.empty() ? frame.clouds : nullptr};
  auto const *const details{frame.prop_vapour && !frame.prop_vapour->triangles.empty() ? frame.prop_vapour : nullptr};
  auto const *const smoke{frame.dust_smoke && !frame.dust_smoke->puffs.empty() ? frame.dust_smoke : nullptr};
  // With shadows landing beneath clouds, propeller discs, vapour, dust or smoke, each view's alpha keeps how much of each
  // pixel shows through them.
  bool const veiled{(clouds || details || smoke) && (!frame.cloud_clearness.empty() || frame.keep_clearness)};
  // Clouds, discs, vapour, dust and smoke read the depth output, to be cut short or hidden by what is nearer.
  bool const depths{smooth || shadows || clouds || details || smoke};
  bool const indices{!frame.surface_colours.empty() || frame.keep_indices};
  if(frame.glow && outputs[glow_output] == 0) prepare_output(glow_output);
  if(depths && outputs[depth_output] == 0) prepare_output(depth_output);
  if(indices && outputs[index_output] == 0) prepare_output(index_output);
  if(smooth && outputs[order_output] == 0) prepare_output(order_output);
  if(smooth) prepare_work();
  if(clouds || details || smoke) prepare_clouds();
  if(smoke) prepare_smoke();
  // The outputs on go beside the colour into the target drawn: the blending target while smooth edges are on, from which
  // the views' colours alone are then brought back into the target. What draws no depth, a star, draws no depth output
  // either.
  auto draw_outputs{[&](bool const drawn, bool const surface_depth){
    unsigned int chosen{1u << colour_output};
    if(drawn && frame.glow) chosen |= 1u << glow_output;
    if(drawn && depths && surface_depth) chosen |= 1u << depth_output;
    if(drawn && indices) chosen |= 1u << index_output;
    if(drawn && smooth) chosen |= 1u << order_output;
    auto const places{output_places(chosen)};
    if(!places) throw std::runtime_error{"smooth edges are drawn in full colour, which keeps no palette indices"};
    std::array<GLenum, place_count> attachments{};
    for(unsigned int kind{0}; kind != output_count; ++kind) {
      if((chosen & 1u << kind) != 0) attachments[(*places)[kind]] = gl::colour_attachment0 + (*places)[kind];
    }
    api.DrawBuffers(static_cast<GLsizei>(attachments.size()), attachments.data());
  }};
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  draw_outputs(!smooth, true);
  if(smooth) {
    // A fringe, which leaves depth and the indexed frame as they were, draws its colour and glow alone.
    api.BindFramebuffer(gl::framebuffer, fringe_framebuffer);
    std::array<GLenum, 2> const attachments{gl::colour_attachment0, frame.glow ? gl::colour_attachment1 : gl::none};
    api.DrawBuffers(static_cast<GLsizei>(attachments.size()), attachments.data());
    api.BindFramebuffer(gl::framebuffer, work_framebuffer);
    draw_outputs(true, true);
  }
  api.BlendFunc(gl::src_alpha, gl::one_minus_src_alpha);
  api.Viewport(0, 0, static_cast<GLsizei>(frame.size.width), static_cast<GLsizei>(frame.size.height));
  api.Disable(gl::dither);
  api.Enable(gl::scissor_test);
  api.DepthFunc(gl::gequal);
  std::array<GLfloat, 64> palette{};
  for(unsigned int i{0}; i != frame.colours.size(); ++i) {
    auto const &colour{frame.colours[i]};
    palette[i * 4] = colour.red / 255.0f;
    palette[i * 4 + 1] = colour.green / 255.0f;
    palette[i * 4 + 2] = colour.blue / 255.0f;
    palette[i * 4 + 3] = 1.0f;
  }
  for(unsigned int table{0}; table != table_count; ++table) {
    api.ActiveTexture(gl::texture0 + table);
    api.BindTexture(gl::texture_2d, tables[table]);
  }
  api.ActiveTexture(gl::texture0);
  // In full colour, the palette before effects, in levels, and the tables the full-colour target draws with; clouds,
  // dust and smoke and the ground texture are shown through the same tables in the original colours too.
  std::array<GLfloat, 64> base{};
  bool const hazy{look && look->haze};
  // Time-of-day skies colour haze's sky gradient, whose colours the frame then gives before the palette's effects.
  auto const *const skies{hazy ? frame.skies : nullptr};
  if(look || clouds || details || smoke || frame.ground) {
    auto const &effects{look ? look->effect_tables() : clouds ? clouds->effects : details ? details->effects : smoke ? smoke->effects : frame.ground->effects};
    std::array<uint8_t, 256 * 4> levels{};
    for(unsigned int level{0}; level != 256; ++level) {
      for(unsigned int channel{0}; channel != 3; ++channel) levels[level * 4 + channel] = effects[channel][level];
      levels[level * 4 + 3] = 255;
    }
    api.ActiveTexture(gl::texture0 + effects_table);
    api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::rgba8), 256, 1, 0, gl::rgba, gl::unsigned_byte_type, levels.data());
  }
  if(look) {
    for(unsigned int i{0}; i != 16; ++i) {
      auto const &colour{look->colour(static_cast<uint8_t>(i))};
      base[i * 4] = colour.red;
      base[i * 4 + 1] = colour.green;
      base[i * 4 + 2] = colour.blue;
      base[i * 4 + 3] = 255.0f;
    }
    if(hazy) {
      // The sky's 8193 colours, 1024 to a row.
      std::vector<render::rgba_pixel> sky(1024 * ((frame.sky.size() + 1023) / 1024));
      std::ranges::copy(frame.sky, sky.begin());
      api.ActiveTexture(gl::texture0 + sky_table);
      api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::rgba8), 1024, static_cast<GLsizei>(sky.size() / 1024), 0, gl::rgba, gl::unsigned_byte_type, sky.data());
    }
  }
  std::vector<cloud_vertex> puffs;
  std::vector<unsigned int> fringed;
  std::vector<vapour_vertex> vapour;
  if(details) {
    render::mark_frame(render::frame_part::draw);
    gather_vapour(*details, vapour);
    render::mark_frame(render::frame_part::geometry);
    api.BindBuffer(gl::array_buffer, buffers[vapour_shader]);
    api.BufferData(gl::array_buffer, static_cast<GLsizeiptr>(vapour.size() * sizeof(vapour[0])), vapour.data(), gl::stream_draw);
  }
  std::vector<smoke_vertex> motes;
  std::vector<bool> glowing(frame.views.size());
  for(unsigned int index{0}; index != frame.views.size(); ++index) {
    auto const &view{frame.views[index]};
    auto const &bounds{view.bounds};
    if(bounds.right <= bounds.left || bounds.bottom <= bounds.top) continue;
    render::mark_frame(render::frame_part::draw);
    gather(drawing, index, view, {.smooth = smooth, .glowing = frame.glow != nullptr, .frame = frame.frame, .sun_disc = skies ? &skies->tones.sun_disc : nullptr},
           geometry);
    render::mark_frame(render::frame_part::geometry);
    glowing[index] = geometry.glows;
    if(look) {
      // Where the horizon splits each row, worked out as the CPU works it out, in doubles: in single precision the
      // split can fall a column later, moving the end of a whole span of the sky's interpolation.
      std::vector<int32_t> splits(1024 * ((static_cast<size_t>(bounds.bottom - bounds.top) + 1023) / 1024));
      for(int y{bounds.top}; y != bounds.bottom; ++y) {
        auto const [boundary, sky_first]{graphics::colour_target::split_row(view, frame.rotation, y)};
        splits[static_cast<size_t>(y - bounds.top)] = boundary * 2 + (sky_first ? 1 : 0);
      }
      api.ActiveTexture(gl::texture0 + split_table);
      api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::r32i), 1024, static_cast<GLsizei>(splits.size() / 1024), 0, gl::red_integer, gl::int_type, splits.data());
      api.ActiveTexture(gl::texture0);
    }
    // On OpenGL ES each shape's vertices come after an unused one, so that no draw starts at a buffer's first: on Android's
    // emulator such a draw can start where the last one from the same vertex array did, and shows something else, or nothing,
    // in its place. Clouds, smoke, vapour and shadows need none: every draw of theirs starts at the first.
    int const unused{dialect.es ? 1 : 0};
    auto upload{[&](shader_kind const kind, auto const &vertices){
      auto const each{static_cast<GLsizeiptr>(sizeof(vertices[0]))};
      auto const bytes{static_cast<GLsizeiptr>(vertices.size()) * each};
      api.BindBuffer(gl::array_buffer, buffers[kind]);
      if(unused == 0 || vertices.empty()) {
        api.BufferData(gl::array_buffer, bytes, vertices.empty() ? nullptr : vertices.data(), gl::stream_draw);
      } else {
        api.BufferData(gl::array_buffer, unused * each + bytes, nullptr, gl::stream_draw);
        api.BufferSubData(gl::array_buffer, unused * each, bytes, vertices.data());
      }
    }};
    upload(polygon_shader, geometry.polygons);
    upload(line_shader, geometry.lines);
    upload(point_shader, geometry.points);
    upload(disc_shader, geometry.discs);
    upload(star_shader, geometry.stars);
    upload(fringe_shader, geometry.fringes);
    for(unsigned int kind{0}; kind != resolve_shader; ++kind) {
      auto const &uniforms{programs[kind]};
      api.UseProgram(uniforms.id);
      api.Uniform2f(uniforms.frame_size, static_cast<GLfloat>(frame.size.width), static_cast<GLfloat>(frame.size.height));
      api.Uniform4fv(uniforms.lens, 1, std::array{static_cast<GLfloat>(view.centre_x), static_cast<GLfloat>(view.centre_y),
                                                  static_cast<GLfloat>(view.focal_x), static_cast<GLfloat>(view.focal_y)}.data());
      api.Uniform1f(uniforms.rear, view.rear ? -1.0f : 1.0f);
      api.Uniform1f(uniforms.pixel_scale, static_cast<GLfloat>(view.pixel_scale));
      api.Uniform4fv(uniforms.palette, 16, palette.data());
      api.Uniform1ui(uniforms.frame, frame.frame);
      api.Uniform3f(uniforms.horizon, frame.rotation.rows[0].z / 32768.0f, frame.rotation.rows[1].z / 32768.0f, frame.rotation.rows[2].z / 32768.0f);
      api.Uniform1i(uniforms.full_colour, look ? 1 : 0);
      api.Uniform1i(uniforms.linear_light, smooth ? 1 : 0);
      if(look) {
        auto const &air{look->profile()};
        api.Uniform4fv(uniforms.base, 16, base.data());
        api.Uniform1i(uniforms.haze, hazy ? 1 : 0);
        api.Uniform3f(uniforms.haze_colour, air.horizon.red, air.horizon.green, air.horizon.blue);
        api.Uniform1f(uniforms.haze_scale, static_cast<GLfloat>(look->haze_scale()));
        api.Uniform3f(uniforms.extent, static_cast<GLfloat>(bounds.left), static_cast<GLfloat>(bounds.right), static_cast<GLfloat>(bounds.top));
      }
      api.Uniform1i(uniforms.skies, skies ? 1 : 0);
      if(skies) {
        auto const &tones{skies->tones};
        api.Uniform3f(uniforms.sun, static_cast<GLfloat>(skies->sun.x), static_cast<GLfloat>(skies->sun.y), static_cast<GLfloat>(skies->sun.z));
        api.Uniform1f(uniforms.sun_low, static_cast<GLfloat>(tones.low));
        api.Uniform3f(uniforms.sun_glow, tones.glow.red, tones.glow.green, tones.glow.blue);
        api.Uniform3f(uniforms.sun_band, tones.band.red, tones.band.green, tones.band.blue);
        api.Uniform1f(uniforms.eye_height, static_cast<GLfloat>(skies->eye_height));
      }
    }
    // Rows are stored top first, so a view's top row is its lowest in OpenGL's terms.
    api.Scissor(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
    api.Disable(gl::depth_test);
    if(depths) draw_outputs(true, true);
    api.UseProgram(programs[background_shader].id);
    set_ground(programs[background_shader], frame);
    api.BindVertexArray(arrays[background_shader]);
    api.DrawArrays(gl::triangles, 0, 3);
    for(unsigned int pass{0}; pass != geometry.passes; ++pass) {
      GLfloat constexpr farthest{0};
      api.ClearBufferfv(gl::depth, 0, &farthest);
      // The depth output is cleared with depth, as the CPU renderer clears its depth buffer, and the order output with it.
      if(depths) {
        draw_outputs(true, true);
        std::array<GLfloat, 4> constexpr none{};
        api.ClearBufferfv(gl::colour, static_cast<GLint>(place_of(depth_output)), none.data());
        if(smooth) {
          api.ClearBufferfv(gl::colour, static_cast<GLint>(place_of(order_output)), none.data());
        }
      }
      fringed.clear();
      for(unsigned int index{0}; index != geometry.runs.size(); ++index) {
        auto const &run{geometry.runs[index]};
        if(run.pass != pass) continue;
        if(run.shape == drawn_shape::fringe) {
          fringed.push_back(index);
          continue;
        }
        auto const kind{run.shape == drawn_shape::polygon ? polygon_shader
          : run.shape == drawn_shape::line ? line_shader
          : run.shape == drawn_shape::point ? point_shader
          : run.shape == drawn_shape::disc ? disc_shader : star_shader};
        if(kind == star_shader) {
          api.Disable(gl::depth_test);
        } else {
          api.Enable(gl::depth_test);
        }
        if(depths) draw_outputs(true, kind != star_shader);
        api.UseProgram(programs[kind].id);
        if(smooth) api.Uniform1ui(programs[kind].order, run.order);
        api.BindVertexArray(arrays[kind]);
        api.DrawArrays(kind == star_shader ? gl::points : gl::triangles, unused + run.first, run.count);
      }
      // The pass's fringes, each blended over what is there, tested against the depth output in its shader, in order.
      if(!fringed.empty()) {
        api.BindFramebuffer(gl::framebuffer, fringe_framebuffer);
        api.Disable(gl::depth_test);
        api.Enable(gl::blend);
        api.UseProgram(programs[fringe_shader].id);
        api.BindVertexArray(arrays[fringe_shader]);
        for(auto const index : fringed) {
          auto const &run{geometry.runs[index]};
          api.Uniform1ui(programs[fringe_shader].order, run.order);
          api.DrawArrays(gl::points, unused + run.first, run.count);
        }
        api.Disable(gl::blend);
        api.BindFramebuffer(gl::framebuffer, work_framebuffer);
      }
    }
    if(smooth) {
      // The view back in sRGB levels, in the target read back below; the blending target is read only meanwhile.
      api.BindFramebuffer(gl::framebuffer, framebuffer);
      api.Disable(gl::depth_test);
      api.ActiveTexture(gl::texture0 + work_unit);
      api.BindTexture(gl::texture_2d, work_colour);
      api.UseProgram(programs[resolve_shader].id);
      api.BindVertexArray(arrays[resolve_shader]);
      api.DrawArrays(gl::triangles, 0, 3);
      api.BindTexture(gl::texture_2d, 0);
      api.ActiveTexture(gl::texture0);
      api.BindFramebuffer(gl::framebuffer, work_framebuffer);
    }
    if(clouds || smoke) {
      // Over the finished view, in its sRGB levels, the clouds and then the dust and smoke; they blend their colour and
      // veil the glow. They leave alpha whole, or, veiled, start it whole and leave in it how much of each pixel shows
      // through them.
      render::mark_frame(render::frame_part::draw);
      if(clouds) gather_clouds(*clouds, view, frame.rotation, puffs);
      if(smoke) gather_smoke(*smoke, view, frame.rotation, motes);
      render::mark_frame(render::frame_part::geometry);
      bool const drawn{veiled || !puffs.empty() || !motes.empty()};
      if(drawn) api.BindFramebuffer(gl::framebuffer, cloud_framebuffer);
      if(veiled) {
        api.ColorMask(0, 0, 0, 1);
        std::array<GLfloat, 4> constexpr whole{0, 0, 0, 1};
        api.ClearBufferfv(gl::colour, 0, whole.data());
        api.ColorMask(1, 1, 1, 1);
      }
      if(!puffs.empty()) {
        api.BindBuffer(gl::array_buffer, buffers[cloud_shader]);
        api.BufferData(gl::array_buffer, static_cast<GLsizeiptr>(puffs.size() * sizeof(puffs[0])), puffs.data(), gl::stream_draw);
        std::array<GLenum, 2> const attachments{gl::colour_attachment0, frame.glow ? gl::colour_attachment1 : gl::none};
        api.DrawBuffers(static_cast<GLsizei>(attachments.size()), attachments.data());
        api.Disable(gl::depth_test);
        api.Enable(gl::blend);
        api.BlendFuncSeparate(gl::src_alpha, gl::one_minus_src_alpha, gl::zero, veiled ? gl::one_minus_src_alpha : gl::one);
        auto const &uniforms{programs[cloud_shader]};
        api.UseProgram(uniforms.id);
        // The camera's rows are the world's axes in camera space; as columns they take a camera direction into the world.
        std::array<GLfloat, 9> axes{};
        for(unsigned int row{0}; row != 3; ++row) {
          for(unsigned int column{0}; column != 3; ++column) axes[row * 3 + column] = frame.rotation.rows[row][column] / 32768.0f;
        }
        api.UniformMatrix3fv(uniforms.axes, 1, 0, axes.data());
        api.Uniform3f(uniforms.light, static_cast<GLfloat>(clouds->light.x), static_cast<GLfloat>(clouds->light.y), static_cast<GLfloat>(clouds->light.z));
        api.Uniform3f(uniforms.ambient, static_cast<GLfloat>(clouds->ambient[0]), static_cast<GLfloat>(clouds->ambient[1]), static_cast<GLfloat>(clouds->ambient[2]));
        api.Uniform3f(uniforms.diffuse, static_cast<GLfloat>(clouds->diffuse[0]), static_cast<GLfloat>(clouds->diffuse[1]), static_cast<GLfloat>(clouds->diffuse[2]));
        api.Uniform1f(uniforms.brightest, static_cast<GLfloat>(clouds->brightest));
        api.Uniform3f(uniforms.cloud_colour, clouds->colour.red, clouds->colour.green, clouds->colour.blue);
        api.Uniform1f(uniforms.opacity, static_cast<GLfloat>(clouds->opacity));
        api.Uniform1f(uniforms.clear_distance, static_cast<GLfloat>(clouds->clear_distance));
        api.Uniform2f(uniforms.fade, static_cast<GLfloat>(clouds->fade_start), static_cast<GLfloat>(clouds->fade_end));
        api.BindVertexArray(arrays[cloud_shader]);
        api.DrawArrays(gl::triangles, 0, static_cast<GLsizei>(puffs.size()));
        api.BlendFunc(gl::src_alpha, gl::one_minus_src_alpha);
        api.Disable(gl::blend);
      }
      if(!motes.empty()) {
        // The view's puffs, farthest first, blended premultiplied into its smoke layer, cleared first; ...
        api.BindFramebuffer(gl::framebuffer, smoke_framebuffer);
        api.DrawBuffers(1, std::array<GLenum, 1>{gl::colour_attachment0}.data());
        std::array<GLfloat, 4> constexpr clear{};
        api.ClearBufferfv(gl::colour, 0, clear.data());
        api.BindBuffer(gl::array_buffer, buffers[smoke_shader]);
        api.BufferData(gl::array_buffer, static_cast<GLsizeiptr>(motes.size() * sizeof(motes[0])), motes.data(), gl::stream_draw);
        api.Disable(gl::depth_test);
        api.Enable(gl::blend);
        api.BlendFuncSeparate(gl::one, gl::one_minus_src_alpha, gl::one, gl::one_minus_src_alpha);
        auto const &uniforms{programs[smoke_shader]};
        api.UseProgram(uniforms.id);
        std::array<GLfloat, 9> axes{};
        for(unsigned int row{0}; row != 3; ++row) {
          for(unsigned int column{0}; column != 3; ++column) axes[row * 3 + column] = frame.rotation.rows[row][column] / 32768.0f;
        }
        api.UniformMatrix3fv(uniforms.axes, 1, 0, axes.data());
        api.Uniform3f(uniforms.light, static_cast<GLfloat>(smoke->light.x), static_cast<GLfloat>(smoke->light.y), static_cast<GLfloat>(smoke->light.z));
        api.Uniform3f(uniforms.ambient, static_cast<GLfloat>(smoke->ambient[0]), static_cast<GLfloat>(smoke->ambient[1]), static_cast<GLfloat>(smoke->ambient[2]));
        api.Uniform3f(uniforms.diffuse, static_cast<GLfloat>(smoke->diffuse[0]), static_cast<GLfloat>(smoke->diffuse[1]), static_cast<GLfloat>(smoke->diffuse[2]));
        api.Uniform1f(uniforms.brightest, static_cast<GLfloat>(smoke->brightest));
        api.Uniform2f(uniforms.fade, static_cast<GLfloat>(smoke->fade_start), static_cast<GLfloat>(smoke->fade_end));
        api.Uniform1f(uniforms.ground, static_cast<GLfloat>(smoke->ground));
        api.BindVertexArray(arrays[smoke_shader]);
        api.DrawArrays(gl::triangles, 0, static_cast<GLsizei>(motes.size()));
        // ... then laid over the view, its colour and glow, and its alpha where veiled, through the cloud target.
        api.BindFramebuffer(gl::framebuffer, cloud_framebuffer);
        std::array<GLenum, 2> const attachments{gl::colour_attachment0, frame.glow ? gl::colour_attachment1 : gl::none};
        api.DrawBuffers(static_cast<GLsizei>(attachments.size()), attachments.data());
        api.BlendFuncSeparate(gl::src_alpha, gl::one_minus_src_alpha, gl::zero, veiled ? gl::one_minus_src_alpha : gl::one);
        api.ActiveTexture(gl::texture0 + smoke_unit);
        api.BindTexture(gl::texture_2d, smoke_layer);
        auto const &veil{programs[veil_shader]};
        api.UseProgram(veil.id);
        api.Uniform1f(veil.clear_distance, static_cast<GLfloat>(graphics::smoke_frame::clear_distance));
        api.Uniform1f(veil.see_through, static_cast<GLfloat>(graphics::smoke_frame::see_through));
        api.BindVertexArray(arrays[veil_shader]);
        api.DrawArrays(gl::triangles, 0, 3);
        api.BindTexture(gl::texture_2d, 0);
        api.ActiveTexture(gl::texture0);
        api.BlendFunc(gl::src_alpha, gl::one_minus_src_alpha);
        api.Disable(gl::blend);
      }
      if(drawn) api.BindFramebuffer(gl::framebuffer, smooth ? work_framebuffer : framebuffer);
    }
    if(details) {
      // Over the finished view and its clouds, dust and smoke, blended as the clouds are; veiled, they start the alpha whole
      // unless the clouds, dust or smoke did, and leave in it how much of each pixel shows through them.
      api.BindFramebuffer(gl::framebuffer, cloud_framebuffer);
      if(veiled && !clouds && !smoke) {
        api.ColorMask(0, 0, 0, 1);
        std::array<GLfloat, 4> constexpr whole{0, 0, 0, 1};
        api.ClearBufferfv(gl::colour, 0, whole.data());
        api.ColorMask(1, 1, 1, 1);
      }
      std::array<GLenum, 2> const attachments{gl::colour_attachment0, frame.glow ? gl::colour_attachment1 : gl::none};
      api.DrawBuffers(static_cast<GLsizei>(attachments.size()), attachments.data());
      api.Disable(gl::depth_test);
      api.Enable(gl::blend);
      api.BlendFuncSeparate(gl::src_alpha, gl::one_minus_src_alpha, gl::zero, veiled ? gl::one_minus_src_alpha : gl::one);
      api.UseProgram(programs[vapour_shader].id);
      api.BindVertexArray(arrays[vapour_shader]);
      api.DrawArrays(gl::triangles, 0, static_cast<GLsizei>(vapour.size()));
      api.BlendFunc(gl::src_alpha, gl::one_minus_src_alpha);
      api.Disable(gl::blend);
      api.BindFramebuffer(gl::framebuffer, smooth ? work_framebuffer : framebuffer);
    }
  }
  api.BindVertexArray(0);
  api.UseProgram(0);
  return glowing;
}

world_renderer::frame_reads world_renderer::plan_reads(graphics::world_frame const &frame, render::framebuffer &output, std::vector<bool> const &glowing) const {
  /// Each view of the colour, then the depth and palette indices where the scene casts the frame's shadows, then the
  /// glow of the views where anything glows, each in a frame of the target's size
  frame_reads plan;
  plan.size = frame.size;
  plan.output = &output;
  auto const pixels{static_cast<std::size_t>(frame.size.width) * frame.size.height};
  if(output.pixels.size() != pixels) throw std::runtime_error{"the output does not match the frame"};
  auto add{[&](output_kind const buffer, GLenum const format, GLenum const type, unsigned int const bytes, std::byte *const destination,
               graphics::clip_rectangle const &bounds){
    auto const offset{(static_cast<std::size_t>(bounds.top) * frame.size.width + static_cast<unsigned int>(bounds.left)) * bytes};
    plan.reads.push_back({buffer, attachment_of(buffer), format, type, bytes, bounds, destination, offset});
  }};
  auto each_view{[&](output_kind const buffer, GLenum const format, GLenum const type, unsigned int const bytes, void *const destination){
    for(auto const &view : frame.views) {
      auto const &bounds{view.bounds};
      if(bounds.right <= bounds.left || bounds.bottom <= bounds.top) continue;
      add(buffer, format, type, bytes, static_cast<std::byte *>(destination), bounds);
    }
  }};
  each_view(colour_output, gl::rgba, gl::unsigned_byte_type, 4, output.pixels.data());
  for(auto const &view : frame.views) plan.views.push_back(view.bounds);
  // How much of each pixel shows through its clouds, propeller discs, vapour, dust and smoke comes from the views' alpha,
  // which shows whole again.
  if(!frame.cloud_clearness.empty()) {
    if(frame.cloud_clearness.size() != pixels) throw std::runtime_error{"the cloud clearness does not match the frame"};
    plan.clearness = frame.cloud_clearness;
    plan.veiled = (frame.clouds && !frame.clouds->puffs.empty()) || (frame.prop_vapour && !frame.prop_vapour->triangles.empty()) ||
                  (frame.dust_smoke && !frame.dust_smoke->puffs.empty());
  }
  // Each view's depth and palette indices, where the scene casts the frame's shadows.
  if(!frame.surface_depths.empty()) {
    if(frame.surface_depths.size() != pixels) throw std::runtime_error{"the depth buffer does not match the frame"};
    each_view(depth_output, gl::red, gl::float_type, 4, frame.surface_depths.data());
  }
  if(!frame.surface_colours.empty()) {
    if(frame.surface_colours.size() != pixels) throw std::runtime_error{"the indexed frame does not match the frame"};
    each_view(index_output, gl::red, gl::unsigned_byte_type, 1, frame.surface_colours.data());
  }
  if(frame.glow) {
    // The glow of the views where anything glows, marked as a whole, as a band's are, for bloom to find the sources in;
    // record_glow cleared the rest.
    auto &sources{*frame.glow};
    if(sources.width != frame.size.width || sources.strengths.size() != pixels) throw std::runtime_error{"the glow sources do not match the frame"};
    plan.glow = &sources;
    for(unsigned int index{0}; index != frame.views.size(); ++index) {
      if(!glowing[index]) continue;
      auto const &bounds{frame.views[index].bounds};
      add(glow_output, gl::red, gl::unsigned_byte_type, 1, reinterpret_cast<std::byte *>(sources.strengths.data()), bounds);
      plan.glowing.push_back(bounds);
    }
  }
  return plan;
}

void world_renderer::read_pixels(frame_reads const &plan, readback *const slot) {
  /// Into the frame itself, or into the slot's copies, at the same places; either way, waiting for the GPU to finish
  /// drawing them
  if(slot) {
    auto const pixels{static_cast<std::size_t>(plan.size.width) * plan.size.height};
    for(auto const &read : plan.reads) slot->copies[read.buffer].resize(pixels * read.bytes);
  }
  context.wait_until_drawn();
  api.PixelStorei(gl::pack_row_length, static_cast<GLint>(plan.size.width));
  if(dialect.es && reading_framebuffer == 0) api.GenFramebuffers(1, &reading_framebuffer);
  for(auto const &read : plan.reads) {
    if(dialect.es && read.buffer != colour_output) {
      api.BindFramebuffer(gl::framebuffer, reading_framebuffer);
      api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0, gl::texture_2d, outputs[read.buffer], 0);
    } else {
      api.BindFramebuffer(gl::framebuffer, framebuffer);
      api.ReadBuffer(read.attachment);
    }
    api.PixelStorei(gl::pack_alignment, read.bytes == 4 ? 4 : 1);
    auto const &bounds{read.bounds};
    auto *const whole_frame{slot ? slot->copies[read.buffer].data() : read.destination};
    auto *const first{whole_frame + read.offset};
    GLint format{static_cast<GLint>(read.format)};
    GLint type{static_cast<GLint>(read.type)};
    if(dialect.es && read.format != gl::rgba) {
      api.GetIntegerv(gl::readable_format, &format);
      api.GetIntegerv(gl::readable_type, &type);
    }
    if(static_cast<GLenum>(format) == read.format && static_cast<GLenum>(type) == read.type) {
      api.ReadPixels(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, read.format, read.type, first);
      continue;
    }
    // OpenGL ES promises to hand back every channel, and one alone only where it says so.
    auto const across{static_cast<std::size_t>(bounds.right - bounds.left)};
    auto const down{static_cast<std::size_t>(bounds.bottom - bounds.top)};
    std::vector<std::byte> pixels(across * down * 4 * read.bytes);
    api.PixelStorei(gl::pack_row_length, 0);
    api.ReadPixels(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, gl::rgba, read.type, pixels.data());
    api.PixelStorei(gl::pack_row_length, static_cast<GLint>(plan.size.width));
    pixel_rectangle const part{static_cast<std::size_t>(bounds.left), static_cast<std::size_t>(bounds.top), across, down};
    std::span const frame{whole_frame, static_cast<std::size_t>(plan.size.width) * plan.size.height * read.bytes};
    if(!take_first_channel(pixels, read.bytes, part, frame, plan.size.width)) throw std::runtime_error{"a view read back does not fit its frame"};
  }
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  api.ReadBuffer(gl::colour_attachment0);
  api.PixelStorei(gl::pack_row_length, 0);
  api.BindFramebuffer(gl::framebuffer, 0);
}

void world_renderer::settle(frame_reads const &plan) {
  if(!plan.clearness.empty()) {
    std::ranges::fill(plan.clearness, uint8_t{255});
    if(plan.veiled) {
      auto &pixels{plan.output->pixels};
      for(auto const &bounds : plan.views) {
        for(int y{bounds.top}; y < bounds.bottom; ++y) {
          for(int x{bounds.left}; x < bounds.right; ++x) {
            auto const index{static_cast<std::size_t>(y) * plan.size.width + static_cast<unsigned int>(x)};
            plan.clearness[index] = pixels[index].alpha;
            pixels[index].alpha = 255;
          }
        }
      }
    }
  }
  if(plan.glow) {
    auto &marked{plan.glow->marked};
    for(auto const &bounds : plan.glowing) {
      marked = {std::min(marked.left, bounds.left), std::min(marked.top, bounds.top), std::max(marked.right, bounds.right), std::max(marked.bottom, bounds.bottom)};
    }
  }
}

void world_renderer::render(graphics::world_frame const &frame, view_drawing const &drawing, render::framebuffer &output) {
  current const made_current{context};
  keep_unread();
  auto const glowing{draw_views(frame, drawing)};
  render::mark_frame(render::frame_part::draw);
  auto const plan{plan_reads(frame, output, glowing)};
  read_pixels(plan, nullptr);
  settle(plan);
  check_gl(api, "drawing the 3D views");
}

void world_renderer::forget(readback &slot) noexcept {
  if(slot.ticket == unread) unread = 0;
  slot.ticket = 0;
  slot.reads = {};
  slot.kept = false;
  slot.copies = {};
}

void world_renderer::keep_unread() {
  /// A frame begun whose views would be drawn over before it is finished is read back now, into copies of its own
  if(unread == 0) return;
  auto const slot{std::ranges::find(readbacks, unread, &readback::ticket)};
  unread = 0;
  if(slot == readbacks.end()) return;
  render::mark_frame(render::frame_part::scene);
  read_pixels(slot->reads, &*slot);
  slot->kept = true;
  check_gl(api, "keeping the 3D views of a frame not yet finished");
  render::mark_frame(render::frame_part::readback);
}

void world_renderer::submit(graphics::world_frame const &frame, view_drawing const &drawing, render::framebuffer &output, std::uint64_t const ticket) {
  /// Draws the views and has the GPU start on them at once, leaving them to be read back when the frame is finished; with
  /// no slot free, the frame begun longest ago is forgotten
  current const made_current{context};
  keep_unread();
  auto const glowing{draw_views(frame, drawing)};
  render::mark_frame(render::frame_part::draw);
  auto plan{plan_reads(frame, output, glowing)};
  api.Flush();
  check_gl(api, "drawing the 3D views");
  auto slot{std::ranges::find(readbacks, std::uint64_t{0}, &readback::ticket)};
  if(slot == readbacks.end()) {
    slot = std::ranges::min_element(readbacks, {}, &readback::ticket);
    forget(*slot);
  }
  slot->ticket = ticket;
  slot->reads = std::move(plan);
  unread = ticket;
}

void world_renderer::collect(std::uint64_t const ticket) {
  /// Reads the frame's views back into it, waiting for the GPU to finish them, or copies them from where they were kept;
  /// frames begun before it are forgotten
  current const made_current{context};
  readback *slot{nullptr};
  for(auto &each : readbacks) {
    if(each.ticket == ticket) {
      slot = &each;
    } else if(each.ticket != 0 && each.ticket < ticket) {
      forget(each);
    }
  }
  if(!slot) throw std::runtime_error{"the GPU renderer has no frame begun to finish"};
  auto const &plan{slot->reads};
  if(slot->kept) {
    for(auto const &read : plan.reads) {
      auto const &bounds{read.bounds};
      auto const row{static_cast<std::size_t>(plan.size.width) * read.bytes};
      auto const width{static_cast<std::size_t>(bounds.right - bounds.left) * read.bytes};
      auto const *const kept{slot->copies[read.buffer].data()};
      for(int y{0}; y != bounds.bottom - bounds.top; ++y) {
        auto const at{read.offset + static_cast<std::size_t>(y) * row};
        std::copy_n(kept + at, width, read.destination + at);
      }
    }
  } else if(unread == ticket) {
    read_pixels(plan, nullptr);
    unread = 0;
  } else {
    throw std::runtime_error{"the GPU renderer no longer has the frame to finish"};
  }
  settle(plan);
  forget(*slot);
  check_gl(api, "reading the 3D views back");
}

void world_renderer::drop(std::uint64_t const ticket) noexcept {
  for(auto &slot : readbacks) {
    if(slot.ticket == ticket) forget(slot);
  }
}

bool world_renderer::finishes() const noexcept {
  return finisher != nullptr;
}

void world_renderer::keep(graphics::world_frame const &frame, view_drawing const &drawing) {
  /// Draws the views and keeps them, and what finishing them needs, on the card, reading nothing back
  current const made_current{context};
  keep_unread();
  auto const glowing{draw_views(frame, drawing)};
  kept.size = frame.size;
  kept.colour = colour;
  kept.depths = frame.keep_depths ? outputs[depth_output] : 0;
  kept.indices = frame.keep_indices ? outputs[index_output] : 0;
  kept.glow = frame.glow ? outputs[glow_output] : 0;
  kept.linear_levels = tables[linear_table];
  kept.views.clear();
  for(size_t index{0}; index != frame.views.size(); ++index) {
    auto const &view{frame.views[index]};
    kept.views.push_back({view.bounds, view.pixel_scale, index < glowing.size() && glowing[index]});
  }
  kept.veiled = frame.keep_clearness && ((frame.clouds && !frame.clouds->puffs.empty()) || (frame.prop_vapour && !frame.prop_vapour->triangles.empty()) ||
                                         (frame.dust_smoke && !frame.dust_smoke->puffs.empty()));
  check_gl(api, "drawing the 3D views");
}

void world_renderer::complete(graphics::frame_finish const &finish) {
  current const made_current{context};
  if(kept.colour == 0 || !finisher) throw std::runtime_error{"the GPU renderer has no views kept to finish"};
  finisher->finish(kept, finish);
}

void world_renderer::hand_back(render::framebuffer &output) {
  current const made_current{context};
  if(!finisher) throw std::runtime_error{"the GPU renderer has finished no frame"};
  context.wait_until_drawn();
  finisher->read(output);
}

} // namespace corncob::gpu
