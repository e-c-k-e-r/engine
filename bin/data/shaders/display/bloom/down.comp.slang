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
[[vk::binding(1, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageBright; // yucky, needed for making things happy
[[vk::binding(2, 0)]] [[vk::image_format("rgba16f")]] globallycoherent RWTexture2D<float4> outImage[MIPS];

[[vk::binding(3, 0)]] RWStructuredBuffer<uint> spdCounter;

struct UBO {
	float threshold;
	float smoothness;
	uint size;
	float padding1;

	float weights[32];
};
[[vk::binding(4, 0)]] ConstantBuffer<UBO> ubo;

// FidelityFX' SPD is written for both GLSL and HLSL, Slang takes the latter
#define A_HLSL 1
#define A_GPU 1
#define SPD_NO_WAVE_OPERATIONS 0
#include "../../ext/ffx_a.h"

groupshared AU1 spd_counter;
groupshared AF4 spd_intermediate[16][16];

float3 applySoftKnee(float3 color, float luminance) {
	float rq = clamp(luminance - ubo.threshold + ubo.smoothness, 0.0, 2.0 * ubo.smoothness);
	rq = (rq * rq) / (4.0 * ubo.smoothness + 0.0001);

	float value = max(rq, luminance - ubo.threshold);

	return color * (value / (max(luminance, 0.0001)));
}

AF4 SpdLoadSourceImage(ASU2 p, AU1 slice) {
	int2 size = imageSizeXY(imageColor);

	// sample color if in bound, else black
	float3 c0 = p.x < size.x && p.y < size.y ? imageColor[p + int2(0, 0)].rgb : float3(0.0);
	float3 c1 = p.x + 1 < size.x && p.y < size.y ? imageColor[p + int2(1, 0)].rgb : float3(0.0);
	float3 c2 = p.x < size.x && p.y + 1 < size.y ? imageColor[p + int2(0, 1)].rgb : float3(0.0);
	float3 c3 = p.x + 1 < size.x && p.y + 1 < size.y ? imageColor[p + int2(1, 1)].rgb : float3(0.0);

	// get luma
	float b0 = luma(c0);
	float b1 = luma(c1);
	float b2 = luma(c2);
	float b3 = luma(c3);

	// soften
	c0 = applySoftKnee(c0, b0);
	c1 = applySoftKnee(c1, b1);
	c2 = applySoftKnee(c2, b2);
	c3 = applySoftKnee(c3, b3);

	// karis luma weighted average
	float w0 = 1.0 / (b0 + 1.0);
	float w1 = 1.0 / (b1 + 1.0);
	float w2 = 1.0 / (b2 + 1.0);
	float w3 = 1.0 / (b3 + 1.0);
	float inv_wsum = 1.0 / (w0 + w1 + w2 + w3);

	// store to mip 0
	if (p.x < size.x && p.y < size.y) outImage[0][p + int2(0, 0)] = float4(c0, 1.0);
	if (p.x + 1 < size.x && p.y < size.y) outImage[0][p + int2(1, 0)] = float4(c1, 1.0);
	if (p.x < size.x && p.y + 1 < size.y) outImage[0][p + int2(0, 1)] = float4(c2, 1.0);
	if (p.x + 1 < size.x && p.y + 1 < size.y) outImage[0][p + int2(1, 1)] = float4(c3, 1.0);

	// average
	return AF4((c0 * w0 + c1 * w1 + c2 * w2 + c3 * w3) * inv_wsum, 1.0);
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

// average filter
AF4 SpdReduce4(AF4 v0, AF4 v1, AF4 v2, AF4 v3) {
	return (v0 + v1 + v2 + v3) * 0.25;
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
