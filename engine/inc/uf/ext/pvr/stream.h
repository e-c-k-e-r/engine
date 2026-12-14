#pragma once

#include <uf/ext/pvr/formats.h>
#include <uf/utils/memory/vector.h>
#include <cstring>

// a frame of what the TA is given (.agents/PVR.md): each list's parameters in the order sent, and the frame's registers the lists are drawn with
// the PC's reference draws one of these; on the Dreamcast the same parameters go to the TA
namespace ext {
	namespace pvr {
		static constexpr uint8_t LISTS = 5; // (List's values)

		struct UF_API Parameter {
			uint32_t words[8] = {};

			Parameter() = default;
			Parameter( const Header& h ) { memcpy( words, &h, sizeof( words ) ); }
			Parameter( const Vertex& v ) { memcpy( words, &v, sizeof( words ) ); }
			uint32_t type() const { return words[0] & pcw::TYPE_MASK; }
			Header header() const { Header h; memcpy( &h, words, sizeof( h ) ); return h; }
			Vertex vertex() const { Vertex v; memcpy( &v, words, sizeof( v ) ); return v; }
		};

		struct UF_API Frame {
			uint32_t width = 640, height = 480;
			uf::stl::vector<Parameter> lists[LISTS];
			uint32_t background = 0xFF000000; // ARGB, behind everything
			uint8_t punchThrough = 0; // PT_ALPHA_REF: a punch-through pixel is drawn when its alpha is at least this
			bool autosort = true; // the translucent list sorted for each pixel (else drawn in the order sent)

			void clear() { for ( auto& list : lists ) list.clear(); }
			void add( List list, const Header& h ) { lists[(uint8_t) list].emplace_back( h ); }
			void add( List list, const Vertex& v ) { lists[(uint8_t) list].emplace_back( v ); }
		};
	}
}
