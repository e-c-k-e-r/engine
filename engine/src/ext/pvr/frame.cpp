#if UF_USE_PVR

#include "backend.h"
#include <uf/engine/graph/graph.h>
#include <uf/utils/mesh/algorithms.h>
#include <cmath>

// a view's frame: each draw of each drawable of its scene, as GL draws it on the Dreamcast (.agents/PVR.md "Engine data -> PVR"), sent as the TA's parameters
namespace {
	using namespace ext::pvr;
	using A = uf::renderer::SceneArray;

	// a vertex in clip space (the engine's: y up, depth 0 to 1 reversed), with what is drawn of it
	struct Clip {
		float x = 0, y = 0, z = 0, w = 1;
		float u = 0, v = 0, s = 0, t = 0; // its UV, its lightmap's ST
		uint32_t argb = 0xFFFFFFFF;
	};
	Clip mix( const Clip& a, const Clip& b, float t ) {
		Clip c;
		c.x = a.x + ( b.x - a.x ) * t; c.y = a.y + ( b.y - a.y ) * t; c.z = a.z + ( b.z - a.z ) * t; c.w = a.w + ( b.w - a.w ) * t;
		c.u = a.u + ( b.u - a.u ) * t; c.v = a.v + ( b.v - a.v ) * t; c.s = a.s + ( b.s - a.s ) * t; c.t = a.t + ( b.t - a.t ) * t;
		c.argb = 0;
		for ( uint32_t shift = 0; shift < 32; shift += 8 ) {
			const float ca = ( a.argb >> shift ) & 255, cb = ( b.argb >> shift ) & 255;
			c.argb |= (uint32_t) std::lround( ca + ( cb - ca ) * t ) << shift;
		}
		return c;
	}
	// how far inside the near plane: in front of it is z <= w (reversed depth: the near plane is at depth 1)
	inline float inside( const Clip& c ) { return c.w - c.z; }

	// what one pass of a draw is drawn with, and which of its UVs it reads
	struct Pass {
		Header header;
		List list = List::OPAQUE;
		bool st = false;
	};

	struct Sender {
		Frame& frame;
		float width, height;
		size_t vertices = 0;

