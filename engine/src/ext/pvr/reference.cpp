#if UF_USE_PVR && !UF_ENV_DREAMCAST

#include <uf/ext/pvr/reference.h>
#include <uf/ext/pvr/vram.h>
#include <algorithm>
#include <cmath>

namespace {
	using namespace ext::pvr;

	struct Color { float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f; };
	Color fromARGB( uint32_t c ) { return { ( ( c >> 16 ) & 255 ) / 255.0f, ( ( c >> 8 ) & 255 ) / 255.0f, ( c & 255 ) / 255.0f, ( ( c >> 24 ) & 255 ) / 255.0f }; }
	uint32_t toARGB( const Color& c ) { return ext::pvr::argb( c.r, c.g, c.b, c.a ); }
	Color mix( const Color& a, const Color& b, float t ) { return { a.r + ( b.r - a.r ) * t, a.g + ( b.g - a.g ) * t, a.b + ( b.b - a.b ) * t, a.a + ( b.a - a.a ) * t }; }

	// a texture as a header names it, in video memory
	struct Texture {
		const uint8_t* top = NULL; // its top level (VQ: its indices)
		const uint16_t* codebook = NULL;
		TextureLayout layout;
		bool valid = false;
	};
	Texture textureOf( const HeaderDesc& d, const uint8_t* vram ) {
		Texture t;
		t.layout = d.texture.layout;
		if ( !vram || !d.texture.enabled ) return t;
		const auto& l = t.layout;
		size_t offset = l.address;
		if ( l.vq ) {
			// the codebook, then each level's indices smallest first: a byte for the 1 x 1 level, a byte for each 2 x 2 texels above it
			t.codebook = (const uint16_t*) ( vram + offset );
			offset += 2048;
			if ( l.mipmap ) { offset += 1; for ( uint32_t s = 2; s < l.width; s <<= 1 ) offset += ( s / 2 ) * ( s / 2 ); }
		} else if ( l.mipmap ) {
			// three texels of padding, then each level smallest first
			size_t texels = 3;
			for ( uint32_t s = 1; s < l.width; s <<= 1 ) texels += s * s;
			offset += texels * 2;
		}
		const size_t bytes = l.vq ? (size_t) ( l.width / 2 ) * ( l.height / 2 ) : (size_t) l.width * l.height * 2;
		if ( offset + bytes > ext::pvr::vram::SIZE ) return t;
		t.top = vram + offset;
		t.valid = true;
		return t;
	}
	uint16_t fetch( const Texture& t, uint32_t x, uint32_t y ) {
		const auto& l = t.layout;
		if ( l.vq ) {
			const uint8_t index = t.top[twiddled( x >> 1, y >> 1, l.width >> 1, l.height >> 1 )];
			return t.codebook[index * 4 + ( ( ( x & 1 ) << 1 ) | ( y & 1 ) )]; // a 2 x 2 entry, twiddled
		}
		const uint16_t* texels = (const uint16_t*) t.top;
		return texels[l.twiddled ? twiddled( x, y, l.width, l.height ) : y * l.width + x];
	}
	int32_t wrap( int32_t i, int32_t size, bool clamp, bool flip ) {
		if ( clamp ) return std::clamp( i, 0, size - 1 );
		if ( flip ) { const int32_t period = size * 2, m = ( ( i % period ) + period ) % period; return m < size ? m : period - 1 - m; }
		return ( ( i % size ) + size ) % size;
	}
	Color sample( const Texture& t, const HeaderDesc& d, float u, float v ) {
		const auto& s = d.texture;
		const auto& l = t.layout;
		auto read = [&]( int32_t x, int32_t y ) {
			uint8_t rgba[4];
			unpack( fetch( t, wrap( x, l.width, s.clampU, s.flipU ), wrap( y, l.height, s.clampV, s.flipV ) ), l.pixel, rgba );
			return Color{ rgba[0] / 255.0f, rgba[1] / 255.0f, rgba[2] / 255.0f, rgba[3] / 255.0f };
		};
		constexpr float LIMIT = 1 << 24;
		const float fx = std::clamp( u * l.width, -LIMIT, LIMIT ), fy = std::clamp( v * l.height, -LIMIT, LIMIT );
		Color c;
		if ( s.filter == Filter::NEAREST ) {
			c = read( (int32_t) std::floor( fx ), (int32_t) std::floor( fy ) );
		} else {
			const float sx = fx - 0.5f, sy = fy - 0.5f;
			const int32_t x0 = (int32_t) std::floor( sx ), y0 = (int32_t) std::floor( sy );
			const float ax = sx - x0, ay = sy - y0;
			c = mix( mix( read( x0, y0 ), read( x0 + 1, y0 ), ax ), mix( read( x0, y0 + 1 ), read( x0 + 1, y0 + 1 ), ax ), ay );
		}
		if ( s.ignoreAlpha ) c.a = 1.0f;
		return c;
	}

