[[vk::binding(0, 0)]] Sampler2D samplerTexture;

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] float4 inColor;
	[[vk::location(2)]] nointerpolation float2 inStyle;
};

// how much of the pixel a signed distance glyph covers past `edge`: four samples (small text has many texels to a pixel)
float coverage( float2 uv, float edge ) {
	const float2 dx = ddx( uv ) * 0.354, dy = ddy( uv ) * 0.354;
	const float soft = max( 0.7 * fwidth( samplerTexture.Sample( uv ).r ), 0.01 );
	float sum = 0.0;
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv + dx + dy ).r );
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv + dx - dy ).r );
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv - dx + dy ).r );
	sum += smoothstep( edge - soft, edge + soft, samplerTexture.Sample( uv - dx - dy ).r );
	return sum * 0.25;
}

[shader("fragment")]
float4 main( FragmentInput input ) : SV_Target0 {
	if ( input.inStyle.x < 0.5 ) return input.inColor;
	float3 rgb = input.inColor.rgb;
	float alpha;
	// 3: a glyph made at its size, coverage as it is
	if ( input.inStyle.x > 2.5 ) alpha = samplerTexture.Sample( input.inUv ).r;
	// 2: the dark edge, drawn under the string's fills
	else if ( input.inStyle.x > 1.5 ) { rgb = float3( 0, 0, 0 ); alpha = coverage( input.inUv, 0.5 - 0.2 * input.inStyle.y ); }
	// 1: signed distances, 0.5 at the outline
	else alpha = coverage( input.inUv, 0.5 );
	alpha *= input.inColor.a;
	if ( alpha < 0.004 ) discard;
	return float4( rgb, alpha );
}
