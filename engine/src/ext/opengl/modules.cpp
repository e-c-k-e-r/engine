#if UF_USE_OPENGL

#include <uf/ext/opengl/opengl.h>
#include <uf/ext/opengl/shader.h>
#include <uf/ext/opengl/graphic.h>
#include <uf/utils/math/quant.h>

// what fixed function has no shader for, done by the CPU: modules bound to the shaders' files, run once a frame for each graphic (ext::opengl::tick)
#if UF_USE_OPENGL_FIXED_FUNCTION
namespace {
	const ext::opengl::Buffer* aliased( const ext::opengl::Shader& shader, const char* name ) {
		for ( const auto& alias : shader.metadata.aliases.buffers ) if ( alias.name == name ) return &alias.fallback;
		return NULL;
	}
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

	// graph/base/skinned.vert: an instance's positions, the sum of its weighted joints (vert.slangh), in its object's space (the draw's model matrix does the rest)
	void skinned( const ext::opengl::Shader& shader, ext::opengl::Graphic& graphic, void* ) {
		const auto* jointBuffer = aliased( shader, "joint" );
		const auto* instanceBuffer = aliased( shader, "instance" );
		if ( !graphic.device || !jointBuffer || !instanceBuffer || !jointBuffer->buffer || !instanceBuffer->buffer ) return;
		const auto* joints = (const pod::Matrix4f*) graphic.device->getBuffer( jointBuffer->buffer );
		const auto* instances = (const pod::Instance*) graphic.device->getBuffer( instanceBuffer->buffer );
		const size_t jointCount = jointBuffer->allocationInfo.size / sizeof( pod::Matrix4f ), instanceCount = instanceBuffer->allocationInfo.size / sizeof( pod::Instance );
		const auto& inputs = graphic.descriptor.inputs;
		if ( !joints || !instances || !inputs.indirect.count || inputs.indirect.attributes.empty() || !inputs.indirect.attributes.front().pointer ) return;
		const uf::Mesh::Attribute* position = NULL, * jointsOf = NULL, * weights = NULL;
		for ( const auto& attribute : inputs.vertex.attributes ) {
			if ( attribute.descriptor.name == "position" ) position = &attribute;
			else if ( attribute.descriptor.name == "joints" ) jointsOf = &attribute;
			else if ( attribute.descriptor.name == "weights" ) weights = &attribute;
		}
		if ( !position || !jointsOf || !weights || !position->pointer || !jointsOf->pointer || !weights->pointer ) return;

		const auto* commands = (const pod::DrawCommand*) inputs.indirect.attributes.front().pointer;
		// what is read, made once (again for another mesh): the attributes as they are stored (quantized, interleaved) read and turned once, not each frame
		auto& skin = graphic.skin;
		if ( skin.source != position->pointer || skin.count != inputs.vertex.count || skin.draws.size() != inputs.indirect.count ) {
			skin.source = position->pointer; skin.count = inputs.vertex.count;
			skin.positions.resize( inputs.vertex.count );
			for ( size_t v = 0; v < inputs.vertex.count; ++v ) { float p[3]; readAttribute<float, 3>( *position, v, p ); skin.positions[v] = { p[0], p[1], p[2] }; }
			skin.draws.assign( inputs.indirect.count, {} );
			for ( size_t d = 0; d < inputs.indirect.count; ++d ) {
				auto& draw = skin.draws[d];
				const size_t end = std::min<size_t>( (size_t) commands[d].vertexID + commands[d].vertices, inputs.vertex.count );
				uf::stl::vector<uf::stl::vector<std::pair<uint32_t, float>>> byJoint;
				for ( size_t v = commands[d].vertexID; v < end; ++v ) {
					float w[4]; uint32_t j[4];
					readAttribute<uint32_t, 4>( *jointsOf, v, j );
					readAttribute<float, 4>( *weights, v, w );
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
		}
		for ( size_t d = 0; d < inputs.indirect.count; ++d ) {
			const auto& command = commands[d];
			const auto& draw = skin.draws[d];
			for ( uint32_t o = 0; o < command.instances; ++o ) {
				const uint32_t instanceID = command.instanceID + o;
				if ( instanceID >= instanceCount || instances[instanceID].jointID < 0 ) continue;
				const size_t base = (size_t) instances[instanceID].jointID;
				auto& out = graphic.skinned[instanceID];
				// (made, or made bigger: its draws are recorded again, to point at it)
				if ( out.size() < inputs.vertex.count ) { out.resize( inputs.vertex.count ); ext::opengl::states::rebuild = true; }
				const size_t end = std::min<size_t>( (size_t) command.vertexID + command.vertices, out.size() );
				std::fill( out.begin() + std::min<size_t>( command.vertexID, end ), out.begin() + end, pod::Vector3f{} );
				// a joint at a time, over the vertices it moves (graph/base/skinned.vert: the sum of its weighted joints)
				for ( size_t k = 0; k < draw.joints.size(); ++k ) {
					if ( base + draw.joints[k] >= jointCount ) continue;
					uf::matrix::transformWeighted( joints[base + draw.joints[k]], skin.positions.data(), draw.vertices.data() + draw.offsets[k], draw.weights.data() + draw.offsets[k], draw.offsets[k + 1] - draw.offsets[k], out.data() );
				}
				for ( auto v : draw.unweighted ) out[v] = skin.positions[v];
			}
		}
	}
}

void ext::opengl::bindModules() {
	ext::opengl::Shader::bind( "graph/base/skinned.vert.spv", ::skinned );
	ext::opengl::Shader::bind( "graph/base/skinned.instanced.vert.spv", ::skinned );
}
#endif

#endif
