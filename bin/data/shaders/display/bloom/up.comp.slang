#define COMPUTE 1

[[vk::constant_id(0)]] const uint MIPS = 6;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] Sampler2D samplerBloom;

struct UBO {
	float threshold;
	float smoothness;
	uint size;
	float padding1;

	float weights[32];
};
[[vk::binding(2, 0)]] ConstantBuffer<UBO> ubo;

// 9-tap bilinear tent filter
float3 tentFilter(Sampler2D tex, float2 uv, float lod) {
	uint texWidth, texHeight, texLevels;
	tex.GetDimensions(int(lod), texWidth, texHeight, texLevels);
	float2 texSize = float2(texWidth, texHeight);
	float4 d = (1.0 / texSize.xyxy) * float4(1.0, 1.0, -1.0, 0.0);

	float3 s = tex.SampleLevel(uv - d.xy, lod).rgb;
	s += tex.SampleLevel(uv - d.wy, lod).rgb * 2.0;
	s += tex.SampleLevel(uv - d.zy, lod).rgb;
	s += tex.SampleLevel(uv + d.zw, lod).rgb * 2.0;
	s += tex.SampleLevel(uv,		lod).rgb * 4.0;
	s += tex.SampleLevel(uv + d.xw, lod).rgb * 2.0;
	s += tex.SampleLevel(uv + d.zy, lod).rgb;
	s += tex.SampleLevel(uv + d.wy, lod).rgb * 2.0;
	s += tex.SampleLevel(uv + d.xy, lod).rgb;

	return s * (1.0 / 16.0);
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	int2 texel = int2(dispatchThreadID.xy);
	uint imageWidth, imageHeight;
	imageColor.GetDimensions(imageWidth, imageHeight);
	int2 size = int2(imageWidth, imageHeight);
	if ( texel.x >= size.x || texel.y >= size.y ) return;

	float2 uv = (float2(texel) + 0.5) / float2(size);
	float3 bloomAcc = float3(0.0);
	float weightSum = 0.0;

	for ( uint i = 0; i < min(MIPS, ubo.size); ++i ) {
		float w = ubo.weights[i];
		bloomAcc += samplerBloom.SampleLevel(uv, float(i)).rgb * w;
		//bloomAcc += tentFilter(samplerBloom, uv, float(i)) * w;
		weightSum += w;
	}

	if ( weightSum > 0.0 ) bloomAcc /= weightSum;

	float3 base = imageColor[texel].rgb;
	imageColor[texel] = float4(base + bloomAcc, 1.0);
}
