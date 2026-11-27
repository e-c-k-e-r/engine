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
	output.position = float4(positions[vertexIndex], 0.0f, 1.0f);
	return output;
}
