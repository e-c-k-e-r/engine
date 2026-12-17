[[vk::binding(1, 0)]] Sampler2D samplerTexture;

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] float4 inColor;
};

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	float4 outColor;
	float4 color = samplerTexture.Sample( input.inUv ) * input.inColor;
	if ( color.a == 0.0f ) discard;
	
	outColor.rgb = color.rgb * color.a; // (the forward pass blends premultiplied)
	outColor.a = color.a;
	return outColor;
}
