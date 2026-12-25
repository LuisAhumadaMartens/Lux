Texture2D<float4> source_image : register(t0, space2);
SamplerState source_sampler : register(s0, space2);

cbuffer VideoEffectParams : register(b0, space3) {
  float4 extent;
  float4 parameters[4];
};

struct PixelInput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
  float gain = parameters[0].x;
  float lift = parameters[0].y;
  float rows = parameters[0].z;
  float scale = parameters[1].x;
  float4 pixel = source_image.SampleLevel(source_sampler, input.uv, 0.0);
  float3 colour = pixel.bgr * gain + lift;
  colour.g = lerp(colour.g, input.uv.y, rows);
  colour.b = lerp(colour.b, extent.x / extent.z, scale);
  return float4(colour, 0.0);
}
