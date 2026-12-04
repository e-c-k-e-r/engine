#define COMPUTE 1

// The chain of the DOF after the first level (the SPD's: the colour of a texel of the frame, weighted by how far out of focus it is, and in its alpha the greatest CoC under it): the levels below it, made one from the one above
// (the sharp does not bleed into the blur); the levels from the coarsest to the finest, each its own colour where what is under it is in focus and the level above it (through a tent filter) where it is out of it, by how far (a level
// a texel is out of focus by one more is another level of blur); and the frame's, which takes between the two levels that its own CoC is between. Every step is a dispatch (`PushConstant.aux` says which: a level, DOWN + a level, FINAL), a level of the chain written where it was.

[[vk::constant_id(0)]] const uint MIPS = 6;

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

static const uint FINAL = 255;
static const uint DOWN = 128; // (DOWN + the level: a level made from the one above it)
static const uint TOP = 8; // (the coarsest level that is blurred to: a sixty-fourth of the frame is as wide as a blur is)

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> imageColor;
[[vk::binding(1, 0)]] Sampler2D samplerDepth;
[[vk::binding(2, 0)]] Sampler2D samplerDof;
[[vk::binding(3, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outImage[MIPS];

struct UBO {
	float focusDistance;
	float focusRange;
	float maxCoC;
	float nearPlane;

	float speed;
	float dt;
	uint autofocus;
	float skyScale; // (how much the sky's camera has the world smaller by: its distances times this are the world's)
};
[[vk::binding(4, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(5, 0)]] RWStructuredBuffer<float> dofFocus;

static int2 frameSize;

// The distance of a depth from the eye. What the sky's camera draws is in a band of the depth behind the world's (see DeferredRenderMode: SKY_DEPTH of it at its nearest, and less the farther it is from the sky's camera): its distance
// from that camera is the band's top times the near plane over the depth, and the world has it as far again as the sky is scaled, `skyScale` times (a hill that is a sixteenth of the size and a sixteenth of the way is where it
// would be if it were the world's). A scene that has no sky's camera has no scale, and what is in the band is as far as the depth can say
static const float SKY_DEPTH = 1.0e-6;
float eyeDistance( float d ) {
	if ( d <= SKY_DEPTH ) return ( ubo.skyScale > 0.0 ? ubo.skyScale : 1.0 ) * SKY_DEPTH * ubo.nearPlane / max( d, 1.0e-12 );
	return ubo.nearPlane / d;
}

float calculateCoC( float depth ) {
	// where there is no depth nothing was drawn: the sky that is a picture (the skybox's cube), which is not blurred, and what is blurred is not blurred into it. What the sky's camera draws, the 3D skybox (the buildings that are
	// far away), has a depth in a band behind the world's, and is as far out of focus as the distance that the band says it is at
	if ( depth <= 0.0 ) return 0.0;
	float dist = abs(eyeDistance(depth) - dofFocus[0]);
	return clamp(dist / ubo.focusRange, 0.0, 1.0) * ubo.maxCoC;
}

int2 levelSize( uint level ) { return max( frameSize >> level, int2( 1 ) ); }

// a point of a level, read through the sampler (linear, and not nearer the edge than half a texel, which the sampler would take from the other side of the frame)
float3 sampleLevel( uint level, float2 uv ) {
	const float2 edge = 0.5 / float2( levelSize( level ) );
	return samplerDof.SampleLevel( clamp( uv, edge, 1.0 - edge ), float( level ) ).rgb;
}

// a level of the chain at a point of the frame, through a tent filter of nine taps (1 2 1 / 2 4 2 / 1 2 1 of the level's texels about the point, each tap one that is made between four): it is smooth where a single tap of a
// level that is a sixteenth of the frame is blocks
float3 tent( float2 uv, uint level ) {
	const float2 texel = 1.0 / float2( levelSize( level ) );
	float3 sum = float3( 0.0 );
	[unroll] for ( int y = -1; y <= 1; ++y ) {
		[unroll] for ( int x = -1; x <= 1; ++x ) {
			sum += sampleLevel( level, uv + float2( x, y ) * texel ) * float( ( 2 - abs( x ) ) * ( 2 - abs( y ) ) );
		}
	}
	return sum * ( 1.0 / 16.0 );
}

// a level after the first, from the one above it: 4 x 4 of its texels with the weights of a tent (1 3 3 1 each way) and of how far out of focus each is, and the greatest CoC of the four in the middle: the sharp does not
// bleed into the blur, and what is in focus is not lost to a box of 2 x 2 that is aliased
void down( uint made, int2 texel ) {
	const int2 above = levelSize( made - 1 );
	const float tentWeights[4] = { 1.0, 3.0, 3.0, 1.0 };
	float3 sum = float3( 0.0 );
	float weight = 0.0, greatest = 0.0;
	[unroll] for ( int y = 0; y < 4; ++y ) {
		[unroll] for ( int x = 0; x < 4; ++x ) {
			const int2 at = clamp( texel * 2 + int2( x - 1, y - 1 ), int2( 0 ), above - 1 );
			const float4 s = outImage[made - 1][at];
			const float w = tentWeights[x] * tentWeights[y] * ( s.a + 0.0001 );
			sum += s.rgb * w;
			weight += w;
			if ( x >= 1 && x <= 2 && y >= 1 && y <= 2 ) greatest = max( greatest, s.a );
		}
	}
	outImage[made][texel] = float4( sum / weight, greatest );
}

// a level of the chain: its own colour, and the blur above it by how far out of focus it is
void up( uint level, int2 texel ) {
	const float4 own = outImage[level][texel];
	const float outOfFocus = saturate( own.a * float( MIPS - 1 ) - float( level ) );
	float3 color = own.rgb;
	if ( outOfFocus > 0.0 ) color = lerp( own.rgb, tent( ( float2( texel ) + 0.5 ) / float2( levelSize( level ) ), level + 1 ), outOfFocus );
	outImage[level][texel] = float4( color, own.a );
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 dispatchThreadID : SV_DispatchThreadID ) {
	const int2 texel = int2(dispatchThreadID.xy);
	const uint stage = PushConstant.aux;
	const uint top = min(TOP, MIPS - 1); // (a small frame has fewer levels)
	uint imageWidth, imageHeight;
	imageColor.GetDimensions(imageWidth, imageHeight);
	frameSize = int2(imageWidth, imageHeight);

	if ( stage != FINAL && stage >= DOWN ) {
		const uint made = stage - DOWN;
		const int2 size = levelSize( made );
		if ( texel.x >= size.x || texel.y >= size.y || made < 2 || made > top ) return;
		down( made, texel );
		return;
	}

	if ( stage != FINAL ) {
		const int2 size = levelSize( stage );
		if ( texel.x >= size.x || texel.y >= size.y || stage == 0 || stage >= top ) return;
		up( stage, texel );
		return;
	}

	if ( texel.x >= frameSize.x || texel.y >= frameSize.y ) return;
	const float2 uv = ( float2(texel) + 0.5 ) / float2(frameSize);
	// the level of blur of the pixel itself (not of what is about it: what is in focus stays sharp at the edge of what is not)
	const float target = min( calculateCoC( samplerDepth.SampleLevel( uv, 0.0 ).r ) * float( MIPS - 1 ), float( top ) );
	if ( target <= 0.001 ) return;

	const float3 base = imageColor[texel].rgb;
	const uint low = uint( floor( target ) );
	const float between = target - float( low );
	const float3 a = low == 0 ? base : tent( uv, low );
	const float3 b = between > 0.001 && low < top ? tent( uv, low + 1 ) : a;
	imageColor[texel] = float4( lerp( a, b, between ), 1.0 );
}