		Vertex screen( const Clip& c, bool st, bool last ) const {
			Vertex v;
			v.flags = pcw::VERTEX | ( last ? pcw::END_OF_STRIP : 0 );
			const float iw = 1.0f / c.w;
			v.x = ( c.x * iw * 0.5f + 0.5f ) * width;
			v.y = ( 0.5f - c.y * iw * 0.5f ) * height;
			v.z = iw;
			v.u = st ? c.s : c.u; v.v = st ? c.t : c.v;
			v.argb = c.argb;
			return v;
		}
		// a triangle, cut at the near plane: what is left (a triangle or a quad) as one strip
		void triangle( const Pass& pass, const Clip& a, const Clip& b, const Clip& c ) {
			const Clip* in[3] = { &a, &b, &c };
			const float d[3] = { inside( a ), inside( b ), inside( c ) };
			if ( d[0] < 0 && d[1] < 0 && d[2] < 0 ) return;
			Clip out[4];
			uint32_t n = 0;
			if ( d[0] >= 0 && d[1] >= 0 && d[2] >= 0 ) { out[0] = a; out[1] = b; out[2] = c; n = 3; }
			else for ( int e = 0; e < 3; ++e ) {
				const int f = ( e + 1 ) % 3;
				if ( d[e] >= 0 ) out[n++] = *in[e];
				if ( ( d[e] >= 0 ) != ( d[f] >= 0 ) ) out[n++] = mix( *in[e], *in[f], d[e] / ( d[e] - d[f] ) );
			}
			for ( uint32_t i = 0; i < n; ++i ) if ( !( out[i].w > 1.0e-6f ) ) return;
			// a quad as a strip: 0 1 3 2 (its every other triangle turned back, so both wind as it does)
			static const uint8_t order3[3] = { 0, 1, 2 }, order4[4] = { 0, 1, 3, 2 };
			const uint8_t* order = n == 4 ? order4 : order3;
			for ( uint32_t i = 0; i < n; ++i ) frame.add( pass.list, screen( out[order[i]], pass.st, i + 1 == n ) );
			vertices += n;
		}
	};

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
	void sample( HeaderDesc& desc, const Texture& t, Shading shading ) {
		desc.texture.enabled = true;
		desc.texture.layout = t.layout;
		desc.texture.shading = shading;
		desc.texture.filter = t.desc.filter == uf::renderer::TextureFilter::NEAREST ? Filter::NEAREST : Filter::BILINEAR;
		desc.texture.clampU = desc.texture.clampV = t.desc.address == uf::renderer::TextureAddress::CLAMP_TO_EDGE;
		desc.texture.flipU = desc.texture.flipV = t.desc.address == uf::renderer::TextureAddress::MIRRORED_REPEAT;
	}
	uint32_t colorOf( const uf::Mesh::View& view, const uf::Mesh::AttributeView& attribute, size_t i ) {
		float c[4] = { 1, 1, 1, 1 };
		const size_t n = std::min<size_t>( attribute.components(), 4 );
		if ( attribute.type() == uf::renderer::enums::Type::UBYTE ) {
			const uint8_t* p = (const uint8_t*) attribute.data( view.vertex.first + i );
			for ( size_t k = 0; k < n; ++k ) c[k] = p[k] / 255.0f;
		} else if ( attribute.type() == uf::renderer::enums::Type::FLOAT ) {
			const float* p = (const float*) attribute.data( view.vertex.first + i );
			for ( size_t k = 0; k < n; ++k ) c[k] = p[k];
		}
		return ext::pvr::argb( c[0], c[1], c[2], c[3] );
	}
}

