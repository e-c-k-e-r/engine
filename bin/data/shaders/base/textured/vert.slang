#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

// the amount of passes the camera holds,
// Slang can't size an array inside of a uniform buffer from a specialization constant (it's kept so it can still be specialized)
[[vk::constant_id(0)]] const uint PASSES = 1;

struct VertexInput {
	[[vk::location(0)]] float3 inPos;
	[[vk::location(1)]] float2 inUv;
	[[vk::location(2)]] float4 inColor;
	[[vk::location(3)]] float2 inOffset;
};

struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] float4 outColor;
};

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

struct Camera {
	Viewport viewport[6];
};
[[vk::binding(0, 0)]] ConstantBuffer<Camera> camera;

[shader("vertex")]
VertexOutput main( VertexInput input, uint viewIndex : SV_ViewID ) {
	VertexOutput output;

	uint viewportIndex = viewIndex;
	if ( PushConstant.aux == 1 ) viewportIndex += 2;

	output.outUv = input.inUv;
	output.outColor = input.inColor;
	
	float4 clipPos = mul(camera.viewport[viewportIndex].projection, mul(camera.viewport[viewportIndex].view, float4(input.inPos.xyz, 1.0)));
	//clipPos.xy += input.inOffset * (clipPos.w / max(clipPos.w, 1.0));
	clipPos.xy += input.inOffset * min(clipPos.w, 1.0);
	output.position = clipPos;
	return output;
}
