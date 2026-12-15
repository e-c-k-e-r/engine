#include <uf/engine/record/record.h>

#include <algorithm>
#include <cmath>
#include <cstring>

void uf::record::Writer::vec3( const pod::Vector3f& value ) { f32( value.x ); f32( value.y ); f32( value.z ); }

void uf::record::Writer::quat( const pod::Quaternion<float>& value ) {
	float c[4] = { value.x, value.y, value.z, value.w };
	const float length = std::sqrt( c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3] );
	if ( length > 0.0f ) for ( float& v : c ) v /= length; else c[3] = 1.0f;
	int largest = 0;
	for ( int i = 1; i < 4; ++i ) if ( std::fabs( c[i] ) > std::fabs( c[largest] ) ) largest = i;
	const float sign = c[largest] < 0.0f ? -1.0f : 1.0f;
	constexpr float most = 0.70710678f;
	constexpr int steps = 16383;
	uint64_t bits = (uint64_t) largest; // 2 bits, then 15 each
	int shift = 2;
	for ( int i = 0; i < 4; ++i ) {
		if ( i == largest ) continue;
		const float clamped = std::clamp( c[i] * sign / most, -1.0f, 1.0f );
		const int stepped = (int) std::lround( clamped * steps ) + 16384; // 1..32767
		bits |= (uint64_t) stepped << shift;
		shift += 15;
	}
	uint8_t raw[6];
	for ( int i = 0; i < 6; ++i ) raw[i] = (uint8_t) ( bits >> ( 8 * i ) );
	bytes( raw, 6 );
}

pod::Vector3f uf::record::Reader::vec3() { pod::Vector3f value; value.x = f32(); value.y = f32(); value.z = f32(); return value; }

pod::Quaternion<float> uf::record::Reader::quat() {
	uint8_t raw[6] = {};
	if ( !bytes( raw, 6 ) ) return pod::Quaternion<float>{ 0, 0, 0, 1 };
	uint64_t bits = 0;
	for ( int i = 0; i < 6; ++i ) bits |= (uint64_t) raw[i] << ( 8 * i );
	const int largest = (int) ( bits & 3 );
	constexpr float most = 0.70710678f;
	constexpr int steps = 16383;
	float c[4] = {};
	float sum = 0.0f;
	int shift = 2;
	for ( int i = 0; i < 4; ++i ) {
		if ( i == largest ) continue;
		const int stepped = (int) ( ( bits >> shift ) & 0x7FFF ) - 16384;
		c[i] = (float) stepped / steps * most;
		sum += c[i] * c[i];
		shift += 15;
	}
	c[largest] = std::sqrt( std::max( 0.0f, 1.0f - sum ) );
	return pod::Quaternion<float>{ c[0], c[1], c[2], c[3] };
}
