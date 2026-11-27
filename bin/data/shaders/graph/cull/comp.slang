// the amount of passes the camera buffer holds, groupshared memory is sized by it
[[vk::constant_id(0)]] const uint PASSES = 6;

#define COMPUTE 1
#define QUERY_MIPMAPS 1
#define DEPTH_BIAS 0.00005
#define FRUSTUM_CULLING 0
#define OCCLUSION_CULLING 0 // currently whack
#define LODS 1
#define MAX_LODS 4

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

float mipLevels( float2 size ) {
	return ceil(log2(max(size.x, size.y)));
}
float mipLevels( int2 size ) {
	return ceil(log2(max(size.x, size.y)));
}

float4 aabbToSphere( Bounds bounds ) {
	float4 sphere;
	sphere.xyz = bounds.center;
	sphere.w = length( bounds.extent );
	return sphere;
}

// 2D Polyhedral Bounds of a Clipped, Perspective-Projected 3D Sphere. Michael Mara, Morgan McGuire. 2013
bool projectSphere(float3 C, float r, float znear, float P00, float P11, out float4 aabb)
{
	aabb = float4(0);

	if (C.z < r + znear)
		return false;

	float2 cx = -C.xz;
	float2 vx = float2(sqrt(dot(cx, cx) - r * r), r);
	float2 minx = mul(float2x2(vx.x, -vx.y, vx.y, vx.x), cx);
	float2 maxx = mul(float2x2(vx.x, vx.y, -vx.y, vx.x), cx);

	float2 cy = -C.yz;
	float2 vy = float2(sqrt(dot(cy, cy) - r * r), r);
	float2 miny = mul(float2x2(vy.x, -vy.y, vy.y, vy.x), cy);
	float2 maxy = mul(float2x2(vy.x, vy.y, -vy.y, vy.x), cy);

	aabb = float4(minx.x / minx.y * P00, miny.x / miny.y * P11, maxx.x / maxx.y * P00, maxy.x / maxy.y * P11);
	aabb = aabb.xwzy * float4(0.5f, -0.5f, 0.5f, -0.5f) + float4(0.5f); // clip space -> uv space

	return true;
}

// GLSL's mat[column] (Slang indexes matrices by row)
float4 column( float4x4 m, int c ) {
	return float4(m[0][c], m[1][c], m[2][c], m[3][c]);
}

