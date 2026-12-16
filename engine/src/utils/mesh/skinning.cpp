#include <uf/utils/mesh/skinning.h>
#include <uf/utils/math/matrix.h>
#include <algorithm>

namespace {
	// a vertex's attribute as what it stands for (uf::mesh::read): floats, or integers (joints)
	template<typename T, size_t N> void readAttribute( const uf::Mesh::Attribute& attribute, size_t vertex, T* out ) {
		if constexpr ( std::is_integral_v<T> ) {
			uint32_t values[N] = {};
			uf::mesh::readIntegers( attribute, vertex, values, N );
			for ( size_t i = 0; i < N; ++i ) out[i] = (T) values[i];
		} else {
			float values[N] = {};
			uf::mesh::read( attribute, vertex, values, N );
			for ( size_t i = 0; i < N; ++i ) out[i] = (T) values[i];
		}
	}
}

bool uf::mesh::Skin::prepare( const uf::Mesh::Attribute& position, const uf::Mesh::Attribute& jointsOf, const uf::Mesh::Attribute& weights, const pod::DrawCommand* commands, size_t drawCount, size_t vertexCount, const uf::Mesh::Attribute* normal ) {
	// (the attributes as they are stored, quantized or interleaved, read and turned once, not each frame)
	const bool wantsNormals = normal && normal->pointer;
	if ( source == position.pointer && count == vertexCount && draws.size() == drawCount && ( !wantsNormals || normals.size() == vertexCount ) ) return false;
	source = position.pointer; count = vertexCount;
	positions.resize( vertexCount );
	for ( size_t v = 0; v < vertexCount; ++v ) { float p[3]; readAttribute<float, 3>( position, v, p ); positions[v] = { p[0], p[1], p[2] }; }
	normals.clear();
	if ( wantsNormals ) {
		normals.resize( vertexCount );
		for ( size_t v = 0; v < vertexCount; ++v ) { float n[3]; readAttribute<float, 3>( *normal, v, n ); normals[v] = { n[0], n[1], n[2] }; }
	}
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

void uf::mesh::Skin::apply( size_t d, const pod::DrawCommand& command, const pod::Matrix4f* joints, size_t jointCount, size_t base, pod::Vector3f* out, size_t outCount, pod::Vector3f* normalsOut ) const {
	if ( d >= draws.size() || positions.size() > outCount ) return;
	const auto& draw = draws[d];
	const size_t end = std::min<size_t>( (size_t) command.vertexID + command.vertices, outCount );
	const bool turning = normalsOut && normals.size() == positions.size();
	std::fill( out + std::min<size_t>( command.vertexID, end ), out + end, pod::Vector3f{} );
	if ( turning ) std::fill( normalsOut + std::min<size_t>( command.vertexID, end ), normalsOut + end, pod::Vector3f{} );
	// a joint at a time, over the vertices it moves (and their normals by its turn)
	for ( size_t k = 0; k < draw.joints.size(); ++k ) {
		if ( base + draw.joints[k] >= jointCount ) continue;
		const auto& joint = joints[base + draw.joints[k]];
		const uint32_t* vertices = draw.vertices.data() + draw.offsets[k];
		const float* weights = draw.weights.data() + draw.offsets[k];
		const size_t n = draw.offsets[k + 1] - draw.offsets[k];
		uf::matrix::transformWeighted( joint, positions.data(), vertices, weights, n, out );
		if ( turning ) uf::matrix::transformWeighted( joint, normals.data(), vertices, weights, n, normalsOut, 0.0f );
	}
	for ( auto v : draw.unweighted ) out[v] = positions[v];
	if ( turning ) for ( auto v : draw.unweighted ) normalsOut[v] = normals[v];
}
