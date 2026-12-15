#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include "backend.h"
#include <uf/ext/vulkan/graphic.h>
#include <uf/ext/vulkan/rendermodes/deferred.h>
#include <uf/utils/debug/profile.h>
#include <uf/engine/ext.h>
#include <uf/utils/string/ext.h>
#include <mutex>

// a graph's drawables: what draws a mesh the engine keeps (registerMesh, by reference) in a renderer scene, the graphic (its pipelines, bindings and sets) the backend's
namespace {
	constexpr size_t MIN_CULLED_DRAWS = 16; // (fewer draws than this cost more to cull than to draw)
	constexpr uint8_t BURIED_TICKS = 8; // (a graphic given up is destroyed when the frames that may use it are done)
	using A = uf::renderer::SceneArray;

	struct Mesh { uf::Mesh* mesh = NULL; bool live = false; };
	struct Held {
		uf::renderer::SceneId scene = 0;
		uf::renderer::MeshId mesh = 0;
		uf::renderer::DrawState state;
		uf::stl::vector<pod::Primitive>* draws = NULL; // (the engine's: each draw's device addresses are written into them)
		ext::vulkan::Graphic graphic;
		bool visible = true;
		uf::stl::vector<uint64_t> bound; // its scene's arrays as they were bound (one made again, bigger, is bound again)
	};
	std::mutex drawablesMutex;
	uf::stl::vector<Mesh> meshes( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::MeshId> unusedMeshes;
	uf::stl::vector<Held*> drawables( 1 ); // [0]: none (pointers: a render mode keeps its graphics' while it records)
	uf::stl::vector<uf::renderer::DrawableId> unusedDrawables;
	struct Buried { Held* drawable = NULL; uint8_t ticks = BURIED_TICKS; };
	uf::stl::vector<Buried> graveyard;

	// an id is its slot and the slot's generation (one more each time what was there is let go): an id of one let go is no other's (an entity collected a frame after its scene still names its drawable)
	constexpr uint32_t SLOT_BITS = 20, SLOT_MASK = ( 1u << SLOT_BITS ) - 1;
	uf::stl::vector<uint32_t> drawableGenerations( 1, 1 ), meshGenerations( 1, 1 );
	uint32_t nextGeneration( uint32_t g ) { const uint32_t n = ( g + 1 ) & ( ~0u >> SLOT_BITS ); return n ? n : 1; }
	Held* drawableOf( uf::renderer::DrawableId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::drawables.size() && ::drawableGenerations[slot] == ( id >> SLOT_BITS ) ? ::drawables[slot] : NULL;
	}
	Mesh* meshOf( uf::renderer::MeshId id ) {
		const uint32_t slot = id & SLOT_MASK;
		return slot && slot < ::meshes.size() && ::meshes[slot].live && ::meshGenerations[slot] == ( id >> SLOT_BITS ) ? &::meshes[slot] : NULL;
	}
	ext::vulkan::Buffer& arrayOf( const Held& d, A array ) { return ext::vulkan::sceneArray( d.scene, array ); }
	void resetBuffers( ext::vulkan::Shader& shader ) { shader.metadata.aliases.buffers.clear(); }
	size_t maxTextures( const char* kind, size_t fallback ) { return uf::config["engine"]["scenes"]["textures"]["max"][kind].as<size_t>( fallback ); }

	// the skinning pass's bindings in its shader's order: the joints can be made again bigger, and what it skins with them follows
	void bindSkinning( Held& d, const uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		if ( !graphic.material.hasShader("compute", "skinning") || graphic.metadata.buffers.count("vertexSkinned") == 0 ) return;
		auto& shader = graphic.material.getShader("compute", "skinning");
		struct PushConstant { uint32_t instanceID; uint32_t vertexCount; };
		auto& pushConstant = shader.pushConstants.front().get<PushConstant>();
		pushConstant = {
			.instanceID = mesh.indirect.count && !mesh.indirect.attributes.empty() ? ( (const pod::DrawCommand*) mesh.indirect.attributes.front().pointer )[0].instanceID : 0u,
			.vertexCount = (uint32_t) mesh.vertex.count,
		};
		::resetBuffers( shader );
		shader.aliasBuffer( "joint", ::arrayOf( d, A::JOINTS ) );
		shader.aliasBuffer( "vertexPositionBuffer", graphic.buffers.at( graphic.metadata.buffers.at("vertex[position]") ) );
		shader.aliasBuffer( "vertexJointsBuffer", graphic.buffers.at( graphic.metadata.buffers.at("vertex[joints]") ) );
		shader.aliasBuffer( "vertexWeightsBuffer", graphic.buffers.at( graphic.metadata.buffers.at("vertex[weights]") ) );
		shader.aliasBuffer( "vertexOutPosition", graphic.buffers.at( graphic.metadata.buffers.at("vertexSkinned") ) );
		shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
	}

	// its shaders: the engine's (resolved), the ones the backend has of its own (its shadow maps', culling, baking, ray tracing's skinning)
	void attachShaders( Held& d, uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		const auto& state = d.state;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( state.vertex, ext::vulkan::enums::Shader::VERTEX );
		graphic.material.attachShader( state.fragment, ext::vulkan::enums::Shader::FRAGMENT );
		if ( !state.geometry.empty() && ext::vulkan::device.enabledFeatures.geometryShader ) graphic.material.attachShader( state.geometry, ext::vulkan::enums::Shader::GEOMETRY );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		graphic.material.getShader("vertex").setSpecializationConstants({ { "PASSES", uint32_t( 6 ) } });
		graphic.material.getShader("fragment").setSpecializationConstants({ { "TEXTURES", ::maxTextures( "2D", 4096 ) }, { "CUBEMAPS", ::maxTextures( "cube", 256 ) } });

		// depth only (shadow maps)
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( state.depth, ext::vulkan::enums::Shader::FRAGMENT, "depth" );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		graphic.material.getShader("fragment", "depth").setSpecializationConstants({ { "TEXTURES", (uint32_t) ::maxTextures( "2D", 4096 ) } });

		if ( ext::vulkan::settings::pipelines::culling && graphic.descriptor.inputs.indirect.count >= ::MIN_CULLED_DRAWS ) {
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			const uf::stl::string culling = !state.culling.empty() ? state.culling : uf::io::resolveURI( ext::vulkan::settings::pipelines::occlusion ? "/graph/cull/occlusion.comp.spv" : "/graph/cull/comp.spv" ); // (the graph's, else the pass's)
			graphic.material.attachShader( culling, ext::vulkan::enums::Shader::COMPUTE, ext::vulkan::settings::pipelines::names::culling );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
		}
		if ( state.baking ) {
			uf::stl::string vertexShaderFilename = uf::io::resolveURI("/graph/baking/vert.spv");
			uf::stl::string fragmentShaderFilename = uf::io::resolveURI("/graph/baking/frag.spv");
			if ( ext::vulkan::settings::pipelines::rt ) fragmentShaderFilename = uf::string::replace( fragmentShaderFilename, "frag", "rt.frag" );
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( vertexShaderFilename, ext::vulkan::enums::Shader::VERTEX, "baking" );
			graphic.material.attachShader( fragmentShaderFilename, ext::vulkan::enums::Shader::FRAGMENT, "baking" );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			graphic.material.getShader("vertex", "baking").setSpecializationConstants({ { "PASSES", uint32_t( 6 ) } });
			graphic.material.getShader("fragment", "baking").setSpecializationConstants({ { "TEXTURES", ::maxTextures( "2D", 4096 ) }, { "CUBEMAPS", ::maxTextures( "cube", 256 ) } });
		}
		// ray tracing: a skinned mesh is skinned into a buffer of its own, which its bottom structure is made of
		if ( ext::vulkan::settings::pipelines::rt && mesh.vertex.count ) {
			if ( state.skinned ) {
				graphic.material.attachShader( state.skinning, ext::vulkan::enums::Shader::COMPUTE, "skinning" );
				graphic.descriptor.bind.width = mesh.vertex.count;
				graphic.descriptor.bind.height = 1;
				graphic.descriptor.bind.depth = 1;
				uf::Mesh::Attribute vertexPos;
				for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) if ( attribute.buffer >= 0 && attribute.descriptor.name == "position" ) vertexPos = attribute;
				auto& source = mesh.buffers[vertexPos.buffer];
				const size_t skinned = graphic.initializeBuffer( (const void*) source.data(), source.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR );
				graphic.metadata.buffers["vertexSkinned"] = skinned;
				::bindSkinning( d, mesh );
			}
			graphic.generateBottomAccelerationStructures();
		}
	}