void ext::pvr::encode( State& s, const View& view, Frame& frame ) {
	frame.clear();
	frame.width = uf::renderer::settings::width;
	frame.height = uf::renderer::settings::height;
	frame.background = 0xFF000000;
	frame.punchThrough = 0;
	s.counts = {};
	auto* scene = s.scenes.get( view.scene );
	if ( !scene || view.camera.count == 0 ) return;

	Sender sender{ frame, (float) frame.width, (float) frame.height };
	bool cutoff = false;
	static thread_local uf::stl::vector<Clip> clips;

	s.drawables.each( [&]( uint32_t, Drawable& d ) {
		if ( !d.visible || d.scene != view.scene || d.state.cull == uf::renderer::Cull::BOTH ) return;
		const auto* held = s.meshes.get( d.mesh );
		if ( !held || !held->mesh || held->mesh->indirect.count == 0 ) return; // (a graph's: drawn by its draw commands)
		const uf::Mesh& mesh = *held->mesh;
		const auto* commands = (const pod::DrawCommand*) mesh.getBuffer( mesh.indirect ).data();
		const auto& eye = view.camera.eyes[0];
		const pod::Matrix4f viewProjection = uf::matrix::multiply( eye.projection, d.state.sky ? view.camera.sky[0] : eye.view );
		const Cull cull = ::cullOf( d.state );

		for ( size_t i = 0; i < mesh.indirect.count && i < mesh.buffer_views.size(); ++i ) {
			const auto& command = commands[i];
			const auto& mv = mesh.buffer_views[i];
			if ( !mv.has( "position" ) || !mv.has( "index" ) || command.indices < 3 ) continue;
			const auto& positions = mv["position"];
			const auto& indices = mv["index"];
			const auto* uvs = mv.has( "uv" ) ? &mv["uv"] : NULL;
			const auto* sts = mv.has( "st" ) ? &mv["st"] : NULL;
			const auto* colors = mv.has( "color" ) ? &mv["color"] : NULL;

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
				const uint32_t constantARGB = ext::pvr::argb( constant.x, constant.y, constant.z, constant.w );

				// what it is drawn with: its texture by its UVs (modulated by a colour), its lightmap by its STs as a second pass multiplying what is there (GLdc's)
				const auto* albedo = ::textureOf( s, *scene, material->indexAlbedo );
				const auto* lightmap = sts ? ::textureOf( s, *scene, instance->lightmapID ) : NULL;
				const bool colored = uniform || colors;
				const List list = material->modeAlpha == pod::Material::AlphaMode::BLEND ? List::TRANSLUCENT : material->modeAlpha == pod::Material::AlphaMode::MASK ? List::PUNCH_THROUGH : List::OPAQUE;
				if ( list == List::PUNCH_THROUGH && !cutoff ) {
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
					desc.alpha = list != List::OPAQUE;
					if ( list != List::OPAQUE ) { desc.source = Blend::SOURCE_ALPHA; desc.destination = Blend::INVERSE_SOURCE_ALPHA; }
					bool st = false;
					if ( albedo && uvs ) ::sample( desc, *albedo, colored ? Shading::MODULATE_ALPHA : Shading::REPLACE );
					else if ( lightmap ) { ::sample( desc, *lightmap, Shading::MODULATE_ALPHA ); st = true; lightmap = NULL; }
					passes[count++] = { compile( desc ), list, st };
				}
				if ( lightmap && albedo && uvs ) {
					HeaderDesc desc;
					desc.list = List::TRANSLUCENT;
					desc.cull = cull;
					desc.depth = Depth::EQUAL;
					desc.depthWrite = false;
					desc.source = Blend::ZERO; desc.destination = Blend::OTHER_COLOR; // what is there, times the lightmap
					::sample( desc, *lightmap, Shading::REPLACE );
					passes[count++] = { compile( desc ), List::TRANSLUCENT, true };
				}

				// its vertices in clip space, once for all its passes (as many as its indices reach: a draw's vertex count is not kept by every mesh)
				const pod::Matrix4f clip = uf::matrix::multiply( viewProjection, object->model );
				size_t reached = 0;
				for ( size_t t = 0; t < command.indices; ++t ) reached = std::max( reached, uf::mesh::fetchIndex( mv, indices, t ) + 1 );
				clips.resize( reached );
				for ( size_t v = 0; v < reached; ++v ) {
					const pod::Vector3f p = uf::mesh::fetchVertexAttribute<pod::Vector3f>( mv, positions, v );
					const pod::Vector4f c = uf::matrix::multiply( clip, pod::Vector4f{ p.x, p.y, p.z, 1.0f } );
					auto& out = clips[v];
					out.x = c.x; out.y = c.y; out.z = c.z; out.w = c.w;
					if ( uvs ) { const auto uv = uf::mesh::fetchVertexAttribute<pod::Vector2f>( mv, *uvs, v ); out.u = uv.x; out.v = uv.y; }
					if ( sts ) { const auto st = uf::mesh::fetchVertexAttribute<pod::Vector2f>( mv, *sts, v ); out.s = st.x; out.t = st.y; }
					out.argb = uniform ? constantARGB : colors ? ::colorOf( mv, *colors, v ) : 0xFFFFFFFF;
				}
				for ( uint32_t p = 0; p < count; ++p ) {
					const auto& pass = passes[p];
					frame.add( pass.list, pass.header );
					++s.counts.headers;
					for ( size_t t = 0; t + 2 < command.indices; t += 3 ) {
						const size_t a = uf::mesh::fetchIndex( mv, indices, t ), b = uf::mesh::fetchIndex( mv, indices, t + 1 ), c = uf::mesh::fetchIndex( mv, indices, t + 2 );
						if ( a >= clips.size() || b >= clips.size() || c >= clips.size() ) continue;
						sender.triangle( pass, clips[a], clips[b], clips[c] );
					}
				}
				++s.counts.items;
			}
		}
	} );
	s.counts.vertices = sender.vertices;
}

#endif
