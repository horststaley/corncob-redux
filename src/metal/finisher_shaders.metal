// The Metal frame finisher's shaders: src/gpu/frame_finisher.cpp's OpenGL shaders in the Metal shading language. Their
// arithmetic rounds exactly as the processor's does: a value passed through keep is opaque to the compiler, so that it
// can neither fuse a multiplication into the addition after it nor reorder a sum, and a multiply-add fuses where
// glow_spread::multiply_add does. FUSED is defined when the library is compiled.
#include <metal_stdlib>
using namespace metal;

// Each program's settings, in one struct; must match src/metal/frame_finisher.mm's finish_uniforms.
struct finish_uniforms {
  int4 bounds;
  int4 cells;                                                                  // xy cells, zw halves
  float4 frame_size;                                                           // xy
  uint zero_bits;
  uint veiled;
  uint first;
  uint palette;
  uint shadowing;
  uint full_colour;
  uint kept_light;
  uint shadow_levels;
  int shade_index;
  int cell;
  float per_pixel;
  uint down;
  int extent;
  int chunk;
  int radius;
  float scale;
  int curve_size;
  float gain;
  float tight_share;
  float wide_share;
  float steps;
  int last_column;
  int padding[2];
};

float keep(float v, uint zero) {return as_type<float>(as_type<uint>(v) ^ zero);}
float3 keep(float3 v, uint zero) {return as_type<float3>(as_type<uint3>(v) ^ uint3(zero));}
float add(float a, float b, uint z) {return keep(a + b, z);}
float3 add(float3 a, float3 b, uint z) {return keep(a + b, z);}
float sub(float a, float b, uint z) {return keep(a - b, z);}
float3 sub(float3 a, float3 b, uint z) {return keep(a - b, z);}
float mul(float a, float b, uint z) {return keep(a * b, z);}
float3 mul(float3 a, float3 b, uint z) {return keep(a * b, z);}
float madd(float a, float b, float c, uint z) {
#if FUSED
  return keep(fma(a, b, c), z);
#else
  return keep(keep(a * b, z) + c, z);
#endif
}
float3 madd(float3 a, float3 b, float3 c, uint z) {
#if FUSED
  return keep(fma(a, b, c), z);
#else
  return keep(keep(a * b, z) + c, z);
#endif
}
uint byte_level(float v) {return uint(v * 255.0 + 0.5);}
uint4 levels(float4 v) {return uint4(v * 255.0 + 0.5);}
// A pixel of the processor's layer that covers the views only in part, the third-person view's HUD, over them.
uint3 blended(uint3 under, uint4 over) {return (under * (255u - over.a) + over.rgb * over.a + 127u) / 255u;}

struct fullscreen_out {
  float4 position [[position]];
};
vertex fullscreen_out finish_fullscreen(uint id [[vertex_id]]) {
  fullscreen_out out;
  out.position = float4(float((id & 1u) * 4u) - 1.0, float((id & 2u) * 2u) - 1.0, 0.0, 1.0);
  return out;
}

// Each pixel of a shadow, at its centre; must match graphics::shadow_fragment.
struct shadow_fragment {
  ushort x;
  ushort y;
  float nearest;
  uint data;
};
struct shadow_out {
  float4 position [[position]];
  float point_size [[point_size]];
  float nearest [[flat]];
  uint data [[flat]];
};
vertex shadow_out shadow_vertex(uint id [[vertex_id]], device const shadow_fragment *shadows [[buffer(1)]], constant finish_uniforms &u [[buffer(0)]]) {
  shadow_fragment s = shadows[id];
  float2 at = (float2(s.x, s.y) + 0.5) / u.frame_size.xy * 2.0 - 1.0;
  shadow_out out;
  out.position = float4(at.x, -at.y, 0.0, 1.0);
  out.point_size = 1.0;
  out.nearest = s.nearest;
  out.data = s.data;
  return out;
}
// A shadow's pixel where nothing nearer hides it: in full colour its strength, veiled by the clouds over it, or, first,
// its haze; in the palette's colours its level, where anything shows through the clouds.
fragment float4 shadow_fragment_main(shadow_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], texture2d<float> depths [[texture(0)]],
                                     texture2d<float> colours [[texture(1)]]) {
  uint2 at = uint2(in.position.xy);
  if(depths.read(at).r > in.nearest) discard_fragment();
  uint clear = u.veiled != 0u ? byte_level(colours.read(at).a) : 255u;
  if(u.palette != 0u) {
    if(clear == 0u) discard_fragment();
    return float4(float(in.data), 0.0, 0.0, 0.0);
  }
  if(u.first != 0u) return float4(float(in.data >> 16), 0.0, 0.0, 0.0);
  uint strength = in.data & 0xffffu;
  return float4(float(u.veiled != 0u ? (strength * clear + 127u) / 255u : strength), 0.0, 0.0, 0.0);
}

