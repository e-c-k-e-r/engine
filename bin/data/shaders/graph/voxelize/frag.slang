#define FRAGMENT 1
#define DEFERRED_SAMPLING 0
#define CUBEMAPS 1

#define BLEND 0
#define USE_LIGHTMAP 1
[[vk::constant_id(0)]] const uint TEXTURES = 512;
[[vk::constant_id(1)]] const uint REGIONS = 16;

#define MAX_TEXTURES textures.getCount()
#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

[[vk::binding(7, 0)]] Sampler2D samplerTextures[TEXTURES];
[[vk::binding(8, 0)]] StructuredBuffer<DrawCommand, Std140DataLayout> drawCommands;
[[vk::binding(9, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(10, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(11, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(12, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(13, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;
[[vk::binding(14, 0)]] StructuredBuffer<Region, Std140DataLayout> regions;

[[vk::binding(15, 0)]] [[vk::image_format("r32ui")]] RWTexture3D<uint> voxelId[REGIONS];
[[vk::binding(16, 0)]] [[vk::image_format("r32ui")]] RWTexture3D<uint> voxelNormal[REGIONS];
[[vk::binding(17, 0)]] [[vk::image_format("r32ui")]] RWTexture3D<uint> voxelRadiance[REGIONS];
[[vk::binding(18, 0)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> voxelOutput[REGIONS];

#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] nointerpolation uint4 inId;
	[[vk::location(1)]] nointerpolation float4 inPOS0;
	[[vk::location(2)]] float4 inPOS1;
	[[vk::location(3)]] float3 inPosition;
	[[vk::location(4)]] float2 inUv;
	[[vk::location(5)]] float4 inColor;
	[[vk::location(6)]] float2 inSt;
	[[vk::location(7)]] float3 inNormal;
	[[vk::location(8)]] float3 inTangent;
};

[shader("fragment")]
void main( FragmentInput input ) {
	// the derivatives first: after a discard the neighbours of a pixel that was discarded have none, and the gradients the textures are sampled with are the surface's (see graph/base/frag.slang)
	const float2 uvDx = ddx(input.inUv), uvDy = ddy(input.inUv);
	const float2 stDx = ddx(input.inSt), stDy = ddy(input.inSt);

	const uint REGION_INDEX = input.inId.w;
	if ( REGIONS <= REGION_INDEX ) discard;

	Region region = regions[REGION_INDEX];

	const float3 P = (input.inPosition.xyz - region.minBounds) / (region.maxBounds - region.minBounds);
	const float epsilon = 0.001;
	if ( any(P < float3(-epsilon)) || any(P > float3(1.0 + epsilon)) ) discard;

	const uint triangleID = uint(input.inId.x);
	const uint drawID = uint(input.inId.y);
	const uint instanceID = uint(input.inId.z);

	surface.uv.xy = wrap(input.inUv.xy);
	surface.dUvDx = uvDx;
	surface.dUvDy = uvDy;
	surface.uv.z = mipLevel(uvDx, uvDy);
	surface.st.xy = input.inSt;
	surface.st.z = mipLevel(stDx, stDy);

	const DrawCommand drawCommand = drawCommands[drawID];
	const Instance instance = instances[instanceID];
	const Material material = materials[instance.materialID];
	surface.instance = instance;

	float4 A = material.colorBase;

	if ( validTextureIndex( material.indexAlbedo ) ) {
		A = sampleTexture( material.indexAlbedo );
	}
	if ( material.modeAlpha == 0 ) {
		A.a = 1;
	} else if ( material.modeAlpha == 2 ) {
		if ( A.a < abs(material.factorAlphaCutoff) ) discard;
		A.a = 1;
	}
	if ( A.a == 0 ) discard;

#if USE_LIGHTMAP
	if ( validTextureIndex( instance.lightmapID ) ) {
		A.rgb *= sampleTexture( instance.lightmapID, input.inSt, stDx, stDy ).rgb;
	}
#endif

	float3 N = input.inNormal;
	float3 T = input.inTangent;
	T = normalize(T - dot(T, N) * N);
	float3 B = cross(T, N);
	// columns are (tangent, bitangent, normal)
	float3x3 TBN = transpose(float3x3(T, B, N));
	if ( any(T != float3(0)) && validTextureIndex( material.indexNormal ) ) {
		N = mul(TBN, normalize( sampleTexture( material.indexNormal ).xyz * 2.0 - 1.0 ));
	}

	const int3 voxelSize = imageSizeXYZ(voxelOutput[NONUNIFORM(REGION_INDEX)]);
	const int3 uvw = int3(P * float3(voxelSize));

	{
		uint packedId = ( instanceID + 1 ) << 16 | ( drawID + 1 );
		InterlockedMax(voxelId[NONUNIFORM(REGION_INDEX)][uvw], packedId);
	}
	{
		float2 N_E = encodeNormals( normalize( N ) );
		uint packedNormal = packHalf2x16(N_E);
		InterlockedMax(voxelNormal[NONUNIFORM(REGION_INDEX)][uvw], packedNormal);
	}
	{
		uint l = uint(clamp(luma(A.rgb), 0.0, 1.0) * 15.0) & 0xF;
		uint a = uint(clamp(		A.a, 0.0, 1.0) * 15.0) & 0xF;
		float packedLumaAlpha = float((l << 4) | a) / 255.0;
		uint packedRadiance = packUnorm4x8(float4(A.rgb, packedLumaAlpha));
		InterlockedMax(voxelRadiance[NONUNIFORM(REGION_INDEX)][uvw], packedRadiance);
	}
}
