#define COMPUTE 1

[[vk::constant_id(0)]] const uint MIPS = 6;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] Sampler2D samplerDepth;
[[vk::binding(2, 0)]] Sampler2D samplerDof;

struct UBO {
	float focusDistance;
	float focusRange;
	float maxCoC;
	float nearPlane;
};
[[vk::binding(3, 0)]] ConstantBuffer<UBO> ubo;


float linearizeDepth( float d ) {
	return ubo.nearPlane / max(d, 0.000001);
}

float calculateCoC( float depth ) {
	float dist = abs(linearizeDepth(depth) - ubo.focusDistance);
	return clamp(dist / ubo.focusRange, 0.0, 1.0) * ubo.maxCoC;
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

	float3 base = imageColor[texel].rgb;
	float depth = samplerDepth.SampleLevel( uv, 0.0 ).r;

	float pixelCoC = calculateCoC(depth);

	float4 neighborhoodDof = samplerDof.SampleLevel( uv, 1.0 );
	float neighborhoodCoC = neighborhoodDof.a;

	float effectiveCoC = max(pixelCoC, neighborhoodCoC);

	if ( effectiveCoC > 0.001 ) {
		float targetMip = effectiveCoC * float(MIPS - 1);

		float4 dofSample = samplerDof.SampleLevel( uv, targetMip );

		float blendFactor = smoothstep( 0.0, 0.1, effectiveCoC );

		base = lerp( base, dofSample.rgb, blendFactor );
	}

	imageColor[texel] = float4(base, 1.0);
}
