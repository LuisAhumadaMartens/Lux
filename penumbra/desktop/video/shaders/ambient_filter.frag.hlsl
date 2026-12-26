Texture2D<float4> source_image : register(t0, space2);
SamplerState source_sampler : register(s0, space2);

cbuffer AmbientFilterParams : register(b0, space3) {
  float4 stage_values;
  float4 extent;
  float4 backdrop;
  float4 operations[8];
  float4 tints[8];
};

struct PixelInput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

static const int kStageBlur = 1;
static const int kStageColour = 2;

static const int kBrightness = 0;
static const int kContrast = 1;
static const int kSaturate = 2;
static const int kTint = 3;
static const int kOpacity = 4;
static const int kVignette = 5;
static const int kNoise = 6;

static const uint kNoiseTile = 64;

float4 Blurred(float2 uv) {
  float sigma = stage_values.y;
  int radius = int(extent.w);
  float4 total = float4(0.0, 0.0, 0.0, 0.0);
  float weights = 0.0;
  for (int index = -radius; index <= radius; ++index) {
    float distance = float(index) / sigma;
    float weight = exp(-0.5 * distance * distance);
    total += weight * source_image.SampleLevel(source_sampler, uv + stage_values.zw * float(index), 0.0);
    weights += weight;
  }
  return total / weights;
}

float NoiseAt(uint2 position) {
  uint hash = (position.x % kNoiseTile) * 0x9E3779B1u + (position.y % kNoiseTile) * 0x85EBCA77u;
  hash ^= hash >> 15;
  hash *= 0x2C1B3C6Du;
  hash ^= hash >> 12;
  hash *= 0x297A2D39u;
  hash ^= hash >> 15;
  return float(hash >> 24) / 255.0;
}

float VignetteRamp(uint2 position) {
  float2 centred = ((float2(position) + 0.5) / extent.xy) * 2.0 - 1.0;
  float radius = sqrt(dot(centred, centred) / 2.0);
  return saturate((radius - 0.5) * 2.0);
}

float4 Composite(float4 under, float3 colour, float coverage) {
  float kept = under.a * (1.0 - coverage);
  float alpha = coverage + kept;
  if (alpha <= 0.0) {
    return under;
  }
  return saturate(float4((colour * coverage + under.rgb * kept) / alpha, alpha));
}

float4 Applied(int index, float4 pixel, uint2 position) {
  int kind = int(operations[index].x);
  float amount = operations[index].y;
  if (kind == kBrightness) {
    return saturate(float4(pixel.rgb * amount, pixel.a));
  }
  if (kind == kContrast) {
    float offset = 0.5 - 0.5 * amount;
    return saturate(float4(pixel.rgb * amount + offset, pixel.a));
  }
  if (kind == kSaturate) {
    float grey = dot(pixel.rgb, float3(0.213, 0.715, 0.072));
    return saturate(float4(grey + (pixel.rgb - grey) * amount, pixel.a));
  }
  if (kind == kTint) {
    return Composite(pixel, tints[index].rgb, amount * tints[index].a);
  }
  if (kind == kOpacity) {
    return saturate(float4(pixel.rgb, pixel.a * amount));
  }
  if (kind == kVignette) {
    return Composite(pixel, float3(0.0, 0.0, 0.0), amount * VignetteRamp(position));
  }
  if (kind == kNoise) {
    float offset = amount * (2.0 * NoiseAt(position) - 1.0);
    return saturate(float4(pixel.rgb + offset, pixel.a));
  }
  return pixel;
}

float4 main(PixelInput input) : SV_Target0 {
  int stage = int(stage_values.x);
  if (stage == kStageBlur) {
    return Blurred(input.uv);
  }
  float4 pixel = source_image.SampleLevel(source_sampler, input.uv, 0.0);
  if (stage != kStageColour) {
    return pixel;
  }
  uint2 position = uint2(input.position.xy);
  int count = int(extent.z);
  for (int index = 0; index < count; ++index) {
    pixel = Applied(index, pixel, position);
  }
  if (backdrop.a <= 0.0) {
    return pixel;
  }
  return Composite(backdrop, pixel.rgb, pixel.a);
}