	// what its shaders read: its scene's arrays (and, until 3.7, the depth pyramid the culling reads: the scene's storage's)
	void bindBuffers( Held& d, uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		ext::vulkan::Buffer* indirect = NULL;
		for ( auto& buffer : graphic.buffers ) if ( !indirect && buffer.usage & ext::vulkan::enums::Buffer::INDIRECT ) indirect = &buffer;
		{
			auto& shader = graphic.material.getShader("vertex");
			::resetBuffers( shader );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			if ( indirect ) shader.aliasBuffer( "indirect", *indirect );
			shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "object", ::arrayOf( d, A::OBJECTS ) );
			shader.aliasBuffer( "joint", ::arrayOf( d, A::JOINTS ) );
		}
		{
			auto& shader = graphic.material.getShader("fragment");
			::resetBuffers( shader );
			shader.aliasBuffer( "drawCommands", ::arrayOf( d, A::DRAW_COMMANDS ) );
			shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "addresses", ::arrayOf( d, A::ADDRESSES ) );
			shader.aliasBuffer( "material", ::arrayOf( d, A::MATERIALS ) );
			shader.aliasBuffer( "texture", ::arrayOf( d, A::TEXTURES ) );
			shader.aliasBuffer( "light", ::arrayOf( d, A::LIGHTS ) );
			shader.aliasBuffer( "object", ::arrayOf( d, A::OBJECTS ) );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			if ( shader.hasUniform( "SceneTime" ) ) shader.aliasBuffer( "sceneTime", ::arrayOf( d, A::TIME ) );
		}
		{
			auto& shader = graphic.material.getShader("fragment", "depth");
			::resetBuffers( shader );
			shader.aliasBuffer( "drawCommands", ::arrayOf( d, A::DRAW_COMMANDS ) );
			shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "addresses", ::arrayOf( d, A::ADDRESSES ) );
			shader.aliasBuffer( "material", ::arrayOf( d, A::MATERIALS ) );
			shader.aliasBuffer( "texture", ::arrayOf( d, A::TEXTURES ) );
			shader.aliasBuffer( "light", ::arrayOf( d, A::LIGHTS ) );
		}
		if ( ext::vulkan::settings::pipelines::culling && indirect && graphic.descriptor.inputs.indirect.count >= ::MIN_CULLED_DRAWS ) {
			auto& shader = graphic.material.getShader("compute", ext::vulkan::settings::pipelines::names::culling);
			::resetBuffers( shader );
			shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
			shader.aliasBuffer( "indirect", *indirect );
			shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
			shader.aliasBuffer( "object", ::arrayOf( d, A::OBJECTS ) );
			shader.textures.clear();
			// (the depth of the frame before, the view's: the one there is, until a drawable is drawn by more than one)
			if ( ext::vulkan::settings::pipelines::occlusion && ext::vulkan::hasRenderMode( "", true ) ) shader.textures.emplace_back().aliasTexture( ( (ext::vulkan::DeferredRenderMode&) ext::vulkan::getRenderMode( "", true ) ).depthPyramid );
		}
		if ( graphic.material.hasShader("vertex", "baking") ) {
			{
				auto& shader = graphic.material.getShader("vertex", "baking");
				::resetBuffers( shader );
				shader.aliasBuffer( "camera", ::arrayOf( d, A::CAMERA ) );
				if ( indirect ) shader.aliasBuffer( "indirect", *indirect );
				shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
				shader.aliasBuffer( "object", ::arrayOf( d, A::OBJECTS ) );
				shader.aliasBuffer( "joint", ::arrayOf( d, A::JOINTS ) );
			}
			{
				// (a bake of its scene's: its uniforms first, its image the one the shader writes; the scene's images and shadow maps are the texture table's)
				auto& shader = graphic.material.getShader("fragment", "baking");
				::resetBuffers( shader );
				shader.textures.clear();
				const ext::vulkan::Buffer* uniforms = NULL;
				const ext::vulkan::Texture3D* image = NULL;
				if ( ext::vulkan::bakeBindings( d.scene, uniforms, image ) ) {
					shader.aliasBuffer( *uniforms );
					shader.textures.emplace_back().aliasTexture( *image );
				}
				shader.aliasBuffer( "drawCommands", ::arrayOf( d, A::DRAW_COMMANDS ) );
				shader.aliasBuffer( "instance", ::arrayOf( d, A::INSTANCES ) );
				shader.aliasBuffer( "addresses", ::arrayOf( d, A::ADDRESSES ) );
				shader.aliasBuffer( "material", ::arrayOf( d, A::MATERIALS ) );
				shader.aliasBuffer( "texture", ::arrayOf( d, A::TEXTURES ) );
				shader.aliasBuffer( "light", ::arrayOf( d, A::LIGHTS ) );
			}
		}
		::bindSkinning( d, mesh );
		d.bound.clear();
		for ( size_t i = 0; i < (size_t) A::COUNT; ++i ) d.bound.emplace_back( (uint64_t) ::arrayOf( d, (A) i ).buffer );
	}

	// each draw's device addresses (what the deferred pass reads its vertices by), into the engine's draws: the scene's ADDRESSES rows are made of them
	void bindAddresses( Held& d, uf::Mesh& mesh ) {
		auto& graphic = d.graphic;
		if ( !d.draws || !ext::vulkan::settings::invariant::deviceAddressing || !mesh.indirect.count ) return;
		pod::Instance::Addresses addresses;
		if ( mesh.vertex.count ) for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) {
			if ( attribute.buffer < 0 || !graphic.buffers.at( attribute.buffer ).buffer ) continue; // (none made: nothing in it)
			const auto address = graphic.buffers.at( attribute.buffer ).getAddress();
			if ( attribute.descriptor.name == "position" ) addresses.position = address;
			else if ( attribute.descriptor.name == "uv" ) addresses.uv = address;
			else if ( attribute.descriptor.name == "color" ) addresses.color = address;
			else if ( attribute.descriptor.name == "st" ) addresses.st = address;
			else if ( attribute.descriptor.name == "normal" ) addresses.normal = address;
			else if ( attribute.descriptor.name == "tangent" ) addresses.tangent = address;
			else if ( attribute.descriptor.name == "joints" ) addresses.joints = address;
			else if ( attribute.descriptor.name == "weights" ) addresses.weights = address;
		}
		if ( mesh.index.count && graphic.buffers.at( graphic.descriptor.inputs.index.attributes.front().buffer ).buffer ) addresses.index = graphic.buffers.at( graphic.descriptor.inputs.index.attributes.front().buffer ).getAddress();
		addresses.indirect = graphic.buffers.at( graphic.descriptor.inputs.indirect.attributes.front().buffer ).getAddress();
		auto& draws = *d.draws;
		for ( size_t drawID = 0; drawID < mesh.indirect.count && drawID < draws.size(); ++drawID ) {
			draws[drawID].addresses = addresses;
			draws[drawID].addresses.drawID = drawID; // (the deferred pass stores instance + primitive to fetch the draw, then the triangle)
		}
	}

	ext::vulkan::enums::CullMode::type_t cullOf( uf::renderer::Cull cull ) {
		switch ( cull ) {
			case uf::renderer::Cull::NONE: return ext::vulkan::enums::CullMode::NONE;
			case uf::renderer::Cull::FRONT: return ext::vulkan::enums::CullMode::FRONT;
			case uf::renderer::Cull::BOTH: return ext::vulkan::enums::CullMode::BOTH;
			default: return ext::vulkan::enums::CullMode::BACK;
		}
	}
}

