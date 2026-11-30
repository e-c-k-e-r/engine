#define COMPUTE 1

#define VXGI 1
#define GAMMA_CORRECT 1
#define PBR 0
#define LAMBERT 1
#define LIGHTING_IN_WORLD_SPACE 1

[[vk::constant_id(0)]] const uint TEXTURES = 512;
[[vk::constant_id(1)]] const uint CUBEMAPS = 128;
[[vk::constant_id(2)]] const uint REGIONS = 16;

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

struct UBO {
	EyeMatrices eyes[2];

	Settings settings;
};
[[vk::binding(0, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(1, 0)]] StructuredBuffer<DrawCommand, Std140DataLayout> drawCommands;
[[vk::binding(2, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(3, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(4, 0)]] StructuredBuffer<Object, Std140DataLayout> objects;
[[vk::binding(5, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(6, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(7, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;

[[vk::binding(8, 0)]] Sampler2D samplerTextures[TEXTURES];
[[vk::binding(9, 0)]] SamplerCube samplerCubemaps[CUBEMAPS];

[[vk::binding(10, 0)]] [[vk::image_format("r32ui")]] RWTexture3D<uint> voxelId[REGIONS];
[[vk::binding(11, 0)]] [[vk::image_format("r32ui")]] RWTexture3D<uint> voxelNormal[REGIONS];
[[vk::binding(12, 0)]] [[vk::image_format("r32ui")]] RWTexture3D<uint> voxelRadiance[REGIONS];
[[vk::binding(13, 0)]] [[vk::image_format("rgba8")]] RWTexture3D<float4> voxelOutput[REGIONS];
[[vk::binding(14, 0)]] StructuredBuffer<Region, Std140DataLayout> regions; // (the regions' bounds: where a voxel is in the world; bound by the render mode, after the other buffers)

#include "../../common/functions.slangh"
#include "../../common/light.slangh"
#include "../../common/ambient.slangh"
// shadows are traced through the voxels everywhere else, not here
#undef VXGI
#define VXGI 0
#include "../../common/shadows.slangh"

// (the opposite of packHalf2x16, which the raster packs the voxels' normals with)
float2 unpackHalf2x16( uint v ) {
	return float2( f16tof32( v & 0xFFFF ), f16tof32( v >> 16 ) );
}

[shader("compute")]
[numthreads(8, 8, 8)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	globalInvocationID = dispatchThreadID;

	const float3 tUvw = float3(dispatchThreadID);
	for ( uint REGION = 0; REGION < REGIONS; ++REGION ) {
#if 0
		float4 A = unpackUnorm4x8(voxelRadiance[REGION][int3(tUvw)]);
		A.a = length(luma(A.rgb)) > 0.001 ? 1 : 0;
		voxelOutput[REGION][int3(tUvw)] = A;
#else
		surface.pass = 0; // PushConstant.pass;
		surface.fragment = float4(0);
		surface.light = float4(0);
		surface.motion = float2(0);
		surface.material.indirect = float4(0);

		const uint packedID = voxelId[REGION][int3(tUvw)];
		const uint2 ID = uint2(
			(packedID & 0xFFFF),
			(packedID >> 16)
		);
		const bool DISCARD_DUE_TO_DIVERGENCE = ID.x == 0 || ID.y == 0;

		const uint drawID = ID.x == 0 ? 0 : ID.x - 1;
		const uint instanceID = ID.y == 0 ? 0 : ID.y - 1;

	//	if ( ID.x == 0 || ID.y == 0 ) {
	#if 1
		if ( DISCARD_DUE_TO_DIVERGENCE ) {
			voxelOutput[REGION][int3(tUvw)] = float4(0);
			continue;
		}
	#endif
	
		const DrawCommand drawCommand = drawCommands[drawID];
		surface.instance = instances[instanceID];
		surface.object = objects[surface.instance.objectID];
		const Material material = materials[surface.instance.materialID];
		surface.material.albedo = material.colorBase;
		surface.fragment = material.colorEmissive;

	#if 0
		float4 A = voxelOutput[REGION][int3(tUvw)];
	#else
		float4 A = unpackUnorm4x8(voxelRadiance[REGION][int3(tUvw)]);
		A.a = float(uint(A.a * 255.0 + 0.5) & 0xF) / 15.0;
	#endif

		// where the voxel is and which way its surface faces (the raster stored them: the id and the normal; the position is the voxel's centre in its region), which is what the lights need to light it
		{
			const Region region = regions[REGION];
			const float3 uvw = (tUvw + 0.5) / float(max(region.resolution, 1u));
			surface.position.world = region.minBounds + uvw * (region.maxBounds - region.minBounds);
			surface.ray.origin = ubo.eyes[0].eyePos.xyz; // (the eye the cascades of a sun are measured from)
			surface.normal.world = decodeNormals( unpackHalf2x16( voxelNormal[REGION][int3(tUvw)] ) );
		}

		surface.material.albedo = A;
		surface.material.metallic = material.factorMetallic;
		surface.material.roughness = material.factorRoughness;
		surface.material.occlusion = material.factorOcclusion;

		const float3 ambient = ubo.settings.lighting.ambient.rgb * surface.material.occlusion;
		if ( validTextureIndex( surface.instance.lightmapID ) ) {
			surface.fragment.rgb += surface.material.albedo.rgb;
		} else {
			// (a prop bounces the ambient light of the place it stands in too)
			surface.fragment.rgb += surface.material.albedo.rgb * ( ambient + ambientCube( surface.object, surface.normal.world ) * surface.material.occlusion );
		#if PBR
			pbr();
		#elif LAMBERT
			lambert();
		#endif
		}
		surface.fragment.rgb += surface.light.rgb;

	#if TONE_MAP
		toneMap(surface.fragment.rgb, ubo.settings.bloom.exposure);
	#endif
	#if GAMMA_CORRECT
		gammaCorrect(surface.fragment.rgb, 1.0 / ubo.settings.bloom.gamma);
	#endif

		if ( DISCARD_DUE_TO_DIVERGENCE ) {
			voxelOutput[REGION][int3(tUvw)] = float4(0);
		} else {
			voxelOutput[REGION][int3(tUvw)] = float4(surface.fragment.rgb, surface.material.albedo.a);
		}
#endif
	}
}
