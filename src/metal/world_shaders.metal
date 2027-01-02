// The Metal world renderer's shaders: src/gpu/world_renderer.cpp's OpenGL shaders, line for line, in the Metal shading
// language. Rows run downwards from the first in memory, as there, so a clip position's y is negated: Metal's normalised
// y runs upwards. Tables the OpenGL shaders read as textures are buffers here, read by index.
//
// FETCH, which the renderer defines as 1 or 0, says whether the GPU lets a fragment read what is in its target. Where it
// does not, as in the iOS Simulator, the fringes read a copy of the target and the smoke layer is blended by the pipeline.
#include <metal_stdlib>
using namespace metal;

// Must match src/metal/world_renderer.mm's view_uniforms.
struct view_uniforms {
  float4 frame_size;                                                           // xy
  float4 lens;                                                                 // the view's centre and focal lengths
  float4 palette[16];
  float4 base[16];
  float4 horizon;                                                              // xyz
  float4 haze_colour;                                                          // xyz
  float4 extent;                                                               // the view's first column, the one past its last, and its top row
  float4 sun;                                                                  // xyz
  float4 sun_glow;                                                             // xyz
  float4 sun_band;                                                             // xyz
  float4 axes[3];                                                              // the camera's rows: the world's axes in camera space
  float rear;
  float pixel_scale;
  float haze_scale;
  float sun_low;
  float eye_height;
  uint frame;
  uint full_colour;
  uint haze;
  uint linear_light;
  uint skies;
  uint haze_steps;
  uint padding;
};

// Must match src/metal/world_renderer.mm's ground_uniforms.
struct ground_uniforms {
  float4 block;                                                                // xy
  float4 eye;                                                                  // xyz
  float4 amounts;
  float4 warm;
  float4 cool;
  float4 ripples;
  float4 light;
  float4 ambient;
  float4 diffuse;
  float4 colour;
  float4 fade;                                                                 // xy
  float relief;
  float brightest;
  uint on;
  uint padding;
};

// Must match src/metal/world_renderer.mm's puff_uniforms: the clouds', the smoke's or the veil's.
struct puff_uniforms {
  float4 light;
  float4 ambient;
  float4 diffuse;
  float4 colour;
  float4 fade;                                                                 // xy
  float brightest;
  float opacity;
  float clear_distance;
  float ground;
  float see_through;
  float padding[3];
};

// The vertices src/gpu/view_geometry.h gathers.
struct solid_vertex {
  packed_float3 position;
  packed_float3 plane;
  float anchor;
  float bias;
  uint colour;
  uint shading;
};
struct line_vertex {
  packed_float3 position;
  packed_float3 other;
  packed_float2 corner;
  float anchor;
  float bias;
  uint colour;
  uint shading;
};
struct point_vertex {
  packed_float3 position;
  packed_float2 corner;
  float footprint;
  float bias;
  uint colour;
  uint shading;
};
struct disc_vertex {
  packed_float3 position;
  packed_float2 corner;
  float diameter;
  float anchor;
  float bias;
  uint colour;
  uint shading;
  packed_float4 light;
  packed_float3 ambient;
  packed_float3 diffuse;
};
struct star_vertex {
  packed_float2 pixel;
  uint colour;
};
struct fringe_vertex {
  packed_float2 pixel;
  float depth;
  float nearest;
  float weight;
  uint colour;
  uint shading;
};
struct cloud_vertex {
  packed_float4 rect;
  packed_float2 corner;
  packed_float3 offset;
  packed_float4 shape;
  packed_float2 layer;
};
struct vapour_vertex {
  packed_float3 position;
  packed_float2 local;
  float alpha;
  packed_float3 colour;
  packed_float3 rim;
  float kind;
};
struct smoke_vertex {
  packed_float4 rect;
  packed_float2 corner;
  packed_float3 offset;
  packed_float4 shape;
  packed_float3 colour;
};

// What a fragment shader reads besides its inputs.
struct tables {
  constant view_uniforms *u;
  device const uchar4 *effects;                                                // the palette effects' levels, a channel each
  device const ushort *haze_weights;
  device const uchar4 *sky;                                                    // the sky's colours by elevation
  device const int *splits;                                                    // where the horizon splits each of the view's rows
  device const ushort *linear_levels;
};

// Camera space has x ahead, y left and z up; the mirror reverses depth only.
float3 orient(float3 p, float rear) {return float3(p.x * rear, p.y, p.z);}
float2 screen(float3 p, float4 lens) {return float2(lens.x - p.y * lens.z / p.x, lens.y - p.z * lens.w / p.x);}
// A pixel position at depth x, as clip coordinates whose w is that depth; the near plane is at x = 1.
float4 place(float2 s, float x, float2 frame_size) {return float4((2.0 * s.x / frame_size.x - 1.0) * x, -(2.0 * s.y / frame_size.y - 1.0) * x, 1.0, x);}
// A point of camera space, as polygon and vapour corners are placed.
float4 project(float3 p, float4 lens, float2 frame_size) {
  return float4(2.0 * (lens.x * p.x - p.y * lens.z) / frame_size.x - p.x, -(2.0 * (lens.y * p.x - p.z * lens.w) / frame_size.y - p.x), 1.0, p.x);
}
// A pixel's centre, at no depth.
float4 pixel_centre(float2 pixel, float2 frame_size) {
  float2 at = 2.0 * (pixel + 0.5) / frame_size - 1.0;
  return float4(at.x, -at.y, 0.0, 1.0);
}
// The CPU renderer's width for a detail point or stroke at a reciprocal depth.
float detail_width(float reciprocal, float footprint, constant view_uniforms &u) {return clamp(50.0 * footprint * u.lens.z * reciprocal, 1.0, max(1.0, u.pixel_scale));}

constant uint hazed = 1u << 30;

// The outputs beside the colour: glow out of 255; the reciprocal depth and palette index, as the CPU renderer's depth
// buffer and indexed frame keep them; and while smooth edges are on, where the shape that drew the pixel comes in its
// pass's paint order: its run's part, and the rest from its colour's top 16 bits.
struct world_out {
  float4 colour [[color(0)]];
  float4 glow [[color(1)]];
  float depth [[color(2)]];
  float index [[color(3)]];
  uint order [[color(4)]];
};
struct world_depth_out {
  float4 colour [[color(0)]];
  float4 glow [[color(1)]];
  float depth [[color(2)]];
  float index [[color(3)]];
  uint order [[color(4)]];
  float fragment_depth [[depth(any)]];
};

void surface(thread world_out &out, float reciprocal, uint colour) {
  out.depth = reciprocal;
  out.index = float(colour & 15u) / 255.0;
}