// The views as the processor shades them, by the tables of colours in rows of 257: the floors and blacks darken shades
// towards by haze, then the palette as shown, then shaded by level.
uint4 tone(device const uchar4 *tones, int x, int y) {return uint4(tones[y * 257 + x]);}
int brightness(uint3 c) {return 299 * int(c.r) + 587 * int(c.g) + 114 * int(c.b);}
uint3 blend(uint3 from, uint3 to, uint weight) {return (from * (256u - weight) + to * weight + 128u) >> 8u;}
uint3 shaded(uint3 colour, uint strength, uint3 shade, uint3 black, uint kept_light) {
  uint3 lowest = blend(black, shade, 128u);
  uint3 towards = 2 * abs(brightness(colour) - brightness(black)) < abs(brightness(lowest) - brightness(black)) ? lowest : black;
  return blend(colour, towards, min(strength, 256u) * (256u - kept_light) / 256u);
}
uint channel(uint now, uint from, uint to, uint clear) {
  int change = (int(to) - int(from)) * int(clear);
  int rounded = change + (change < 0 ? -127 : 127);
  int moved = rounded < 0 ? -(-rounded / 255) : rounded / 255;
  return uint(clamp(int(now) + moved, 0, 255));
}
fragment float4 resolve_shadows(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], device const uchar4 *tones [[buffer(2)]],
                                texture2d<float> colours [[texture(0)]], texture2d<float> strengths [[texture(1)]], texture2d<float> firsts [[texture(2)]],
                                texture2d<float> indices [[texture(3)]]) {
  uint2 at = uint2(in.position.xy);
  uint4 pixel = levels(colours.read(at));
  uint clear = u.veiled != 0u ? pixel.a : 255u;
  if(u.veiled != 0u) pixel.a = 255u;
  if(u.shadowing != 0u) {
    if(u.full_colour != 0u) {
      uint strength = uint(strengths.read(at).r + 0.5);
      if(strength != 0u) {
        int veil = int(firsts.read(at).r + 0.5);
        pixel.rgb = shaded(pixel.rgb, strength, tone(tones, veil, 0).rgb, tone(tones, veil, 1).rgb, u.kept_light);
      }
    } else {
      uint shadow = uint(firsts.read(at).r + 0.5);
      if(shadow != 0u) {
        int colour = int(byte_level(indices.read(at).r) & 15u);
        uint4 ground = tone(tones, colour, 2);
        uint4 dark = tone(tones, int(min(shadow, 15u)) * 16 + colour, 3);
        if(clear >= 255u) {
          pixel.rgb = shaded(pixel.rgb, min(shadow, u.shadow_levels) * 256u / u.shadow_levels, tone(tones, u.shade_index, 2).rgb, tone(tones, 16, 2).rgb, u.kept_light);
        } else {
          pixel.rgb = uint3(channel(pixel.r, ground.r, dark.r, clear), channel(pixel.g, ground.g, dark.g, clear), channel(pixel.b, ground.b, dark.b, clear));
        }
      }
    }
  }
  return float4(pixel) / 255.0;
}

// Each cell's light from the sources in it, in linear light, added in the order of the pixels.
fragment float4 accumulate_glow(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], device const ushort *linear_levels [[buffer(2)]],
                                texture2d<float> colours [[texture(0)]], texture2d<float> glow [[texture(1)]]) {
  int2 at = int2(in.position.xy);
  int2 first = u.bounds.xy + at * u.cell;
  int2 last = min(first + u.cell, u.bounds.zw);
  float3 light = float3(0.0);
  for(int y = first.y; y < last.y; ++y) {
    for(int x = first.x; x < last.x; ++x) {
      uint strength = byte_level(glow.read(uint2(x, y)).r);
      if(strength == 0u) continue;
      float weight = mul(float(strength), u.per_pixel, u.zero_bits);
      uint3 pixel = levels(colours.read(uint2(x, y))).rgb;
      light = madd(float3(float(linear_levels[pixel.r]), float(linear_levels[pixel.g]), float(linear_levels[pixel.b])), float3(weight), light, u.zero_bits);
    }
  }
  return float4(light, 0.0);
}

// The wide glow's cells, each a quarter of the four cells it covers.
fragment float4 downsample_glow(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], texture2d<float> tight [[texture(0)]]) {
  int2 at = int2(in.position.xy);
  float3 sum = float3(0.0);
  for(int y = 0; y != 2; ++y) {
    for(int x = 0; x != 2; ++x) {
      int2 from = at * 2 + int2(x, y);
      if(from.x < u.cells.x && from.y < u.cells.y) sum = add(sum, mul(tight.read(uint2(from)).rgb, float3(0.25), u.zero_bits), u.zero_bits);
    }
  }
  return float4(sum, 0.0);
}

