#define COMPUTE 1
#define SPD 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

[[vk::constant_id(0)]] const uint MIPS = 6;

struct PushBlock {
	uint mips;
	uint numWorkGroups;
	uint workGroupOffset;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant_;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] Sampler2D samplerDepth;
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageBright; // yucky, needed for making things happy
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] globallycoherent RWTexture2D<float4> outImage[MIPS];

struct UBO {
	float focusDistance;
	float focusRange;
	float maxCoC;
	float nearPlane;

	float speed;
	float dt;
	uint autofocus;
	float skyScale;
};
[[vk::binding(4, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(5, 0)]] RWStructuredBuffer<float> dofFocus;

// distance of a depth from the eye; the sky camera's band is behind the world's, scaled by `skyScale`
// no sky camera, no scale
static const float SKY_DEPTH = 1.0e-6;
float eyeDistance( float d ) {
	if ( d <= SKY_DEPTH ) return ( ubo.skyScale > 0.0 ? ubo.skyScale : 1.0 ) * SKY_DEPTH * ubo.nearPlane / max( d, 1.0e-12 );
	return ubo.nearPlane / d;
}

// 0.0 = perfectly in focus, 1.0 = maximum blur
float calculateCoC(float depth, float focus) {
	// no depth is the sky picture, not blurred
	if ( depth <= 0.0 ) return 0.0;
	float dist = abs(eyeDistance(depth) - focus);
	float coc = clamp(dist / ubo.focusRange, 0.0, 1.0);
	return coc * ubo.maxCoC;
}

// The CoC-weighted mean of four texels, with the greatest of their CoCs
float4 reduce4(float4 v0, float4 v1, float4 v2, float4 v3) {
	float maxCoC = max(max(v0.a, v1.a), max(v2.a, v3.a));

	float w0 = v0.a + 0.0001;
	float w1 = v1.a + 0.0001;
	float w2 = v2.a + 0.0001;
	float w3 = v3.a + 0.0001;
	float wSum = w0 + w1 + w2 + w3;

	float3 weightedColor = (v0.rgb * w0 + v1.rgb * w1 + v2.rgb * w2 + v3.rgb * w3) / wSum;

	return float4(weightedColor, maxCoC);
}

// first level: each texel reduces four 2x2 blocks, 16x16 group covers 32x32 of the frame
groupshared float4 tile[33 * 33]; // the colour, and the CoC

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 groupID : SV_GroupID, uint3 local : SV_GroupThreadID ) {
	if ( PushConstant_.mips < 2 ) return;
	const int2 size = imageSizeXY(imageColor);
	const int2 origin = int2(groupID.xy) * 32;
	const uint index = local.y * 16 + local.x;
	const float focus = dofFocus[0];

	for ( uint i = index; i < 33 * 33; i += 256 ) {
		const int2 q = min(origin + int2(i % 33, i / 33), size - 1);
		tile[i] = float4(imageColor[q].rgb, calculateCoC(samplerDepth.Load(int3(q, 0)).x, focus));
	}
	GroupMemoryBarrierWithGroupSync();

	const int2 texel = int2(groupID.xy) * 16 + int2(local.xy);
	const int2 first = max(size >> 1, int2(1));
	if ( texel.x >= first.x || texel.y >= first.y ) return;

	float4 v[3][3];
	[unroll] for ( int y = 0; y < 3; ++y ) {
		[unroll] for ( int x = 0; x < 3; ++x ) {
			v[y][x] = tile[(local.y * 2 + y) * 33 + local.x * 2 + x];
		}
	}

	// mip 0 is not stored, upsample has it from the frame

	outImage[1][texel] = reduce4(
		reduce4(v[0][0], v[0][1], v[1][0], v[1][1]),
		reduce4(v[1][0], v[1][1], v[2][0], v[2][1]),
		reduce4(v[0][1], v[0][2], v[1][1], v[1][2]),
		reduce4(v[1][1], v[1][2], v[2][1], v[2][2])
	);
}
