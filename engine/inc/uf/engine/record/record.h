#pragma once

// what of an entity is not as its map made it, for a region that lets go of it

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>

#include <cstdint>

namespace uf {
	namespace record {
		class UF_API Writer {
		public:
			void u8( uint8_t value );
			void u16( uint16_t value );
			void u32( uint32_t value );
			void u64( uint64_t value );
			void varint( uint64_t value );
			void zigzag( int64_t value );
			void f32( float value );
			void f64( double value );
			void string( const uf::stl::string& value );
			void bytes( const void* data, size_t length );
			void vec3( const pod::Vector3f& value ); // three floats, as they are
			// orientation in 6 bytes: drop the largest component, 15 bits for each of the other three
			void quat( const pod::Quaternion<float>& value );
			// a number as a count of steps (0.01 m/s in 1/128 steps is 1 byte)
			void quantized( float value, float step );

			const uf::stl::vector<uint8_t>& data() const { return buffer; }
			size_t size() const { return buffer.size(); }
			void clear() { buffer.clear(); }
		private:
			uf::stl::vector<uint8_t> buffer;
		};

		class UF_API Reader {
		public:
			Reader() = default;
			Reader( const uint8_t* data, size_t length ) : cursor( data ), end( data + length ) {}
			explicit Reader( const uf::stl::vector<uint8_t>& data ) : cursor( data.data() ), end( data.data() + data.size() ) {}

			uint8_t u8();
			uint16_t u16();
			uint32_t u32();
			uint64_t u64();
			uint64_t varint();
			int64_t zigzag();
			float f32();
			double f64();
			uf::stl::string string();
			bool bytes( void* data, size_t length );
			pod::Vector3f vec3();
			pod::Quaternion<float> quat();
			float quantized( float step );

			Reader window( size_t length );
			size_t remaining() const { return (size_t) ( end - cursor ); }
			// false once any read was past the end
			bool ok() const { return !failed; }

		private:
			bool take( size_t length );
			const uint8_t* cursor = NULL;
			const uint8_t* end = NULL;
			bool failed = false;
		};
	}
}
