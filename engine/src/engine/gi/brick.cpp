#include <uf/engine/gi/brick.h>

#if !UF_ENV_DREAMCAST
#include <cmath>
#include <algorithm>

namespace {
	// (the hot loop is plain floats: it is run for every voxel of every brick near every triangle of a map)
	struct V3 { float x, y, z; };
	inline V3 operator+( V3 a, V3 b ) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline V3 operator-( V3 a, V3 b ) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline V3 operator*( V3 a, float s ) { return { a.x * s, a.y * s, a.z * s }; }
	inline float dot( V3 a, V3 b ) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline V3 of( const pod::Vector3f& v ) { return { v.x, v.y, v.z }; }

	// Ericson, Real-Time Collision Detection, 5.1.5
	V3 closest( V3 p, V3 a, V3 b, V3 c ) {
		const V3 ab = b - a, ac = c - a, ap = p - a;
		const float d1 = dot( ab, ap ), d2 = dot( ac, ap );
		if ( d1 <= 0 && d2 <= 0 ) return a;
		const V3 bp = p - b;
		const float d3 = dot( ab, bp ), d4 = dot( ac, bp );
		if ( d3 >= 0 && d4 <= d3 ) return b;
		const float vc = d1 * d4 - d3 * d2;
		if ( vc <= 0 && d1 >= 0 && d3 <= 0 ) return a + ab * ( d1 / ( d1 - d3 ) );
		const V3 cp = p - c;
		const float d5 = dot( ab, cp ), d6 = dot( ac, cp );
		if ( d6 >= 0 && d5 <= d6 ) return c;
		const float vb = d5 * d2 - d1 * d6;
		if ( vb <= 0 && d2 >= 0 && d6 <= 0 ) return a + ac * ( d2 / ( d2 - d6 ) );
		const float va = d3 * d6 - d5 * d4;
		if ( va <= 0 && ( d4 - d3 ) >= 0 && ( d5 - d6 ) >= 0 ) return b + ( c - b ) * ( ( d4 - d3 ) / ( ( d4 - d3 ) + ( d5 - d6 ) ) );
		const float denom = 1.0f / ( va + vb + vc );
		return a + ab * ( vb * denom ) + ac * ( vc * denom );
	}

	constexpr float SCALE = 32766.0f; // (the distance of a voxel at the edge of the band; the one past it is the unknown)

	uint64_t key( const pod::Vector3i& cell ) {
		constexpr int32_t BIAS = 1 << 20; // (a million bricks either way of the origin, which is farther than any map goes)
		return ( uint64_t( cell.x + BIAS ) & 0x1FFFFF ) | ( ( uint64_t( cell.y + BIAS ) & 0x1FFFFF ) << 21 ) | ( ( uint64_t( cell.z + BIAS ) & 0x1FFFFF ) << 42 );
	}
}

pod::Vector3f uf::gi::closestPoint( const pod::Vector3f& point, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c ) {
	const V3 r = closest( of( point ), of( a ), of( b ), of( c ) );
	return { r.x, r.y, r.z };
}

uint16_t uf::gi::packNormal( const pod::Vector3f& normal ) {
	// octahedral: the sphere folded onto the square (Cigolle et al., A Survey of Efficient Representations for Independent Unit Vectors)
	const float l1 = std::abs( normal.x ) + std::abs( normal.y ) + std::abs( normal.z );
	float x = l1 > 0 ? normal.x / l1 : 0, y = l1 > 0 ? normal.y / l1 : 1, z = l1 > 0 ? normal.z / l1 : 0;
	if ( z < 0 ) {
		const float ox = x, oy = y;
		x = ( 1.0f - std::abs( oy ) ) * ( ox >= 0 ? 1.0f : -1.0f );
		y = ( 1.0f - std::abs( ox ) ) * ( oy >= 0 ? 1.0f : -1.0f );
	}
	const auto byte = []( float v ) { return uint16_t( std::lround( std::clamp( v * 0.5f + 0.5f, 0.0f, 1.0f ) * 255.0f ) ); };
	return byte( x ) | ( byte( y ) << 8 );
}

