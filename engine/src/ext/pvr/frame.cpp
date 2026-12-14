#if UF_USE_PVR

#include "backend.h"
#include <uf/engine/graph/graph.h>
#include <uf/utils/mesh/lighting.h>
#include <cmath>
#if UF_USE_SH4ZAM
#include <shz_xmtrx.h>
#endif
#if UF_USE_MESHOPT
#include <meshoptimizer.h>
#endif

// a frame: the view's sky, each draw of each drawable of its scene (as GL draws it on the Dreamcast), world text and debug lines, the Gui's layer over all, sent as the TA's parameters
// a draw's vertices are made once (transformed, placed on the screen, marked by which of its edges and the near plane they are past),
// then a triangle is a few tests and three copies: off the screen or facing away it is not sent, across the near plane it is cut there
namespace {
	using namespace ext::pvr;
	using A = uf::renderer::SceneArray;
	namespace Type = uf::renderer::enums::Type;

	enum : uint8_t { NEAR_PLANE = 1, LEFT = 2, RIGHT = 4, BELOW = 8, ABOVE = 16, OUTSIDE = LEFT | RIGHT | BELOW | ABOVE }; // (past the near plane, past an edge of the screen)

	// (the hot ones always inlined: at -Os they were calls)
	// how far inside the near plane, as the platform's projection has it (uf::matrix::perspective)
#if UF_ENV_DREAMCAST
	FORCE_INLINE float inside( float z, float w ) { return z + w; } // GL's: depth -1 at the near plane
#else
	FORCE_INLINE float inside( float z, float w ) { return w - z; } // reversed: depth 1 at the near plane
#endif

