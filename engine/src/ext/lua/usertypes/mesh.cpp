#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>

namespace binds {
	void updateDescriptor( uf::Mesh& self ) {
		self.updateDescriptor();
	}

	std::tuple<uint32_t, uint32_t> unpackID( uf::Mesh& self, size_t packedID ) {
		return pod::BVH::unpackID( packedID );
	}
	std::tuple<const uf::Mesh::View*, size_t> fetchView( uf::Mesh& self, size_t triID ) {
		const auto* view = uf::mesh::fetchView( self, triID );
		return std::make_tuple( view, triID );
	}
	// to-do: fix
	const pod::DrawCommand& fetchDrawCommand( uf::Mesh& mesh, size_t viewID ) {
		return uf::mesh::fetchDrawCommand( mesh, mesh.buffer_views[viewID] );
	}

	size_t fetchIndex( const uf::Mesh::View& view, const uf::stl::string& name, size_t index ) {
		return uf::mesh::fetchIndex( view, name, index );
	}

	uf::stl::vector<float> fetchVertexAttribute( const uf::Mesh::View& view, const uf::stl::string& name, size_t index ) {
		uf::stl::vector<float> res;
		if ( !view.has( name ) ) return res;
		const auto& attr = view[name];
		if ( !attr.valid() ) return res;

		size_t comps = attr.components();
		auto type = attr.type();

		const uint8_t* ptr = static_cast<const uint8_t*>(attr.data(view.vertex.first + index));
		if ( attr.attribute.descriptor.quantized() || attr.attribute.descriptor.encoding != uf::renderer::AttributeDescriptor::Encoding::PLAIN ) { // (what its integers stand for)
			float values[4] = {};
			uf::mesh::read( attr.attribute.descriptor, ptr, values, 4 );
			const size_t n = attr.attribute.descriptor.encoding == uf::renderer::AttributeDescriptor::Encoding::OCTAHEDRAL ? 3 : std::min<size_t>( comps, 4 );
			res.assign( values, values + n );
			return res;
		}

		for ( size_t i = 0; i < comps; ++i ) {
			switch ( type ) {
				case uf::renderer::enums::Type::BYTE: res.emplace_back( (float)( reinterpret_cast<const int8_t*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::UBYTE: res.emplace_back( (float)( reinterpret_cast<const uint8_t*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::SHORT: res.emplace_back( (float)( reinterpret_cast<const int16_t*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::USHORT: res.emplace_back( (float)( reinterpret_cast<const uint16_t*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::INT: res.emplace_back( (float)( reinterpret_cast<const int32_t*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::UINT: res.emplace_back( (float)( reinterpret_cast<const uint32_t*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::FLOAT: res.emplace_back( (float)( reinterpret_cast<const float*>(ptr)[i] ) ); break;
				case uf::renderer::enums::Type::DOUBLE: res.emplace_back( (float)( reinterpret_cast<const double*>(ptr)[i] ) ); break;
				default: res.emplace_back( 0.0 ); break;
			}
		}

		return res;
	}
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(uf::Mesh::View)
UF_LUA_REGISTER_COMPONENT(uf::Mesh)

// bound by the Lua C API (native.h), as Sol had them: no constructors but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeMesh( []{
		ext::lua::onInitialization( []{
			lua_State* L = ext::lua::state.lua_state();
			Class<uf::Mesh::View>( L, "View" )
				.field<&uf::Mesh::View::indirectIndex>( "indirectIndex" )
				.method<&make<uf::Mesh::View>>( "new" )
				.global( "View" )
				.done();
			Class<uf::Mesh>( L, "Mesh" )
				.method<&binds::updateDescriptor>( "updateDescriptor" )
				.method<&binds::fetchView>( "fetchView" )
				.method<&binds::fetchDrawCommand>( "fetchDrawCommand" )
				.method<&binds::fetchIndex>( "fetchIndex" )
				.method<&binds::unpackID>( "unpackID" )
				.method<&make<uf::Mesh>>( "new" )
				.global( "Mesh" )
				.done();
		} );
	} );
}
#endif
