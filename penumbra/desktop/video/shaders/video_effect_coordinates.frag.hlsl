Texture2D<float4> source_image : register(t0, space2);
SamplerState source_sampler : register(s0, space2);

struct PixelInput {
  float4 position : SV_Position;
  float2 uv : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target0 {
  float4 pixel = source_image.SampleLevel(source_sampler, input.uv, 0.0);
  return float4(pixel.r, input.uv.y, pixel.b, pixel.a);
}
