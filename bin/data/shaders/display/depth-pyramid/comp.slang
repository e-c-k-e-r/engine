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

[[vk::binding(0, 0)]] Sampler2D samplerDepth;
[[vk::binding(1, 0)]] [[vk::image_format("r32f")]] globallycoherent RWTexture2D<float> outImage[MIPS];

[[vk::binding(2, 0)]] RWStructuredBuffer<uint> spdCounter;


// FidelityFX' SPD is written for both GLSL and HLSL, Slang takes the latter
#define A_HLSL 1
#define A_GPU 1
#define SPD_NO_WAVE_OPERATIONS 0
#define SPD_LINEAR_SAMPLER 1 // (the loader is given the base of the texels of the first level, once: see SpdLoadSourceImage)
#include "../../ext/ffx_a.h"

groupshared AU1 spd_counter;
groupshared AF1 spd_intermediate[16][16];

// The texel of the first level that the 2x2 texels at `p` (the thread's own, p is even) are: the least of them (the farthest, the depth is reversed). The loader is called once for them (SPD_LINEAR_SAMPLER), where it was called for each of
// the four, which read the four and stored them and made use of one
AF4 SpdLoadSourceImage(ASU2 p, AU1 slice) {
	int2 size = imageSizeXY(outImage[0]);

	// sample depth if in bound, else 0 (0 for reverse-z projection, use 1 if normal projection)
	float d0 = p.x < size.x && p.y < size.y ? samplerDepth.Load(int3(p + int2(0, 0), 0)).x : 0.0;
	float d1 = p.x + 1 < size.x && p.y < size.y ? samplerDepth.Load(int3(p + int2(1, 0), 0)).x : 0.0;
	float d2 = p.x < size.x && p.y + 1 < size.y ? samplerDepth.Load(int3(p + int2(0, 1), 0)).x : 0.0;
	float d3 = p.x + 1 < size.x && p.y + 1 < size.y ? samplerDepth.Load(int3(p + int2(1, 1), 0)).x : 0.0;

	// store to mip 0
	if (p.x < size.x && p.y < size.y) outImage[0][p + int2(0, 0)] = d0;
	if (p.x + 1 < size.x && p.y < size.y) outImage[0][p + int2(1, 0)] = d1;
	if (p.x < size.x && p.y + 1 < size.y) outImage[0][p + int2(0, 1)] = d2;
	if (p.x + 1 < size.x && p.y + 1 < size.y) outImage[0][p + int2(1, 1)] = d3;

	const float d = min(min(d0, d1), min(d2, d3));
	return AF4(d, d, d, d);
}

AF4 SpdLoad(ASU2 p, AU1 slice) {
	// (the sixth of the levels that the first stage stores, one for each tile of 64 x 64: SpdStore puts the n-th of them in `outImage[n + 1]`, which is the level after the source one)
	uint loadMip = min(6u, MIPS - 1);
	float d = outImage[loadMip][p];
	return AF4(d, d, d, d);
}

void SpdStore(ASU2 p, AF4 value, AU1 mip, AU1 slice) {
	if ( mip + 1 < MIPS ) {
		outImage[mip + 1][p] = value.x;
	}
}

AF4 SpdLoadIntermediate(AU1 x, AU1 y) {
		float d = spd_intermediate[x][y];
		return AF4(d, d, d, d);
}
void SpdStoreIntermediate(AU1 x, AU1 y, AF4 value) { spd_intermediate[x][y] = value.x; }
void SpdIncreaseAtomicCounter(AU1 slice) { uint original; InterlockedAdd(spdCounter[0], 1, original); spd_counter = original; }
AU1 SpdGetAtomicCounter() { return spd_counter; }
void SpdResetAtomicCounter(AU1 slice) { spdCounter[0] = 0; }

// min filter
AF4 SpdReduce4(AF4 v0, AF4 v1, AF4 v2, AF4 v3) {
	float minVal = min(min(v0.x, v1.x), min(v2.x, v3.x));
	return AF4(minVal, minVal, minVal, minVal);
}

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
