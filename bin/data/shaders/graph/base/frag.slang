#define FRAGMENT 1
#define CAN_DISCARD 1

#define MAX_TEXTURES textures.getCount()

[[vk::constant_id(0)]] const uint TEXTURES = 1;

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

#if BARYCENTRIC && !BARYCENTRIC_CALCULATE
	// AMD has a specific extension with a helpful intrinsic, but it's not necessary
	#if AMD
		#define BARYCENTRIC_STABILIZE 1
	#else
		#define BARYCENTRIC_STABILIZE 0
	#endif
#endif
#ifndef BARYCENTRIC_STABILIZE
	#define BARYCENTRIC_STABILIZE 0
#endif

[[vk::binding(6, 0)]] Sampler2D samplerTextures[TEXTURES];
[[vk::binding(7, 0)]] StructuredBuffer<DrawCommand, Std140DataLayout> drawCommands;
[[vk::binding(8, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;
[[vk::binding(9, 0)]] StructuredBuffer<InstanceAddresses, Std140DataLayout> addresses;
[[vk::binding(10, 0)]] StructuredBuffer<Material, Std140DataLayout> materials;
[[vk::binding(11, 0)]] StructuredBuffer<Texture, Std140DataLayout> textures;
[[vk::binding(12, 0)]] StructuredBuffer<Light, Std140DataLayout> lights;

#include "../../common/functions.slangh"

struct FragmentInput {
	[[vk::location(0)]] nointerpolation uint4 inId;
	[[vk::location(1)]] nointerpolation float4 inPOS0;
	// with AMD's stabilization the vertices' original values are fetched through GetAttributeAtVertex
#if BARYCENTRIC_STABILIZE
	[[vk::location(2)]] nointerpolation float4 inPOS1;
#else
	[[vk::location(2)]] float4 inPOS1;
#endif
	[[vk::location(3)]] float3 inPosition;
	[[vk::location(4)]] float2 inUv;
	[[vk::location(5)]] float4 inColor;
	[[vk::location(6)]] float2 inSt;
	[[vk::location(7)]] float3 inNormal;
	[[vk::location(8)]] float3 inTangent;
};

struct FragmentOutput {
	uint2 outId : SV_Target0;
#if BARYCENTRIC
	float2 outBary : SV_Target1;
#else
	float4 outUv : SV_Target1;
	float4 outNormal : SV_Target2;
#endif
};

[shader("fragment")]
FragmentOutput main(
	FragmentInput input,
	uint primitiveID : SV_PrimitiveID
#if BARYCENTRIC && !BARYCENTRIC_CALCULATE
	, float3 baryCoord : SV_Barycentrics
#endif
) {
	FragmentOutput output;

	const uint triangleID = primitiveID; // uint(input.inId.x);
	const uint drawID = uint(input.inId.y);
	const uint instanceID = uint(input.inId.z);

#if CAN_DISCARD
	const DrawCommand drawCommand = drawCommands[drawID];
	const Instance instance = instances[instanceID];
	const Material material = materials[instance.materialID];

	surface.uv.xy = wrap(input.inUv.xy);
	// (the gradients the albedo is sampled with: `sampleTexture` takes them from the surface, and left unset they are an undefined value, not zero. The compiler is free to make anything of that, and on Nvidia the alpha of a masked texture was a random texel's: the transparent parts of a sign passed the cutoff at random and were shaded black. They are taken before any discard, which would leave the neighbours' undefined)
	surface.dUvDx = ddx(input.inUv);
	surface.dUvDy = ddy(input.inUv);
	surface.uv.z = mipLevel(surface.dUvDx, surface.dUvDy);
	
	surface.st.xy = wrap(input.inSt.xy);
	surface.st.z = mipLevel(ddx(input.inSt), ddy(input.inSt));

	float4 A = input.inColor * material.colorBase;	
	// sample albedo
	if ( validTextureIndex( material.indexAlbedo ) ) {
		A = sampleTexture( material.indexAlbedo );
	}
	// alpha mode OPAQUE
	if ( material.modeAlpha == 0 ) {
		A.a = 1;
	// alpha mode BLEND
	} else if ( material.modeAlpha == 1 ) {

	// alpha mode MASK
	} else if ( material.modeAlpha == 2 ) {
		if ( A.a < abs(material.factorAlphaCutoff) ) discard;
		A.a = 1;
	// alpha mode EMISSIVE
	} else if ( material.modeAlpha == 3 ) {
		A.a = 1;
	}
	if ( A.a < 0.0001 ) discard;

#if !BARYCENTRIC
	output.outUv = float4(surface.uv.xy, surface.st.xy);
	output.outNormal = float4( encodeNormals(input.inNormal), encodeNormals(input.inTangent) );
#endif

#endif

	output.outId = uint2(triangleID + 1, instanceID + 1);

#if BARYCENTRIC && !BARYCENTRIC_CALCULATE
	float3 bary = float3(baryCoord.xy, 1 - baryCoord.x - baryCoord.y);
	// AMD's barycentric emits a different order for coords
	#if AMD
		bary = bary.yzx;
	#endif
	#if BARYCENTRIC_STABILIZE
		float4 v0 = GetAttributeAtVertex(input.inPOS1, 0);
		float4 v1 = GetAttributeAtVertex(input.inPOS1, 1);
		float4 v2 = GetAttributeAtVertex(input.inPOS1, 2);
		if (all(v0 == input.inPOS0)) output.outBary = encodeBarycentrics(bary.yzx);
		else if (all(v1 == input.inPOS0)) output.outBary = encodeBarycentrics(bary.zxy);
		else if (all(v2 == input.inPOS0)) output.outBary = encodeBarycentrics(bary.xyz);
	#else
		output.outBary = encodeBarycentrics(bary.xyz);
	#endif
#endif
	return output;
}