pod::Vector3f uf::gi::unpackNormal( uint16_t packed ) {
	const float x = float( packed & 0xFF ) / 255.0f * 2.0f - 1.0f, y = float( packed >> 8 ) / 255.0f * 2.0f - 1.0f;
	float nx = x, ny = y, nz = 1.0f - std::abs( x ) - std::abs( y );
	if ( nz < 0 ) {
		nx = ( 1.0f - std::abs( y ) ) * ( x >= 0 ? 1.0f : -1.0f );
		ny = ( 1.0f - std::abs( x ) ) * ( y >= 0 ? 1.0f : -1.0f );
	}
	const float l = std::sqrt( nx * nx + ny * ny + nz * nz );
	return l > 0 ? pod::Vector3f{ nx / l, ny / l, nz / l } : pod::Vector3f{ 0, 1, 0 };
}

uf::gi::BrickGrid::BrickGrid( float voxelSize, uint32_t band ) : m_voxelSize( voxelSize ), m_band( band ) {}

void uf::gi::BrickGrid::clear() {
	this->m_bricks.clear();
	this->m_index.clear();
	this->m_known = 0;
}

const uf::gi::Brick* uf::gi::BrickGrid::find( const pod::Vector3i& cell ) const {
	auto it = this->m_index.find( key( cell ) );
	return it == this->m_index.end() ? NULL : &this->m_bricks[it->second];
}

pod::Vector3i uf::gi::BrickGrid::cellOf( const pod::Vector3f& point ) const {
	const float inv = 1.0f / this->brickSize();
	return { int32_t( std::floor( point.x * inv ) ), int32_t( std::floor( point.y * inv ) ), int32_t( std::floor( point.z * inv ) ) };
}

uf::gi::Brick& uf::gi::BrickGrid::obtain( const pod::Vector3i& cell ) {
	auto it = this->m_index.find( key( cell ) );
	if ( it != this->m_index.end() ) return this->m_bricks[it->second];
	this->m_index[key( cell )] = uint32_t( this->m_bricks.size() );
	auto& brick = this->m_bricks.emplace_back();
	brick.cell = cell;
	if ( this->owner ) {
		const float size = this->brickSize();
		brick.owner = this->owner( { ( cell.x + 0.5f ) * size, ( cell.y + 0.5f ) * size, ( cell.z + 0.5f ) * size } );
	}
	return brick;
}

const uf::gi::Voxel* uf::gi::BrickGrid::voxelAt( const pod::Vector3f& point ) const {
	const auto cell = this->cellOf( point );
	const Brick* brick = this->find( cell );
	if ( !brick ) return NULL;
	const float size = this->m_voxelSize;
	auto at = [&]( float p, int32_t c ) { return std::clamp( int32_t( std::floor( p / size ) ) - c * int32_t( BRICK_SIZE ), 0, int32_t( BRICK_SIZE ) - 1 ); };
	const auto& voxel = brick->voxels[at( point.x, cell.x ) + BRICK_SIZE * ( at( point.y, cell.y ) + BRICK_SIZE * at( point.z, cell.z ) )];
	return voxel.distance == VOXEL_UNKNOWN ? NULL : &voxel;
}

bool uf::gi::BrickGrid::distance( const pod::Vector3f& point, float& distance ) const {
	const Voxel* voxel = this->voxelAt( point );
	if ( !voxel ) return false;
	distance = float( voxel->distance ) / SCALE * this->bandSize();
	return true;
}

bool uf::gi::BrickGrid::replaces( int16_t q, int16_t existing ) {
	if ( existing == VOXEL_UNKNOWN ) return true;
	// (the nearest surface keeps a voxel, and the one in front of its voxel wins a tie: the same whatever order the triangles come in)
	return std::abs( q ) < std::abs( existing ) || ( std::abs( q ) == std::abs( existing ) && q > existing );
}

void uf::gi::BrickGrid::merge( const BrickGrid& other ) {
	if ( other.m_voxelSize != this->m_voxelSize || other.m_band != this->m_band ) return;
	for ( const auto& source : other.m_bricks ) {
		Brick* brick = NULL;
		for ( uint32_t v = 0; v < BRICK_VOXELS; ++v ) {
			const Voxel& from = source.voxels[v];
			if ( from.distance == VOXEL_UNKNOWN ) continue;
			if ( !brick ) {
				const size_t before = this->m_bricks.size();
				brick = &this->obtain( source.cell );
				if ( this->m_bricks.size() != before ) brick->owner = source.owner;
			}
			auto& voxel = brick->voxels[v];
			if ( !replaces( from.distance, voxel.distance ) ) continue;
			if ( voxel.distance == VOXEL_UNKNOWN ) ++this->m_known;
			voxel = from;
		}
	}
}