uf::renderer::MeshId ext::vulkan::registerMesh( const uf::Mesh& mesh ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	uint32_t slot;
	if ( !::unusedMeshes.empty() ) { slot = ::unusedMeshes.back(); ::unusedMeshes.pop_back(); }
	else { slot = (uint32_t) ::meshes.size(); ::meshes.emplace_back(); ::meshGenerations.emplace_back( 1 ); }
	::meshes[slot] = { const_cast<uf::Mesh*>( &mesh ), true };
	return ( ::meshGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::vulkan::destroyMesh( uf::renderer::MeshId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	if ( !::meshOf( id ) ) return;
	const uint32_t slot = id & SLOT_MASK;
	::meshes[slot] = {};
	::meshGenerations[slot] = ::nextGeneration( ::meshGenerations[slot] );
	::unusedMeshes.emplace_back( slot );
}
uf::renderer::DrawableId ext::vulkan::addDrawable( uf::renderer::SceneId scene, uf::renderer::MeshId meshId, const uf::renderer::DrawState& state, uf::stl::vector<pod::Primitive>* draws ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return 0;
	auto& mesh = *held->mesh;
	auto* d = new Held;
	d->scene = scene; d->mesh = meshId; d->state = state; d->draws = draws;
	auto& graphic = d->graphic;
	graphic.initialize();
	graphic.initializeMesh( mesh );
	graphic.device = &ext::vulkan::device;
	graphic.material.device = &ext::vulkan::device;
	graphic.descriptor.frontFace = state.clockwise ? ext::vulkan::enums::Face::CW : ext::vulkan::enums::Face::CCW;
	graphic.descriptor.cullMode = ::cullOf( state.cull );
	if ( state.sky ) graphic.descriptor.aux = 1;
	if ( state.forward ) graphic.descriptor.renderTarget = 1;
	if ( state.giStatic ) graphic.material.metadata.json["gi"]["static"] = true;
	::attachShaders( *d, mesh );
	::bindBuffers( *d, mesh );
	::bindAddresses( *d, mesh );
	graphic.process = true;

	uint32_t slot;
	if ( !::unusedDrawables.empty() ) { slot = ::unusedDrawables.back(); ::unusedDrawables.pop_back(); }
	else { slot = (uint32_t) ::drawables.size(); ::drawables.emplace_back(); ::drawableGenerations.emplace_back( 1 ); }
	::drawables[slot] = d;
	return ( ::drawableGenerations[slot] << SLOT_BITS ) | slot;
}
void ext::vulkan::removeDrawable( uf::renderer::DrawableId id ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d ) return;
	const uint32_t slot = id & SLOT_MASK;
	::drawables[slot] = NULL;
	::drawableGenerations[slot] = ::nextGeneration( ::drawableGenerations[slot] );
	::unusedDrawables.emplace_back( slot );
	::graveyard.emplace_back( Buried{ d } ); // (no new command buffer has it: drawn by the ones in flight until they are done)
	ext::vulkan::states::rebuild = true;
}
void ext::vulkan::setVisible( uf::renderer::DrawableId id, bool visible ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* d = ::drawableOf( id );
	if ( !d || d->visible == visible ) return;
	d->visible = visible;
	ext::vulkan::states::rebuild = true;
}
// its buffers again (a mesh that streamed in, or changed): each drawable of it that was made again is bound again
bool ext::vulkan::updateMesh( uf::renderer::MeshId meshId, const uf::Mesh& given ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	auto* held = ::meshOf( meshId );
	if ( !held ) return false;
	held->mesh = const_cast<uf::Mesh*>( &given );
	auto& mesh = *held->mesh;
	bool rebuilt = false;
	for ( auto* d : ::drawables ) {
		if ( !d || d->mesh != meshId ) continue;
		if ( !d->graphic.updateMesh( mesh ) ) continue;
		::bindBuffers( *d, mesh );
		::bindAddresses( *d, mesh );
		d->graphic.updateAllDescriptorSets();
		rebuilt = true;
	}
	if ( rebuilt ) ext::vulkan::states::rebuild = true;
	return rebuilt;
}
// its draw commands only: the instances each draws (the scene's layout moved them)
void ext::vulkan::updateDraws( uf::renderer::MeshId meshId, const uf::Mesh& mesh ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	if ( mesh.indirect.count == 0 || mesh.indirect.attributes.empty() ) return;
	const auto& attribute = mesh.indirect.attributes.front();
	for ( auto* d : ::drawables ) {
		if ( !d || d->mesh != meshId ) continue;
		d->graphic.updateBuffer( (const void*) attribute.pointer, attribute.length, d->graphic.metadata.buffers["indirect[" + attribute.descriptor.name + "]"] );
	}
}
// the render modes' graphics: the drawables shown (ready: initialized, or not yet, for the tick to make their pipelines)
void ext::vulkan::drawableGraphics( uf::stl::vector<ext::vulkan::Graphic*>& out, bool initialized, uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || !d->visible || !d->graphic.process || d->graphic.initialized != initialized || ( scene && d->scene != scene ) || !ext::vulkan::sceneLive( d->scene ) || !::meshOf( d->mesh ) ) continue; // (a scene or a mesh let go of: its drawables go with its entities, a frame on)
		out.emplace_back( &d->graphic );
	}
}
// a scene's drawables bound again (what they bake into changed): the ones not made yet too, which are made with what they are bound to now
void ext::vulkan::rebindDrawables( uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) {
		if ( !d || d->scene != scene || !::meshOf( d->mesh ) ) continue;
		::bindBuffers( *d, *::meshOf( d->mesh )->mesh );
		if ( d->graphic.initialized ) d->graphic.updateAllDescriptorSets();
	}
}
// a render mode that is gone (a bake's): every drawable's pipelines and sets for it dropped
void ext::vulkan::releaseRenderModeDrawables( const uf::stl::string& name ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	for ( auto* d : ::drawables ) if ( d ) d->graphic.releaseRenderMode( name );
}
// each tick: a drawable whose scene's arrays were made again (bigger) is bound to them again; the ones given up long enough ago are destroyed; at the end, every one
void ext::vulkan::tickDrawables( bool all ) {
	std::lock_guard<std::mutex> lock( ::drawablesMutex );
	size_t rebound = 0, written = 0;
	if ( !all ) for ( auto* d : ::drawables ) {
		if ( !d || !d->graphic.initialized || !ext::vulkan::sceneLive( d->scene ) || !::meshOf( d->mesh ) ) continue;
		bool same = d->bound.size() == (size_t) A::COUNT;
		for ( size_t i = 0; same && i < (size_t) A::COUNT; ++i ) same = d->bound[i] == (uint64_t) ::arrayOf( *d, (A) i ).buffer;
		if ( same ) continue;
		::bindBuffers( *d, *::meshOf( d->mesh )->mesh );
		written += d->graphic.updateAllDescriptorSets();
		++rebound;
	}
	if ( rebound ) uf::profile::count( "graph graphics bound to buffers made again", int64_t( rebound ) );
	if ( written ) uf::profile::count( "graph descriptor sets written", int64_t( written ) );
	for ( size_t i = 0; i < ::graveyard.size(); ) {
		auto& b = ::graveyard[i];
		if ( !all && b.ticks-- > 0 ) { ++i; continue; }
		b.drawable->graphic.destroy();
		delete b.drawable;
		b = ::graveyard.back(); ::graveyard.pop_back();
	}
	if ( !all ) return;
	for ( auto*& d : ::drawables ) if ( d ) { d->graphic.destroy(); delete d; d = NULL; }
	::drawables.clear(); ::drawables.resize( 1 ); ::unusedDrawables.clear(); ::drawableGenerations.assign( 1, 1 );
	::meshes.clear(); ::meshes.resize( 1 ); ::unusedMeshes.clear(); ::meshGenerations.assign( 1, 1 );
}
#endif
