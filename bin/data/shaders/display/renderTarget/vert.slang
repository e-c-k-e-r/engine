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

[shader("vertex")]
VertexOutput main( uint vertexIndex : SV_VulkanVertexID ) {
	VertexOutput output;
	output.outUv = float2((vertexIndex << 1) & 2, vertexIndex & 2);
	output.outPass = PushConstant.pass;
	output.position = float4(output.outUv * 2.0f + -1.0f, 0.0f, 1.0f);
	return output;
}
