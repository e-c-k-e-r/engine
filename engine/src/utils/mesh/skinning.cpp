#include <uf/utils/mesh/skinning.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/quant.h>
#include <algorithm>

namespace {
	// a vertex's attribute: floats (float, half, or 16 bit quantized, as uf::mesh reads them) or integers (joints)
	template<typename T, size_t N> void readAttribute( const uf::Mesh::Attribute& attribute, size_t vertex, T* out ) {
		const uint8_t* at = attribute.pointer + attribute.stride * vertex;
		const size_t n = std::min( N, (size_t) attribute.descriptor.components );
		for ( size_t i = 0; i < N; ++i ) out[i] = T( 0 );
		switch ( attribute.descriptor.type ) {
			case uf::renderer::enums::Type::FLOAT: for ( size_t i = 0; i < n; ++i ) out[i] = (T) ( (const float*) at )[i]; break;
		#if UF_USE_FLOAT16
			case uf::renderer::enums::Type::HALF: for ( size_t i = 0; i < n; ++i ) out[i] = (T) (float) ( (const std::float16_t*) at )[i]; break;
		#endif
			case uf::renderer::enums::Type::USHORT:
			case uf::renderer::enums::Type::SHORT:
				if constexpr ( std::is_integral_v<T> ) for ( size_t i = 0; i < n; ++i ) out[i] = (T) ( (const uint16_t*) at )[i];
				else for ( size_t i = 0; i < n; ++i ) out[i] = (T) uf::quant::dequantize( ( (const uint16_t*) at )[i] );
				break;
			case uf::renderer::enums::Type::UBYTE:
				if constexpr ( std::is_integral_v<T> ) for ( size_t i = 0; i < n; ++i ) out[i] = (T) at[i];
				else for ( size_t i = 0; i < n; ++i ) out[i] = (T) ( at[i] / 255.0f );
				break;
			case uf::renderer::enums::Type::UINT: for ( size_t i = 0; i < n; ++i ) out[i] = (T) ( (const uint32_t*) at )[i]; break;
			default: break;
		}
	}
}

bool uf::mesh::Skin::prepare( const uf::Mesh::Attribute& position, const uf::Mesh::Attribute& jointsOf, const uf::Mesh::Attribute& weights, const pod::DrawCommand* commands, size_t drawCount, size_t vertexCount ) {
	// (the attributes as they are stored, quantized or interleaved, read and turned once, not each frame)
	if ( source == position.pointer && count == vertexCount && draws.size() == drawCount ) return false;
	source = position.pointer; count = vertexCount;
	positions.resize( vertexCount );
	for ( size_t v = 0; v < vertexCount; ++v ) { float p[3]; readAttribute<float, 3>( position, v, p ); positions[v] = { p[0], p[1], p[2] }; }
	draws.assign( drawCount, {} );
	for ( size_t d = 0; d < drawCount; ++d ) {
		auto& draw = draws[d];
		const size_t end = std::min<size_t>( (size_t) commands[d].vertexID + commands[d].vertices, vertexCount );
		uf::stl::vector<uf::stl::vector<std::pair<uint32_t, float>>> byJoint;
		for ( size_t v = commands[d].vertexID; v < end; ++v ) {
			float w[4]; uint32_t j[4];
			readAttribute<uint32_t, 4>( jointsOf, v, j );
			readAttribute<float, 4>( weights, v, w );
			bool moved = false;
			for ( int k = 0; k < 4; ++k ) {
				if ( w[k] == 0.0f ) continue;
				if ( byJoint.size() <= j[k] ) byJoint.resize( j[k] + 1 );
				byJoint[j[k]].emplace_back( (uint32_t) v, w[k] );
				moved = true;
			}
			if ( !moved ) draw.unweighted.emplace_back( (uint32_t) v );
		}
		for ( uint32_t joint = 0; joint < byJoint.size(); ++joint ) {
			if ( byJoint[joint].empty() ) continue;
			draw.joints.emplace_back( joint );
			draw.offsets.emplace_back( (uint32_t) draw.vertices.size() );
			for ( auto& [v, w] : byJoint[joint] ) { draw.vertices.emplace_back( v ); draw.weights.emplace_back( w ); }
		}
		draw.offsets.emplace_back( (uint32_t) draw.vertices.size() );
	}
	return true;
}

void uf::mesh::Skin::apply( size_t d, const pod::DrawCommand& command, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f* out, size_t outCount ) const {
	if ( d >= draws.size() || positions.size() > outCount ) return;
	const auto& draw = draws[d];
	const size_t end = std::min<size_t>( (size_t) command.vertexID + command.vertices, outCount );
	std::fill( out + std::min<size_t>( command.vertexID, end ), out + end, pod::Vector3f{} );
	// a joint at a time, over the vertices it moves
	for ( size_t k = 0; k < draw.joints.size(); ++k ) {
		if ( base + draw.joints[k] >= jointCount ) continue;
		uf::matrix::transformWeighted( joints[base + draw.joints[k]], positions.data(), draw.vertices.data() + draw.offsets[k], draw.weights.data() + draw.offsets[k], draw.offsets[k + 1] - draw.offsets[k], out );
	}
	for ( auto v : draw.unweighted ) out[v] = positions[v];
}
