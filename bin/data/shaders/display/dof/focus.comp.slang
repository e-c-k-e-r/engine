#define COMPUTE 1

// distance in focus: autofocus reads the middle of the frame, eased over `speed`

struct UBO {
	float focusDistance;
	float focusRange;
	float maxCoC;
	float nearPlane;

	float speed;
	float dt;
	uint autofocus;
	float skyScale;
};
[[vk::binding(0, 0)]] Sampler2D samplerDepth;
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(2, 0)]] RWStructuredBuffer<float> dofFocus; // [0]: the distance that is in focus now

static const uint SAMPLES = 64;
static const float NOTHING = 1.0e30;
groupshared float distances[SAMPLES];
groupshared float median;
groupshared uint found;

[shader("compute")]
[numthreads(64, 1, 1)]
void main( uint3 groupThreadID : SV_GroupThreadID ) {
	const uint i = groupThreadID.x;
	uint width, height;
	samplerDepth.GetDimensions( width, height );
	const int2 size = int2( width, height );

	// 8x8 patch about the middle, a fiftieth of the frame height apart: crosshair width
	const int step = max( int( height ) / 50, 2 );
	const int2 offset = int2( int( i & 7u ) - 4, int( i >> 3u ) - 4 ) * step + step / 2;
	const int2 at = clamp( size / 2 + offset, int2( 0 ), size - 1 );
	const float depth = samplerDepth.Load( int3( at, 0 ) ).x;
	distances[i] = depth > 1.0e-6 ? ubo.nearPlane / depth : NOTHING;
	if ( i == 0 ) { median = -1.0; found = 0; }
	GroupMemoryBarrierWithGroupSync();

	uint rank = 0, valid = 0;
	for ( uint j = 0; j < SAMPLES; ++j ) {
		if ( distances[j] < NOTHING ) ++valid;
		if ( distances[j] < distances[i] || ( distances[j] == distances[i] && j < i ) ) ++rank;
	}
	if ( distances[i] < NOTHING && rank == valid / 2 ) { median = distances[i]; found = valid; }
	GroupMemoryBarrierWithGroupSync();

	if ( i != 0 ) return;
	const float before = dofFocus[0];
	float focus = ubo.focusDistance;
	if ( ubo.autofocus != 0 ) {
		const float target = found >= SAMPLES / 4 ? clamp( median, 0.25, 200.0 ) : ( before > 0.0 ? before : ubo.focusDistance );
		focus = before > 0.0 ? lerp( before, target, 1.0 - exp( -max( ubo.speed, 0.0 ) * ubo.dt ) ) : target;
	}
	dofFocus[0] = focus;
}
