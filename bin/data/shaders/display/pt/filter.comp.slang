#define COMPUTE 1

// The filter of the light the paths make (see rt.slangh, ptTemporalResolve). What the shading made of it for a pixel is a sample of it kept over some frames: not yet smooth where the frames are few (a place that was behind
// something a frame ago has one), and this makes it so by spreading it over the pixels about that are of the same place (their distance from the camera, the way they face, and how much they differ in light, by how much
// the light is known to differ there): the filter of Schied et al., "Spatiotemporal Variance-Guided Filtering", with the passes of it (a 5 x 5 kernel each, the taps twice as far apart every time) a dispatch each: `PushConstant.aux` is which
// pass it is (the low bits), and 0x100 if it is the last, which puts what the filter made of the light in the frame. The shading put the light that the pixel has in the frame already, times what the surface takes of it
// (`ptAux`: what it takes in 10 bits for a colour, and that the pixel has light of the paths at all): what is put here is what the filter made of it less what was put, times what the surface takes.
// The light the pass reads is the kept light of the frame (what `ptTemporal` has for the frame that was shaded last: the pass before for the later ones, in `ptFilter`, A and B in turn), with how far and which way each pixel is.

#include "../../common/macros.slangh"
#include "../../common/structs.slangh"
#include "../../common/ptpack.slangh"

struct PushBlock {
	uint pass;
	uint draw;
	uint aux;
};
[[vk::push_constant]] ConstantBuffer<PushBlock> PushConstant;

[[vk::binding(0, 0)]] [[vk::image_format("rgba16f")]] RWTexture2DArray<float4> imageColor;

struct UBO {
	EyeMatrices eyes[2];

	Settings settings;
};
[[vk::binding(1, 0)]] ConstantBuffer<UBO> ubo;
[[vk::binding(2, 0)]] RWStructuredBuffer<uint4> ptTemporal;  // (two frames of the kept light, one after the other: x y the light and how many frames it is, z the distance from the camera, w the way it faces)
[[vk::binding(3, 0)]] RWStructuredBuffer<uint2> ptFilter;    // (A, then B: the light, and how much it differs about the pixel)
[[vk::binding(4, 0)]] RWStructuredBuffer<uint> ptAux;        // (what the surface takes of the light in 10 bits each for red, green, blue, over 4; the bit 30 set where the pixel has light of the paths)

static const float PT_VARIANCE_MAX = 6.0e4; // (the variance is kept in halves, which are infinite past 65504: an infinity times the weight of a pixel that is not of the place is not a number)
static const uint GROUP = 16;
static const uint MAX_TILE = GROUP + 16; // (the taps of the last pass are 4 apart, the kernel's reach 2 of them: 8 pixels about the group)

groupshared float4 tileLight[MAX_TILE * MAX_TILE]; // (the light, and how much it differs)
groupshared float2 tileHistory[MAX_TILE * MAX_TILE]; // (how many frames the light of the pixel is of, and the root of the mean of the square of its luminance: see ptpack.slangh)
groupshared float tileDepth[MAX_TILE * MAX_TILE];  // (negative: the pixel has nothing to give)
groupshared uint tileNormal[MAX_TILE * MAX_TILE];  // (the normal, 10 bits each)

uint packNormal( float3 n ) {
	const uint3 q = uint3( clamp( n * 0.5 + 0.5, 0.0, 1.0 ) * 1023.0 + 0.5 );
	return q.x | ( q.y << 10u ) | ( q.z << 20u );
}
float3 unpackNormal( uint p ) {
	return float3( float( p & 1023u ), float( ( p >> 10u ) & 1023u ), float( ( p >> 20u ) & 1023u ) ) * ( 2.0 / 1023.0 ) - 1.0;
}
float2 unpackPair( uint v ) {
	return float2( f16tof32( v & 0xFFFFu ), f16tof32( v >> 16u ) );
}