// Stippled colours cover about half their pixels, as the CPU renderer's random test does.
bool stippled(uint colour, float2 spot, uint frame) {
  if((colour & 255u) < 16u) return false;
  uint2 p = uint2(spot);
  uint h = p.x * 0x8da6b343u ^ p.y * 0xd8163841u ^ frame * 0xcb1ab31fu;
  h ^= h >> 15u;
  h *= 0x2c1b3c6du;
  h ^= h >> 12u;
  return (h & 1u) == 0u;
}

// Haze's weight out of 256 along the pixel's ray, as colour_target::haze_at measures it.
uint haze_weight(thread tables const &t, float2 spot, float reciprocal) {
  float2 ray = (spot - t.u->lens.xy) / t.u->lens.zw;
  float step = sqrt(1.0 + dot(ray, ray)) / reciprocal * t.u->haze_scale;
  return step < float(t.u->haze_steps) ? uint(t.haze_weights[int(step)]) : 256u;
}

// Levels shown through the palette's effects.
float3 effected_levels(thread tables const &t, uint3 at) {
  return float3(float(t.effects[at.r].r), float(t.effects[at.g].g), float(t.effects[at.b].b)) / 255.0;
}

// Lit as `shading` says, then veiled by haze along the pixel's ray, then shown through the palette's effects.
float4 coloured(thread tables const &t, float2 spot, uint colour, float reciprocal, uint shading) {
  if(t.u->full_colour == 0u) return t.u->palette[colour & 15u];
  uint3 value = uint3(t.u->base[colour & 15u].rgb);
  uint3 scale = uint3(shading, shading >> 10u, shading >> 20u) & 1023u;
  value = min((value * scale + 128u) >> 8u, uint3(255u));
  if(t.u->haze != 0u && (shading & hazed) != 0u) {
    uint weight = haze_weight(t, spot, reciprocal);
    value = (value * (256u - weight) + uint3(t.u->haze_colour.rgb) * weight + 128u) >> 8u;
  }
  return float4(effected_levels(t, value), 1.0);
}

// How strongly the pixel glows, out of 255, as colour_target::mark_glow measures it: its shape's glow, fading into haze.
float glow_of(thread tables const &t, float2 spot, uint colour, float reciprocal, uint shading) {
  uint strength = (colour >> 8u) & 255u;
  if(strength == 0u) return 0.0;
  uint weight = t.u->full_colour != 0u && t.u->haze != 0u && (shading & hazed) != 0u ? haze_weight(t, spot, reciprocal) : 0u;
  return float((strength * (256u - weight)) >> 8u);
}

// The pixel's colour, in linear light while smooth edges blend, with its coverage as alpha, and its glow.
float4 presented(thread tables const &t, float4 colour, float coverage) {
  if(t.u->linear_light == 0u) return colour;
  int3 level = int3(colour.rgb * 255.0 + 0.5);
  return float4(float(t.linear_levels[level.r]), float(t.linear_levels[level.g]), float(t.linear_levels[level.b]), coverage);
}
void present(thread world_out &out, thread tables const &t, float4 colour, float strength, float coverage) {
  out.glow = float4(strength / 255.0, 0.0, 0.0, coverage);
  out.colour = presented(t, colour, coverage);
}

world_depth_out with_depth(world_out out, float depth) {
  world_depth_out result;
  result.colour = out.colour;
  result.glow = out.glow;
  result.depth = out.depth;
  result.index = out.index;
  result.order = out.order;
  result.fragment_depth = depth;
  return result;
}

// A shape's pixel, unless stippled out.
bool shade(thread world_depth_out &result, thread tables const &t, float2 spot, uint colour, float reciprocal, float bias, uint shading, uint order) {
  if(stippled(colour, spot, t.u->frame)) return false;
  world_out out;
  present(out, t, coloured(t, spot, colour, reciprocal, shading), glow_of(t, spot, colour, reciprocal, shading), 1.0);
  surface(out, reciprocal, colour);
  out.order = order + (colour >> 16u);
  result = with_depth(out, min(reciprocal * bias, 1.0));
  return true;
}

// The sky behind a pixel: the horizon divides the view as the CPU renderer's background() divides each row.
float height_at(constant view_uniforms &u, float x, float y) {
  return u.horizon.x * u.rear - u.horizon.z * (y - u.lens.y) / u.lens.w - u.horizon.y * (x - u.lens.x) / u.lens.z;
}
// The ray's elevation at a pixel's corner, as its step in the sky's colours, in 1/65536ths, within the horizon's side.
int elevation(constant view_uniforms &u, float x, float y, int2 side) {
  float2 ray = (float2(x, y) - u.lens.xy) / u.lens.zw;
  return clamp(int((height_at(u, x, y) / sqrt(1.0 + dot(ray, ray)) + 1.0) * 4096.0 * 65536.0 + 32768.0), side.x, side.y);
}
// Levels shown through the palette's effects, as coloured() shows them.
float4 shown(thread tables const &t, float3 value) {
  return float4(effected_levels(t, uint3(int3(clamp(floor(value + 0.5), 0.0, 255.0)))), 1.0);
}
// The camera-space ray through the centre of the pixel whose corner is p.
float3 ray_through(constant view_uniforms &u, float2 p) {return normalize(float3(u.rear, (u.lens.x - p.x - 0.5) / u.lens.z, (u.lens.y - p.y - 0.5) / u.lens.w));}
// How far a low sun warms the sky along a ray towards the band along the horizon beneath it, and towards its glow.
float2 warmth(thread tables const &t, float3 ray, bool above) {
  constant view_uniforms &u = *t.u;
  float3 horizon = u.horizon.xyz;
  float3 sun = u.sun.xyz;
  float rise = dot(ray, horizon);
  float3 level_ray = ray - rise * horizon;
  float3 level_sun = sun - dot(sun, horizon) * horizon;
  float across = clamp(dot(level_ray, level_sun) / max(length(level_ray) * length(level_sun), 1e-6), -1.0, 1.0);
  float band = 0.7 * exp(-max(rise, 0.0) / 0.15) * (0.2 + 0.8 * pow(0.5 + 0.5 * across, 3.0));
  float towards = dot(ray, sun);
  float aureole = 0.6 * exp((towards - 1.0) * 20.0) + 0.3 * exp((towards - 1.0) * 4.0);
  float share = 1.0;
  if(!above) {
    float step = u.eye_height / max(-rise, 1e-6) * u.haze_scale;
    share = step < float(u.haze_steps) ? float(t.haze_weights[int(step)]) / 256.0 : 1.0;
  }
  return clamp(float2(band, aureole) * u.sun_low * share, 0.0, 1.0);
}
// Levels before the palette's effects warmed by warmth()'s band and glow, in linear light.
float3 warmed(constant view_uniforms &u, float3 value, float2 warm) {
  if(warm.x > 0.0 || warm.y > 0.0) {
    float3 light = mix(pow(value / 255.0, float3(2.2)), pow(u.sun_band.rgb / 255.0, float3(2.2)), warm.x);
    value = pow(mix(light, pow(u.sun_glow.rgb / 255.0, float3(2.2)), warm.y), float3(1.0 / 2.2)) * 255.0;
  }
  return value;
}
// The sky or ground behind the pixel, and in side_colour the palette's, as the indexed frame keeps it.
float4 background(thread tables const &t, float2 spot, thread uint &side_colour) {
  constant view_uniforms &u = *t.u;
  float2 p = floor(spot);
  if(u.full_colour == 0u) {
    side_colour = height_at(u, p.x, p.y) >= 0.0 ? 11u : 2u;
    return u.palette[side_colour];
  }
  int x = int(p.x);
  int row = int(p.y) - int(u.extent.z);
  int split = t.splits[row];
  int boundary = split >> 1;
  bool before = x < boundary;
  bool above = before == ((split & 1) != 0);
  side_colour = above ? 11u : 2u;
  if(u.haze == 0u) return u.palette[side_colour];
  int first = before ? int(u.extent.x) : boundary;
  int last = before ? boundary : int(u.extent.y);
  int2 side = above ? int2(4096 << 16, 8192 << 16) : int2(0, (4096 << 16) - 1);
  int start = first + (x - first) / 16 * 16;
  int end = min(last, start + 16);
  int from = elevation(u, float(start), p.y, side);
  int change = elevation(u, float(end), p.y, side) - from;
  int step = (change < 0 ? -1 : 1) * (abs(change) / (end - start));
  int at = (from + step * (x - start)) >> 16;
  float4 colour = float4(t.sky[at]) / 255.0;
  if(u.skies == 0u) return colour;
  return shown(t, warmed(u, floor(colour.rgb * 255.0 + 0.5), warmth(t, ray_through(u, p), above)));
}

