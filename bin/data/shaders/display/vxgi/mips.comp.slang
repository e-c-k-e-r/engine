#define COMPUTE 1
#define SPD 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/functions.slangh"

[[vk::constant_id(0)]] const uint REGIONS = 8;
[[vk::constant_id(1)]] const uint MIPS = 9; // 256^3 texture = 9 mips

struct PushBlock {
	uint mips;
	uint cascade;
	uint numWorkGroups;
	uint workGroupOffset;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant_;

[[vk::binding(0, 0)]] Sampler3D voxelRadiance[REGIONS];
[[vk::binding(1, 0)]] [[vk::image_format("rgba8")]] globallycoherent RWTexture3D<float4> voxelMips[REGIONS * (MIPS - 1)];

[[vk::binding(2, 0)]] RWStructuredBuffer<uint> spdCounter;


// 8^3 = 512 threads
groupshared float4 s_colorAlpha[512];
groupshared uint s_isLastWG;

float4 reduce8(float4 v[8]) {
	float3 color = float3(0.0);
	float alpha = 0.0;

	for( int i = 0; i < 8; ++i ) {
		float a = float(uint(v[i].a * 255.0 + 0.5) & 0xF) / 15.0;
		color += v[i].rgb * a;
		alpha += a;
	}

	if ( alpha > 0.001 ) color /= alpha;
	alpha /= 8.0;

	uint lum4 = uint(clamp(luma(color), 0.0, 1.0) * 15.0) & 0xF;
	uint alpha4 = uint(clamp(alpha, 0.0, 1.0) * 15.0) & 0xF;
	return float4(color, float((lum4 << 4) | alpha4) / 255.0);
}

int3 index3D(uint idx, uint sizeX, uint sizeY) {
	return int3( idx % sizeX, (idx / sizeX) % sizeY, idx / (sizeX * sizeY) );
}

float4 reduceFromShared( uint lid, uint dst ) {
	int3 pos = index3D(lid, dst, dst) * 2;
	float4 v[8];
	uint src = dst * 2;
	for ( int z = 0; z < 2; ++z ) {
		for ( int y = 0; y < 2; ++y ) {
			for ( int x = 0; x < 2; ++x ) {
				int3 p = pos + int3(x,y,z);
				uint flatIdx = p.x + p.y * src + p.z * src * src;
				v[x + y*2 + z*4] = s_colorAlpha[flatIdx];
			}
		}
	}
	return reduce8(v);
}

[shader("compute")]
[numthreads(8, 8, 8)]
void main( uint3 workGroupID : SV_GroupID, uint localInvocationIndex : SV_GroupIndex ) {
	uint lid = localInvocationIndex;
	int3 wgID = int3(workGroupID);

	// mip 0 => 1
	if ( 1 < PushConstant_.mips ) {
		int3 gid = wgID * 8 + index3D(lid, 8, 8);
		int3 pos = gid * 2;

		float4 v[8];
		v[0] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(0,0,0), 0));
		v[1] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(1,0,0), 0));
		v[2] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(0,1,0), 0));
		v[3] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(1,1,0), 0));
		v[4] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(0,0,1), 0));
		v[5] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(1,0,1), 0));
		v[6] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(0,1,1), 0));
		v[7] = voxelRadiance[PushConstant_.cascade].Load(int4(pos + int3(1,1,1), 0));

		float4 color = reduce8(v);
		voxelMips[PushConstant_.cascade + PushConstant_.mips * 0][gid] = color;
		s_colorAlpha[lid] = color;
	}
	GroupMemoryBarrierWithGroupSync();

	// mip 1 => 2 => 3 => 4
	int threads[3] = { 64, 8, 1 };
	int edges[3]   = { 4, 2, 1 };
	
	{
		for ( int i = 0; i < 3; ++i ) {
			uint mipLevel = i + 2;
			if ( mipLevel < PushConstant_.mips ) {
				if ( lid < threads[i] ) {
					float4 color = reduceFromShared(lid, edges[i]);
					int3 pos = wgID * edges[i] + index3D(lid, edges[i], edges[i]);
					voxelMips[PushConstant_.cascade + PushConstant_.mips * (mipLevel - 1)][pos] = color;
					s_colorAlpha[lid] = color;
				}
			}
			GroupMemoryBarrierWithGroupSync();
		}
	}
	if ( PushConstant_.mips <= 5 ) return; // bail if 16^3 or smaller
	// atomic sync
	
	{
		if ( lid == 0 ) {
			uint ticket;
			InterlockedAdd(spdCounter[0], 1, ticket);
			s_isLastWG = (ticket == PushConstant_.numWorkGroups - 1) ? 1 : 0;
		}
		GroupMemoryBarrierWithGroupSync();
		if ( s_isLastWG == 0 ) return; // use last workgroup
		if ( lid == 0 ) spdCounter[0] = 0; // reset for next frame
	}
	// mip 4 => 5
	if ( 5 < PushConstant_.mips ) {
		int3 pos = index3D(lid, 8, 8) * 2;
		uint m4_idx = PushConstant_.cascade + PushConstant_.mips * 3;
		float4 v[8];
		v[0] = voxelMips[m4_idx][pos + int3(0,0,0)];
		v[1] = voxelMips[m4_idx][pos + int3(1,0,0)];
		v[2] = voxelMips[m4_idx][pos + int3(0,1,0)];
		v[3] = voxelMips[m4_idx][pos + int3(1,1,0)];
		v[4] = voxelMips[m4_idx][pos + int3(0,0,1)];
		v[5] = voxelMips[m4_idx][pos + int3(1,0,1)];
		v[6] = voxelMips[m4_idx][pos + int3(0,1,1)];
		v[7] = voxelMips[m4_idx][pos + int3(1,1,1)];

		float4 color = reduce8(v);
		voxelMips[PushConstant_.cascade + PushConstant_.mips * 4][pos / 2] = color;
		s_colorAlpha[lid] = color;
	}
	GroupMemoryBarrierWithGroupSync();

	// mip 5 => 6 => 7 => 8
	for ( int i = 0; i < 3; ++i ) {
		uint mipLevel = i + 6; // Mips 6, 7, 8
		if ( mipLevel < PushConstant_.mips ) {
			if ( lid < threads[i] ) {
				float4 color = reduceFromShared(lid, edges[i]);
				int3 pos = index3D(lid, edges[i], edges[i]);
				voxelMips[PushConstant_.cascade + PushConstant_.mips * (mipLevel - 1)][pos] = color;
				s_colorAlpha[lid] = color;
			}
		}
		GroupMemoryBarrierWithGroupSync();
	}
}
