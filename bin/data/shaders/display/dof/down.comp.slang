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
[[vk::binding(1, 0)]] Sampler2D samplerDepth; // (read as it is drawn: a depth format is not a storage image)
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
	float skyScale; // (how much the sky's camera has the world smaller by: its distances times this are the world's)
};
[[vk::binding(4, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(5, 0)]] RWStructuredBuffer<float> dofFocus; // (the distance that is in focus: made by dof/focus.comp.slang, before this)

// The distance of a depth from the eye. What the sky's camera draws is in a band of the depth behind the world's (see DeferredRenderMode: SKY_DEPTH of it at its nearest, and less the farther it is from the sky's camera): its distance
// from that camera is the band's top times the near plane over the depth, and the world has it as far again as the sky is scaled, `skyScale` times (a hill that is a sixteenth of the size and a sixteenth of the way is where it
// would be if it were the world's). A scene that has no sky's camera has no scale, and what is in the band is as far as the depth can say
static const float SKY_DEPTH = 1.0e-6;
float eyeDistance( float d ) {
	if ( d <= SKY_DEPTH ) return ( ubo.skyScale > 0.0 ? ubo.skyScale : 1.0 ) * SKY_DEPTH * ubo.nearPlane / max( d, 1.0e-12 );
	return ubo.nearPlane / d;
}

// 0.0 = perfectly in focus, 1.0 = maximum blur
float calculateCoC(float depth, float focus) {
	// where there is no depth nothing was drawn: the sky that is a picture (the skybox's cube), which is not blurred, and has no weight in what is. What the sky's camera draws, the 3D skybox (the buildings that are far
	// away), has a depth in a band behind the world's, and is as far out of focus as the distance that the band says it is at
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

// The first level of the chain, made by a group of 16 x 16 threads for the 16 x 16 texels of it that are 32 x 32 of the frame's: a texel of it is the reduction of the four reductions of the 2x2 blocks that start at the 2x2 texels it is
// the base of, p, p + (1, 0), p + (0, 1) and p + (1, 1), which is the 3 x 3 texels from p. What is read is the 33 x 33 of the group, once each, with its CoC, and put in the group's memory, where the threads read their 3 x 3: each of
// the texels was read nine times from the image and from the depth (by the threads whose 3 x 3 it is in), and what the pass spent its time on was the loads, which it is the number of that decides
groupshared float4 tile[33 * 33]; // (the colour, and the CoC)

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 groupID : SV_GroupID, uint3 local : SV_GroupThreadID ) {
	if ( PushConstant_.mips < 2 ) return; // (the first level of the chain only: the ones after it are made by the steps of the upsample's shader)
	const int2 size = imageSizeXY(imageColor);
	const int2 origin = int2(groupID.xy) * 32;
	const uint index = local.y * 16 + local.x;
	const float focus = dofFocus[0];

	for ( uint i = index; i < 33 * 33; i += 256 ) {
		// (past the edge of the frame it is the texel at the edge: black with the CoC of no depth was the heaviest of the four, and the frame's last row and column were dark and blurred)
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

	// (mip 0 is not stored: it is the colour and the CoC of the frame, which the upsample has at the texel it reads them at, and was 40 MB of writes at 3440 x 1440)

	outImage[1][texel] = reduce4(
		reduce4(v[0][0], v[0][1], v[1][0], v[1][1]),
		reduce4(v[1][0], v[1][1], v[2][0], v[2][1]),
		reduce4(v[0][1], v[0][2], v[1][1], v[1][2]),
		reduce4(v[1][1], v[1][2], v[2][1], v[2][2])
	);
}