tables make_tables(constant view_uniforms &u, device const uchar4 *effects, device const ushort *haze_weights, device const uchar4 *sky, device const int *splits,
                   device const ushort *linear_levels) {
  tables t;
  t.u = &u;
  t.effects = effects;
  t.haze_weights = haze_weights;
  t.sky = sky;
  t.splits = splits;
  t.linear_levels = linear_levels;
  return t;
}
#define TABLES constant view_uniforms &u [[buffer(0)]], device const uchar4 *effects [[buffer(1)]], device const ushort *haze_weights [[buffer(2)]], \
  device const uchar4 *sky [[buffer(3)]], device const int *splits [[buffer(4)]], device const ushort *linear_levels [[buffer(5)]]
#define MAKE_TABLES make_tables(u, effects, haze_weights, sky, splits, linear_levels)

// One triangle over the whole frame, which the scissor limits to a view.
struct fullscreen_out {
  float4 position [[position]];
};
vertex fullscreen_out fullscreen_vertex(uint id [[vertex_id]]) {
  fullscreen_out out;
  out.position = float4(float((id & 1u) * 4u) - 1.0, float((id & 2u) * 2u) - 1.0, 0.0, 1.0);
  return out;
}

// A lattice point's value, -1 to 1, the same for the same point of the world in every frame.
float ground_lattice(int2 point, uint wrap, uint seed) {
  uint2 v = uint2(point) & uint2(wrap - 1u);
  uint h = v.x * 0x8da6b343u ^ v.y * 0xd8163841u ^ seed * 0xcb1ab31fu;
  h ^= h >> 16u;
  h *= 0x7feb352du;
  h ^= h >> 15u;
  h *= 0x846ca68bu;
  h ^= h >> 16u;
  return float(h >> 8u) / 8388607.5 - 1.0;
}
float cell_size(int level) {return 1.28 * exp2(float(level));}
// Smooth value noise on a lattice of 2^level units at `local` metres into the eye's block: its value, and its slope.
float3 ground_noise(constant ground_uniforms &g, int level, float2 local, uint seed) {
  float cell = cell_size(level);
  int2 block = int2(g.block.xy);
  int2 origin = level >= 0 ? block * (1024 >> level) : block * (1024 << -level);
  uint wrap = 1u << uint(25 - level);
  float2 q = local / cell;
  float2 f = floor(q);
  int2 c = origin + int2(f);
  float2 s0 = q - f;
  float2 s = s0 * s0 * s0 * (s0 * (s0 * 6.0 - 15.0) + 10.0);
  float2 ds = 30.0 * s0 * s0 * (s0 * (s0 - 2.0) + 1.0);
  float a = ground_lattice(c, wrap, seed);
  float b = ground_lattice(c + int2(1, 0), wrap, seed);
  float d = ground_lattice(c + int2(0, 1), wrap, seed);
  float e = ground_lattice(c + int2(1, 1), wrap, seed);
  float k = a - b - d + e;
  return float3(a + (b - a) * s.x + (d - a) * s.y + k * s.x * s.y, ds * float2(b - a + k * s.y, d - a + k * s.x) / cell);
}
float shows(int level, float footprint) {return 1.0 - smoothstep(0.2, 0.5, footprint / cell_size(level));}
float3 octaves(constant ground_uniforms &g, int high, int low, float2 local, float footprint, uint seed) {
  float3 sum = float3(0.0);
  float weight = 1.0;
  float total = 0.0;
  for(int level = high; level >= low; --level) {
    float amount = weight * shows(level, footprint);
    if(amount > 0.0) sum += amount * ground_noise(g, level, local, seed + uint(level + 16));
    total += weight;
    weight *= 0.5;
  }
  return sum / total;
}
// How much the ground seen along `ray` scales each channel of its colour, and in `along` its depth in metres.
float3 ground_scale(constant view_uniforms &u, constant ground_uniforms &g, float3 ray, thread float &along) {
  along = 0.0;
  float3x3 axes(u.axes[0].xyz, u.axes[1].xyz, u.axes[2].xyz);
  float3 world = axes * ray;
  float above = g.eye.z;
  if(world.z >= 0.0 || above <= 0.0) return float3(1.0);
  along = above / -world.z;
  float reach = along * length(ray);
  float fade = 1.0 - smoothstep(g.fade.x, g.fade.y, reach);
  if(fade <= 0.0) return float3(1.0);
  float footprint = reach / u.lens.z * sqrt(reach / above);
  float2 offset = world.xy * along;
  float2 local = g.eye.xy + offset;
  float patches = octaves(g, 8, 6, local, footprint, 1u).x * 1.6;
  float mottling = octaves(g, 4, 2, local, footprint, 2u).x * 1.6;
  float grain = octaves(g, 0, -2, local, footprint, 3u).x * 1.6;
  float ripples = 0.0;
  if(g.amounts.z > 0.0) {
    float showing = 1.0 - smoothstep(0.1, 0.25, footprint / g.ripples.z);
    if(showing > 0.0) {
      float warp = ground_noise(g, 4, local, 4u).x * 3.0;
      float area = smoothstep(0.0, 0.5, ground_noise(g, 6, local, 5u).x);
      ripples = sin(g.ripples.w + 6.2831853 / g.ripples.z * dot(offset, g.ripples.xy) + warp) * area * showing;
    }
  }
  float3 tint = patches >= 0.0 ? mix(float3(1.0), g.warm.xyz, min(patches, 1.0)) : mix(float3(1.0), g.cool.xyz, min(-patches, 1.0));
  float grained = 1.0 + g.amounts.x * mottling + g.amounts.y * grain + g.amounts.z * ripples;
  float2 slope = octaves(g, 7, 4, local, footprint, 6u).yz * g.relief;
  float3 normal = normalize(float3(-slope, 1.0));
  float3 lit = g.ambient.xyz + g.diffuse.xyz * (dot(normal, g.light.xyz) + 1.0) * 0.5;
  return mix(float3(1.0), min(tint * grained * lit, float3(g.brightest)), fade);
}
float3 effected(thread tables const &t, float3 level) {
  return effected_levels(t, uint3(int3(clamp(level + 0.5, 0.0, 255.0))));
}