	struct Corner {
		float x = 0.0f, y = 0.0f, z = 0.0f, u = 0.0f, v = 0.0f;
		Color color, offset;
	};
	Color interpolate( const uf::raster::Fragment& f, const Color& a, const Color& b, const Color& c ) {
		return { uf::raster::interpolate( f, a.r, b.r, c.r ), uf::raster::interpolate( f, a.g, b.g, c.g ), uf::raster::interpolate( f, a.b, b.b, c.b ), uf::raster::interpolate( f, a.a, b.a, c.a ) };
	}

	// what a pixel of a triangle is before it is blended: the vertex colour (gouraud, else the last vertex's), the texel shaded with it, the offset colour added
	Color shade( const HeaderDesc& d, const Texture& t, const Corner* c[3], const uf::raster::Fragment& f ) {
		Color color = d.gouraud ? interpolate( f, c[0]->color, c[1]->color, c[2]->color ) : c[2]->color;
		if ( !d.alpha ) color.a = 1.0f;
		Color out = color;
		if ( d.texture.enabled && t.valid ) {
			const Color tx = sample( t, d, uf::raster::interpolate( f, c[0]->u, c[1]->u, c[2]->u ), uf::raster::interpolate( f, c[0]->v, c[1]->v, c[2]->v ) );
			switch ( d.texture.shading ) {
				case Shading::REPLACE: out = tx; break;
				case Shading::MODULATE: out = { color.r * tx.r, color.g * tx.g, color.b * tx.b, tx.a }; break;
				case Shading::DECAL: out = { tx.r * tx.a + color.r * ( 1 - tx.a ), tx.g * tx.a + color.g * ( 1 - tx.a ), tx.b * tx.a + color.b * ( 1 - tx.a ), color.a }; break;
				case Shading::MODULATE_ALPHA: out = { color.r * tx.r, color.g * tx.g, color.b * tx.b, color.a * tx.a }; break;
			}
		}
		if ( d.offset ) {
			const Color o = d.gouraud ? interpolate( f, c[0]->offset, c[1]->offset, c[2]->offset ) : c[2]->offset;
			out.r = std::min( 1.0f, out.r + o.r ); out.g = std::min( 1.0f, out.g + o.g ); out.b = std::min( 1.0f, out.b + o.b );
		}
		return out;
	}

	Color blend( Blend source, Blend destination, const Color& s, const Color& d ) {
		auto factor = [&]( Blend b, const Color& other ) -> Color {
			switch ( b ) {
				case Blend::ZERO: return { 0, 0, 0, 0 };
				case Blend::ONE: return { 1, 1, 1, 1 };
				case Blend::OTHER_COLOR: return other;
				case Blend::INVERSE_OTHER_COLOR: return { 1 - other.r, 1 - other.g, 1 - other.b, 1 - other.a };
				case Blend::SOURCE_ALPHA: return { s.a, s.a, s.a, s.a };
				case Blend::INVERSE_SOURCE_ALPHA: return { 1 - s.a, 1 - s.a, 1 - s.a, 1 - s.a };
				case Blend::DESTINATION_ALPHA: return { d.a, d.a, d.a, d.a };
				case Blend::INVERSE_DESTINATION_ALPHA: return { 1 - d.a, 1 - d.a, 1 - d.a, 1 - d.a };
			}
			return { 0, 0, 0, 0 };
		};
		const Color fs = factor( source, d ), fd = factor( destination, s );
		auto one = []( float v ) { return std::clamp( v, 0.0f, 1.0f ); };
		return { one( s.r * fs.r + d.r * fd.r ), one( s.g * fs.g + d.g * fd.g ), one( s.b * fs.b + d.b * fd.b ), one( s.a * fs.a + d.a * fd.a ) };
	}

	bool passes( Depth test, float z, float stored ) {
		switch ( test ) {
			case Depth::NEVER: return false;
			case Depth::LESS: return z < stored;
			case Depth::EQUAL: return z == stored;
			case Depth::LEQUAL: return z <= stored;
			case Depth::GREATER: return z > stored;
			case Depth::NOTEQUAL: return z != stored;
			case Depth::GEQUAL: return z >= stored;
			case Depth::ALWAYS: return true;
		}
		return false;
	}
	uf::raster::Cull cullOf( Cull cull ) {
		switch ( cull ) {
			case Cull::CW: return uf::raster::Cull::CW;
			case Cull::CCW: return uf::raster::Cull::CCW;
			default: return uf::raster::Cull::NONE; // (SMALL: the hardware's own threshold, not modelled)
		}
	}

