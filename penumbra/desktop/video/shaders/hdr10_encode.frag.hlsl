Texture2D<float4> linear_scene : register(t0, space2);
SamplerState scene_sampler : register(s0, space2);

struct PixelInput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

static const float kPqM1 = 2610.0 / 16384.0;
static const float kPqM2 = 2523.0 / 4096.0 * 128.0;
static const float kPqC1 = 3424.0 / 4096.0;
static const float kPqC2 = 2413.0 / 4096.0 * 32.0;
static const float kPqC3 = 2392.0 / 4096.0 * 32.0;
static const float kPqPeakNits = 10000.0;

float4 main(PixelInput input) : SV_Target0 {
  float3 nits = linear_scene.Sample(scene_sampler, input.uv).rgb;
  float3 power = pow(saturate(nits / kPqPeakNits), kPqM1);
  float3 pq = pow((kPqC1 + (kPqC2 * power)) / (1.0 + (kPqC3 * power)), kPqM2);
  return float4(pq, 1.0);
}