struct PushBlock {
	uint pass;
	uint passes;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

// Slang can't size an array inside of a uniform buffer from a specialization constant,
// so this is always the maximum amount of passes (which PASSES is specialized to anyways)
struct Camera {
	Viewport viewport[6];
};
[[vk::binding(0, 0)]] ConstantBuffer<Camera> camera;

[[vk::binding(1, 0)]] RWStructuredBuffer<DrawCommand, Std430DataLayout> drawCommands;

[[vk::binding(2, 0)]] RWStructuredBuffer<Instance, Std430DataLayout> instances;

[[vk::binding(3, 0)]] RWStructuredBuffer<LODMetadata, Std430DataLayout> lodMetadata;

[[vk::binding(4, 0)]] RWStructuredBuffer<Object, Std430DataLayout> objects;

[[vk::binding(5, 0)]] Sampler2D samplerDepth;

groupshared float4 sharedPlanes[PASSES][6];

float4 normalizePlane( float4 p ) {
	return p / length(p.xyz);
}

[shader("compute")]
[numthreads(64, 1, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID, uint groupIndex : SV_GroupIndex ) {
	const uint gID = dispatchThreadID.x;
	const uint lID = groupIndex;

	if ( lID == 0 ) {
		for (uint pass = 0; pass < PushConstant.passes; ++pass) {
			float4x4 mat = mul(camera.viewport[pass].projection, camera.viewport[pass].view);
			for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 2; ++j) {
				// planes are built from the matrix' columns
				sharedPlanes[pass][i*2+j].x = mat[3][0] + (j == 0 ? mat[i][0] : -mat[i][0]);
				sharedPlanes[pass][i*2+j].y = mat[3][1] + (j == 0 ? mat[i][1] : -mat[i][1]);
				sharedPlanes[pass][i*2+j].z = mat[3][2] + (j == 0 ? mat[i][2] : -mat[i][2]);
				sharedPlanes[pass][i*2+j].w = mat[3][3] + (j == 0 ? mat[i][3] : -mat[i][3]);
				sharedPlanes[pass][i*2+j] = normalizePlane( sharedPlanes[pass][i*2+j] );
			}
		}
	}
	GroupMemoryBarrierWithGroupSync();

	if ( gID >= drawCommands.getCount() ) return;

	const DrawCommand drawCommand = drawCommands[gID];
	if ( drawCommand.indices == 0 || drawCommand.vertices == 0 ) return;
//	if ( drawCommand.instances > 1 ) return;


	const Instance instance = instances[drawCommand.instanceID];
	const Object object = objects[instance.objectID];

	float4 sphere = aabbToSphere( instance.bounds );
	float3 worldCenter = mul(object.model, float4(sphere.xyz, 1.0)).xyz;

	float scaleX = length(column(object.model, 0).xyz);
	float scaleY = length(column(object.model, 1).xyz);
	float scaleZ = length(column(object.model, 2).xyz);
	float maxScale = max(max(scaleX, scaleY), scaleZ);
	float worldRadius = sphere.w * maxScale;

	bool isVisible = false;
#if FRUSTUM_CULLING
	for ( uint pass = 0; pass < PushConstant.passes; ++pass ) {
		bool insideFrustum = true;
		for ( int p = 0; p < 6; ++p ) {
			if ( dot(sharedPlanes[pass][p].xyz, worldCenter) + sharedPlanes[pass][p].w < -worldRadius ) {
				insideFrustum = false;
				break;
			}
		}
		if ( insideFrustum ) {
			isVisible = true;
			break;
		}
	}
#else
	isVisible = true;
#endif
#if OCCLUSION_CULLING
	if ( isVisible ) {
		isVisible = false;
		for ( uint pass = 0; pass < PushConstant.passes; ++pass ) {
			float4 aabb;
			float3 viewCenter = mul( camera.viewport[pass].view, float4(worldCenter, 1.0) ).xyz;

			float4x4 proj = camera.viewport[pass].projection;
			float znear = proj[2][3];
			float P00 = proj[0][0];
			float P11 = proj[1][1];

			if ( projectSphere(viewCenter, worldRadius, znear, P00, P11, aabb) ) {
				uint pyramidWidth, pyramidHeight, pyramidLevels;
				samplerDepth.GetDimensions(0, pyramidWidth, pyramidHeight, pyramidLevels);
				float2 pyramidSize = float2(pyramidWidth, pyramidHeight);
				float width = (aabb.z - aabb.x) * pyramidSize.x;
				float height = (aabb.w - aabb.y) * pyramidSize.y;

				float level = mipLevels(float2(width, height));
				level = max(0.0, level);

				float d1 = samplerDepth.SampleLevel(float2(aabb.x, aabb.y), level).x;
				float d2 = samplerDepth.SampleLevel(float2(aabb.z, aabb.y), level).x;
				float d3 = samplerDepth.SampleLevel(float2(aabb.x, aabb.w), level).x;
				float d4 = samplerDepth.SampleLevel(float2(aabb.z, aabb.w), level).x;

				float depth = min(min(d1, d2), min(d3, d4));
				float depthSphere = znear / (viewCenter.z - worldRadius);

				if ( depthSphere >= depth - DEPTH_BIAS ) {
					isVisible = true;
					break;
				}
			} else {
				isVisible = true;
				break;
			}
		}
	}
#endif
#if FRUSTUM_CULLING || OCCLUSION_CULLING
	drawCommands[gID].instances = isVisible ? 1 : 0;
#endif
#if LODS
	if ( isVisible ) {
		float3 viewCenter = mul(camera.viewport[0].view, float4(worldCenter, 1.0)).xyz;
		float dist = length(viewCenter);
		float P11 = abs(camera.viewport[0].projection[1][1]);
		float projectedSize = (worldRadius * P11) / max(dist, 0.001);

		uint lodLevel = 0;
	/*
		if ( projectedSize < 0.20 ) lodLevel = 1;
		if ( projectedSize < 0.08 ) lodLevel = 2;
		if ( projectedSize < 0.02 ) lodLevel = 3;
		lodLevel = min(lodLevel, MAX_LODS - 1);
		while ( lodLevel > 0 && lodMetadata[drawCommand.instanceID].levels[lodLevel].indices == 0 ) {
			lodLevel--;
		}
	*/

		LOD lod = lodMetadata[gID].levels[lodLevel];

		if ( lod.indices > 0 ) {
			drawCommands[gID].indices = lod.indices;
			drawCommands[gID].indexID = lod.indexID;
			drawCommands[gID].vertexID = lod.vertexID;
			drawCommands[gID].vertices = lod.vertices;
		}
	}
#endif
}
