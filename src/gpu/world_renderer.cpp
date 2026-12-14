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

namespace corncob::gpu {

namespace {

using graphics::view_drawing;
using graphics::perspective_view;
using graphics::view_point;

// Each step of paint order raises depth this much, so that later artwork in the same plane wins, as the CPU
// renderer's depth test lets it, whether it is the same object's or the next one's. A face's depth comes from its
// plane, so faces in one plane agree closely and a small step suffices; strokes, interpolated by the hardware, need
// it too. The raise also stays with the pixel, letting later artwork win up to 0.4% behind earlier, at the cap; the
// scene draws objects far to near, so later artwork is mostly nearer anyway.
double constexpr order_step{1e-6};
uint32_t constexpr maximum_order{4096};
// The background shader's sky writes colour_target's steps of elevation and span of interpolation out as numbers.
static_assert(graphics::colour_target::elevation_steps == 4096 && graphics::colour_target::interpolation_span == 16);
// The background shader's ground texture counts lattice points of 2^level units of 1.28 metres from the eye's block of
// 1024 units, and wraps them as the world's 2^32 centimetres, 2^25 units, wrap.
static_assert(graphics::ground_frame::unit == 1.28 && graphics::ground_frame::block_shift == 17
              && graphics::ground_frame::block_size == 1024 * graphics::ground_frame::unit);
// A stroke's depth is its own line's, not the face's under it at the pixel's centre, and on a face seen at a slant,
// such as a building's outline along the corner of two walls, the two differ by more than a step of order. The CPU
// renderer lets a pixel win up to a part in 100,000 behind what is there already, so a stroke after anything but a
// stroke, typically after the faces it lies on, stands that many steps above it. Paint order goes on from there, so
// what is drawn after the stroke, the next of an outline's strokes among them, wins over it by a step, as over
// anything else; an outline's strokes take the jump once, so the raise doesn't climb by it with every stroke.
uint32_t constexpr stroke_steps{10};
static_assert(stroke_steps * order_step > 0.99e-5 && stroke_steps * order_step < 1.01e-5, "the CPU renderer's depth tolerance");

// How the full-colour look shades a shape: each channel's sun lighting, out of 256, in ten bits each, and whether haze
// may veil it, as colour_target's lit face and `hazed` say. Ignored in the original colours.
uint32_t constexpr hazed_shading{1u << 30};
uint32_t shading(std::array<uint16_t, 3> const &light, bool const hazed) {
  auto channel{[](uint16_t const scale){return std::min<uint32_t>(scale, 1023);}};
  return channel(light[0]) | channel(light[1]) << 10 | channel(light[2]) << 20 | (hazed ? hazed_shading : 0);
}
std::array<uint16_t, 3> constexpr unlit{256, 256, 256};

struct solid_vertex {
  float position[3];
  float plane[3];                                                              // Reciprocal depth across the screen; all 0 for none.
  float anchor;                                                                // Reciprocal depth shared by billboard artwork; 0 for none.
  float bias;
  uint32_t colour;
  uint32_t shading;
};
struct line_vertex {
  float position[3];
  float other[3];
  float corner[2];                                                             // Which end (-1 first, 1 last) and which side.
  float anchor;
  float bias;
  uint32_t colour;
  uint32_t shading;
};
struct point_vertex {
  float position[3];
  float corner[2];                                                             // Which corner of the square, 0 or 1 each way.
  float footprint;
  float bias;
  uint32_t colour;
  uint32_t shading;
};
struct disc_vertex {
  float position[3];
  float corner[2];
  float diameter;
  float anchor;
  float bias;
  uint32_t colour;
  uint32_t shading;
  // A ball's sun lighting, lit as a sphere pixel by pixel: the light's direction and brightest scale, 0 for none.
  float light[4];
  float ambient[3];
  float diffuse[3];
};
struct star_vertex {
  float pixel[2];
  uint32_t colour;
};
// A pixel of a smooth edge's fringe, blended over what is there by its coverage, without writing depth; it passes where
// what is there is no nearer than `nearest`.
struct fringe_vertex {
  float pixel[2];
  float depth;
  float nearest;
  float weight;                                                                // Coverage, out of 1, in 256ths.
  uint32_t colour;
  uint32_t shading;
};
// A cloud's puff, drawn over a rectangle of pixels that holds it.
struct cloud_vertex {
  float rect[4];                                                               // Its pixels' left, top, right and bottom.
  float corner[2];                                                             // Which corner of the rectangle, 0 or 1 each way.
  float offset[3];                                                             // From the eye along the world's axes.
  float shape[4];                                                              // Its radius, squash, density and billows' seed.
  float layer[2];                                                              // Its cloud's base and top above the eye.
};
// A corner of a propeller's disc or of a stretch of wingtip vapour, in camera space.
struct vapour_vertex {
  float position[3];
  float local[2];                                                              // Across the disc from its hub, or across the trail.
  float alpha;
  float colour[3];                                                             // Its levels, and a disc's tips', before haze and effects.
  float rim[3];
  float kind;                                                                  // 0 for a disc, 1 for vapour.
};

// A puff of dust or smoke, drawn over a rectangle of pixels that holds it.
struct smoke_vertex {
  float rect[4];
  float corner[2];
  float offset[3];
  float shape[4];                                                              // Its radius, squash, density and billows' seed.
  float colour[3];                                                             // Its own colour in levels of 255.
};

std::string_view constexpr common_source{R"(#version 330 core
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

std::string_view constexpr fragment_common{R"(#version 330 core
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
out vec4 result;
out vec4 glow_result;
// The pixel's reciprocal depth and palette index, as the CPU renderer's depth buffer and indexed frame keep them: for
// smooth edges' fringes to be tested against, and for the shadows the scene casts on them.
out float surface_depth;
out float surface_colour;
// While smooth edges are on, the run that drew the pixel, for the pass's fringes to leave out what it drew over.
uniform uint draw_order;
out uint order_result;
void surface(float reciprocal, uint colour) {
  surface_depth = reciprocal;
  surface_colour = float(colour & 15u) / 255.0;
}
const uint hazed = 1u << 30;
// A shape's colour is its palette index, 16 more when stippled, with its glow out of 255 above them.
// Stippled colours cover about half their pixels, as the CPU renderer's random test does.
bool stippled(uint colour) {
  if((colour & 255u) < 16u) return false;
  uvec2 p = uvec2(gl_FragCoord.xy);
  uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u ^ frame * 0xcb1ab31fu;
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
  result = vec4(float(texelFetch(linear_levels, ivec2(level.r, 0), 0).r), float(texelFetch(linear_levels, ivec2(level.g, 0), 0).r),
                float(texelFetch(linear_levels, ivec2(level.b, 0), 0).r), coverage);
}
void shade(uint colour, float reciprocal, float bias, uint shading) {
  if(stippled(colour)) discard;
  gl_FragDepth = min(reciprocal * bias, 1.0);
  present(coloured(colour, reciprocal, shading), glow(colour, reciprocal, shading), 1.0);
  surface(reciprocal, colour);
  order_result = draw_order;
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
  uint h = u.x * 0x8da6b343u ^ u.y * 0xd8163841u ^ seed * 0xcb1ab31fu;
  h ^= h >> 16u;
  h *= 0x7feb352du;
  h ^= h >> 15u;
  h *= 0x846ca68bu;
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
  order_result = draw_order;
}
)",
    {"pixel", "colour"},
    true,
  },
  {
    // A fringe pixel, as colour_target::cover blends it: depth tested as the CPU renderer tests it, against the depth
    // output, and leaving depth as it was. Fringes are drawn at the end of their pass, so a pixel that a later run drew
    // over, whose order is greater than the fringe's own, is left out, as the run would have covered it.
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
uniform usampler2D draw_orders;
flat in float fringe_depth;
flat in float fringe_nearest;
flat in float fringe_weight;
flat in uint fringe_colour;
flat in uint fringe_shading;
void main() {
  ivec2 at = ivec2(gl_FragCoord.xy);
  if(texelFetch(draw_orders, at, 0).r > draw_order || fringe_nearest < texelFetch(surface_depths, at, 0).r) discard;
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
  h *= 0x846ca68bu;
  h ^= h >> 16u;
  return h;
}
float lattice(vec3 p) {
  uvec3 q = uvec3(ivec3(p) + 4096);
  return float(scramble(q.x * 0x8da6b343u ^ q.y * 0xd8163841u ^ q.z * 0xcb1ab31fu) & 0xffffu) / 65535.0;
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
  h *= 0x846ca68bu;
  h ^= h >> 16u;
  return h;
}
float lattice(vec3 p) {
  uvec3 q = uvec3(ivec3(p) + 4096);
  return float(scramble(q.x * 0x8da6b343u ^ q.y * 0xd8163841u ^ q.z * 0xcb1ab31fu) & 0xffffu) / 65535.0;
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
  int level = clamp(int(linear), 0, 65535);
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

GLuint compile(gl_api const &api, GLenum const kind, std::string_view const prelude, std::string_view const body, std::string_view const shared = "") {
  GLuint const shader{api.CreateShader(kind)};
  std::array<GLchar const *, 3> const parts{prelude.data(), shared.data(), body.data()};
  std::array<GLint, 3> const lengths{static_cast<GLint>(prelude.size()), static_cast<GLint>(shared.size()), static_cast<GLint>(body.size())};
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

void set(float (&target)[3], view_point const &source) {
  target[0] = static_cast<float>(source.x);
  target[1] = static_cast<float>(source.y);
  target[2] = static_cast<float>(source.z);
}

// Makes a context current for its lifetime.
struct current {
  gl_context &context;
  explicit current(gl_context &context) : context{context} {context.make_current();}
  ~current() {context.release();}
  current(current const &) = delete;
  current &operator=(current const &) = delete;
};

// What a recorded shape is drawn as, and so by which shader.
enum class drawn_shape : uint8_t {
  polygon,
  line,
  point,
  disc,
  star,
  fringe,
};

// Whether the shaders' stipple leaves out this pixel, as stippled() decides it.
bool stipple_drops(int const x, int const y, uint32_t const frame) {
  uint32_t h{static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ frame * 0xcb1ab31fu};
  h ^= h >> 15;
  h *= 0x2c1b3c6du;
  h ^= h >> 12;
  return (h & 1u) == 0;
}

// What one view draws, in paint order: each run is a range of one shape's vertices, in one pass of the recording, each
// of which starts with a cleared depth buffer.
struct view_geometry {
  struct run {
    drawn_shape shape;
    unsigned int pass;
    GLint first;
    GLsizei count;
  };
  std::vector<solid_vertex> polygons;
  std::vector<line_vertex> lines;
  std::vector<point_vertex> points;
  std::vector<disc_vertex> discs;
  std::vector<star_vertex> stars;
  std::vector<fringe_vertex> fringes;
  std::vector<run> runs;
  unsigned int passes{1};
  bool glows{false};                                                           // Whether anything drawn glows.

  void clear() noexcept {
    polygons.clear();
    lines.clear();
    points.clear();
    discs.clear();
    stars.clear();
    fringes.clear();
    runs.clear();
    passes = 1;
    glows = false;
  }
  std::size_t size(drawn_shape const shape) const noexcept {
    switch(shape) {
    case drawn_shape::polygon:
      return polygons.size();
    case drawn_shape::line:
      return lines.size();
    case drawn_shape::point:
      return points.size();
    case drawn_shape::disc:
      return discs.size();
    case drawn_shape::fringe:
      return fringes.size();
    default:
      return stars.size();
    }
  }
  void extend(drawn_shape const shape, unsigned int const pass, std::size_t const before) {
    auto const added{static_cast<GLsizei>(size(shape) - before)};
    if(added == 0) return;
    if(!runs.empty() && runs.back().shape == shape && runs.back().pass == pass) {
      runs.back().count += added;
    } else {
      runs.push_back({shape, pass, static_cast<GLint>(before), added});
    }
  }
};

// A face's reciprocal depth as a function of its pixel, in its view's oriented camera space. On the face's plane
// n.p = h, the ray through screen point (sx, sy) is p = x (1, (cx - sx) / fx, (cy - sy) / fy), so
// 1 / x = n.x / h + n.y / (fx h) (cx - sx) + n.z / (fy h) (cy - sy). None for a face edge on to the eye.
std::array<float, 3> depth_plane(std::span<view_point const> const outline, graphics::perspective_view const &view) {
  double nx{0};
  double ny{0};
  double nz{0};
  double cx{0};
  double cy{0};
  double cz{0};
  for(std::size_t i{0}; i != outline.size(); ++i) {
    auto const &a{outline[i]};
    auto const &b{outline[(i + 1) % outline.size()]};
    nx += (a.y - b.y) * (a.z + b.z);
    ny += (a.z - b.z) * (a.x + b.x);
    nz += (a.x - b.x) * (a.y + b.y);
    cx += a.x;
    cy += a.y;
    cz += a.z;
  }
  auto const count{static_cast<double>(outline.size())};
  double const h{(nx * cx + ny * cy + nz * cz) / count};
  double const scale{std::hypot(nx, ny, nz) * std::hypot(cx, cy, cz) / count};
  if(!(std::abs(h) > 1e-9 * scale)) return {};
  return {static_cast<float>(nx / h), static_cast<float>(ny / (view.focal_x * h)), static_cast<float>(nz / (view.focal_y * h))};
}

// How a view is drawn: with smooth edges' fringes, and with each shape's glow, from the recording, packed above its colour;
// the frame's number varies the stipple, which a stroke's fringe leaves where it leaves out the stroke.
struct gather_options {
  bool smooth;
  bool glowing;
  uint32_t frame;
  std::array<uint16_t, 3> const *sun_disc{nullptr};                           // With time-of-day skies, how they colour the sun's disc.
};

void gather(view_drawing const &drawing, unsigned int const view_index, graphics::perspective_view const &view, gather_options const options,
            view_geometry &result) {
  /// Polygons and strokes are clipped here as the CPU renderer clips them, so that they fill the same pixels; points and
  /// discs, and polygons, that light no pixel of the view are left out, by the CPU renderer's own pixel rules, since
  /// something that lights none must not raise later artwork. Paint order counts only what the view draws. Fringes are
  /// found here by the CPU renderer's own code, and each follows its shape, as the CPU renderer draws it.
  result.clear();
  double const orientation{view.rear ? -1.0 : 1.0};
  std::vector<view_point> oriented;
  auto inside{[&](double const x, double const y){
    return x >= view.bounds.left && x < view.bounds.right && y >= view.bounds.top && y < view.bounds.bottom;
  }};
  // A point's square of whole pixels, as the CPU's detail point and the point shader place it.
  auto point_shows{[&](view_point const &p, double const footprint){
    if(p.x < 1.0) return false;
    auto const centre{graphics::project(view, p)};
    // The CPU renderer's own first test, which also keeps what follows within int's range.
    double const margin{std::max(1.0, view.pixel_scale)};
    if(centre.x + margin < view.bounds.left || centre.x - margin >= view.bounds.right || centre.y + margin < view.bounds.top || centre.y - margin >= view.bounds.bottom) return false;
    int const size{static_cast<int>(std::lround(graphics::detail_width(view, centre.depth, footprint)))};
    int const left{static_cast<int>(std::floor(centre.x)) - size / 2};
    int const top{static_cast<int>(std::floor(centre.y)) - size / 2};
    return left < view.bounds.right && left + size > view.bounds.left && top < view.bounds.bottom && top + size > view.bounds.top;
  }};
  struct projected_disc {
    graphics::projected_point centre;
    double radius;
  };
  // A disc's centre and radius on the view, unless the CPU renderer first leaves it out, as it does a disc whose radius
  // doesn't reach the view, even one whose centre truncates into it.
  auto disc_reach{[&](view_point const &p, double const diameter) -> std::optional<projected_disc> {
    if(p.x < 1.0) return std::nullopt;
    auto const centre{graphics::project(view, p)};
    double const radius{graphics::disc_radius(view, p.x, diameter)};
    if(centre.x + radius < view.bounds.left || centre.x - radius >= view.bounds.right || centre.y + radius < view.bounds.top || centre.y - radius >= view.bounds.bottom) return std::nullopt;
    return projected_disc{centre, radius};
  }};
  auto disc_shows{[&](projected_disc const &disc){
    auto const &[centre, radius]{disc};
    if(radius <= 0.5) return inside(std::trunc(centre.x), std::trunc(centre.y));
    if(view.bounds.left >= view.bounds.right || view.bounds.top >= view.bounds.bottom) return false;
    // The view's pixel centre nearest the disc's centre.
    double const x{std::clamp(std::floor(centre.x) + 0.5, view.bounds.left + 0.5, view.bounds.right - 0.5)};
    double const y{std::clamp(std::floor(centre.y) + 0.5, view.bounds.top + 0.5, view.bounds.bottom - 0.5)};
    return (x - centre.x) * (x - centre.x) + (y - centre.y) * (y - centre.y) <= radius * radius;
  }};
  // Whether a polygon's fan, clipped and oriented, fills a pixel by the CPU renderer's triangle rows.
  auto polygon_shows{[&](std::span<view_point const> const clipped){
    auto const a{graphics::project(view, clipped[0])};
    for(std::size_t i{1}; i + 1 < clipped.size(); ++i) {
      auto const b{graphics::project(view, clipped[i])};
      auto const c{graphics::project(view, clipped[i + 1])};
      if(std::abs(graphics::triangle_area(a, b, c)) < 1e-12) continue;
      auto const [top, bottom]{graphics::triangle_rows(view, a, b, c)};
      for(int y{top}; y < bottom; ++y) {
        auto const [first, last]{graphics::triangle_row(view, a, b, c, y)};
        if(first <= last) return true;
      }
    }
    return false;
  }};
  // Each pass starts with a cleared depth buffer, and so with no raise.
  unsigned int pass{0};
  uint32_t painted{0};
  bool after_stroke{false};                                                    // Whether the last that drew was a stroke.
  // The full-colour look's haze and sun lighting, as the recording sets them, from a new colour_target's.
  bool hazed{true};
  std::optional<graphics::sun_light> light;
  uint8_t glow{0};
  // A polygon's corners for its fringe, and the pixels a stroke's own walk lit, which its fringe leaves alone.
  std::vector<graphics::projected_point> corners;
  std::vector<uint64_t> lit;
  auto key{[](int const x, int const y){return static_cast<uint64_t>(static_cast<uint32_t>(y)) << 32 | static_cast<uint32_t>(x);}};
  for(auto const &command : drawing.recorded()) {
    if(auto const *const setting{std::get_if<view_drawing::haze>(&command)}) {
      hazed = setting->on;
      continue;
    }
    if(auto const *const setting{std::get_if<view_drawing::glow_level>(&command)}) {
      glow = setting->value;
      continue;
    }
    if(auto const *const setting{std::get_if<view_drawing::lighting>(&command)}) {
      light = setting->light;
      continue;
    }
    // Only sun lighting lights a shape, and only a face, so that everything else keeps its colour; but time-of-day skies
    // colour the sun, the one thing drawn without haze.
    uint32_t const plain{shading(!hazed && options.sun_disc ? *options.sun_disc : unlit, hazed)};
    if(std::holds_alternative<view_drawing::clear_depth>(command)) {
      ++pass;
      result.passes = pass + 1;
      painted = 0;
      after_stroke = false;
      continue;
    }
    auto const raise{[&](uint32_t const steps){return 1.0 + std::min(steps, maximum_order) * order_step;}};
    auto const bias{static_cast<float>(raise(painted))};
    // A billboard's artwork shares its reciprocal depth, or none, 0; nothing is drawn of a billboard behind the eye.
    auto anchored{[&](std::optional<double> const &surface_depth)->std::optional<double>{
      if(!surface_depth) return 0.0;
      double const anchor_depth{*surface_depth * orientation};
      if(anchor_depth < 1.0) return std::nullopt;
      return 1.0 / anchor_depth;
    }};
    // What the command is drawn as, if anything, in this view: a thin stroke is drawn as pixels.
    std::optional<drawn_shape> drawn;
    std::size_t before{0};
    std::size_t const fringes_before{result.fringes.size()};
    uint32_t steps{1};                                                         // Of paint order, if it draws.
    bool stroke{false};
    auto draw_as{[&](drawn_shape const shape){
      drawn = shape;
      before = result.size(shape);
    }};
    uint32_t const glow_bits{options.glowing ? uint32_t{glow} << 8 : 0u};
    // A fringe pixel passes the depth test as the CPU renderer's does, up to a part in 100,000 behind what is there: where
    // the depth there, a float, is at most the largest float at most that far behind, exactly where it is at most that.
    auto fringe_at{[&](graphics::colour_index const colour, uint32_t const fringe_shading){
      return [&result, &inside, colour, fringe_shading, glow_bits](int const x, int const y, double const reciprocal, double const coverage){
        if(!inside(x, y) || !(reciprocal > 0)) return;
        auto const weight{graphics::fringe_weight(colour, coverage)};
        if(weight == 0) return;
        double const reach{reciprocal * 1.00001};
        auto nearest{static_cast<float>(reach)};
        if(nearest > reach) nearest = std::nextafter(nearest, 0.0f);
        result.fringes.push_back({{static_cast<float>(x), static_cast<float>(y)}, static_cast<float>(reciprocal), nearest, static_cast<float>(weight) / 256.0f,
                                  colour | glow_bits, fringe_shading});
      };
    }};
    // A stroke's fringe, around the pixels its walk lit: those in the view the stipple keeps.
    auto stroke_fringe{[&](graphics::projected_point const &first, graphics::projected_point const &last, graphics::colour_index const colour){
      std::ranges::sort(lit);
      graphics::line_fringe(view, first, last, colour > 15, [&](int const x, int const y){return std::ranges::binary_search(lit, key(x, y));},
                            fringe_at(colour, plain));
    }};
    auto lights{[&](int const x, int const y, graphics::colour_index const colour){
      if(inside(x, y) && !(colour > 15 && stipple_drops(x, y, options.frame))) lit.push_back(key(x, y));
    }};
    std::visit([&](auto const &item){
      using item_type = std::remove_cvref_t<decltype(item)>;
      if constexpr(std::is_same_v<item_type, view_drawing::polygon>) {
        if(item.view != view_index) return;
        auto const anchor{anchored(item.surface_depth)};
        if(!anchor) return;
        draw_as(drawn_shape::polygon);
        oriented.clear();
        for(auto const &vertex : drawing.outline(item)) oriented.emplace_back(vertex.x * orientation, vertex.y, vertex.z);
        auto clipped{graphics::clip_polygon(view, oriented)};
        if(clipped.size() < 3) return;
        // Billboard artwork stays unlit; every other face is lit by its own plane, as the CPU renderer lights it.
        auto const normal{light && !item.surface_depth ? graphics::facing_normal(drawing.outline(item)) : std::nullopt};
        uint32_t const face{normal ? shading(graphics::face_light(*light, *normal), hazed) : plain};
        // The fringe goes round the polygon even where its fill lights no pixel, as the CPU renderer's does.
        if(options.smooth) {
          corners.clear();
          for(auto const &corner : clipped) {
            auto &projected{corners.emplace_back(graphics::project(view, corner))};
            if(item.surface_depth) projected.depth = *anchor;
          }
          graphics::polygon_fringe(view, corners, fringe_at(item.colour, face));
        }
        if(!polygon_shows(clipped)) return;
        auto const apex{graphics::project(view, clipped[0])};
        for(std::size_t i{1}; i + 1 < clipped.size(); ++i) {
          // The CPU leaves out a triangle of the fan with no area, which single precision may not see as having none.
          if(std::abs(graphics::triangle_area(apex, graphics::project(view, clipped[i]), graphics::project(view, clipped[i + 1]))) < 1e-12) continue;
          // Each triangle of the fan takes its own plane, as the CPU interpolates each across its own corners: a face
          // that animation has bent is not one plane.
          std::array<view_point, 3> const triangle{view_point{clipped[0]}, view_point{clipped[i]}, view_point{clipped[i + 1]}};
          auto const plane{depth_plane(triangle, view)};
          for(auto const &corner : triangle) {
            solid_vertex &added{result.polygons.emplace_back()};
            // Back into camera space, which the shader orients again.
            set(added.position, view_point{corner.x * orientation, corner.y, corner.z});
            std::ranges::copy(plane, added.plane);
            added.anchor = static_cast<float>(*anchor);
            added.bias = bias;
            added.colour = item.colour | glow_bits;
            added.shading = face;
          }
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::line>) {
        if(item.view != view_index) return;
        auto const anchor{anchored(item.surface_depth)};
        if(!anchor) return;
        view_point a{item.from.x * orientation, item.from.y, item.from.z};
        view_point b{item.to.x * orientation, item.to.y, item.to.z};
        draw_as(drawn_shape::line);
        stroke = true;
        if(!after_stroke) steps = stroke_steps;
        auto const stroke_bias{static_cast<float>(raise(painted + steps - 1))};
        if(!graphics::clip_stroke(view, a, b)) return;
        auto first{graphics::project(view, a)};
        auto last{graphics::project(view, b)};
        if(item.surface_depth) first.depth = last.depth = *anchor;
        double const maximum_width{std::max(graphics::detail_width(view, first.depth), graphics::detail_width(view, last.depth))};
        lit.clear();
        if(maximum_width <= 1.0) {
          // A thin stroke is the CPU renderer's walk, made here in double precision as the CPU makes it: a stroke clipped
          // at two opposite edges of the view spans a whole number of pixels, so every point of its walk falls on a
          // pixel's edge, where single precision would round the whole walk a step along.
          draw_as(drawn_shape::polygon);
          graphics::walk_thin_stroke(first, last, [&](int const x, int const y, double const reciprocal){
            if(!inside(x, y)) return;
            if(options.smooth) lights(x, y, item.colour);
            // The pixel as a square face at oriented depth 2, inside the clip volume, drawn at the walk's depth.
            for(auto const &[across, down] : std::array<std::pair<int, int>, 6>{{{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}}) {
              solid_vertex &added{result.polygons.emplace_back()};
              set(added.position, view_point{2.0 * orientation, (view.centre_x - (x + across)) * 2.0 / view.focal_x, (view.centre_y - (y + down)) * 2.0 / view.focal_y});
              added.anchor = static_cast<float>(reciprocal);
              added.bias = stroke_bias;
              added.colour = item.colour | glow_bits;
              added.shading = plain;
            }
          });
          if(options.smooth) stroke_fringe(first, last, item.colour);
          return;
        }
        // A wide stroke with no length is a detail point, which has no fringe.
        if(options.smooth && std::abs(last.x - first.x) + std::abs(last.y - first.y) >= 1e-8) {
          graphics::wide_stroke(view, first, last, maximum_width, [&](int const x, int const y, double){lights(x, y, item.colour);});
          stroke_fringe(first, last, item.colour);
        }
        a.x *= orientation;
        b.x *= orientation;
        for(auto const &[end, side] : std::array<std::pair<float, float>, 6>{{{-1, -1}, {-1, 1}, {1, 1}, {-1, -1}, {1, 1}, {1, -1}}}) {
          line_vertex &added{result.lines.emplace_back()};
          set(added.position, end < 0 ? a : b);
          set(added.other, end < 0 ? b : a);
          added.corner[0] = end;
          added.corner[1] = side;
          added.anchor = static_cast<float>(*anchor);
          added.bias = stroke_bias;
          added.colour = item.colour | glow_bits;
          added.shading = plain;
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::point>) {
        if(item.view != view_index) return;
        draw_as(drawn_shape::point);
        if(!point_shows({item.position.x * orientation, item.position.y, item.position.z}, item.footprint_scale)) return;
        for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}}) {
          point_vertex &added{result.points.emplace_back()};
          set(added.position, item.position);
          added.corner[0] = x;
          added.corner[1] = y;
          added.footprint = static_cast<float>(item.footprint_scale);
          added.bias = bias;
          added.colour = item.colour | glow_bits;
          added.shading = plain;
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::disc> || std::is_same_v<item_type, view_drawing::ball>) {
        // A ball is a disc with no billboard depth, lit as a sphere by sun lighting.
        if(item.view != view_index) return;
        std::optional<double> anchor{0.0};
        if constexpr(std::is_same_v<item_type, view_drawing::disc>) anchor = anchored(item.surface_depth);
        if(!anchor) return;
        bool const sphere{std::is_same_v<item_type, view_drawing::ball> && light};
        draw_as(drawn_shape::disc);
        view_point const centre{item.centre.x * orientation, item.centre.y, item.centre.z};
        // A disc's fringe, which a ball takes lit at its centre, follows any disc that reaches the view and is over a
        // pixel's radius, as the CPU renderer's does, even where the disc itself lights no pixel.
        auto const reach{disc_reach(centre, item.diameter)};
        if(options.smooth && reach && reach->radius > 0.5) {
          auto projected{reach->centre};
          if(*anchor > 0) projected.depth = *anchor;
          uint32_t const fringe_shading{sphere ? shading(graphics::face_light(*light, view_point{view.rear ? 1.0 : -1.0, 0, 0}), hazed) : plain};
          graphics::disc_fringe(view, projected, reach->radius, fringe_at(item.colour, fringe_shading));
        }
        if(!reach || !disc_shows(*reach)) return;
        for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}}) {
          disc_vertex &added{result.discs.emplace_back()};
          set(added.position, item.centre);
          added.corner[0] = x;
          added.corner[1] = y;
          added.diameter = static_cast<float>(item.diameter);
          added.anchor = static_cast<float>(*anchor);
          added.bias = bias;
          added.colour = item.colour | glow_bits;
          added.shading = plain;
          added.light[3] = 0;
          if(sphere) {
            added.light[0] = static_cast<float>(light->direction.x);
            added.light[1] = static_cast<float>(light->direction.y);
            added.light[2] = static_cast<float>(light->direction.z);
            added.light[3] = static_cast<float>(light->brightest);
            for(unsigned int channel{0}; channel != 3; ++channel) {
              added.ambient[channel] = static_cast<float>(light->ambient[channel]);
              added.diffuse[channel] = static_cast<float>(light->diffuse[channel]);
            }
          }
        }
      } else if constexpr(std::is_same_v<item_type, view_drawing::flat_point>) {
        if(item.view != view_index) return;
        draw_as(drawn_shape::star);
        result.stars.push_back({{static_cast<float>(item.position.x), static_cast<float>(item.position.y)}, item.colour});
      }
    }, command);
    if(!drawn) continue;
    bool const filled{result.size(*drawn) != before};
    bool const fringed{result.fringes.size() != fringes_before};
    if(glow_bits != 0 && (filled || fringed)) result.glows = true;
    // Stars are drawn without depth, so take no part in paint order; nor do fringes, which leave depth as it was.
    if(*drawn != drawn_shape::star && filled) {
      painted += steps;
      after_stroke = stroke;
    }
    result.extend(*drawn, pass, before);
    result.extend(drawn_shape::fringe, pass, fringes_before);
  }
}

// Each of `puffs` that may reach the view and lies nearer than `fade_end`, farthest first, over the pixels its box in
// camera space covers, cut at the near plane; one around the eye covers the whole view. `fill` sets the rest of each of
// a puff's six corners.
template<typename puff_type, typename vertex_type, typename fill_type>
void gather_puffs(std::span<puff_type const> const puffs, double const fade_end, graphics::perspective_view const &view, maths::rotation const &rotation,
                  std::vector<vertex_type> &result, fill_type &&fill) {
  result.clear();
  auto const &bounds{view.bounds};
  double const orientation{view.rear ? -1.0 : 1.0};
  double constexpr near_plane{1.0};
  struct placed {
    double order;
    std::size_t index;
    std::array<float, 4> rect;
  };
  std::vector<placed> order;
  for(std::size_t index{0}; index != puffs.size(); ++index) {
    auto const &puff{puffs[index]};
    double const distance{puff.offset.length()};
    if(distance - puff.radius > fade_end) continue;
    view_point const centre{puff.centre.x * orientation, puff.centre.y, puff.centre.z};
    // The ellipsoid's reach along each camera axis, upright in the world: its radius across and radius * squash up.
    std::array<double, 3> reach{};
    for(unsigned int axis{0}; axis != 3; ++axis) {
      auto const &row{rotation.rows[axis]};
      reach[axis] = std::hypot(row.x * puff.radius, row.y * puff.radius, row.z * puff.radius * puff.squash) / 32768.0;
    }
    if(centre.x + reach[0] <= near_plane) continue;
    // Its box beyond the near plane is a box, whose corners bound what the view shows of it.
    double const front{std::max(centre.x - reach[0], near_plane)};
    auto left{static_cast<double>(bounds.right)};
    auto top{static_cast<double>(bounds.bottom)};
    auto right{static_cast<double>(bounds.left)};
    auto bottom{static_cast<double>(bounds.top)};
    for(unsigned int corner{0}; corner != 8; ++corner) {
      view_point const point{(corner & 1u) != 0 ? centre.x + reach[0] : front, centre.y + ((corner & 2u) != 0 ? reach[1] : -reach[1]),
                             centre.z + ((corner & 4u) != 0 ? reach[2] : -reach[2])};
      auto const projected{graphics::project(view, point)};
      left = std::min(left, projected.x);
      right = std::max(right, projected.x);
      top = std::min(top, projected.y);
      bottom = std::max(bottom, projected.y);
    }
    left = std::max(std::floor(left), static_cast<double>(bounds.left));
    top = std::max(std::floor(top), static_cast<double>(bounds.top));
    right = std::min(std::ceil(right), static_cast<double>(bounds.right));
    bottom = std::min(std::ceil(bottom), static_cast<double>(bounds.bottom));
    if(left >= right || top >= bottom) continue;
    std::array<float, 4> const rect{static_cast<float>(left), static_cast<float>(top), static_cast<float>(right), static_cast<float>(bottom)};
    order.push_back({graphics::draw_order(puff), index, rect});
  }
  std::ranges::sort(order, [](placed const &lhs, placed const &rhs){
    return lhs.order != rhs.order ? lhs.order > rhs.order : lhs.index < rhs.index;
  });
  result.reserve(order.size() * 6);
  for(auto const &[key, index, rect] : order) {
    for(auto const &[x, y] : std::array<std::pair<float, float>, 6>{{{0, 0}, {1, 0}, {1, 1}, {0, 0}, {1, 1}, {0, 1}}}) {
      vertex_type &added{result.emplace_back()};
      std::ranges::copy(rect, added.rect);
      added.corner[0] = x;
      added.corner[1] = y;
      fill(added, puffs[index]);
    }
  }
}

void gather_vapour(graphics::prop_vapour_frame const &details, std::vector<vapour_vertex> &result) {
  /// The same corners serve every view, each orienting them for itself
  result.clear();
  result.reserve(details.triangles.size());
  for(auto const &corner : details.triangles) {
    bool const disc{corner.kind == graphics::prop_vapour_frame::part::disc};
    auto const &colour{disc ? details.disc : details.vapour};
    auto const &rim{disc ? details.tips : details.vapour};
    vapour_vertex &added{result.emplace_back()};
    set(added.position, corner.position);
    added.local[0] = static_cast<float>(corner.across);
    added.local[1] = static_cast<float>(corner.up);
    added.alpha = static_cast<float>(corner.alpha);
    added.colour[0] = colour.red;
    added.colour[1] = colour.green;
    added.colour[2] = colour.blue;
    added.rim[0] = rim.red;
    added.rim[1] = rim.green;
    added.rim[2] = rim.blue;
    added.kind = disc ? 0.0f : 1.0f;
  }
}

void gather_clouds(graphics::cloud_frame const &clouds, graphics::perspective_view const &view, maths::rotation const &rotation,
                   std::vector<cloud_vertex> &result) {
  gather_puffs(std::span{clouds.puffs}, clouds.fade_end, view, rotation, result, [](cloud_vertex &added, graphics::cloud_frame::puff const &puff){
    set(added.offset, puff.offset);
    added.shape[0] = static_cast<float>(puff.radius);
    added.shape[1] = static_cast<float>(puff.squash);
    added.shape[2] = static_cast<float>(puff.density);
    added.shape[3] = static_cast<float>(puff.seed);
    added.layer[0] = static_cast<float>(puff.base);
    added.layer[1] = static_cast<float>(puff.top);
  });
}

void gather_smoke(graphics::smoke_frame const &smoke, graphics::perspective_view const &view, maths::rotation const &rotation,
                  std::vector<smoke_vertex> &result) {
  gather_puffs(std::span{smoke.puffs}, smoke.fade_end, view, rotation, result, [](smoke_vertex &added, graphics::smoke_frame::puff const &puff){
    set(added.offset, puff.offset);
    added.shape[0] = static_cast<float>(puff.radius);
    added.shape[1] = static_cast<float>(puff.squash);
    added.shape[2] = static_cast<float>(puff.density);
    added.shape[3] = static_cast<float>(puff.seed);
    for(unsigned int channel{0}; channel != 3; ++channel) added.colour[channel] = static_cast<float>(puff.colour[channel]);
  });
}

} // anonymous namespace

world_renderer::world_renderer(gl_context &context) :
  context{context} {
  current const made_current{context};
  api = load_gl(context.loader());
  GLint major{0};
  GLint minor{0};
  api.GetIntegerv(gl::major_version, &major);
  api.GetIntegerv(gl::minor_version, &minor);
  auto text{[this](GLenum const name){
    auto const *const value{reinterpret_cast<char const *>(api.GetString(name))};
    return std::string{value ? value : "unknown"};
  }};
  description = text(gl::renderer) + ", OpenGL " + text(gl::version);
  if(major < 3 || (major == 3 && minor < 3)) throw std::runtime_error{"the GPU renderer needs OpenGL 3.3, but " + description + " is older"};
  try {
    for(unsigned int kind{0}; kind != shader_count; ++kind) {
      auto const &source{sources[kind]};
      GLuint const vertex{compile(api, gl::vertex_shader, common_source, source.vertex)};
      GLuint const fragment{compile(api, gl::fragment_shader, fragment_common, source.fragment, source.sky ? sky_source : std::string_view{""})};
      GLuint const id{api.CreateProgram()};
      programs[kind].id = id;
      api.AttachShader(id, vertex);
      api.AttachShader(id, fragment);
      for(unsigned int index{0}; index != source.attributes.size() && source.attributes[index]; ++index) api.BindAttribLocation(id, index, source.attributes[index]);
      api.BindFragDataLocation(id, 0, "result");
      api.BindFragDataLocation(id, 1, "glow_result");
      api.BindFragDataLocation(id, 2, "surface_depth");
      api.BindFragDataLocation(id, 3, "surface_colour");
      api.BindFragDataLocation(id, 4, "order_result");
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
    if(frame_finisher::possible(major)) {
      try {
        finisher = std::make_unique<frame_finisher>(api, major);
      } catch(std::exception const &error) {
        finishing_problem = error.what();
        static_cast<void>(api.GetError());
      }
    } else {
      finishing_problem = "finishing frames on the GPU needs OpenGL 4.0 here, but " + description + " is older";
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
  cloud_framebuffer = 0;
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
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(depths ? gl::r32f : orders ? gl::r32ui : gl::r8), static_cast<GLsizei>(target.width), static_cast<GLsizei>(target.height), 0,
                 orders ? gl::red_integer : gl::red, depths ? gl::float_type : orders ? gl::unsigned_int_type : gl::unsigned_byte_type, nullptr);
  if(!orders) api.BindTexture(gl::texture_2d, outputs[depth_output]);
  api.ActiveTexture(gl::texture0);
  attach_output(kind);
  check_gl(api, "sizing the GPU renderer's extra outputs");
}

void world_renderer::attach_output(output_kind const kind) {
  /// Beside the colour of the target and the blending target, and glow beside the fringe and cloud targets' too; the
  /// order output beside the blending target's alone
  for(GLuint const drawn : {framebuffer, work_framebuffer, fringe_framebuffer, cloud_framebuffer}) {
    if(drawn == 0 || ((drawn == fringe_framebuffer || drawn == cloud_framebuffer) && kind != glow_output)) continue;
    if(kind == order_output && drawn != work_framebuffer) continue;
    api.BindFramebuffer(gl::framebuffer, drawn);
    api.FramebufferTexture2D(gl::framebuffer, gl::colour_attachment0 + kind, gl::texture_2d, outputs[kind], 0);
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
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::rgba32f), width, height, 0, gl::rgba, gl::float_type, nullptr);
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
  api.TexImage2D(gl::texture_2d, 0, static_cast<GLint>(gl::rgba32f), static_cast<GLsizei>(target.width), static_cast<GLsizei>(target.height), 0, gl::rgba,
                 gl::float_type, nullptr);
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
    std::array<GLenum, output_count> const attachments{
      gl::colour_attachment0,
      drawn && frame.glow ? gl::colour_attachment1 : gl::none,
      drawn && depths && surface_depth ? gl::colour_attachment0 + depth_output : gl::none,
      drawn && indices ? gl::colour_attachment0 + index_output : gl::none,
      drawn && smooth ? gl::colour_attachment0 + order_output : gl::none,
    };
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
  api.ClearDepth(0.0);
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
  view_geometry geometry;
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
    auto upload{[&](shader_kind const kind, auto const &vertices){
      api.BindBuffer(gl::array_buffer, buffers[kind]);
      api.BufferData(gl::array_buffer, static_cast<GLsizeiptr>(vertices.size() * sizeof(vertices[0])), vertices.empty() ? nullptr : vertices.data(), gl::stream_draw);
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
      api.Clear(gl::depth_buffer_bit);
      // The depth output is cleared with depth, as the CPU renderer clears its depth buffer, and the order output with it.
      if(depths) {
        draw_outputs(true, true);
        std::array<GLfloat, 4> constexpr none{};
        api.ClearBufferfv(gl::colour, static_cast<GLint>(depth_output), none.data());
        if(smooth) {
          std::array<GLuint, 4> constexpr first{};
          api.ClearBufferuiv(gl::colour, static_cast<GLint>(order_output), first.data());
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
        if(smooth) api.Uniform1ui(programs[kind].order, index);
        api.BindVertexArray(arrays[kind]);
        api.DrawArrays(kind == star_shader ? gl::points : gl::triangles, run.first, run.count);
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
          api.Uniform1ui(programs[fringe_shader].order, index);
          api.DrawArrays(gl::points, run.first, run.count);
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
  auto add{[&](unsigned int const buffer, GLenum const format, GLenum const type, unsigned int const bytes, std::byte *const destination,
               graphics::clip_rectangle const &bounds){
    auto const offset{(static_cast<std::size_t>(bounds.top) * frame.size.width + static_cast<unsigned int>(bounds.left)) * bytes};
    plan.reads.push_back({buffer, gl::colour_attachment0 + buffer, format, type, bytes, bounds, destination, offset});
  }};
  auto each_view{[&](unsigned int const buffer, GLenum const format, GLenum const type, unsigned int const bytes, void *const destination){
    for(auto const &view : frame.views) {
      auto const &bounds{view.bounds};
      if(bounds.right <= bounds.left || bounds.bottom <= bounds.top) continue;
      add(buffer, format, type, bytes, static_cast<std::byte *>(destination), bounds);
    }
  }};
  each_view(0, gl::rgba, gl::unsigned_byte_type, 4, output.pixels.data());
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
  api.PixelStorei(gl::pack_row_length, static_cast<GLint>(plan.size.width));
  api.BindFramebuffer(gl::framebuffer, framebuffer);
  for(auto const &read : plan.reads) {
    api.ReadBuffer(read.attachment);
    api.PixelStorei(gl::pack_alignment, read.bytes == 4 ? 4 : 1);
    auto const &bounds{read.bounds};
    auto *const first{(slot ? slot->copies[read.buffer].data() : read.destination) + read.offset};
    api.ReadPixels(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, read.format, read.type, first);
  }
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
  finisher->read(output);
}

} // namespace corncob::gpu
