// the glyphs, then the images drawn this frame (gui.cpp IMAGE_SLOTS)
#define IMAGES 256
[[vk::binding(0, 0)]] Sampler2D samplerTextures[IMAGES];
#define samplerTexture samplerTextures[0]

struct FragmentInput {
	[[vk::location(0)]] float2 inUv;
	[[vk::location(1)]] float4 inColor;
	[[vk::location(2)]] nointerpolation float2 inStyle;
	[[vk::location(3)]] nointerpolation float4 inShape;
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
	// 5: a box with round corners, or its edge: its distance from the middle's (uv), in pixels
	if ( input.inStyle.x > 4.5 ) {
		const float2 q = abs( input.inUv ) - input.inShape.xy + input.inShape.z;
		const float d = length( max( q, 0.0 ) ) + min( max( q.x, q.y ), 0.0 ) - input.inShape.z;
		float alpha = saturate( 0.5 - d );
		if ( input.inShape.w > 0.0 ) alpha *= saturate( d + input.inShape.w + 0.5 );
		alpha *= input.inColor.a;
		if ( alpha < 0.004 ) discard;
		return float4( input.inColor.rgb, alpha );
	}
	if ( input.inStyle.x > 3.5 ) return samplerTextures[NonUniformResourceIndex( min( uint( input.inStyle.y + 0.5 ), IMAGES - 1 ) )].Sample( input.inUv ) * input.inColor;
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
