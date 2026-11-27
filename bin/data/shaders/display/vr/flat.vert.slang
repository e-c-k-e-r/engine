#include "../../common/macros.slangh"
#include "../../common/structs.slangh"

struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] nointerpolation uint outPass;
};

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

struct UBO {
	Viewport viewport[6];
};
[[vk::binding(0, 0)]] ConstantBuffer<UBO> camera;

static const float2 positions[6] = {
    float2(-1.0, -1.0),
    float2( 1.0, -1.0),
    float2(-1.0,  1.0),
    float2(-1.0,  1.0),
    float2( 1.0, -1.0),
    float2( 1.0,  1.0)
};

static const float2 uvs[6] = {
    float2(0.0, 0.0),
    float2(1.0, 0.0),
    float2(0.0, 1.0),
    float2(0.0, 1.0),
    float2(1.0, 0.0),
    float2(1.0, 1.0)
};

[shader("vertex")]
VertexOutput main( uint vertexIndex : SV_VulkanVertexID ) {
	VertexOutput output;
	output.outUv = uvs[vertexIndex];
	output.outPass = PushConstant.pass;
	output.position = mul(camera.viewport[PushConstant.pass].projection, mul(camera.viewport[PushConstant.pass].view, float4(positions[vertexIndex], 0.0f, 1.0f)));
	return output;
}
