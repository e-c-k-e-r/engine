#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

struct GeometryInput {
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

struct GeometryOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] nointerpolation uint4 outId;
	[[vk::location(1)]] nointerpolation float4 outPOS0;
	[[vk::location(2)]] float4 outPOS1;
	[[vk::location(3)]] float3 outPosition;
	[[vk::location(4)]] float2 outUv;
	[[vk::location(5)]] float4 outColor;
	[[vk::location(6)]] float2 outSt;
	[[vk::location(7)]] float3 outNormal;
	[[vk::location(8)]] float3 outTangent;
};

struct UBO {
	float granularity;
	float occlusionFalloff;
	uint shadows;
	uint padding1;
};
[[vk::binding(5, 0)]] ConstantBuffer<UBO> ubo;

[[vk::binding(6, 0)]] StructuredBuffer<Region, Std140DataLayout> regions;

#define USE_CROSS 0

[shader("geometry")]
[maxvertexcount(3)]
void main( triangle GeometryInput input[3], inout TriangleStream<GeometryOutput> triangleStream ) {
	const float3 triMin = min(input[0].inPosition, min(input[1].inPosition, input[2].inPosition));
	const float3 triMax = max(input[0].inPosition, max(input[1].inPosition, input[2].inPosition));

	uint emittedTriangles = 0;
	for (uint r = 0; r < regions.getCount(); ++r) {
		Region region = regions[r];
		if ( region.resolution == 0 ) continue;

		const float margin = (region.maxBounds.x - region.minBounds.x) / float(region.resolution) * 1.0;

		bool intersects = (triMin.x - margin <= region.maxBounds.x && triMax.x + margin >= region.minBounds.x) &&
						  (triMin.y - margin <= region.maxBounds.y && triMax.y + margin >= region.minBounds.y) &&
						  (triMin.z - margin <= region.maxBounds.z && triMax.z + margin >= region.minBounds.z);

		if ( !intersects ) continue;
		const float HALF_PIXEL = (region.maxBounds.x - region.minBounds.x) / float(region.resolution) * 0.5;
		const float3 C = ( input[0].inPosition + input[1].inPosition + input[2].inPosition ) / 3.0;

#if USE_CROSS
		const float3 N = abs(cross(input[2].inPosition - input[0].inPosition, input[1].inPosition - input[0].inPosition));
#else
		const float3 N = abs(input[0].inNormal + input[1].inNormal + input[2].inNormal);
		 uint A = N.y > N.x ? 1 : 0;
		 A = N.z > N[A] ? 2 : A;
#endif

		float3 P[3];
		[unroll]
		for( uint i = 0; i < 3; ++i ){
			float3 localPos = (input[i].inPosition - region.minBounds) / (region.maxBounds - region.minBounds);
			P[i] = localPos * 2.0 - 1.0;
		}


		[unroll]
		for( uint i = 0; i < 3; ++i ){
			const float3 D = normalize( input[i].inPosition - C ) * HALF_PIXEL;
			float3 projectedD = D / (region.maxBounds - region.minBounds) * 2.0;

			GeometryOutput output;
			output.outPosition = input[i].inPosition + D;
			output.outPOS0 = input[i].inPOS0;
			output.outPOS1 = input[i].inPOS1;
			output.outUv = input[i].inUv;
			output.outSt = input[i].inSt;
			output.outColor = input[i].inColor;
			output.outNormal = input[i].inNormal;
			output.outTangent = input[i].inTangent;
			output.outId = input[i].inId;
			output.outId.w = r;

			const float3 finalP = P[i] + projectedD;
		#if USE_CROSS
			if ( N.z > N.x && N.z > N.y ) output.position = float4(finalP.x, finalP.y, 0, 1);
			else if ( N.x > N.y && N.x > N.z ) output.position = float4(finalP.y, finalP.z, 0, 1);
			else output.position = float4(finalP.x, finalP.z, 0, 1);
		#else
			if ( A == 0 ) output.position = float4(finalP.zy, 0, 1 );
			else if ( A == 1 ) output.position = float4(finalP.xz, 0, 1 );
			else if ( A == 2 ) output.position = float4(finalP.xy, 0, 1 );
		#endif
			triangleStream.Append(output);
		}
		triangleStream.RestartStrip();

		emittedTriangles++;
		if ( emittedTriangles >= 4 ) break;
	}
}
