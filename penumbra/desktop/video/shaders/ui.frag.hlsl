Texture2D<float4> glyph_atlas : register(t0, space2);
Texture2D<float4> icon_atlas : register(t1, space2);
Texture2D<float4> bitmap_image : register(t2, space2);
SamplerState glyph_sampler : register(s0, space2);
SamplerState icon_sampler : register(s1, space2);
SamplerState bitmap_sampler : register(s2, space2);

cbuffer OutputParams : register(b0, space3) {
  float4 output_encoding;
};

struct PixelInput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
  float4 color : TEXCOORD1;
  float4 shape : TEXCOORD2;
  float4 border_color : TEXCOORD3;
  float3 local_kind : TEXCOORD4;
};

static const float kPqM1 = 2610.0 / 16384.0;
static const float kPqM2 = 2523.0 / 4096.0 * 128.0;
static const float kPqC1 = 3424.0 / 4096.0;
static const float kPqC2 = 2413.0 / 4096.0 * 32.0;
static const float kPqC3 = 2392.0 / 4096.0 * 32.0;
static const float kPqPeakNits = 10000.0;
static const float3x3 kBt709ToBt2020 = float3x3(
    0.62740390, 0.32928304, 0.04331307,
    0.06909729, 0.91954040, 0.01136232,
    0.01639144, 0.08801331, 0.89559525);

float3 SrgbToLinear(float3 encoded) {
  float3 clamped = saturate(encoded);
  float3 low = clamped / 12.92;
  float3 high = pow((clamped + 0.055) / 1.055, 2.4);
  return lerp(high, low, step(clamped, 0.04045));
}

float3 NitsToPq(float3 nits) {
  float3 power = pow(saturate(nits / kPqPeakNits), kPqM1);
  return pow((kPqC1 + (kPqC2 * power)) / (1.0 + (kPqC3 * power)), kPqM2);
}

float3 EncodeForTarget(float3 color) {
  if (output_encoding.x < 0.5) {
    return color;
  }
  if (output_encoding.x > 1.5) {
    return SrgbToLinear(color) * output_encoding.y;
  }
  float3 wide = max(mul(kBt709ToBt2020, SrgbToLinear(color)), 0.0);
  return NitsToPq(wide * output_encoding.y);
}

float RoundedBoxDistance(float2 point_from_centre, float2 half_size, float radius) {
  float2 corner = abs(point_from_centre) - half_size + radius;
  return length(max(corner, 0.0)) + min(max(corner.x, corner.y), 0.0) - radius;
}

float4 Premultiply(float4 color, float coverage) {
  return float4(EncodeForTarget(color.rgb) * color.a * coverage, color.a * coverage);
}

float4 PremultipliedBitmap(float4 texel, float opacity) {
  float3 straight = texel.a > 0.0 ? texel.rgb / texel.a : float3(0.0, 0.0, 0.0);
  float alpha = texel.a * opacity;
  return float4(EncodeForTarget(straight) * alpha, alpha);
}

float4 main(PixelInput input) : SV_Target0 {
  float4 bitmap_texel = bitmap_image.Sample(bitmap_sampler, input.uv);
  float glyph_coverage = glyph_atlas.Sample(glyph_sampler, input.uv).r;
  float icon_distance = icon_atlas.Sample(icon_sampler, input.uv).r;
  float icon_width = max(fwidth(icon_distance), 0.0001);
  float icon_coverage = saturate((icon_distance - 0.5) / icon_width + 0.5);

  float box_distance = RoundedBoxDistance(input.local_kind.xy, input.shape.xy, input.shape.z);
  float outer = saturate(0.5 - box_distance);
  float inner = outer;
  if (input.shape.w > 0.0) {
    inner = saturate(0.5 - (box_distance + input.shape.w));
  }
  float4 box = Premultiply(input.color, inner) + Premultiply(input.border_color, outer - inner);

  float kind = input.local_kind.z;
  if (kind > 2.5) {
    return PremultipliedBitmap(bitmap_texel, input.color.a);
  }
  if (kind > 1.5) {
    return Premultiply(input.color, icon_coverage);
  }
  if (kind > 0.5) {
    return Premultiply(input.color, glyph_coverage);
  }
  return box;
}