// Along each row, or down each column, the running sum at every few cells.
fragment float4 prefix_sums(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], texture2d<float> values [[texture(0)]]) {
  int2 at = int2(in.position.xy);
  bool down = u.down != 0u;
  int line = down ? at.x : at.y;
  int count = min((down ? at.y : at.x) * u.chunk, u.extent);
  float3 sum = float3(0.0);
  for(int i = 0; i < count; ++i) sum = add(sum, values.read(uint2(down ? int2(line, i) : int2(i, line))).rgb, u.zero_bits);
  return float4(sum, 0.0);
}

// A box blur along each row, or down each column, as the difference of two running sums.
float3 running(constant finish_uniforms &u, texture2d<float> values, texture2d<float> prefix, int line, int end) {
  bool down = u.down != 0u;
  int kept = end / u.chunk;
  float3 sum = prefix.read(uint2(down ? int2(line, kept) : int2(kept, line))).rgb;
  for(int i = kept * u.chunk; i < end; ++i) sum = add(sum, values.read(uint2(down ? int2(line, i) : int2(i, line))).rgb, u.zero_bits);
  return sum;
}
fragment float4 spread_glow(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], texture2d<float> values [[texture(0)]],
                            texture2d<float> prefix [[texture(1)]]) {
  int2 at = int2(in.position.xy);
  bool down = u.down != 0u;
  int line = down ? at.x : at.y;
  int place = down ? at.y : at.x;
  float3 high = running(u, values, prefix, line, min(u.extent, place + u.radius + 1));
  float3 low = running(u, values, prefix, line, place > u.radius ? place - u.radius : 0);
  return float4(mul(sub(high, low, u.zero_bits), float3(u.scale), u.zero_bits), 0.0);
}

// Each cell's glow: the tight glow and the wide one between its cells' centres, saturating smoothly by the curve. The
// square root is rounded as the processor rounds it, by comparing the squares of the points between it and its
// neighbours with the light, exactly, in 64-bit integers.
uint2 multiply(uint a, uint b) {
  uint a0 = a & 0xffffu;
  uint a1 = a >> 16;
  uint b0 = b & 0xffffu;
  uint b1 = b >> 16;
  uint low = a0 * b0;
  uint first = a1 * b0;
  uint middle = first + a0 * b1;
  uint carry = middle < first ? 0x10000u : 0u;
  uint result_low = low + (middle << 16);
  return uint2(a1 * b1 + (middle >> 16) + carry + (result_low < low ? 1u : 0u), result_low);
}
uint2 shift(uint2 v, int places) {
  if(places >= 64) return uint2(0u);
  if(places >= 32) return uint2(v.y << uint(places - 32), 0u);
  if(places == 0) return v;
  return uint2((v.x << uint(places)) | (v.y >> uint(32 - places)), v.y << uint(places));
}
// The sign of (k * 2^e)^2 - m * 2^g.
int compare(uint k, int e, uint m, int g) {
  uint2 square = multiply(k, k);
  uint2 other = uint2(0u, m);
  int places = g - 2 * e;
  if(places > 0) other = shift(other, places);
  if(places < 0) square = shift(square, -places);
  if(square.x != other.x) return square.x < other.x ? -1 : 1;
  if(square.y != other.y) return square.y < other.y ? -1 : 1;
  return 0;
}
float root(float a) {
  if(!(a >= 1.17549435e-38)) return a <= 0.0 ? a : sqrt(a);
  uint bits = as_type<uint>(a);
  int a_exponent = int(bits >> 23) - 150;
  uint a_mantissa = (bits & 0x7fffffu) | 0x800000u;
  uint candidate = as_type<uint>(sqrt(a));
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
  return as_type<float>(candidate);
}
float encode(constant finish_uniforms &u, device const float *curve, float amount) {
  uint z = u.zero_bits;
  float place = mul(root(amount), u.steps, z);
  float encoded;
  if(place < float(u.curve_size - 1)) {
    int index = int(place);
    float base = curve[index];
    encoded = madd(sub(curve[index + 1], base, z), sub(place, float(index), z), base, z);
  } else {
    encoded = curve[u.curve_size - 1];
  }
  return float(uint(add(encoded, 0.5, z)));
}
// Where a cell's centre lies between the wide glow's, as half_before and half_along do.
void between(int at, int count, thread int &before, thread float &along) {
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
fragment float4 combine_glow(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], device const float *curve [[buffer(2)]],
                             texture2d<float> tight [[texture(0)]], texture2d<float> wide [[texture(1)]]) {
  uint z = u.zero_bits;
  int2 at = int2(in.position.xy);
  int h;
  float along;
  between(at.x, u.cells.z, h, along);
  int above;
  float down;
  between(at.y, u.cells.w, above, down);
  int next = min(h + 1, u.cells.z - 1);
  int below = min(above + 1, u.cells.w - 1);
  float3 top = madd(sub(wide.read(uint2(next, above)).rgb, wide.read(uint2(h, above)).rgb, z), float3(along), wide.read(uint2(h, above)).rgb, z);
  float3 bottom = madd(sub(wide.read(uint2(next, below)).rgb, wide.read(uint2(h, below)).rgb, z), float3(along), wide.read(uint2(h, below)).rgb, z);
  float3 spread = madd(sub(bottom, top, z), float3(down), top, z);
  float3 amount = mul(float3(u.gain), add(mul(float3(u.tight_share), tight.read(uint2(at)).rgb, z), mul(float3(u.wide_share), spread, z), z), z);
  return float4(encode(u, curve, amount.r), encode(u, curve, amount.g), encode(u, curve, amount.b), 0.0) / 255.0;
}