	// a draw's vertex, ready for the PVR when it is in front of the near plane: a cache line of its own (the SH4's are 32 bytes), its codes where its
	// control word goes (written as it is sent); what only a cut or a lightmap pass reads kept apart
	typedef Parameter Made; // words: codes, screen x, y, 1/w, u, v, ARGB, 0
	struct Extra { float s = 0, t = 0; float cx = 0, cy = 0, cz = 0, cw = 1; };
	FORCE_INLINE const Vertex& vertexOf( const Made& m ) { return *(const Vertex*) &m; }
	FORCE_INLINE uint8_t codesOf( const Made& m ) { return (uint8_t) m.words[0]; }
	// the screen, and what 1/w is scaled by as it is sent (the sky's: far behind everything, its texture still in perspective)
	struct Screen { float halfWidth = 0, halfHeight = 0, depth = 1.0f; };
	FORCE_INLINE void project( Vertex& v, float cx, float cy, float cw, const Screen& screen ) {
		const float iw = 1.0f / cw;
		v.x = ( cx * iw + 1.0f ) * screen.halfWidth;
		v.y = ( 1.0f - cy * iw ) * screen.halfHeight;
		v.z = iw * screen.depth;
	}
	// a vertex in clip space made ready: its codes, its place on the screen
	FORCE_INLINE void make( Made& made, Extra& extra, float cx, float cy, float cz, float cw, const Screen& screen ) {
		Vertex& m = *(Vertex*) &made;
		extra.cx = cx; extra.cy = cy; extra.cz = cz; extra.cw = cw;
		uint8_t codes = ::inside( cz, cw ) < 0.0f ? NEAR_PLANE : 0;
		if ( cx < -cw ) codes |= LEFT;
		if ( cx > cw ) codes |= RIGHT;
		if ( cy < -cw ) codes |= BELOW;
		if ( cy > cw ) codes |= ABOVE;
		m.flags = codes;
		if ( !( codes & NEAR_PLANE ) ) ::project( m, cx, cy, cw, screen );
	}
	FORCE_INLINE pod::Vector4f clipOf( const pod::Matrix4f& m, const pod::Vector3f& p ) {
		return { m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13], m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14], m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15] };
	}

	// a mesh attribute of a draw (from its first vertex), read as floats whatever it is kept as: quantized shorts and halves are IEEE halves
	struct Attribute {
		const uint8_t* data = NULL;
		size_t stride = 0;
		uint32_t type = 0, components = 0;
	};
	Attribute attributeOf( const uf::Mesh::View& view, const char* name, size_t first ) {
		Attribute a;
		for ( const auto& attribute : view.attributes ) {
			if ( attribute.attribute.descriptor.name != name || !attribute.valid() ) continue;
			a.data = (const uint8_t*) attribute.data( first );
			a.stride = attribute.stride();
			a.type = attribute.type();
			a.components = (uint32_t) attribute.components();
			break;
		}
		return a;
	}
	FORCE_INLINE float half( uint16_t h ) {
		const uint32_t sign = (uint32_t) ( h & 0x8000 ) << 16;
		const int32_t em = h & 0x7fff;
		int32_t r = ( em + ( 112 << 10 ) ) << 13;
		r = em < ( 1 << 10 ) ? 0 : r;
		r += em >= ( 31 << 10 ) ? ( 112 << 23 ) : 0;
		const uint32_t bits = sign | (uint32_t) r;
		float f;
		memcpy( &f, &bits, sizeof( f ) );
		return f;
	}
	FORCE_INLINE void fetch( const Attribute& a, size_t i, float* out, uint32_t n ) {
		const uint8_t* p = a.data + a.stride * i;
		const uint32_t k = std::min( n, a.components );
		switch ( a.type ) {
			case Type::FLOAT: for ( uint32_t c = 0; c < k; ++c ) out[c] = ( (const float*) p )[c]; break;
			case Type::SHORT: case Type::USHORT: case Type::HALF: for ( uint32_t c = 0; c < k; ++c ) out[c] = ::half( ( (const uint16_t*) p )[c] ); break;
			case Type::UBYTE: for ( uint32_t c = 0; c < k; ++c ) out[c] = p[c] / 255.0f; break;
			case Type::BFLOAT: for ( uint32_t c = 0; c < k; ++c ) { const uint32_t bits = (uint32_t) ( (const uint16_t*) p )[c] << 16; memcpy( &out[c], &bits, 4 ); } break;
			default: break;
		}
	}
	FORCE_INLINE uint32_t indexAt( const uint8_t* indices, size_t stride, size_t i ) {
		switch ( stride ) {
			case 2: return ( (const uint16_t*) indices )[i];
			case 1: return indices[i];
			default: return ( (const uint32_t*) indices )[i];
		}
	}
	// a colour attribute as packed ARGB: bytes as they are, else 0-1 each
	FORCE_INLINE uint32_t colorAt( const Attribute& a, size_t i ) {
		if ( a.type == Type::UBYTE ) {
			const uint8_t* p = a.data + a.stride * i;
			return ( (uint32_t) ( a.components > 3 ? p[3] : 255 ) << 24 ) | ( (uint32_t) p[0] << 16 ) | ( (uint32_t) p[1] << 8 ) | p[2];
		}
		float c[4] = { 1, 1, 1, 1 };
		::fetch( a, i, c, 4 );
		return ext::pvr::argb( c[0], c[1], c[2], c[3] );
	}
	FORCE_INLINE uint32_t argbOf( const pod::Vector4f& c ) { return ext::pvr::argb( c.x, c.y, c.z, c.w ); }
	// a packed colour times a hue (each at most 1)
	FORCE_INLINE uint32_t tinted( uint32_t argb, const pod::Vector4f& hue ) {
		return ( argb & 0xFF000000u ) | ( (uint32_t) ( ( ( argb >> 16 ) & 255 ) * hue.x ) << 16 ) | ( (uint32_t) ( ( ( argb >> 8 ) & 255 ) * hue.y ) << 8 ) | (uint32_t) ( ( argb & 255 ) * hue.z );
	}

	// what one pass of a draw is drawn with, and which of its UVs it reads (and, vertex fogged, the table its vertices' fog is read from)
	struct Pass {
		Header header;
		List list = List::OP;
		Cull cull = Cull::NONE;
		bool st = false;
		const FogTable* fog = NULL;
		float fogScale = 0;
		const struct Shade* shade = NULL;
	};
	// a draw's vertices lit as they are first sent (what is behind the eye, off the screen or facing away is never lit): where its positions and normals are,
	// its lights; without a lightmap its colour is lit (with the ambient), with one its offset colour has the lights that move
	enum : uint32_t { UNLIT = 32 }; // (a made vertex's word 0, past its codes: not lit yet)
	struct Shade {
		Attribute from, turned;
		const uf::mesh::Lighting* lighting = NULL;
		bool lit = false;
		bool floats = false; // (both read as they are: floats, three or more)
	};
	void light( Made& m, uint32_t index, const Shade& shade ) {
		m.words[0] &= ~UNLIT;
		pod::Vector3f light;
		if ( shade.floats ) light = shade.lighting->at( *(const pod::Vector3f*) ( shade.from.data + shade.from.stride * index ), *(const pod::Vector3f*) ( shade.turned.data + shade.turned.stride * index ) );
		else {
			float p[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 };
			::fetch( shade.from, index, p, 3 );
			::fetch( shade.turned, index, n, 3 );
			light = shade.lighting->at( { p[0], p[1], p[2] }, { n[0], n[1], n[2] } );
		}
		Vertex& v = *(Vertex*) &m;
		if ( shade.lit ) v.argb = uf::mesh::displayed( light, v.argb );
		else v.oargb |= uf::mesh::displayed( light, 0x00FFFFFFu );
	}
	FORCE_INLINE void shaded( const Pass& pass, const Made* made, uint32_t index ) {
		if ( pass.shade && ( made[index].words[0] & UNLIT ) ) ::light( const_cast<Made&>( made[index] ), index, *pass.shade );
	}

	// whether the PVR would draw it facing as it does (its CW is clockwise on the screen, y down)
	FORCE_INLINE bool facing( const Vertex& a, const Vertex& b, const Vertex& c, Cull cull ) {
		if ( cull != Cull::CW && cull != Cull::CCW ) return true;
		const float area = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ); // > 0: clockwise
		return cull == Cull::CW ? area < 0.0f : area > 0.0f;
	}
	// (word by word: at -Os a memcpy of it is a call)
	FORCE_INLINE void put( Parameter* to, const Made& m, const Extra* st, bool last ) {
		const uint32_t* from = m.words;
		uint32_t* words = to->words;
		words[0] = last ? pcw::VERTEX | pcw::END_OF_STRIP : pcw::VERTEX;
		words[1] = from[1]; words[2] = from[2]; words[3] = from[3];
		if ( st ) { const uint32_t* lightmap = (const uint32_t*) &st->s; words[4] = lightmap[0]; words[5] = lightmap[1]; }
		else { words[4] = from[4]; words[5] = from[5]; }
		words[6] = from[6]; words[7] = from[7];
	}

	// a triangle across the near plane: cut there (a triangle or a quad left), sent as one strip
	struct Cut { float x, y, z, w, u, v, s, t; float color[4], offset[4]; };
	Cut cutOf( const Made& m, const Extra& e ) {
		const Vertex& v = vertexOf( m );
		Cut c{ e.cx, e.cy, e.cz, e.cw, v.u, v.v, e.s, e.t };
		for ( int k = 0; k < 4; ++k ) { c.color[k] = ( v.argb >> ( 8 * k ) ) & 255; c.offset[k] = ( v.oargb >> ( 8 * k ) ) & 255; }
		return c;
	}
	size_t cut( ParameterList& list, const Pass& pass, const Made* made, const Extra* extra, uint32_t ia, uint32_t ib, uint32_t ic, const Screen& screen ) {
		const Cut in[3] = { cutOf( made[ia], extra[ia] ), cutOf( made[ib], extra[ib] ), cutOf( made[ic], extra[ic] ) };
		float d[3];
		for ( int i = 0; i < 3; ++i ) d[i] = ::inside( in[i].z, in[i].w );
		Cut out[4];
		uint32_t n = 0;
		for ( int e = 0; e < 3; ++e ) {
			const int f = ( e + 1 ) % 3;
			if ( d[e] >= 0 ) out[n++] = in[e];
			if ( ( d[e] >= 0 ) == ( d[f] >= 0 ) ) continue;
			const float t = d[e] / ( d[e] - d[f] );
			Cut& m = out[n++];
			const float* p = &in[e].x; const float* q = &in[f].x; float* r = &m.x;
			for ( int k = 0; k < 16; ++k ) r[k] = p[k] + ( q[k] - p[k] ) * t;
		}
		if ( n < 3 ) return 0;
		Vertex left[4];
		for ( uint32_t i = 0; i < n; ++i ) {
			if ( !( out[i].w > 1.0e-6f ) ) return 0;
			Vertex& v = left[i];
			v.flags = pcw::VERTEX;
			::project( v, out[i].x, out[i].y, out[i].w, screen );
			v.u = pass.st ? out[i].s : out[i].u; v.v = pass.st ? out[i].t : out[i].v;
			v.argb = v.oargb = 0;
			for ( int k = 0; k < 4; ++k ) {
				v.argb |= (uint32_t) ( std::clamp( out[i].color[k], 0.0f, 255.0f ) + 0.5f ) << ( 8 * k );
				v.oargb |= (uint32_t) ( std::clamp( out[i].offset[k], 0.0f, 255.0f ) + 0.5f ) << ( 8 * k );
			}
			if ( pass.fog ) v.oargb = ( v.oargb & 0x00FFFFFFu ) | (uint32_t) pass.fog->at( v.z, pass.fogScale ) << 24; // (its fog at its own depth)
		}
		if ( !::facing( left[0], left[1], left[2], pass.cull ) ) return 0;
		// a quad as a strip: 0 1 3 2 (its every other triangle turned back, so both wind as it does)
		static const uint8_t order3[3] = { 0, 1, 2 }, order4[4] = { 0, 1, 3, 2 };
		const uint8_t* order = n == 4 ? order4 : order3;
		Parameter* to = list.grow( n );
		for ( uint32_t i = 0; i < n; ++i ) {
			to[i] = Parameter( left[order[i]] );
			if ( i + 1 == n ) to[i].words[0] |= pcw::END_OF_STRIP;
		}
		return n;
	}
	// a triangle of made vertices: not sent behind the eye, off the screen or facing away, cut at the near plane; how many vertices it sent
	FORCE_INLINE size_t triangle( ParameterList& out, const Pass& pass, const Made* made, const Extra* extra, uint32_t ia, uint32_t ib, uint32_t ic, const Screen& screen ) {
		const Made& a = made[ia];
		const Made& b = made[ib];
		const Made& c = made[ic];
		const uint8_t all = codesOf( a ) & codesOf( b ) & codesOf( c ), any = codesOf( a ) | codesOf( b ) | codesOf( c );
		if ( all & NEAR_PLANE ) return 0; // behind the eye
		if ( any & NEAR_PLANE ) { ::shaded( pass, made, ia ); ::shaded( pass, made, ib ); ::shaded( pass, made, ic ); return ::cut( out, pass, made, extra, ia, ib, ic, screen ); }
		if ( all & OUTSIDE ) return 0; // past one edge of the screen
		if ( !::facing( vertexOf( a ), vertexOf( b ), vertexOf( c ), pass.cull ) ) return 0;
		::shaded( pass, made, ia ); ::shaded( pass, made, ib ); ::shaded( pass, made, ic );
		Parameter* to = out.grow( 3 );
		::put( to, a, pass.st ? &extra[ia] : NULL, false );
		::put( to + 1, b, pass.st ? &extra[ib] : NULL, false );
		::put( to + 2, c, pass.st ? &extra[ic] : NULL, true );
		return 3;
	}

	// a draw's strips (restarts of ~0 between them): each triangle tested as a list's is, the ones kept sent as strips again, a strip broken where one is not;
	// a strip begun on an odd triangle is led by its first vertex twice, so the PVR turns its triangles as the source's (an odd one's area is the other way)
	size_t strips( ParameterList& out, const Pass& pass, const Made* made, const Extra* extra, const uint32_t* strip, size_t n, const Screen& screen ) {
		size_t sent = 0;
		const bool culls = pass.cull == Cull::CW || pass.cull == Cull::CCW, keepClockwise = pass.cull == Cull::CCW;
		for ( size_t start = 0; start < n; ) {
			size_t end = start;
			while ( end < n && strip[end] != ~0u ) ++end;
			bool open = false; // (the triangle before was sent: the list's last vertex is its strip's)
			for ( size_t j = start + 2; j < end; ++j ) {
				const bool odd = ( j - start ) & 1;
				const uint32_t i0 = strip[j - 2], i1 = strip[j - 1], i2 = strip[j];
				const Made& m0 = made[i0];
				const Made& m1 = made[i1];
				const Made& m2 = made[i2];
				const uint8_t c0 = codesOf( m0 ), c1 = codesOf( m1 ), c2 = codesOf( m2 );
				const uint8_t all = c0 & c1 & c2, any = c0 | c1 | c2;
				bool kept = !( all & ( NEAR_PLANE | OUTSIDE ) );
				if ( kept && ( any & NEAR_PLANE ) ) {
					if ( open ) { out[out.size() - 1].words[0] |= pcw::END_OF_STRIP; open = false; }
					::shaded( pass, made, i0 ); ::shaded( pass, made, i1 ); ::shaded( pass, made, i2 );
					sent += odd ? ::cut( out, pass, made, extra, i1, i0, i2, screen ) : ::cut( out, pass, made, extra, i0, i1, i2, screen );
					continue;
				}
				if ( kept && culls ) {
					const Vertex& a = vertexOf( m0 ); const Vertex& b = vertexOf( m1 ); const Vertex& c = vertexOf( m2 );
					const float area = ( b.x - a.x ) * ( c.y - a.y ) - ( b.y - a.y ) * ( c.x - a.x ); // > 0: clockwise, as sent
					kept = ( odd ? -area : area ) > 0.0f ? keepClockwise : ( odd ? -area : area ) < 0.0f && !keepClockwise;
				}
				if ( !kept ) {
					if ( open ) { out[out.size() - 1].words[0] |= pcw::END_OF_STRIP; open = false; }
					continue;
				}
				if ( open ) {
					::shaded( pass, made, i2 );
					::put( out.grow( 1 ), m2, pass.st ? &extra[i2] : NULL, false );
					sent += 1;
					continue;
				}
				::shaded( pass, made, i0 ); ::shaded( pass, made, i1 ); ::shaded( pass, made, i2 );
				Parameter* to = out.grow( odd ? 4 : 3 );
				if ( odd ) ::put( to++, m0, pass.st ? &extra[i0] : NULL, false );
				::put( to, m0, pass.st ? &extra[i0] : NULL, false );
				::put( to + 1, m1, pass.st ? &extra[i1] : NULL, false );
				::put( to + 2, m2, pass.st ? &extra[i2] : NULL, false );
				sent += odd ? 4 : 3;
				open = true;
			}
			if ( open ) out[out.size() - 1].words[0] |= pcw::END_OF_STRIP;
			start = end + 1;
		}
		return sent;
	}

	// the engine's clockwise is as a screen with y down sees it (Vulkan's), and so is the PVR's: the back faces of clockwise fronts wind counter-clockwise (GLdc's mapping too)
	Cull cullOf( const uf::renderer::DrawState& state ) {
		switch ( state.cull ) {
			case uf::renderer::Cull::BACK: return state.clockwise ? Cull::CCW : Cull::CW;
			case uf::renderer::Cull::FRONT: return state.clockwise ? Cull::CW : Cull::CCW;
			default: return Cull::NONE;
		}
	}
	// a scene array as its elements, NULL past its end
	template<typename T> const T* element( const Scene& scene, A array, size_t i ) {
		const auto& bytes = scene.arrays[(size_t) array];
		return ( i + 1 ) * sizeof( T ) <= bytes.size() ? (const T*) bytes.data() + i : NULL;
	}
	// a texture of the scene's (pod::Texture's place in its images) that the PVR can draw
	const Texture* textureOf( State& s, const Scene& scene, int32_t index ) {
		if ( index < 0 ) return NULL;
		const auto* texture = element<pod::Texture>( scene, A::TEXTURES, index );
		if ( !texture || texture->index < 0 || (size_t) texture->index >= scene.flat.size() ) return NULL;
		const auto* t = s.textures.get( scene.flat[texture->index] );
		return t && t->memory != vram::NONE ? t : NULL;
	}
	void sample( HeaderDesc& desc, const TextureLayout& layout, const uf::renderer::TextureDesc& from, Shading shading ) {
		desc.texture.enabled = true;
		desc.texture.layout = layout;
		desc.texture.shading = shading;
		desc.texture.filter = from.filter == uf::renderer::TextureFilter::NEAREST ? Filter::NEAREST : Filter::BILINEAR;
		desc.texture.clampU = desc.texture.clampV = from.address == uf::renderer::TextureAddress::CLAMP_TO_EDGE;
		desc.texture.flipU = desc.texture.flipV = from.address == uf::renderer::TextureAddress::MIRRORED_REPEAT;
	}
	void sample( HeaderDesc& desc, const Texture& t, Shading shading ) { ::sample( desc, t.layout, t.desc, shading ); }

	// scratch for what is made each frame (the renderer's thread's: grown, never shrunk)
	uf::stl::vector<Made> made;
	uf::stl::vector<Extra> extra;
	void reserve( size_t n ) { if ( made.size() < n ) { made.resize( n ); extra.resize( n ); } }

	// the sky: the cube's faces, each a quad round the eye where GL's sky (and the deferred shader's ray) has it, behind everything
	void sky( State& s, const View& view, Frame& frame, const Screen& base ) {
		const auto* cube = s.textures.get( view.sky );
		if ( !cube || view.camera.count == 0 ) return;
		static const pod::Vector3f axes[6][3] = {
			{ { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },
			{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
			{ { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 } }, { { 0, 0, -1 }, { -1, 0, 0 }, { 0, -1, 0 } },
		};
		static const pod::Vector2f corners[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
		pod::Matrix4f turn = view.camera.eyes[0].view;
		turn[12] = turn[13] = turn[14] = 0; // (its turn only: the sky is as far as anything)
		const pod::Matrix4f clip = uf::matrix::multiply( view.camera.eyes[0].projection, turn );
		Screen screen = base;
		screen.depth = 1.0e-6f; // (behind anything the scene has nearer than 500 km, and the map's sky geometry nearer than 500 m to its camera; its own 1/w kept in proportion)
		auto& out = frame.lists[(uint8_t) List::OP];
		::reserve( 4 );
		for ( int f = 0; f < 6; ++f ) {
			if ( cube->faceMemory[f] == vram::NONE ) continue;
			Pass pass;
			HeaderDesc desc;
			::sample( desc, cube->faces[f], cube->desc, Shading::REPLACE );
			desc.texture.clampU = desc.texture.clampV = true;
			pass.header = compile( desc );
			for ( int k = 0; k < 4; ++k ) {
				const pod::Vector3f p = axes[f][0] + axes[f][1] * ( corners[k].x * 2 - 1 ) + axes[f][2] * ( corners[k].y * 2 - 1 );
				const pod::Vector4f c = ::clipOf( clip, p );
				::make( made[k], extra[k], c.x, c.y, c.z, c.w, screen );
				Vertex& v = *(Vertex*) &made[k];
				v.u = corners[k].x; v.v = corners[k].y; v.argb = 0xFFFFFFFF; v.oargb = 0;
			}
			*out.grow( 1 ) = Parameter( pass.header );
			++s.counts.headers;
			s.counts.vertices += ::triangle( out, pass, made.data(), extra.data(), 0, 1, 2, screen );
			s.counts.vertices += ::triangle( out, pass, made.data(), extra.data(), 0, 2, 3, screen );
		}
	}

	// the fog of the water the eye is in, made again when it changes: each channel's light left after a depth is its colour to the depth over `end` (Vulkan's
	// composite), the table the mean of the three, toward 1.5 times its colour (the light the water scatters back), as far as its brightest channel is a 255th
	void underwater( State& s, const pod::Vector3f& color, float end, FogTable& fog ) {
		const pod::Vector4f key = { color.x, color.y, color.z, end };
		if ( s.underwater == key ) return;
		s.underwater = key;
		const float c[3] = { std::clamp( color.x, 0.01f, 0.99f ), std::clamp( color.y, 0.01f, 0.99f ), std::clamp( color.z, 0.01f, 0.99f ) };
		fog.color = ext::pvr::argb( c[0] * 1.5f, c[1] * 1.5f, c[2] * 1.5f, 1.0f );
		fog.vertexColor = 0xFFFFFFFF; // (a lightmap's pass multiplies what is there: fogged toward one, the fog the first pass left stays)
		const float brightest = std::max( { c[0], c[1], c[2] } );
		fog.make( end * std::min( 32.0f, std::log( 255.0f ) / -std::log( brightest ) ), [&]( float depth ) {
			const float n = depth / end;
			return 1.0f - ( std::pow( c[0], n ) + std::pow( c[1], n ) + std::pow( c[2], n ) ) / 3.0f;
		} );
	}

	// quads of world-space corners (a, b, c, d in order), each corner's UV and colour, sent as two triangles of a pass
	struct Corner { pod::Vector3f position; pod::Vector2f uv; uint32_t argb; };
	size_t quad( ParameterList& out, const Pass& pass, const pod::Matrix4f& clip, const Corner corners[4], const Screen& screen ) {
		for ( int k = 0; k < 4; ++k ) {
			const pod::Vector4f c = ::clipOf( clip, corners[k].position );
			::make( made[k], extra[k], c.x, c.y, c.z, c.w, screen );
			Vertex& v = *(Vertex*) &made[k];
			v.u = corners[k].uv.x; v.v = corners[k].uv.y; v.argb = corners[k].argb; v.oargb = 0;
		}
		return ::triangle( out, pass, made.data(), extra.data(), 0, 1, 2, screen ) + ::triangle( out, pass, made.data(), extra.data(), 0, 2, 3, screen );
	}

	// world text's masks, made again when its atlas is: 1 bit of alpha, white, where the signed distance is past the outline's edge and the fill's (GL's 0.30 and 0.5)
	bool textMasks( State& s, const Texture& atlas, uf::renderer::TextureId id ) {
		auto& m = s.textMasks;
		if ( m.atlas == id && m.version == atlas.version && m.edgeMemory != vram::NONE ) return true;
		if ( m.edgeMemory != vram::NONE ) s.retired.push_back( { m.edgeMemory } );
		if ( m.fillMemory != vram::NONE ) s.retired.push_back( { m.fillMemory } );
		m.edgeMemory = m.fillMemory = vram::NONE;
		m.atlas = id; m.version = atlas.version;
		const uint32_t w = atlas.layout.width, h = atlas.layout.height;
		if ( atlas.alpha.size() != (size_t) w * h ) return false;
		static uf::stl::vector<uint8_t> rgba;
		static uf::stl::vector<uint16_t> texels;
		rgba.resize( (size_t) w * h * 4 ); texels.resize( (size_t) w * h );
		for ( int which = 0; which < 2; ++which ) {
			const uint8_t edge = which == 0 ? 77 : 128; // (0.30, 0.5 of 255)
			for ( size_t i = 0; i < (size_t) w * h; ++i ) { rgba[i * 4 + 0] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255; rgba[i * 4 + 3] = atlas.alpha[i] >= edge ? 255 : 0; }
			ext::pvr::convert( rgba.data(), w, h, Pixel::ARGB1555, true, texels.data() );
			uint32_t& memory = which == 0 ? m.edgeMemory : m.fillMemory;
			TextureLayout& layout = which == 0 ? m.edge : m.fill;
			memory = vram::allocate( texels.size() * 2 );
			if ( memory == vram::NONE ) return false;
			vram::write( memory, texels.data(), texels.size() * 2 );
			layout = { memory, (uint16_t) w, (uint16_t) h, Pixel::ARGB1555 };
		}
		return true;
	}
}

void ext::pvr::begin( State& s, Frame& frame ) {
	frame.clear();
	frame.width = uf::renderer::settings::width;
	frame.height = uf::renderer::settings::height;
	frame.background = 0xFF000000;
	frame.punchThrough = 128; // (unless a cut material says otherwise: world text's masks are 0 or 1)
	s.counts = {};
}

// the Gui's layer: GL's (each run of triangles of a texture blended over what is there, untested), in the translucent list nearer than anything else,
// each triangle a step nearer than the one before so the PVR's sort keeps the Gui's order
void ext::pvr::encodeOverlay( State& s, Frame& frame ) {
	const auto& o = s.overlay;
	if ( o.indices.empty() ) return;
	auto& out = frame.lists[(uint8_t) List::TR];
	const Texture* drawn = NULL;
	bool headed = false;
	float z = 1.0e6f; // (over the scene's 1/w, under 1/near, and debug lines drawn over it)
	for ( size_t t = 0; t + 2 < o.indices.size(); t += 3 ) {
		const uint32_t i[3] = { o.indices[t], o.indices[t + 1], o.indices[t + 2] };
		if ( i[0] >= o.vertices.size() || i[1] >= o.vertices.size() || i[2] >= o.vertices.size() ) continue;
		const auto& style = o.vertices[i[0]].style;
		const size_t slot = style.x > 3.5f && style.x < 4.5f ? (size_t) ( style.y + 0.5f ) : 0; // an image's (style 4), else the glyphs'
		const Texture* texture = slot < o.textures.size() ? s.textures.get( o.textures[slot] ) : NULL;
		if ( !texture || texture->memory == vram::NONE ) continue;
		if ( !headed || texture != drawn ) {
			HeaderDesc desc;
			desc.list = List::TR;
			desc.depth = Depth::ALWAYS;
			desc.depthWrite = false;
			desc.alpha = true;
			desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
			::sample( desc, *texture, Shading::MODULATE_ALPHA );
			*out.grow( 1 ) = Parameter( compile( desc ) );
			++s.counts.headers;
			drawn = texture; headed = true;
		}
		Parameter* to = out.grow( 3 );
		for ( int k = 0; k < 3; ++k ) {
			const auto& v = o.vertices[i[k]];
			Vertex vertex;
			vertex.flags = k == 2 ? pcw::VERTEX | pcw::END_OF_STRIP : pcw::VERTEX;
			vertex.x = v.position.x; vertex.y = v.position.y; vertex.z = z;
			vertex.u = v.uv.x; vertex.v = v.uv.y;
			vertex.argb = ::argbOf( v.color );
			to[k] = Parameter( vertex );
		}
		s.counts.vertices += 3;
		z += 1.0f;
	}
}

// world text: GL's billboards (a quad a glyph along the eye's axes), its outlines then its fills cut from the signed distances (two masks), the ones tested against depth first;
// debug lines as quads their width in pixels across, debug labels as GL lays them out (not turned to the eye), both blended
void ext::pvr::encodeWorld( State& s, const View* view, Frame& frame ) {
	const Screen screen{ frame.width * 0.5f, frame.height * 0.5f };
	::reserve( 4 );

	const auto& text = s.worldText;
	const auto* atlas = text.glyphs.empty() ? NULL : s.textures.get( text.atlas );
	if ( atlas && ::textMasks( s, *atlas, text.atlas ) ) {
		const pod::Matrix4f clip = uf::matrix::multiply( text.projection, text.view );
		const pod::Vector3f right = { text.view(0,0), text.view(0,1), text.view(0,2) }, up = { text.view(1,0), text.view(1,1), text.view(1,2) };
		auto& out = frame.lists[(uint8_t) List::PT];
		for ( bool depth : { true, false } ) for ( bool edge : { true, false } ) {
			Pass pass;
			pass.list = List::PT;
			HeaderDesc desc;
			desc.list = List::PT;
			desc.depth = depth ? Depth::GEQUAL : Depth::ALWAYS;
			desc.depthWrite = false;
			desc.alpha = true;
			desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
			::sample( desc, edge ? s.textMasks.edge : s.textMasks.fill, atlas->desc, Shading::MODULATE_ALPHA );
			pass.header = compile( desc );
			bool headed = false;
			for ( const auto& g : text.glyphs ) {
				if ( g.depth != depth ) continue;
				// where an offset (the glyph's corner, its y down) puts it: along the eye's axes in metres, or as far on the screen whatever the distance
				const float w = text.view(2,0) * g.anchor.x + text.view(2,1) * g.anchor.y + text.view(2,2) * g.anchor.z + text.view(2,3);
				auto at = [&]( float x, float y ) {
					if ( !g.screen ) return g.anchor + right * x - up * y;
					return g.anchor + right * ( x * w / text.projection(0,0) ) - up * ( y * w / std::abs( text.projection(1,1) ) );
				};
				const uint32_t color = edge ? 0xFF000000 : ::argbOf( pod::Vector4f{ g.color.x, g.color.y, g.color.z, 1 } );
				const Corner corners[4] = {
					{ at( g.box.x, g.box.y + g.box.w ), { g.uv.x, g.uv.w }, color }, { at( g.box.x, g.box.y ), { g.uv.x, g.uv.y }, color },
					{ at( g.box.x + g.box.z, g.box.y ), { g.uv.z, g.uv.y }, color }, { at( g.box.x + g.box.z, g.box.y + g.box.w ), { g.uv.z, g.uv.w }, color },
				};
				if ( !headed ) { *out.grow( 1 ) = Parameter( pass.header ); ++s.counts.headers; headed = true; }
				s.counts.vertices += ::quad( out, pass, clip, corners, screen );
			}
		}
	}

	const auto& debug = s.debug;
	if ( ( debug.lines.empty() && debug.labels.empty() ) || !view || view->camera.count == 0 ) return;
	const pod::Matrix4f clip = uf::matrix::multiply( view->camera.eyes[0].projection, view->camera.eyes[0].view );
	auto& out = frame.lists[(uint8_t) List::TR];
	// (not hidden: nearer than the scene, under the Gui's layer)
	Screen screen2 = screen;
	if ( !debug.depth ) screen2.depth = 1.0e3f;
	HeaderDesc desc;
	desc.list = List::TR;
	desc.depth = debug.depth ? Depth::GEQUAL : Depth::ALWAYS;
	desc.depthWrite = false;
	desc.alpha = true;
	desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA;
	if ( !debug.lines.empty() ) {
		Pass pass;
		pass.list = List::TR;
		pass.header = compile( desc );
		*out.grow( 1 ) = Parameter( pass.header );
		++s.counts.headers;
		const float half = std::max( 0.5f, debug.width * 0.5f );
		for ( size_t i = 0; i + 1 < debug.lines.size(); i += 2 ) {
			// the segment cut at the near plane in clip space, then widened across on the screen
			pod::Vector4f a = ::clipOf( clip, debug.lines[i].position ), b = ::clipOf( clip, debug.lines[i + 1].position );
			const float da = ::inside( a.z, a.w ), db = ::inside( b.z, b.w );
			if ( da < 0 && db < 0 ) continue;
			if ( da < 0 ) a = a + ( b - a ) * ( da / ( da - db ) );
			else if ( db < 0 ) b = b + ( a - b ) * ( db / ( db - da ) );
			if ( !( a.w > 1.0e-6f ) || !( b.w > 1.0e-6f ) ) continue;
			Vertex pa, pb;
			::project( pa, a.x, a.y, a.w, screen2 ); ::project( pb, b.x, b.y, b.w, screen2 );
			float nx = pb.y - pa.y, ny = pa.x - pb.x;
			const float length = std::sqrt( nx * nx + ny * ny );
			if ( length <= 0.0f ) continue;
			nx *= half / length; ny *= half / length;
			const uint32_t ca = ::argbOf( debug.lines[i].color ), cb = ::argbOf( debug.lines[i + 1].color );
			Parameter* to = out.grow( 4 );
			const Vertex corners[4] = {
				{ pcw::VERTEX, pa.x + nx, pa.y + ny, pa.z, 0, 0, ca, 0 }, { pcw::VERTEX, pa.x - nx, pa.y - ny, pa.z, 0, 0, ca, 0 },
				{ pcw::VERTEX, pb.x + nx, pb.y + ny, pb.z, 0, 0, cb, 0 }, { pcw::VERTEX | pcw::END_OF_STRIP, pb.x - nx, pb.y - ny, pb.z, 0, 0, cb, 0 },
			};
			for ( int k = 0; k < 4; ++k ) to[k] = Parameter( corners[k] );
			s.counts.vertices += 4;
		}
	}
	const auto* labels = debug.labels.empty() ? NULL : s.textures.get( debug.atlas );
	if ( labels && labels->memory != vram::NONE ) {
		Pass pass;
		pass.list = List::TR;
		::sample( desc, *labels, Shading::MODULATE_ALPHA );
		pass.header = compile( desc );
		*out.grow( 1 ) = Parameter( pass.header );
		++s.counts.headers;
		for ( const auto& g : debug.labels ) {
			const uint32_t color = ::argbOf( g.color );
			auto at = [&]( float x, float y ) { return pod::Vector3f{ g.anchor.x + x, g.anchor.y + y, g.anchor.z }; };
			const Corner corners[4] = {
				{ at( g.box.x, g.box.y + g.box.w ), { g.uv.x, g.uv.w }, color }, { at( g.box.x, g.box.y ), { g.uv.x, g.uv.y }, color },
				{ at( g.box.x + g.box.z, g.box.y ), { g.uv.z, g.uv.y }, color }, { at( g.box.x + g.box.z, g.box.y + g.box.w ), { g.uv.z, g.uv.w }, color },
			};
			s.counts.vertices += ::quad( out, pass, clip, corners, screen2 );
		}
	}
}

void ext::pvr::encode( State& s, const View& view, Frame& frame ) {
	auto* scene = s.scenes.get( view.scene );
	if ( !scene || view.camera.count == 0 ) return;

	const Screen screen{ frame.width * 0.5f, frame.height * 0.5f };
	::sky( s, view, frame, screen );
	bool cutoff = false;
	// under water, the world is fogged by its depth from the eye (Vulkan's fogs by the length of each ray in the water: what is past the surface is
	// as fogged here as if it were in the water, but for the sky, which is not fogged, so it is seen through the surface), and its colours are
	// the water's hue (Vulkan's tint as it is past a few metres)
	const auto& water = view.settings.water;
	const bool underwater = water.under && water.end > 0.0f;
	pod::Vector4f hue = { 1, 1, 1, 1 };
	if ( underwater ) {
		::underwater( s, water.color, water.end, frame.fog );
		const float most = std::max( { water.color.x, water.color.y, water.color.z, 1.0e-3f } );
		hue = { 0.4f + 0.6f * std::max( water.color.x, 0.01f ) / most, 0.4f + 0.6f * std::max( water.color.y, 0.01f ) / most, 0.4f + 0.6f * std::max( water.color.z, 0.01f ) / most, 1.0f };
	}
	const float fogScale = frame.fog.scale();
	// the scene's lights (its last entry empty: none past it) and the light everything has
	const auto& lightBytes = scene->arrays[(size_t) A::LIGHTS];
	const pod::Light* lights = (const pod::Light*) lightBytes.data();
	const size_t lightCount = lightBytes.size() / sizeof( pod::Light );
	const bool lighted = lightCount > 1;
	static uf::stl::vector<pod::Vector3f> skinned, skinnedNormals; // (the renderer's thread's)
	static uf::mesh::Lighting lighting;

	s.drawables.each( [&]( uint32_t, Drawable& d ) {
		if ( !d.visible || d.scene != view.scene || d.state.cull == uf::renderer::Cull::BOTH ) return;
		auto* held = s.meshes.get( d.mesh );
		if ( !held || !held->mesh || held->mesh->indirect.count == 0 ) return; // (a graph's: drawn by its draw commands)
		const uf::Mesh& mesh = *held->mesh;
		const auto* commands = (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
		const auto& eye = view.camera.eyes[0];
		const pod::Matrix4f viewProjection = uf::matrix::multiply( eye.projection, d.state.sky ? view.camera.sky[0] : eye.view );
		const Cull cull = ::cullOf( d.state );
		const bool fogged = underwater && !d.state.sky;
		// a map's sky geometry (seen by the sky's camera) behind the world and in front of the sky's cube: its 1/w scaled down as the cube's is, less
		Screen placed = screen;
		if ( d.state.sky ) placed.depth = 1.0e-3f;
		if ( held->reached.size() != mesh.indirect.count ) held->reached.assign( mesh.indirect.count, ~0u );
		// what skins it, when an instance of it has joints (the mesh's positions, joints and weights)
		const uf::Mesh::Attribute* skinPosition = NULL, * skinJoints = NULL, * skinWeights = NULL, * skinNormal = NULL;
		for ( const auto& attribute : mesh.vertex.attributes ) {
			if ( !attribute.pointer ) continue;
			if ( attribute.descriptor.name == "position" ) skinPosition = &attribute;
			else if ( attribute.descriptor.name == "joints" ) skinJoints = &attribute;
			else if ( attribute.descriptor.name == "weights" ) skinWeights = &attribute;
			else if ( attribute.descriptor.name == "normal" ) skinNormal = &attribute;
		}
		const auto& jointBytes = scene->arrays[(size_t) A::JOINTS];
		const bool skinnable = skinPosition && skinJoints && skinWeights && !jointBytes.empty();
		const bool lightable = lighted && !d.state.sky && ext::pvr::settings::lighting != ext::pvr::settings::Lighting::FLAT; // (the sky's geometry is as it is painted)
		if ( skinnable ) held->skin.prepare( *skinPosition, *skinJoints, *skinWeights, commands, mesh.indirect.count, mesh.vertex.count, lightable ? skinNormal : NULL );

		for ( size_t i = 0; i < mesh.indirect.count && i < mesh.buffer_views.size(); ++i ) {
			const auto& command = commands[i];
			const auto& mv = mesh.buffer_views[i];
			if ( command.indices < 3 ) continue;
			const Attribute positions = ::attributeOf( mv, "position", mv.vertex.first );
			const Attribute uvs = ::attributeOf( mv, "uv", mv.vertex.first );
			const Attribute sts = ::attributeOf( mv, "st", mv.vertex.first );
			const Attribute colors = ::attributeOf( mv, "color", mv.vertex.first );
			const Attribute normals = ::attributeOf( mv, "normal", mv.vertex.first );
			const Attribute indices = ::attributeOf( mv, "index", mv.index.first );
			if ( !positions.data || !indices.data ) continue;

			// as many vertices as its indices reach (a draw's vertex count is not kept by every mesh), found once
			uint32_t& reached = held->reached[i];
			if ( reached == ~0u ) {
				reached = 0;
				for ( size_t t = 0; t < command.indices; ++t ) reached = std::max( reached, ::indexAt( indices.data, indices.stride, t ) + 1 );
			}
			// its triangles as strips, made once: in the order that makes them long, then strung together (each kept triangle a vertex instead of three)
			const uf::stl::vector<uint32_t>* strip = NULL;
		#if UF_USE_MESHOPT
			if ( ext::pvr::settings::strips ) {
				if ( held->strips.size() != mesh.indirect.count ) held->strips.assign( mesh.indirect.count, {} );
				auto& stripped = held->strips[i];
				if ( stripped.empty() ) {
					uf::stl::vector<uint32_t> list( command.indices - command.indices % 3 ), ordered( list.size() );
					for ( size_t t = 0; t < list.size(); ++t ) list[t] = ::indexAt( indices.data, indices.stride, t );
					meshopt_optimizeVertexCacheStrip( ordered.data(), list.data(), list.size(), reached );
					stripped.resize( meshopt_stripifyBound( ordered.size() ) );
					stripped.resize( meshopt_stripify( stripped.data(), ordered.data(), ordered.size(), reached, (uint32_t) ~0u ) );
				}
				if ( !stripped.empty() ) strip = &stripped;
			}
		#endif

			for ( uint32_t k = 0; k < command.instances; ++k ) {
				const auto* instance = element<pod::Instance>( *scene, A::INSTANCES, command.instanceID + k );
				if ( !instance ) continue;
				const auto* object = element<pod::Instance::Object>( *scene, A::OBJECTS, instance->objectID );
				const auto* material = element<pod::Material>( *scene, A::MATERIALS, instance->materialID );
				if ( !object || !material ) continue;

				// its colour: the object's times the material's, all of it when it is not white (GL's: then its vertex colours are not read)
				const pod::Vector4f constant = object->color * material->colorBase;
				if ( constant.w == 0.0f ) continue;
				const bool uniform = constant != pod::Vector4f{ 1, 1, 1, 1 };
				const uint32_t constantARGB = ::argbOf( fogged ? constant * hue : constant );

				// what it is drawn with: its texture by its UVs (modulated by a colour), its lightmap by its STs as a second pass multiplying what is there (GLdc's)
				const auto* albedo = ::textureOf( s, *scene, material->indexAlbedo );
				const auto* lightmap = sts.data ? ::textureOf( s, *scene, instance->lightmapID ) : NULL;
				// lit (Vulkan's Lambert): without a lightmap by the lights that reach it and the ambient, in its vertices' colours; with one by the lights that
				// move alone, added to its lightmap in the offset colour of the pass that draws it
				bool lit = false, offsetLit = false;
				if ( lightable && normals.data ) {
					const auto& bounds = instance->bounds;
					const bool bounded = bounds.min.x <= bounds.max.x;
					const pod::Vector4f middle = ::clipOf( object->model, bounded ? bounds.center : pod::Vector3f{} );
					const pod::Vector3f center = { middle.x, middle.y, middle.z };
					const float scale = std::sqrt( object->model[0] * object->model[0] + object->model[1] * object->model[1] + object->model[2] * object->model[2] );
					const float radius = bounded ? std::sqrt( bounds.extent.x * bounds.extent.x + bounds.extent.y * bounds.extent.y + bounds.extent.z * bounds.extent.z ) * scale : 0.0f;
					lighting.choose( lights, lightCount, object->model, center, radius, lightmap != NULL, uf::renderer::caps().lights );
					// the light all around it (a lightmap has its own): its place's, else the scene's
					if ( !lightmap ) {
						pod::Vector3f world[6];
						if ( uf::graph::ambientOf( *object, world ) ) lighting.ambient( world, object->model );
						else lighting.ambient( view.settings.ambient );
					}
					using L = ext::pvr::settings::Lighting;
					const auto mode = ext::pvr::settings::lighting;
					lighting.simplify( mode == L::AMBIENT ? uf::mesh::Lighting::Mode::AMBIENT : mode == L::DIRECTIONAL ? uf::mesh::Lighting::Mode::DIRECTIONAL : uf::mesh::Lighting::Mode::VERTEX );
					lit = lightmap == NULL;
					offsetLit = lightmap != NULL && !lighting.empty();
				}
				const bool colored = uniform || colors.data || fogged || lit;
				const List list = material->modeAlpha == pod::Material::AlphaMode::BLEND ? List::TR : material->modeAlpha == pod::Material::AlphaMode::MASK ? List::PT : List::OP;
				if ( list == List::PT && !cutoff ) {
					// one reference for the frame (a register): the first cut material's (GL's test is greater than it)
					frame.punchThrough = (uint8_t) std::min( 255.0f, std::floor( std::fabs( material->factorAlphaCutoff ) * 255.0f ) + 1.0f );
					cutoff = true;
				}
				Pass passes[2];
				uint32_t count = 0;
				{
					HeaderDesc desc;
					desc.list = list;
					desc.cull = cull;
					desc.alpha = list != List::OP;
					desc.fog = fogged ? Fog::TABLE : Fog::NONE;
					if ( list != List::OP ) { desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA; }
					bool st = false;
					if ( albedo && uvs.data ) ::sample( desc, *albedo, colored ? Shading::MODULATE_ALPHA : Shading::REPLACE );
					else if ( lightmap ) { ::sample( desc, *lightmap, Shading::MODULATE_ALPHA ); st = true; lightmap = NULL; desc.offset = offsetLit; }
					passes[count++] = { compile( desc ), list, cull, st };
				}
				if ( lightmap && albedo && uvs.data ) {
					HeaderDesc desc;
					desc.list = List::TR;
					desc.cull = cull;
					desc.depth = Depth::EQUAL;
					desc.depthWrite = false;
					desc.source = Blend::ZERO; desc.destination = Blend::OTHER_COLOR; // what is there, times the lightmap
					::sample( desc, *lightmap, Shading::REPLACE );
					// (fogged by its vertices: the table's colour is the first pass's)
					if ( fogged ) { desc.fog = Fog::VERTEX; desc.offset = true; }
					if ( offsetLit ) desc.offset = true;
					passes[count++] = { compile( desc ), List::TR, cull, true, fogged ? &frame.fog : NULL, fogScale };
				}
				const bool vertexFog = count == 2 && passes[1].fog;

				// skinned on the CPU: its positions (and normals, lit), the sum of its weighted joints, read instead of the mesh's
				Attribute from = positions, turned = normals;
				if ( skinnable && instance->jointID >= 0 ) {
					const bool turning = ( lit || offsetLit ) && held->skin.normals.size() == held->skin.positions.size();
					if ( skinned.size() < mesh.vertex.count ) skinned.resize( mesh.vertex.count );
					if ( turning && skinnedNormals.size() < mesh.vertex.count ) skinnedNormals.resize( mesh.vertex.count );
					held->skin.apply( i, command, (const pod::Matrix4f*) jointBytes.data(), jointBytes.size() / sizeof( pod::Matrix4f ), (size_t) instance->jointID, skinned.data(), skinned.size(), turning ? skinnedNormals.data() : NULL );
					from = Attribute{ (const uint8_t*) ( skinned.data() + mv.vertex.first ), sizeof( pod::Vector3f ), Type::FLOAT, 3 };
					if ( turning ) turned = Attribute{ (const uint8_t*) ( skinnedNormals.data() + mv.vertex.first ), sizeof( pod::Vector3f ), Type::FLOAT, 3 };
				}
				Shade shade;
				shade.from = from; shade.turned = turned; shade.lighting = &lighting; shade.lit = lit;
				shade.floats = from.type == Type::FLOAT && turned.type == Type::FLOAT && from.components >= 3 && turned.components >= 3;
				for ( uint32_t p = 0; p < count; ++p ) passes[p].shade = lit || offsetLit ? &shade : NULL;

				// its vertices, made once for all its passes
				const pod::Matrix4f clip = uf::matrix::multiply( viewProjection, object->model );
			#if UF_USE_SH4ZAM
				shz_xmtrx_load_unaligned_4x4( &clip[0] );
			#endif
				::reserve( reached );
				for ( uint32_t v = 0; v < reached; ++v ) {
					float p[3] = { 0, 0, 0 };
					::fetch( from, v, p, 3 );
				#if UF_USE_SH4ZAM
					shz_vec4_t in; in.x = p[0]; in.y = p[1]; in.z = p[2]; in.w = 1.0f;
					const shz_vec4_t c = shz_xmtrx_transform_vec4( in );
					::make( ::made[v], ::extra[v], c.x, c.y, c.z, c.w, placed );
				#else
					const pod::Vector4f c = ::clipOf( clip, { p[0], p[1], p[2] } );
					::make( ::made[v], ::extra[v], c.x, c.y, c.z, c.w, placed );
				#endif
					Vertex& m = *(Vertex*) &::made[v];
					float uv[2] = { 0, 0 };
					if ( uvs.data ) ::fetch( uvs, v, uv, 2 );
					if ( sts.data ) ::fetch( sts, v, &::extra[v].s, 2 );
					m.u = uv[0]; m.v = uv[1];
					m.argb = uniform || !colors.data ? constantARGB : fogged ? ::tinted( ::colorAt( colors, v ), hue ) : ::colorAt( colors, v );
					m.oargb = vertexFog ? (uint32_t) frame.fog.at( m.z, fogScale ) << 24 : 0; // (its fog in the offset colour's alpha)
					if ( lit || offsetLit ) m.flags |= UNLIT; // (lit as it is first sent)
				}

				for ( uint32_t p = 0; p < count; ++p ) {
					const auto& pass = passes[p];
					auto& out = frame.lists[(uint8_t) pass.list];
					*out.grow( 1 ) = Parameter( pass.header );
					++s.counts.headers;
					if ( strip ) { s.counts.vertices += ::strips( out, pass, ::made.data(), ::extra.data(), strip->data(), strip->size(), placed ); continue; }
					for ( size_t t = 0; t + 2 < command.indices; t += 3 ) {
						s.counts.vertices += ::triangle( out, pass, ::made.data(), ::extra.data(), ::indexAt( indices.data, indices.stride, t ), ::indexAt( indices.data, indices.stride, t + 1 ), ::indexAt( indices.data, indices.stride, t + 2 ), placed );
					}
				}
				++s.counts.items;
			}
		}
	} );
}

size_t ext::pvr::sendForTests( ParameterList& out, const pod::Vector4f* clip, const uint32_t* colors, size_t count, const uint32_t* indices, size_t n, bool strip, Cull cull, uint32_t width, uint32_t height ) {
	const Screen screen{ width * 0.5f, height * 0.5f };
	::reserve( count );
	for ( size_t v = 0; v < count; ++v ) {
		::make( ::made[v], ::extra[v], clip[v].x, clip[v].y, clip[v].z, clip[v].w, screen );
		Vertex& m = *(Vertex*) &::made[v];
		m.u = m.v = 0; m.argb = colors[v]; m.oargb = 0;
	}
	Pass pass;
	pass.cull = cull;
	HeaderDesc desc;
	desc.cull = cull;
	pass.header = compile( desc );
	*out.grow( 1 ) = Parameter( pass.header );
	if ( strip ) return ::strips( out, pass, ::made.data(), ::extra.data(), indices, n, screen );
	size_t sent = 0;
	for ( size_t t = 0; t + 2 < n; t += 3 ) sent += ::triangle( out, pass, ::made.data(), ::extra.data(), indices[t], indices[t + 1], indices[t + 2], screen );
	return sent;
}

#endif