[shader("compute")]
[numthreads(16, 16, 1)]
void main( uint3 groupID : SV_GroupID, uint3 local : SV_GroupThreadID ) {
	uint width, height, layers;
	imageColor.GetDimensions( width, height, layers );
	const uint plane = width * height;
	const uint layer = groupID.z;
	const uint pass = PushConstant.aux & 0xFFu;
	const bool last = ( PushConstant.aux & 0x100u ) != 0u;
	const int step = 1 << int( pass );
	const int reach = 2 * step;
	const int tile = int( GROUP ) + 2 * reach;
	const int2 size = int2( width, height );
	// (which of the two frames of the kept light is of this frame is not the filter's to know from its own uniforms, which are not always the shading's for the frame: the shading says it, in the aux word of each pixel it put light in)
	const uint currentBase = layer * plane;
	const uint frameSize = plane * layers;
	const uint readFilter = ( ( pass + 1u ) & 1u ) * plane * layers + layer * plane; // (the pass before wrote A for the first of them...: pass 1 reads A, which pass 0 wrote, pass 2 reads B)
	const uint writeFilter = ( pass & 1u ) * plane * layers + layer * plane;
	const int2 origin = int2( groupID.xy ) * int( GROUP ) - reach;
	const uint index = local.y * GROUP + local.x;

	// the tile: the light, where it is and which way it faces, of every pixel the group's kernels reach, once each
	for ( uint i = index; i < uint( tile * tile ); i += GROUP * GROUP ) {
		const int2 q = origin + int2( int( i ) % tile, int( i ) / tile );
		float4 light = float4( 0 );
		float2 history = float2( 0 );
		float depth = -1.0;
		uint normal = 0u;
		if ( all( q >= 0 ) && all( q < size ) ) {
			const uint at = uint( q.x ) + uint( q.y ) * width;
			if ( ( ptAux[layer * plane + at] & 0x40000000u ) != 0u ) {
				const uint4 h = ptTemporal[( ( ptAux[layer * plane + at] >> 31u ) * frameSize ) + currentBase + at];
				depth = asfloat( h.z );
				// (the way it faces was kept as the octahedral one: see ptTemporalResolve)
				const float2 ang = unpackPair( h.w ) * 2.0 - 1.0;
				const float2 scth = float2( sin( ang.x * PI ), cos( ang.x * PI ) );
				const float2 scphi = float2( sqrt( max( 1.0 - ang.y * ang.y, 0.0 ) ), ang.y );
				normal = packNormal( normalize( float3( scth.y * scphi.x, scth.x * scphi.x, scphi.y ) ) );
				history = float2( ptUnpackKept( h.y >> 16u ), ptUnpackRms( h.y >> 16u ) );
				if ( pass == 0u ) light = float4( unpackPair( h.x ), f16tof32( h.y & 0xFFFFu ), 0.0 );
				else {
					const uint2 f = ptFilter[readFilter + at];
					light = float4( unpackPair( f.x ), unpackPair( f.y ).x, min( unpackPair( f.y ).y, PT_VARIANCE_MAX ) );
				}
			}
		}
		tileLight[i] = light;
		tileHistory[i] = history;
		tileDepth[i] = depth;
		tileNormal[i] = normal;
	}
	GroupMemoryBarrierWithGroupSync();

	const int2 pixel = int2( groupID.xy ) * int( GROUP ) + int2( local.xy );
	if ( pixel.x >= size.x || pixel.y >= size.y ) return;
	const int centre = ( int( local.y ) + reach ) * tile + int( local.x ) + reach;
	const float depthP = tileDepth[centre];
	if ( depthP < 0.0 ) return; // (no light of the paths here)
	const float4 lightP = tileLight[centre];
	const float3 normalP = unpackNormal( tileNormal[centre] );
	const float lumaP = dot( lightP.rgb, float3( 0.2126, 0.7152, 0.0722 ) );

	// how much the light differs about the pixel, for the first pass (the later ones have what the one before made): over the 3 x 3 that are of this place
	float variance = lightP.a;
	if ( pass == 0u ) {
		float sum = 0.0, sumSquare = 0.0, count = 0.0, shown = 0.0;
		[unroll]
		for ( int y = -1; y <= 1; ++y ) {
			[unroll]
			for ( int x = -1; x <= 1; ++x ) {
				const int t = centre + y * tile + x;
				if ( tileDepth[t] < 0.0 || abs( tileDepth[t] - depthP ) > 0.1 * depthP || dot( unpackNormal( tileNormal[t] ), normalP ) < 0.8 ) continue;
				const float l = dot( tileLight[t].rgb, float3( 0.2126, 0.7152, 0.0722 ) );
				sum += l; sumSquare += l * l; count += 1.0;
				// (and how much the light of the pixel has shown over its frames, for the one frame it is the mean of: a pixel's own is not a number that can be filtered by: where it happens to be small the pixel is left as it is,
				// which is the speck. The neighbours' of the same place are averaged in, as the variance of the neighbours' light is)
				const float2 hq = tileHistory[t];
				shown += max( hq.y * hq.y - l * l, 0.0 ) / max( hq.x, 1.0 );
			}
		}
		const float mean = sum / max( count, 1.0 );
		variance = max( sumSquare / max( count, 1.0 ) - mean * mean, 0.0 );
		// (what the place has shown over the frames it is of is better than what its neighbours show, for a place that has them: the variance of the light of one frame, over the frames, is how much the light is known to differ.
		// For the few frames that a place has, the neighbours' is)
		const float2 had = tileHistory[centre];
		const float temporal = shown / max( count, 1.0 );
		variance = min( lerp( variance, temporal, saturate( ( had.x - 2.0 ) * 0.25 ) ), PT_VARIANCE_MAX );
	}

	// how the depth changes across the pixel (the plane that the pixel is on): what a pixel that is of the same plane is from where it is
	const float dzdx = 0.5 * ( ( tileDepth[centre + 1] >= 0.0 ? tileDepth[centre + 1] : depthP ) - ( tileDepth[centre - 1] >= 0.0 ? tileDepth[centre - 1] : depthP ) );
	const float dzdy = 0.5 * ( ( tileDepth[centre + tile] >= 0.0 ? tileDepth[centre + tile] : depthP ) - ( tileDepth[centre - tile] >= 0.0 ? tileDepth[centre - tile] : depthP ) );

	static const float kernel[5] = { 1.0 / 16.0, 1.0 / 4.0, 3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0 };
	float3 sum = float3( 0 );
	float varianceSum = 0.0, weightSum = 0.0;
	const float sigmaLuma = 4.0 * sqrt( max( variance, 0.0 ) ) + 1.0e-4;
	for ( int y = -2; y <= 2; ++y ) {
		for ( int x = -2; x <= 2; ++x ) {
			const int2 offset = int2( x, y ) * step;
			const int t = centre + offset.y * tile + offset.x;
			const float depthQ = tileDepth[t];
			if ( depthQ < 0.0 ) continue;
			const float4 lightQ = tileLight[t];
			const float k = kernel[x + 2] * kernel[y + 2];
			const float wDepth = exp( -abs( depthP - depthQ ) / ( abs( dzdx * float( offset.x ) + dzdy * float( offset.y ) ) + 0.003 * depthP + 1.0e-4 ) );
			const float wNormal = pow( max( dot( normalP, unpackNormal( tileNormal[t] ) ), 0.0 ), 64.0 );
			const float wLuma = exp( -abs( lumaP - dot( lightQ.rgb, float3( 0.2126, 0.7152, 0.0722 ) ) ) / sigmaLuma );
			const float w = k * wDepth * wNormal * wLuma;
			sum += lightQ.rgb * w;
			varianceSum += lightQ.a * w * w;
			weightSum += w;
		}
	}
	const float3 filtered = weightSum > 1.0e-6 ? sum / weightSum : lightP.rgb;
	const float filteredVariance = weightSum > 1.0e-6 ? ( pass == 0u ? variance : varianceSum / ( weightSum * weightSum ) ) : variance;

	if ( !last ) {
		ptFilter[writeFilter + uint( pixel.x ) + uint( pixel.y ) * width] = uint2(
			f32tof16( filtered.r ) | ( f32tof16( filtered.g ) << 16u ),
			f32tof16( filtered.b ) | ( f32tof16( min( filteredVariance, PT_VARIANCE_MAX ) ) << 16u )
		);
		return;
	}
	// (what the shading put in the frame was the light the pixel had of its own, which this was the first pass of: what is there is wrong by the difference, times what the surface takes)
	const uint packed = ptAux[layer * plane + uint( pixel.x ) + uint( pixel.y ) * width];
	const uint4 own = ptTemporal[( ( packed >> 31u ) * frameSize ) + currentBase + uint( pixel.x ) + uint( pixel.y ) * width];
	const float3 shaded = float3( unpackPair( own.x ), f16tof32( own.y & 0xFFFFu ) );
	const float3 takes = float3( float( packed & 1023u ), float( ( packed >> 10u ) & 1023u ), float( ( packed >> 20u ) & 1023u ) ) * ( 4.0 / 1023.0 );
	const uint3 at = uint3( pixel, layer );
	imageColor[at] = float4( imageColor[at].rgb + takes * ( filtered - shaded ), imageColor[at].a );
}