// What the processor draws over the views, and the views elsewhere.
fragment float4 compose_layer(fullscreen_out in [[stage_in]], texture2d<float> layer [[texture(0)]], texture2d<float> colours [[texture(1)]]) {
  uint2 at = uint2(in.position.xy);
  float4 over = layer.read(at);
  if(over.a == 1.0) return over;
  float4 result = colours.read(at);
  if(over.a != 0.0) result.rgb = float3(blended(levels(result).rgb, levels(over))) / 255.0;
  return result;
}

// A glowing view, brightened towards white by the glow between the centres of the cells around each pixel, beneath
// what the processor draws over it: each row's cells and how far down between them, and each column's cell and how
// far along to the next, out of 65536.
uint3 across(texture2d<float> added, int k, uint4 row) {
  uint3 first = levels(added.read(uint2(k, int(row.x)))).rgb;
  uint3 second = levels(added.read(uint2(k, int(row.y)))).rgb;
  return (first * (256u - row.z) + second * row.z) >> 8u;
}
fragment float4 apply_glow(fullscreen_out in [[stage_in]], constant finish_uniforms &u [[buffer(0)]], device const uint4 *rows [[buffer(2)]],
                           device const uint4 *columns [[buffer(3)]], texture2d<float> layer [[texture(0)]], texture2d<float> colours [[texture(1)]],
                           texture2d<float> added [[texture(2)]]) {
  int2 at = int2(in.position.xy);
  float4 over = layer.read(uint2(at));
  if(over.a == 1.0) return over;
  uint4 pixel = levels(colours.read(uint2(at)));
  uint4 row = rows[at.y - u.bounds.y];
  uint4 column = columns[at.x - u.bounds.x];
  int k = int(column.x);
  int3 from = int3(across(added, k, row));
  int3 to = int3(across(added, min(k + 1, u.last_column), row));
  uint3 glow = uint3(((from << 16) + (to - from) * int(column.y)) >> 16);
  pixel.rgb += ((255u - pixel.rgb) * glow + 128u) >> 8u;
  if(over.a != 0.0) pixel.rgb = blended(pixel.rgb, levels(over));
  return float4(pixel) / 255.0;
}

// The finished frame drawn into a drawable: the frame's rectangle within it, the rest black.
struct present_uniforms {
  float4 rectangle;                                                            // left, top, width, height in the drawable's pixels
  float4 drawable;                                                             // xy
};
struct present_out {
  float4 position [[position]];
  float2 texel;
};
vertex present_out present_vertex(uint id [[vertex_id]], constant present_uniforms &p [[buffer(0)]]) {
  float2 corner = float2(float(id & 1u), float((id >> 1) & 1u));
  float2 pixel = p.rectangle.xy + corner * p.rectangle.zw;
  float2 at = pixel / p.drawable.xy * 2.0 - 1.0;
  present_out out;
  out.position = float4(at.x, -at.y, 0.0, 1.0);
  out.texel = corner;
  return out;
}
fragment float4 present_fragment(present_out in [[stage_in]], texture2d<float> frame [[texture(0)]], sampler nearest [[sampler(0)]]) {
  return float4(frame.sample(nearest, in.texel).rgb, 1.0);
}
// The frame times' readout over it, by its alpha.
fragment float4 present_blended_fragment(present_out in [[stage_in]], texture2d<float> frame [[texture(0)]], sampler nearest [[sampler(0)]]) {
  return frame.sample(nearest, in.texel);
}
