#pragma once

#include <uf/ext/pvr/formats.h>
#include <uf/utils/memory/allocator.h>
#include <algorithm>
#include <cstring>

// a frame of what the TA is given: each list's parameters in the order sent, and the frame's registers the lists are drawn with
// the PC's reference draws one of these; on the Dreamcast the same parameters go to the TA
namespace ext {
	namespace pvr {
		static constexpr uint8_t LISTS = 5; // (List's values)

		// on a 32-byte boundary, as the store queues and DMA take a list
		struct UF_API alignas(32) Parameter {
			uint32_t words[8] = {};

			Parameter() = default;
			Parameter( const Header& h ) { memcpy( words, &h, sizeof( words ) ); }
			Parameter( const Vertex& v ) { memcpy( words, &v, sizeof( words ) ); }
			uint32_t type() const { return words[0] & pcw::TYPE_MASK; }
			Header header() const { Header h; memcpy( &h, words, sizeof( h ) ); return h; }
			Vertex vertex() const { Vertex v; memcpy( &v, words, sizeof( v ) ); return v; }
		};

		// a list's parameters in the order sent: kept from frame to frame, grown without clearing what it adds (each is written before it is read)
		class UF_API ParameterList {
		public:
			ParameterList() = default;
			ParameterList( const ParameterList& ) = delete;
			ParameterList& operator=( const ParameterList& ) = delete;
			ParameterList( ParameterList&& other ) noexcept { swap( other ); }
			ParameterList& operator=( ParameterList&& other ) noexcept { swap( other ); return *this; }
			~ParameterList() { if ( pointer ) uf::Allocator<Parameter>().deallocate( pointer, capacity ); }

			// n more at its end, to be written (always inlined: at -Os it was a call for each triangle)
			FORCE_INLINE Parameter* grow( size_t n ) {
				if ( count + n > capacity ) more( n );
				Parameter* at = pointer + count;
				count += n;
				return at;
			}
			void more( size_t n ) { reserve( std::max( { capacity * 2, count + n, (size_t) 256 } ) ); }
			void reserve( size_t n ) {
				if ( n <= capacity ) return;
				Parameter* more = uf::Allocator<Parameter>().allocate( n );
				if ( count ) memcpy( (void*) more, (const void*) pointer, count * sizeof( Parameter ) );
				if ( pointer ) uf::Allocator<Parameter>().deallocate( pointer, capacity );
				pointer = more;
				capacity = n;
			}
			void shrink( size_t n ) { if ( n < count ) count = n; } // (what grow gave and was not written)
			void clear() { count = 0; }
			size_t size() const { return count; }
			bool empty() const { return count == 0; }
			const Parameter* data() const { return pointer; }
			const Parameter* begin() const { return pointer; }
			const Parameter* end() const { return pointer + count; }
			const Parameter& operator[]( size_t i ) const { return pointer[i]; }
			Parameter& operator[]( size_t i ) { return pointer[i]; }
			void swap( ParameterList& other ) { std::swap( pointer, other.pointer ); std::swap( count, other.count ); std::swap( capacity, other.capacity ); }
		private:
			Parameter* pointer = NULL;
			size_t count = 0, capacity = 0;
		};

		struct UF_API Frame {
			uint32_t width = 640, height = 480;
			ParameterList lists[LISTS];
			uint32_t background = 0xFF000000; // ARGB, behind everything
			uint8_t punchThrough = 0; // PT_ALPHA_REF: a punch-through pixel is drawn when its alpha (its texel's times its vertices', bytes: ((t + 1) x (a + 1)) >> 8) is over this, at a vertex alpha of 255 its texel's at least this
			bool autosort = true; // the translucent list sorted for each pixel (else drawn in the order sent)
			FogTable fog; // what a fogged polygon is fogged with
			bool shadows = false; // FPU_SHAD_SCALE: modifier volumes darken what has `modifier` ("cheap shadow"), by shadowScale 256ths
			uint8_t shadowScale = 128;

			void clear() { for ( auto& list : lists ) list.clear(); }
			void add( List list, const Header& h ) { *lists[(uint8_t) list].grow( 1 ) = Parameter( h ); }
			void add( List list, const Vertex& v ) { *lists[(uint8_t) list].grow( 1 ) = Parameter( v ); }
			void add( List list, const VolumeTriangle& t ) { memcpy( lists[(uint8_t) list].grow( 2 ), &t, sizeof( t ) ); }
		};
	}
}