// The background never glows, and lies at no depth.
fragment world_out background_fragment(fullscreen_out in [[stage_in]], TABLES, constant ground_uniforms &g [[buffer(7)]]) {
  tables t = MAKE_TABLES;
  float2 p = in.position.xy;
  uint side_colour = 0u;
  float4 colour = background(t, p, side_colour);
  if(g.on != 0u && side_colour == 2u) {
    float along;
    float3 scale = ground_scale(u, g, float3(u.rear, (u.lens.x - p.x) / u.lens.z, (u.lens.y - p.y) / u.lens.w), along);
    if(along > 0.0) {
      float veil = u.full_colour != 0u && u.haze != 0u ? float(haze_weight(t, p, 1.0 / (along * 50.0))) / 256.0 : 0.0;
      float3 hazed_ground = mix(g.colour.rgb, u.haze_colour.rgb, veil);
      float3 textured = hazed_ground + g.colour.rgb * (scale - 1.0) * (1.0 - veil);
      if(u.full_colour != 0u && u.haze != 0u && u.skies != 0u) {
        float2 warm = warmth(t, ray_through(u, floor(p)), false);
        hazed_ground = warmed(u, hazed_ground, warm);
        textured = warmed(u, textured, warm);
      }
      colour.rgb = clamp(colour.rgb + effected(t, textured) - effected(t, hazed_ground), 0.0, 1.0);
    }
  }
  world_out out;
  present(out, t, colour, 0.0, 1.0);
  surface(out, 0.0, side_colour);
  out.order = 0u;
  return out;
}

// Each pass starts with a cleared depth buffer, depth output and order output, within the view.
struct clear_out {
  float4 colour [[color(0)]];
  float4 glow [[color(1)]];
  float depth [[color(2)]];
  float index [[color(3)]];
  uint order [[color(4)]];
  float fragment_depth [[depth(any)]];
};
fragment clear_out clear_fragment(fullscreen_out in [[stage_in]]) {
  clear_out out;
  out.colour = float4(0.0, 0.0, 0.0, 1.0);
  out.glow = float4(0.0);
  out.depth = 0.0;
  out.index = 0.0;
  out.order = 0u;
  out.fragment_depth = 0.0;
  return out;
}

struct polygon_out {
  float4 position [[position]];
  float3 plane [[flat]];
  float anchor [[flat]];
  float bias [[flat]];
  uint colour [[flat]];
  uint shading [[flat]];
};
vertex polygon_out polygon_vertex(uint id [[vertex_id]], device const solid_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  solid_vertex v = vertices[id];
  float3 p = orient(float3(v.position), u.rear);
  polygon_out out;
  out.position = project(p, u.lens, u.frame_size.xy);
  out.plane = float3(v.plane);
  out.anchor = v.anchor;
  out.bias = v.bias;
  out.colour = v.colour;
  out.shading = v.shading;
  return out;
}
// A triangle's reciprocal depth from its plane, at the pixel's centre, rather than interpolated from its corners.
fragment world_depth_out polygon_fragment(polygon_out in [[stage_in]], TABLES, constant uint &order [[buffer(8)]]) {
  tables t = MAKE_TABLES;
  float4 f = in.position;
  float reciprocal = in.anchor;
  if(!(reciprocal > 0.0)) {
    reciprocal = all(in.plane == float3(0.0)) ? f.w : in.plane.x + in.plane.y * (u.lens.x - f.x) + in.plane.z * (u.lens.y - f.y);
  }
  world_depth_out out;
  if(!shade(out, t, f.xy, in.colour, reciprocal, in.bias, in.shading, order)) discard_fragment();
  return out;
}

