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

[[vk::binding(4, 0)]] RWStructuredBuffer<uint> spdCounter;

struct UBO {
	float focusDistance;
	float focusRange;
	float maxCoC;
	float nearPlane;
};
[[vk::binding(5, 0)]] ConstantBuffer<UBO> ubo;

// FidelityFX' SPD is written for both GLSL and HLSL, Slang takes the latter
#define A_HLSL 1
#define A_GPU 1
#define SPD_NO_WAVE_OPERATIONS 0
#include "../../ext/ffx_a.h"

groupshared AU1 spd_counter;
groupshared AF4 spd_intermediate[16][16];

float linearizeDepth( float d ) {
	return ubo.nearPlane / max(d, 0.000001);
}

// 0.0 = perfectly in focus, 1.0 = maximum blur
float calculateCoC(float depth) {
	float dist = abs(linearizeDepth(depth) - ubo.focusDistance);
	float coc = clamp(dist / ubo.focusRange, 0.0, 1.0);
	return coc * ubo.maxCoC;
}

AF4 SpdReduce4(AF4 v0, AF4 v1, AF4 v2, AF4 v3);

AF4 SpdLoadSourceImage(ASU2 p, AU1 slice) {
	int2 size = imageSizeXY(imageColor);

	// sample color and depth
	float3 c0 = p.x < size.x && p.y < size.y ? imageColor[p + int2(0, 0)].rgb : float3(0.0);
	float3 c1 = p.x + 1 < size.x && p.y < size.y ? imageColor[p + int2(1, 0)].rgb : float3(0.0);
	float3 c2 = p.x < size.x && p.y + 1 < size.y ? imageColor[p + int2(0, 1)].rgb : float3(0.0);
	float3 c3 = p.x + 1 < size.x && p.y + 1 < size.y ? imageColor[p + int2(1, 1)].rgb : float3(0.0);

	float d0 = p.x < size.x && p.y < size.y ? samplerDepth.Load(int3(p + int2(0, 0), 0)).x : 0.0;
	float d1 = p.x + 1 < size.x && p.y < size.y ? samplerDepth.Load(int3(p + int2(1, 0), 0)).x : 0.0;
	float d2 = p.x < size.x && p.y + 1 < size.y ? samplerDepth.Load(int3(p + int2(0, 1), 0)).x : 0.0;
	float d3 = p.x + 1 < size.x && p.y + 1 < size.y ? samplerDepth.Load(int3(p + int2(1, 1), 0)).x : 0.0;

	// calculate CoC
	float4 p0 = float4(c0, calculateCoC(d0));
	float4 p1 = float4(c1, calculateCoC(d1));
	float4 p2 = float4(c2, calculateCoC(d2));
	float4 p3 = float4(c3, calculateCoC(d3));

	// store mip 0
	if (p.x < size.x && p.y < size.y)		 outImage[0][p + int2(0, 0)] = p0;
	if (p.x + 1 < size.x && p.y < size.y)	 outImage[0][p + int2(1, 0)] = p1;
	if (p.x < size.x && p.y + 1 < size.y)	 outImage[0][p + int2(0, 1)] = p2;
	if (p.x + 1 < size.x && p.y + 1 < size.y) outImage[0][p + int2(1, 1)] = p3;

	return SpdReduce4(p0, p1, p2, p3);
}

AF4 SpdLoad(ASU2 p, AU1 slice) {
	uint loadMip = min(6u - 1, MIPS - 1);
	return outImage[loadMip + 1][p];
}

void SpdStore(ASU2 p, AF4 value, AU1 mip, AU1 slice) {
	if ( mip + 1 < MIPS ) {
		outImage[mip + 1][p] = value;
	}
}

AF4 SpdReduce4(AF4 v0, AF4 v1, AF4 v2, AF4 v3) {
	float maxCoC = max(max(v0.a, v1.a), max(v2.a, v3.a));

	float w0 = v0.a + 0.0001;
	float w1 = v1.a + 0.0001;
	float w2 = v2.a + 0.0001;
	float w3 = v3.a + 0.0001;
	float wSum = w0 + w1 + w2 + w3;

	float3 weightedColor = (v0.rgb * w0 + v1.rgb * w1 + v2.rgb * w2 + v3.rgb * w3) / wSum;

	return float4(weightedColor, maxCoC);
}

AF4 SpdLoadIntermediate(AU1 x, AU1 y) { return spd_intermediate[x][y]; }
void SpdStoreIntermediate(AU1 x, AU1 y, AF4 value) { spd_intermediate[x][y] = value; }

void SpdIncreaseAtomicCounter(AU1 slice) { uint original; InterlockedAdd(spdCounter[0], 1, original); spd_counter = original; }
AU1 SpdGetAtomicCounter() { return spd_counter; }
void SpdResetAtomicCounter(AU1 slice) { spdCounter[0] = 0; }

#include "../../ext/ffx_spd.h"

[shader("compute")]
[numthreads(256, 1, 1)]
void main( uint3 workGroupID : SV_GroupID, uint localInvocationIndex : SV_GroupIndex ) {
	SpdDownsample(
		AU2(workGroupID.xy),
		AU1(localInvocationIndex),
		AU1(PushConstant_.mips - 1),
		AU1(PushConstant_.numWorkGroups),
		AU1(PushConstant_.workGroupOffset)
	);
}