	// a list's triangles: a header names what the vertices after it are drawn with, every three vertices of a strip are a triangle, every other one turned so all wind as the first
	template<typename F>
	void triangles( const uf::stl::vector<Parameter>& list, const uint8_t* vram, F&& triangle ) {
		HeaderDesc desc;
		Texture texture;
		bool headed = false;
		Corner strip[2];
		uint32_t count = 0;
		for ( const auto& parameter : list ) {
			const uint32_t type = parameter.type();
			if ( type == pcw::POLYGON ) {
				desc = describe( parameter.header() );
				texture = textureOf( desc, vram );
				headed = true;
				count = 0;
				continue;
			}
			if ( type != pcw::VERTEX || !headed ) continue; // (sprites, user clips, object list sets: not drawn)
			const Vertex v = parameter.vertex();
			Corner c;
			c.x = v.x; c.y = v.y; c.z = v.z; c.u = v.u; c.v = v.v;
			c.color = fromARGB( v.argb ); c.offset = fromARGB( v.oargb );
			if ( count >= 2 ) {
				if ( ( count - 2 ) & 1 ) triangle( desc, texture, strip[1], strip[0], c );
				else triangle( desc, texture, strip[0], strip[1], c );
			}
			strip[0] = strip[1]; strip[1] = c;
			++count;
			if ( v.flags & pcw::END_OF_STRIP ) count = 0;
		}
	}
	bool setup( uf::raster::Triangle& t, const HeaderDesc& d, const Corner& a, const Corner& b, const Corner& c ) {
		auto at = []( const Corner& k ) { uf::raster::Vertex v; v.x = k.x; v.y = k.y; v.z = k.z; v.invW = k.z; return v; };
		return uf::raster::setup( t, at( a ), at( b ), at( c ), cullOf( d.cull ) );
	}
}

void ext::pvr::reference::draw( const Frame& frame, const uint8_t* vram, uf::raster::Buffer<uint32_t>& out ) {
	out.resize( frame.width, frame.height, frame.background );
	uf::raster::Buffer<float> depth;
	depth.resize( frame.width, frame.height, 0.0f ); // the background's 1/w: anything in front of the eye is nearer
	const uf::raster::Rect all = out.rect();

	// opaque, then punch-through: each pixel drawn as it comes and kept by the depth test
	auto solid = [&]( List list ) {
		triangles( frame.lists[(uint8_t) list], vram, [&]( const HeaderDesc& d, const Texture& texture, const Corner& a, const Corner& b, const Corner& c ) {
			uf::raster::Triangle t;
			if ( !::setup( t, d, a, b, c ) ) return;
			const Corner* corners[3] = { &a, &b, &c };
			uf::raster::draw( t, all, [&]( const uf::raster::Fragment& f ) {
				float& stored = depth.at( f.x, f.y );
				if ( !::passes( d.depth, f.z, stored ) ) return;
				const Color s = ::shade( d, texture, corners, f );
				if ( list == List::PUNCH_THROUGH && std::lround( s.a * 255.0f ) < frame.punchThrough ) return;
				uint32_t& pixel = out.at( f.x, f.y );
				pixel = ::toARGB( ::blend( d.source, d.destination, s, ::fromARGB( pixel ) ) );
				if ( d.depthWrite ) stored = f.z;
			} );
		} );
	};
	solid( List::OPAQUE );
	solid( List::PUNCH_THROUGH );
	if ( !frame.autosort ) { solid( List::TRANSLUCENT ); return; }

	// translucent, sorted: each pixel's layers that pass the depth test, blended farthest first (a tie in the order sent)
	struct Layer {
		uint32_t pixel;
		float z;
		uint32_t order;
		Color color;
		Blend source, destination;
	};
	uf::stl::vector<Layer> layers;
	uint32_t order = 0;
	triangles( frame.lists[(uint8_t) List::TRANSLUCENT], vram, [&]( const HeaderDesc& d, const Texture& texture, const Corner& a, const Corner& b, const Corner& c ) {
		uf::raster::Triangle t;
		if ( !::setup( t, d, a, b, c ) ) return;
		const Corner* corners[3] = { &a, &b, &c };
		++order;
		uf::raster::draw( t, all, [&]( const uf::raster::Fragment& f ) {
			if ( !::passes( d.depth, f.z, depth.at( f.x, f.y ) ) ) return;
			layers.push_back( { (uint32_t) f.y * frame.width + f.x, f.z, order, ::shade( d, texture, corners, f ), d.source, d.destination } );
		} );
	} );
	std::sort( layers.begin(), layers.end(), []( const Layer& a, const Layer& b ) {
		if ( a.pixel != b.pixel ) return a.pixel < b.pixel;
		if ( a.z != b.z ) return a.z < b.z;
		return a.order < b.order;
	} );
	for ( const auto& layer : layers ) {
		uint32_t& pixel = out.data[layer.pixel];
		pixel = ::toARGB( ::blend( layer.source, layer.destination, layer.color, ::fromARGB( pixel ) ) );
	}
}

#endif