// A wide stroke is a quad around its centre line, a pixel wider all round than the CPU renderer's stroke; its fragments
// keep only the pixels that stroke lights. A wide stroke with no length is a detail point, placed on whole pixels.
struct line_out {
  float4 position [[position]];
  float4 ends [[flat]];
  float2 depths [[flat]];
  float bias [[flat]];
  uint colour [[flat]];
  uint shading [[flat]];
};
vertex line_out line_vertex_main(uint id [[vertex_id]], device const line_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  line_vertex v = vertices[id];
  float3 p = orient(float3(v.position), u.rear);
  float3 o = orient(float3(v.other), u.rear);
  float2 corner = float2(v.corner);
  float2 a = screen(p, u.lens);
  float2 d = screen(o, u.lens) - a;
  float near = v.anchor > 0.0 ? v.anchor : 1.0 / p.x;
  float far = v.anchor > 0.0 ? v.anchor : 1.0 / o.x;
  float widest = max(detail_width(near, 1.0, u), detail_width(far, 1.0, u));
  line_out out;
  if(widest > 1.0 && abs(d.x) + abs(d.y) < 1e-8) {
    float size = floor(detail_width(max(near, far), 1.0, u) + 0.5);
    out.position = place(floor(a) - floor(size * 0.5) + (corner * 0.5 + 0.5) * size, p.x, u.frame_size.xy);
  } else {
    float radius = widest * 0.5;
    bool steep = abs(d.y) > abs(d.x);
    float major = steep ? d.y : d.x;
    float minor = steep ? d.x : d.y;
    float slope = major != 0.0 ? minor / major : 0.0;
    float ribbon = radius * sqrt(1.0 + slope * slope) + 1.0;
    float reach = radius + 1.0;
    float2 along = major != 0.0 ? -d * (reach / abs(major)) : float2(corner.x * reach, 0.0);
    float2 across = steep ? float2(corner.y * ribbon, 0.0) : float2(0.0, corner.y * ribbon);
    out.position = place(a + along + across, p.x, u.frame_size.xy);
  }
  out.ends = float4(a, a + d);
  out.depths = float2(near, far);
  out.bias = v.bias;
  out.colour = v.colour;
  out.shading = v.shading;
  return out;
}
float stroke_width(float reciprocal, constant view_uniforms &u) {return clamp(50.0 * u.lens.z * reciprocal, 1.0, max(1.0, u.pixel_scale));}
// Whether the CPU renderer's stroke lights this pixel, and the depth it gives it.
bool covers(line_out in, float2 p, constant view_uniforms &u, thread float &depth) {
  float2 a = in.ends.xy;
  float2 d = in.ends.zw - a;
  float widest = max(stroke_width(in.depths.x, u), stroke_width(in.depths.y, u));
  if(abs(d.x) + abs(d.y) < 1e-8) {
    depth = max(in.depths.x, in.depths.y);
    return true;
  }
  bool steep = abs(d.y) > abs(d.x);
  float2 first = steep ? a.yx : a;
  float2 last = steep ? in.ends.wz : in.ends.zw;
  float2 depths = in.depths;
  if(first.x > last.x) {
    float2 swapped = first;
    first = last;
    last = swapped;
    depths = depths.yx;
  }
  float2 q = steep ? p.yx : p;
  float dx = last.x - first.x;
  float dy = last.y - first.y;
  float radius = widest * 0.5;
  float major = q.x - 0.5;
  if(major < floor(first.x - radius) || major >= ceil(last.x + radius)) return false;
  float s = clamp((q.x - first.x) / dx, 0.0, 1.0);
  float centre = first.y + dy * s;
  float reciprocal = mix(depths.x, depths.y, s);
  if(stroke_width(reciprocal, u) < 1.5) {
    if(major + 1.0 < first.x || major > last.x || q.y - 0.5 != floor(centre)) return false;
    depth = reciprocal;
    return true;
  }
  float ribbon = radius * sqrt(1.0 + dy * dy / (dx * dx));
  if(q.y - 0.5 < floor(centre - ribbon) || q.y - 0.5 >= ceil(centre + ribbon)) return false;
  float along = clamp(((q.x - first.x) * dx + (q.y - first.y) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
  depth = mix(depths.x, depths.y, along);
  float width = stroke_width(depth, u);
  float x = q.x - first.x - dx * along;
  float y = q.y - first.y - dy * along;
  float distance = x * x + y * y;
  float limit = width * width * 0.25;
  return distance < limit || (distance == limit && y < 0.0);
}
fragment world_depth_out line_fragment(line_out in [[stage_in]], TABLES, constant uint &order [[buffer(8)]]) {
  tables t = MAKE_TABLES;
  float depth = 0.0;
  if(!covers(in, in.position.xy, u, depth)) discard_fragment();
  world_depth_out out;
  if(!shade(out, t, in.position.xy, in.colour, depth, in.bias, in.shading, order)) discard_fragment();
  return out;
}

// A square footprint placed on whole pixels, as the CPU renderer's detail_point places it.
struct point_out {
  float4 position [[position]];
  float bias [[flat]];
  uint colour [[flat]];
  uint shading [[flat]];
};
vertex point_out point_vertex_main(uint id [[vertex_id]], device const point_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  point_vertex v = vertices[id];
  float3 p = orient(float3(v.position), u.rear);
  point_out out;
  if(p.x < 1.0) {
    out.position = float4(0.0, 0.0, 2.0, 1.0);
  } else {
    float2 s = screen(p, u.lens);
    float size = floor(detail_width(1.0 / p.x, v.footprint, u) + 0.5);
    float2 first = floor(s) - floor(size * 0.5);
    out.position = place(first + float2(v.corner) * size, p.x, u.frame_size.xy);
  }
  out.bias = v.bias;
  out.colour = v.colour;
  out.shading = v.shading;
  return out;
}
fragment world_depth_out point_fragment(point_out in [[stage_in]], TABLES, constant uint &order [[buffer(8)]]) {
  tables t = MAKE_TABLES;
  world_depth_out out;
  if(!shade(out, t, in.position.xy, in.colour, in.position.w, in.bias, in.shading, order)) discard_fragment();
  return out;
}

// The pixels whose centres the disc covers, or the one under its centre while it is smaller than a pixel.
struct disc_out {
  float4 position [[position]];
  float2 centre [[flat]];
  float radius [[flat]];
  float depth [[flat]];
  float bias [[flat]];
  uint colour [[flat]];
  uint shading [[flat]];
  float4 light [[flat]];
  float3 ambient [[flat]];
  float3 diffuse [[flat]];
};
vertex disc_out disc_vertex_main(uint id [[vertex_id]], device const disc_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  disc_vertex v = vertices[id];
  float3 p = orient(float3(v.position), u.rear);
  disc_out out;
  out.centre = float2(0.0);
  out.radius = 0.5;
  if(p.x < 1.0) {
    out.position = float4(0.0, 0.0, 2.0, 1.0);
  } else {
    out.centre = screen(p, u.lens);
    out.radius = max(0.5, v.diameter * u.lens.z / p.x * 0.5);
    out.position = place(out.centre + float2(v.corner) * (out.radius + 1.0), p.x, u.frame_size.xy);
  }
  out.depth = v.anchor > 0.0 ? v.anchor : 1.0 / p.x;
  out.bias = v.bias;
  out.colour = v.colour;
  out.shading = v.shading;
  out.light = float4(v.light);
  out.ambient = float3(v.ambient);
  out.diffuse = float3(v.diffuse);
  return out;
}
fragment world_depth_out disc_fragment(disc_out in [[stage_in]], TABLES, constant uint &order [[buffer(8)]]) {
  tables t = MAKE_TABLES;
  float2 offset = in.position.xy - in.centre;
  bool tiny = in.radius <= 0.5;
  if(tiny ? any(floor(in.position.xy) != trunc(in.centre)) : dot(offset, offset) > in.radius * in.radius) discard_fragment();
  uint shading = in.shading;
  if(in.light.w > 0.0) {
    // A ball is lit as the sphere's surface under the pixel, its normal turned towards the eye in unmirrored camera space.
    float2 across = tiny ? float2(0.0) : offset / in.radius;
    float toward = sqrt(max(0.0, 1.0 - dot(across, across)));
    float3 normal = float3(u.rear < 0.0 ? toward : -toward, -across.x, -across.y);
    float facing = (dot(normal, in.light.xyz) + 1.0) * 0.5;
    uint3 scale = uint3(clamp(floor((in.ambient + in.diffuse * facing) * 256.0 + 0.5), 0.0, floor(in.light.w * 256.0 + 0.5)));
    shading = (shading & hazed) | scale.r | scale.g << 10u | scale.b << 20u;
  }
  world_depth_out out;
  if(!shade(out, t, in.position.xy, in.colour, in.depth, in.bias, shading, order)) discard_fragment();
  return out;
}

// A star is an overlay, which never glows and hides any light under it. With time-of-day skies it shows over the sky
// behind it only where it is brighter, and fades out towards the horizon and in a low sun's light.
struct star_out {
  float4 position [[position]];
  float point_size [[point_size]];
  uint colour [[flat]];
};
vertex star_out star_vertex_main(uint id [[vertex_id]], device const star_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  star_vertex v = vertices[id];
  star_out out;
  out.position = pixel_centre(float2(v.pixel), u.frame_size.xy);
  out.point_size = 1.0;
  out.colour = v.colour;
  return out;
}
fragment world_out star_fragment(star_out in [[stage_in]], TABLES, constant uint &order [[buffer(8)]]) {
  tables t = MAKE_TABLES;
  float4 colour = u.palette[in.colour & 15u];
  if(u.skies != 0u) {
    uint side = 0u;
    float3 behind = background(t, in.position.xy, side).rgb;
    float clear = clamp(dot(ray_through(u, floor(in.position.xy)), u.horizon.xyz) / 0.17, 0.0, 1.0) * (1.0 - 0.75 * u.sun_low);
    colour = float4(max(behind, mix(behind, colour.rgb, clear)), 1.0);
  }
  world_out out;
  present(out, t, colour, 0.0, 1.0);
  surface(out, 0.0, in.colour);
  out.order = order + (in.colour >> 16u);
  return out;
}

// A fringe pixel, as colour_target::cover blends it: depth tested as the CPU renderer tests it, against the depth output,
// and leaving depth as it was; a pixel that a later shape of the pass drew over is left out. It blends over what is there
// itself, reading the blending target, whose 32-bit floats not every GPU blends. Without FETCH it reads a copy of the
// target and of the depth and order outputs, and the renderer draws the pass's fringes in layers, none with two fringes
// on one pixel, each layer over a copy taken after the one before; each fringe's run's part of its order comes with it.
struct fringe_out {
  float4 position [[position]];
  float point_size [[point_size]];
  float depth [[flat]];
  float nearest [[flat]];
  float weight [[flat]];
  uint colour [[flat]];
  uint shading [[flat]];
#if !FETCH
  uint order [[flat]];
#endif
};
vertex fringe_out fringe_vertex_main(uint id [[vertex_id]], device const fringe_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]
#if !FETCH
                                     , device const uint *orders [[buffer(11)]]
#endif
                                     ) {
  fringe_vertex v = vertices[id];
  fringe_out out;
  out.position = pixel_centre(float2(v.pixel), u.frame_size.xy);
  out.point_size = 1.0;
  out.depth = v.depth;
  out.nearest = v.nearest;
  out.weight = v.weight;
  out.colour = v.colour;
  out.shading = v.shading;
#if !FETCH
  out.order = orders[id];
#endif
  return out;
}
struct blended_out {
  float4 colour [[color(0)]];
  float4 glow [[color(1)]];
};
fragment blended_out fringe_fragment(fringe_out in [[stage_in]], TABLES,
#if FETCH
                                     constant uint &order [[buffer(8)]], float4 colour_there [[color(0)]], float4 glow_there_texel [[color(1)]],
                                     float depth_there [[color(2)]], uint order_there [[color(4)]]
#else
                                     texture2d<float> surface_depths [[texture(1)]], texture2d<float> colours [[texture(3)]],
                                     texture2d<float> glows [[texture(4)]], texture2d<uint> orders [[texture(5)]]
#endif
                                     ) {
  tables t = MAKE_TABLES;
#if FETCH
  float glow_there = glow_there_texel.r;
#else
  uint2 at = uint2(in.position.xy);
  uint order = in.order;
  float4 colour_there = colours.read(at);
  // Without glow, its copy is a single texel, which the glow it is blended into, being unattached, never keeps.
  float glow_there = glows.read(min(at, uint2(glows.get_width() - 1, glows.get_height() - 1))).r;
  float depth_there = surface_depths.read(at).r;
  uint order_there = orders.read(at).r;
#endif
  if(order_there > order + (in.colour >> 16u) || in.nearest < depth_there) discard_fragment();
  float a = in.weight;
  float4 source = presented(t, coloured(t, in.position.xy, in.colour, in.depth, in.shading), a);
  float strength = glow_of(t, in.position.xy, in.colour, in.depth, in.shading) / 255.0;
  blended_out out;
  out.colour = source * a + colour_there * (1.0 - a);
  out.glow = float4(strength * a + glow_there * (1.0 - a), 0.0, 0.0, 0.0);
  return out;
}

// The blended view back in sRGB levels: each linear level, rounded down, as the sRGB level nearest it.
fragment float4 resolve_fragment(fullscreen_out in [[stage_in]], texture2d<float> work [[texture(0)]], device const uchar *srgb_levels [[buffer(6)]]) {
  float3 linear = work.read(uint2(in.position.xy)).rgb;
  int3 level = clamp(int3(linear), 0, 65535);
  return float4(float(srgb_levels[level.r]), float(srgb_levels[level.g]), float(srgb_levels[level.b]), 255.0) / 255.0;
}

// The views' alpha whole, where it will keep how much of each pixel shows through clouds, discs, vapour, dust and smoke.
fragment float4 whole_alpha_fragment(fullscreen_out in [[stage_in]]) {
  return float4(0.0, 0.0, 0.0, 1.0);
}

uint scramble(uint h) {
  h ^= h >> 16u;
  h *= 0x7feb352du;
  h ^= h >> 15u;
  h *= 0x846ca68bu;
  h ^= h >> 16u;
  return h;
}
float puff_lattice(float3 p) {
  uint3 q = uint3(int3(p) + 4096);
  return float(scramble(q.x * 0x8da6b343u ^ q.y * 0xd8163841u ^ q.z * 0xcb1ab31fu) & 0xffffu) / 65535.0;
}
float value_noise(float3 p) {
  float3 i = floor(p);
  float3 f = p - i;
  f = f * f * (3.0 - 2.0 * f);
  float lower = mix(mix(puff_lattice(i), puff_lattice(i + float3(1.0, 0.0, 0.0)), f.x), mix(puff_lattice(i + float3(0.0, 1.0, 0.0)), puff_lattice(i + float3(1.0, 1.0, 0.0)), f.x), f.y);
  float upper = mix(mix(puff_lattice(i + float3(0.0, 0.0, 1.0)), puff_lattice(i + float3(1.0, 0.0, 1.0)), f.x), mix(puff_lattice(i + float3(0.0, 1.0, 1.0)), puff_lattice(i + float3(1.0, 1.0, 1.0)), f.x), f.y);
  return mix(lower, upper, f.z);
}

// A cloud's puff: an ellipsoid upright in the world, traced along each pixel's ray. Its thickness along the ray, cut
// short by anything nearer, sets how much it veils.
struct puff_out {
  float4 position [[position]];
  float3 offset [[flat]];
  float4 shape [[flat]];
  float3 extra [[flat]];                                                       // a cloud's layer, or a puff of smoke's colour
};
vertex puff_out cloud_vertex_main(uint id [[vertex_id]], device const cloud_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  cloud_vertex v = vertices[id];
  float4 rect = float4(v.rect);
  float2 at = 2.0 * mix(rect.xy, rect.zw, float2(v.corner)) / u.frame_size.xy - 1.0;
  puff_out out;
  out.position = float4(at.x, -at.y, 0.0, 1.0);
  out.offset = float3(v.offset);
  out.shape = float4(v.shape);
  out.extra = float3(float2(v.layer), 0.0);
  return out;
}
vertex puff_out smoke_vertex_main(uint id [[vertex_id]], device const smoke_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  smoke_vertex v = vertices[id];
  float4 rect = float4(v.rect);
  float2 at = 2.0 * mix(rect.xy, rect.zw, float2(v.corner)) / u.frame_size.xy - 1.0;
  puff_out out;
  out.position = float4(at.x, -at.y, 0.0, 1.0);
  out.offset = float3(v.offset);
  out.shape = float4(v.shape);
  out.extra = float3(v.colour);
  return out;
}
// The clouds, discs, vapour and the smoke layer blend their colour over the view by their alpha, and veil the glow by
// as much: the glow attachment's blend scales what is there by one less the source's red, which carries the alpha.
fragment blended_out cloud_fragment(puff_out in [[stage_in]], TABLES, constant puff_uniforms &c [[buffer(7)]], texture2d<float> surface_depths [[texture(1)]]) {
  tables t = MAKE_TABLES;
  float4 f = in.position;
  float radius = in.shape.x;
  float squash = in.shape.y;
  float3x3 axes(u.axes[0].xyz, u.axes[1].xyz, u.axes[2].xyz);
  float3 ray = axes * float3(u.rear, (u.lens.x - f.x) / u.lens.z, (u.lens.y - f.y) / u.lens.w);
  float3 scale = float3(1.0, 1.0, 1.0 / squash);
  float3 along = ray * scale;
  float3 centre = in.offset * scale;
  float a = dot(along, along);
  float b = dot(along, centre);
  float cc = dot(centre, centre) - radius * radius;
  float crossing = b * b - a * cc;
  if(crossing <= 0.0) discard_fragment();
  float root = sqrt(crossing);
  float enter = (b - root) / a;
  float leave = (b + root) / a;
  // Anything drawn nearer cuts the puff short; the sky, the sun and the stars lie at no depth, behind it.
  float scene = surface_depths.read(uint2(f.xy)).r;
  float limit = scene > 0.0 ? 1.0 / scene : 3.0e38;
  float first = max(enter, 0.0);
  float last = min(leave, limit);
  if(last <= first) discard_fragment();
  float unit = length(ray);
  float3 entry = ray * first;
  float3 local = (entry - in.offset) * scale / radius;
  float billows = 0.62 * value_noise(local * 1.7 + in.shape.w) + 0.38 * value_noise(local * 3.9 + in.shape.w * 1.7);
  float thickness = (last - first) * unit / radius;
  float density = in.shape.z * smoothstep(0.2, 0.8, billows + 0.3 * thickness);
  float alpha = (1.0 - exp(-pow(thickness, 1.7) * 1.6 * density)) * c.opacity;
  float reach = first * unit;
  alpha *= 1.0 - smoothstep(c.fade.x, c.fade.y, reach);
  if(enter > 0.0 && scene > 0.0) alpha *= smoothstep(c.clear_distance * 0.8, c.clear_distance, limit * unit);
  if(alpha < 1.0 / 512.0) discard_fragment();
  float3 normal = normalize(normalize(enter > 0.0 ? local * scale : -ray) + float3(0.0, 0.0, (billows - 0.5) * 0.6));
  float facing = (dot(normal, c.light.xyz) + 1.0) * 0.5;
  float height = clamp((entry.z - in.extra.x) / max(in.extra.y - in.extra.x, 1.0), 0.0, 1.0);
  float3 levels = min(c.colour.rgb * min(c.ambient.xyz * mix(0.78, 1.0, height) + c.diffuse.xyz * facing, float3(c.brightest)), float3(255.0));
  uint3 value = uint3(levels + 0.5);
  if(u.full_colour != 0u && u.haze != 0u && enter > 0.0) {
    uint weight = haze_weight(t, f.xy, 1.0 / enter);
    value = (value * (256u - weight) + uint3(u.haze_colour.rgb) * weight + 128u) >> 8u;
  }
  blended_out out;
  out.colour = float4(effected_levels(t, value), alpha);
  out.glow = float4(alpha, 0.0, 0.0, alpha);
  return out;
}

// A propeller's disc or a stretch of wingtip vapour, translucent over the finished view and its clouds, behind anything
// nearer, hazed as a face is and shown through the palette's effects.
struct vapour_out {
  float4 position [[position]];
  float2 local;
  float alpha;
  float3 colour [[flat]];
  float3 rim [[flat]];
  float kind [[flat]];
};
vertex vapour_out vapour_vertex_main(uint id [[vertex_id]], device const vapour_vertex *vertices [[buffer(10)]], constant view_uniforms &u [[buffer(0)]]) {
  vapour_vertex v = vertices[id];
  float3 p = orient(float3(v.position), u.rear);
  vapour_out out;
  out.position = project(p, u.lens, u.frame_size.xy);
  out.local = float2(v.local);
  out.alpha = v.alpha;
  out.colour = float3(v.colour);
  out.rim = float3(v.rim);
  out.kind = v.kind;
  return out;
}
fragment blended_out vapour_fragment(vapour_out in [[stage_in]], TABLES, texture2d<float> surface_depths [[texture(1)]]) {
  tables t = MAKE_TABLES;
  float reciprocal = in.position.w;
  if(reciprocal < surface_depths.read(uint2(in.position.xy)).r) discard_fragment();
  float alpha = in.alpha;
  float3 levels = in.colour;
  if(in.kind < 0.5) {
    // The blades' blur, thinner towards the hub, soft at its rim, and ringed by the blades' painted tips.
    float r = length(in.local);
    if(r >= 1.0) discard_fragment();
    alpha *= mix(0.55, 1.0, smoothstep(0.15, 0.8, r)) * (1.0 - smoothstep(0.95, 1.0, r));
    float ring = smoothstep(0.84, 0.88, r) * (1.0 - smoothstep(0.93, 0.96, r));
    levels = mix(levels, in.rim, ring);
    alpha = mix(alpha, min(1.0, alpha * 1.6), ring);
  } else {
    // Vapour, densest along the trail's middle and fading out to its sides.
    float side = 1.0 - in.local.x * in.local.x;
    alpha *= side * side;
  }
  if(alpha < 1.0 / 512.0) discard_fragment();
  uint3 value = uint3(clamp(levels, 0.0, 255.0) + 0.5);
  if(u.full_colour != 0u && u.haze != 0u) {
    uint weight = haze_weight(t, in.position.xy, reciprocal);
    value = (value * (256u - weight) + uint3(u.haze_colour.rgb) * weight + 128u) >> 8u;
  }
  blended_out out;
  out.colour = float4(effected_levels(t, value), alpha);
  out.glow = float4(alpha, 0.0, 0.0, alpha);
  return out;
}

// A puff of dust or smoke, traced as a cloud's puff is and cut short by anything nearer and by the ground, blended into
// the smoke layer, its colour premultiplied by how much it veils. It blends over what is there itself, as the 32-bit
// floats of the layer are not blended by every GPU; without FETCH, the layer is in 16-bit floats, which the pipeline blends.
fragment float4 smoke_fragment(puff_out in [[stage_in]], TABLES, constant puff_uniforms &c [[buffer(7)]], texture2d<float> surface_depths [[texture(1)]]
#if FETCH
                               , float4 there [[color(0)]]
#endif
                               ) {
  tables t = MAKE_TABLES;
  float4 f = in.position;
  float radius = in.shape.x;
  float squash = in.shape.y;
  float3x3 axes(u.axes[0].xyz, u.axes[1].xyz, u.axes[2].xyz);
  float3 ray = axes * float3(u.rear, (u.lens.x - f.x) / u.lens.z, (u.lens.y - f.y) / u.lens.w);
  float3 scale = float3(1.0, 1.0, 1.0 / squash);
  float3 along = ray * scale;
  float3 centre = in.offset * scale;
  float a = dot(along, along);
  float b = dot(along, centre);
  float cc = dot(centre, centre) - radius * radius;
  float crossing = b * b - a * cc;
  if(crossing <= 0.0) discard_fragment();
  float root = sqrt(crossing);
  float enter = (b - root) / a;
  float leave = (b + root) / a;
  float scene = surface_depths.read(uint2(f.xy)).r;
  float limit = scene > 0.0 ? 1.0 / scene : 3.0e38;
  if(ray.z < 0.0) limit = min(limit, c.ground / ray.z);
  float first = max(enter, 0.0);
  float last = min(leave, limit);
  if(last <= first) discard_fragment();
  float unit = length(ray);
  float3 entry = ray * first;
  float3 local = (entry - in.offset) * scale / radius;
  float billows = 0.6 * value_noise(local * 1.9 + in.shape.w) + 0.4 * value_noise(local * 4.3 + in.shape.w * 1.3);
  float depth = 0.5 * (last - first) * unit / radius;
  float edge = smoothstep(0.0, 0.75, depth + (billows - 0.5) * 0.7);
  float alpha = (1.0 - exp(-2.2 * in.shape.z * mix(0.45, 1.0, billows) * depth * depth)) * edge;
  alpha *= 1.0 - smoothstep(c.fade.x, c.fade.y, first * unit);
  if(alpha < 1.0 / 512.0) discard_fragment();
  float3 normal = normalize(normalize(enter > 0.0 ? local * scale : -ray) + float3(0.0, 0.0, (billows - 0.5) * 0.6));
  float facing = (dot(normal, c.light.xyz) + 1.0) * 0.5;
  float3 levels = min(in.extra * min(c.ambient.xyz + c.diffuse.xyz * facing, float3(c.brightest)), float3(255.0));
  uint3 value = uint3(levels + 0.5);
  if(u.full_colour != 0u && u.haze != 0u) {
    uint weight = haze_weight(t, f.xy, 1.0 / max(first, 1.0));
    value = (value * (256u - weight) + uint3(u.haze_colour.rgb) * weight + 128u) >> 8u;
  }
  float4 source = float4(effected_levels(t, value) * alpha, alpha);
#if FETCH
  return source + there * (1.0 - alpha);
#else
  return source;
#endif
}

// The smoke layer over the finished view: it blends its colour and veils the glow, but over a building, vehicle or
// aircraft within four fifths of clear_distance it veils no more than see_through of it, easing to full by clear_distance.
fragment blended_out veil_fragment(fullscreen_out in [[stage_in]], constant view_uniforms &u [[buffer(0)]], constant puff_uniforms &c [[buffer(7)]],
                                   texture2d<float> surface_depths [[texture(1)]], texture2d<float> smoke_layer [[texture(2)]]) {
  float4 f = in.position;
  float4 smoke = smoke_layer.read(uint2(f.xy));
  if(smoke.a < 1.0 / 512.0) discard_fragment();
  float alpha = min(smoke.a, 1.0);
  float scene = surface_depths.read(uint2(f.xy)).r;
  float unit = length(float3(1.0, (u.lens.x - f.x) / u.lens.z, (u.lens.y - f.y) / u.lens.w));
  if(scene > 0.0) alpha = min(alpha, mix(c.see_through, 1.0, smoothstep(c.clear_distance * 0.8, c.clear_distance, unit / scene)));
  blended_out out;
  out.colour = float4(smoke.rgb / smoke.a, alpha);
  out.glow = float4(alpha, 0.0, 0.0, alpha);
  return out;
}
