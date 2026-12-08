#include <uf/engine/record/record.h>

#include <algorithm>
#include <cmath>
#include <cstring>

void uf::record::Writer::u8( uint8_t value ) { buffer.push_back( value ); }
void uf::record::Writer::u16( uint16_t value ) { for ( int i = 0; i < 2; ++i ) buffer.push_back( (uint8_t) ( value >> ( 8 * i ) ) ); }
void uf::record::Writer::u32( uint32_t value ) { for ( int i = 0; i < 4; ++i ) buffer.push_back( (uint8_t) ( value >> ( 8 * i ) ) ); }
void uf::record::Writer::u64( uint64_t value ) { for ( int i = 0; i < 8; ++i ) buffer.push_back( (uint8_t) ( value >> ( 8 * i ) ) ); }
void uf::record::Writer::varint( uint64_t value ) {
	while ( value >= 0x80 ) { buffer.push_back( (uint8_t) ( value | 0x80 ) ); value >>= 7; }
	buffer.push_back( (uint8_t) value );
}
void uf::record::Writer::zigzag( int64_t value ) { varint( ( (uint64_t) value << 1 ) ^ (uint64_t) ( value >> 63 ) ); }
void uf::record::Writer::f32( float value ) { uint32_t bits; std::memcpy( &bits, &value, 4 ); u32( bits ); }
void uf::record::Writer::f64( double value ) { uint64_t bits; std::memcpy( &bits, &value, 8 ); u64( bits ); }
void uf::record::Writer::string( const uf::stl::string& value ) { varint( value.size() ); bytes( value.data(), value.size() ); }
void uf::record::Writer::bytes( const void* data, size_t length ) {
	const auto* from = static_cast<const uint8_t*>( data );
	buffer.insert( buffer.end(), from, from + length );
}
void uf::record::Writer::vec3( const pod::Vector3f& value ) { f32( value.x ); f32( value.y ); f32( value.z ); }
void uf::record::Writer::quantized( float value, float step ) { zigzag( (int64_t) std::llround( value / step ) ); }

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
	for ( int i = 0; i < 6; ++i ) buffer.push_back( (uint8_t) ( bits >> ( 8 * i ) ) );
}

bool uf::record::Reader::take( size_t length ) {
	if ( failed || remaining() < length ) { failed = true; cursor = end; return false; }
	return true;
}
uint8_t uf::record::Reader::u8() { if ( !take( 1 ) ) return 0; return *cursor++; }
uint16_t uf::record::Reader::u16() { if ( !take( 2 ) ) return 0; uint16_t value = 0; for ( int i = 0; i < 2; ++i ) value |= (uint16_t) *cursor++ << ( 8 * i ); return value; }
uint32_t uf::record::Reader::u32() { if ( !take( 4 ) ) return 0; uint32_t value = 0; for ( int i = 0; i < 4; ++i ) value |= (uint32_t) *cursor++ << ( 8 * i ); return value; }
uint64_t uf::record::Reader::u64() { if ( !take( 8 ) ) return 0; uint64_t value = 0; for ( int i = 0; i < 8; ++i ) value |= (uint64_t) *cursor++ << ( 8 * i ); return value; }
uint64_t uf::record::Reader::varint() {
	uint64_t value = 0;
	for ( int shift = 0; shift < 70; shift += 7 ) {
		if ( !take( 1 ) ) return 0;
		const uint8_t byte = *cursor++;
		if ( shift < 64 ) value |= (uint64_t) ( byte & 0x7F ) << shift;
		if ( !( byte & 0x80 ) ) return value;
	}
	failed = true;
	return 0;
}
int64_t uf::record::Reader::zigzag() { const uint64_t value = varint(); return (int64_t) ( value >> 1 ) ^ -(int64_t) ( value & 1 ); }
float uf::record::Reader::f32() { const uint32_t bits = u32(); float value; std::memcpy( &value, &bits, 4 ); return value; }
double uf::record::Reader::f64() { const uint64_t bits = u64(); double value; std::memcpy( &value, &bits, 8 ); return value; }
uf::stl::string uf::record::Reader::string() {
	const uint64_t length = varint();
	if ( !take( (size_t) length ) ) return {};
	uf::stl::string value( (const char*) cursor, (size_t) length );
	cursor += length;
	return value;
}
bool uf::record::Reader::bytes( void* data, size_t length ) {
	if ( !take( length ) ) return false;
	std::memcpy( data, cursor, length );
	cursor += length;
	return true;
}
pod::Vector3f uf::record::Reader::vec3() { pod::Vector3f value; value.x = f32(); value.y = f32(); value.z = f32(); return value; }
float uf::record::Reader::quantized( float step ) { return (float) zigzag() * step; }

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

uf::record::Reader uf::record::Reader::window( size_t length ) {
	if ( !take( length ) ) return Reader();
	Reader inside( cursor, length );
	cursor += length;
	return inside;
}
