// the immediate Gui: positions already in clip space (x, y in -1..1, y down)
struct VertexInput {
	[[vk::location(0)]] float2 inPos;
	[[vk::location(1)]] float2 inUv;
	[[vk::location(2)]] float4 inColor;
	[[vk::location(3)]] float2 inStyle; // x: 0 solid, 1 glyph, 2 a glyph's edge, 3 a glyph at its size, 4 an image, 5 a round box; y: outline (an image: its slot)
	[[vk::location(4)]] float4 inShape; // a round box's half size, its corners' radius, its edge's width (0: filled); its uv is from its middle, in pixels
};

struct VertexOutput {
	float4 position : SV_Position;
	[[vk::location(0)]] float2 outUv;
	[[vk::location(1)]] float4 outColor;
	[[vk::location(2)]] nointerpolation float2 outStyle;
	[[vk::location(3)]] nointerpolation float4 outShape;
};

[shader("vertex")]
VertexOutput main( VertexInput input ) {
	VertexOutput output;
	output.position = float4( input.inPos, 0.0, 1.0 );
	output.outUv = input.inUv;
	output.outColor = input.inColor;
	output.outStyle = input.inStyle;
	output.outShape = input.inShape;
	return output;
}
