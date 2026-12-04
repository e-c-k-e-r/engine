#define COMPUTE 1

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

uint4 uvec2_16x4( uint2 i ) {
	uint4 converted;

	converted.x = (i.x >>  0) & 0xFFFF;
	converted.y = (i.x >> 16) & 0xFFFF;
	converted.z = (i.y >>  0) & 0xFFFF;
	converted.w = (i.y >> 16) & 0xFFFF;

	return converted;
}

// the joints of a skin are where its instance says (the instance buffer is the scene's, and the instance is the first draw's of the graphic): the place of the skin in the joints is not known when this is bound, as it depends on
// the skins that come before it, and is not in the primitive that it is bound from (that is -1 there)
struct SkinningPush {
	uint instanceID;
	uint vertexCount;
};
[[vk::push_constant]] ConstantBuffer<SkinningPush> push;

typealias Joint = column_major float4x4;
[[vk::binding(0, 0)]] StructuredBuffer<Joint, Std140DataLayout> joints;

[[vk::binding(1, 0)]] StructuredBuffer<float> verticesInPos;
[[vk::binding(2, 0)]] StructuredBuffer<uint2> verticesInJoints;
[[vk::binding(3, 0)]] StructuredBuffer<float4> verticesInWeights;

[[vk::binding(4, 0)]] RWStructuredBuffer<float> verticesOutPos;

[[vk::binding(5, 0)]] StructuredBuffer<Instance, Std140DataLayout> instances;

[shader("compute")]
[numthreads(32, 1, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	const uint i = dispatchThreadID.x;

	if ( i >= push.vertexCount ) return;
	const int jointID = instances[push.instanceID].jointID;
	if ( jointID < 0 ) return;

	const float3 inPos = float3( verticesInPos[i * 3 + 0], verticesInPos[i * 3 + 1], verticesInPos[i * 3 + 2] );
	const uint4 inJoints = uvec2_16x4(verticesInJoints[i]);
	const float4 inWeights = verticesInWeights[i];

	float4 inPos4 = float4(inPos, 1.0);
    float3 outPos = mul(joints[jointID + int(inJoints.x)], inPos4).xyz * inWeights.x
                  + mul(joints[jointID + int(inJoints.y)], inPos4).xyz * inWeights.y
                  + mul(joints[jointID + int(inJoints.z)], inPos4).xyz * inWeights.z
                  + mul(joints[jointID + int(inJoints.w)], inPos4).xyz * inWeights.w;

	verticesOutPos[i * 3 + 0] = outPos[0];
	verticesOutPos[i * 3 + 1] = outPos[1];
	verticesOutPos[i * 3 + 2] = outPos[2];
}