void uf::gi::BrickGrid::add( const Triangle& triangle ) {
	const V3 a = of( triangle.points[0] ), b = of( triangle.points[1] ), c = of( triangle.points[2] ), n = of( triangle.normal );
	const float vs = this->m_voxelSize, bs = this->brickSize(), band = this->bandSize();
	const uint16_t packed = packNormal( triangle.normal );
	// (for where on the lightmap a point of the triangle is: its barycentrics, from these)
	const V3 e0 = b - a, e1 = c - a;
	const float d00 = dot( e0, e0 ), d01 = dot( e0, e1 ), d11 = dot( e1, e1 );
	const float denominator = d00 * d11 - d01 * d01;
	const bool hasLightmap = triangle.lightmap >= 0 && std::abs( denominator ) > 1.0e-12f;
	const float radius = std::sqrt( 3.0f ) * bs * 0.5f; // (of the sphere about a brick)

	const V3 lo = { std::min( { a.x, b.x, c.x } ) - band, std::min( { a.y, b.y, c.y } ) - band, std::min( { a.z, b.z, c.z } ) - band };
	const V3 hi = { std::max( { a.x, b.x, c.x } ) + band, std::max( { a.y, b.y, c.y } ) + band, std::max( { a.z, b.z, c.z } ) + band };
	const pod::Vector3i cellLo = this->cellOf( { lo.x, lo.y, lo.z } ), cellHi = this->cellOf( { hi.x, hi.y, hi.z } );

	for ( int32_t cz = cellLo.z; cz <= cellHi.z; ++cz )
	for ( int32_t cy = cellLo.y; cy <= cellHi.y; ++cy )
	for ( int32_t cx = cellLo.x; cx <= cellHi.x; ++cx ) {
		// (a brick whose sphere is not within the band of the triangle has no voxel that is)
		const V3 centre = { ( cx + 0.5f ) * bs, ( cy + 0.5f ) * bs, ( cz + 0.5f ) * bs };
		const V3 gap = centre - closest( centre, a, b, c );
		if ( dot( gap, gap ) > ( band + radius ) * ( band + radius ) ) continue;

		Brick* brick = NULL;
		for ( uint32_t z = 0; z < BRICK_SIZE; ++z )
		for ( uint32_t y = 0; y < BRICK_SIZE; ++y )
		for ( uint32_t x = 0; x < BRICK_SIZE; ++x ) {
			const V3 p = { ( cx * int32_t( BRICK_SIZE ) + int32_t( x ) + 0.5f ) * vs, ( cy * int32_t( BRICK_SIZE ) + int32_t( y ) + 0.5f ) * vs, ( cz * int32_t( BRICK_SIZE ) + int32_t( z ) + 0.5f ) * vs };
			const V3 nearest = closest( p, a, b, c );
			const V3 away = p - nearest;
			const float d2 = dot( away, away );
			if ( d2 > band * band ) continue;
			const float d = std::sqrt( d2 );
			const int16_t q = int16_t( std::lround( ( dot( n, away ) >= 0 ? d : -d ) / band * SCALE ) );

			if ( !brick ) brick = &this->obtain( { cx, cy, cz } );
			auto& voxel = brick->voxels[x + BRICK_SIZE * ( y + BRICK_SIZE * z )];
			if ( !replaces( q, voxel.distance ) ) continue;
			if ( voxel.distance == VOXEL_UNKNOWN ) ++this->m_known;
			voxel.distance = q;
			voxel.material = uint16_t( std::min<uint32_t>( triangle.material, 0xFFFF ) );
			voxel.normal = packed;
			voxel.lightmap = 0; voxel.s = 0; voxel.t = 0;
			if ( hasLightmap ) {
				const V3 e2 = nearest - a;
				const float d20 = dot( e2, e0 ), d21 = dot( e2, e1 );
				const float v = ( d11 * d20 - d01 * d21 ) / denominator, w = ( d00 * d21 - d01 * d20 ) / denominator, u = 1.0f - v - w;
				const float s = u * triangle.st[0].x + v * triangle.st[1].x + w * triangle.st[2].x, t = u * triangle.st[0].y + v * triangle.st[1].y + w * triangle.st[2].y;
				voxel.lightmap = uint16_t( std::min<int64_t>( int64_t( triangle.lightmap ) + 1, 0xFFFF ) );
				voxel.s = uint16_t( std::lround( std::clamp( s, 0.0f, 1.0f ) * 65535.0f ) );
				voxel.t = uint16_t( std::lround( std::clamp( t, 0.0f, 1.0f ) * 65535.0f ) );
			}
		}
	}
}
#endif
