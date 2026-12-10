[[vk::binding(1, 0)]] Sampler2D samplerTexture;

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] float4 inColor;
};

// signed distance glyphs, 0.5 at the outline, the edge is below that out to EDGE
static const float EDGE = 0.30;

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	const float field = samplerTexture.Sample( input.inUv ).r;
	const float soft = max( 0.7 * fwidth( field ), 0.01 );
	const float fill = smoothstep( 0.5 - soft, 0.5 + soft, field );
	const float outer = smoothstep( EDGE - soft, EDGE + soft, field );
	if ( outer < 0.01 ) discard;
	// edge colour is in the vertex colour's alpha
	float4 color;
	color.rgb = lerp( float3( 0, 0, 0 ), input.inColor.rgb, fill );
	color.a = input.inColor.a * outer;
	return color;
}
