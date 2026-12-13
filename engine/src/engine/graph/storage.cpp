
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/buffers.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/mesh/grid.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/ffx/fsr.h>

#include <uf/engine/ext.h>

#include "graph_internal.h"

using namespace graphdetail;

// a graph's storage is the current scene's (or the graph's own: `storage.own`, an icon's): the object/graph/global storage modes are retired (.agents/RENDERER.md 3.6)
pod::Graph::Storage& uf::graph::getStorage( pod::Graph& graph ) {
	if ( graph.storage ) return *graph.storage; // just fetch it if it already exists
	return uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
}

pod::Graph::Storage& uf::graph::getStorage( uf::Object& object ) {
	return uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
}

// yucky
const pod::Graph::Storage& uf::graph::getStorage( const uf::Object& object ) {
	auto& o = const_cast<uf::Object&>( object );
	return uf::graph::getStorage( o );
}
const pod::Graph::Storage& uf::graph::getStorage( const pod::Graph& graph ) {
	auto& g = const_cast<pod::Graph&>( graph );
	return uf::graph::getStorage( g );
}

void uf::graph::destroy( pod::Graph& graph ) {
}

void uf::graph::initialize() {
	uf::graph::initialize( uf::scene::getCurrentScene() );
}
void uf::graph::initialize( uf::Object& object, size_t initialElements ) {
	auto& storage = uf::graph::getStorage( object );
	return uf::graph::initialize( storage, initialElements );
}

namespace {
	using B = pod::Graph::Storage::Buffer;
	using Member = uf::renderer::Buffer B::*;
	enum Kind {
		UNIFORM, // `bytes` of a uniform buffer
		SIZED,
		NOTHING,
		READABLE,
	};
	struct Entry {
		Member buffer;
		Kind kind;
		size_t bytes;
		bool vulkan; // made by the renderer that has it only
	};
	// Every buffer of a storage, once: made by initialize and lost by destroy
	const Entry entries[] = {
		// (its arrays, the camera, the draws, instances, materials, lights, ..., are its renderer scene's: uf::renderer::uploadArray)
		{ &B::giPages, NOTHING, 0, true },
		{ &B::giVoxels, NOTHING, 0, true },
		{ &B::giRadiance, NOTHING, 0, true },
		{ &B::giLattice, NOTHING, 0, true },
		{ &B::giSurface, NOTHING, 0, true },
		{ &B::giCascades, NOTHING, 0, true },
		{ &B::giDynDraws, NOTHING, 0, true },
		{ &B::giDynamic, NOTHING, 0, true },
		{ &B::giDynRadiance, NOTHING, 0, true },
		{ &B::giLightMask, READABLE, 0, true },
		{ &B::giScreen, NOTHING, 0, true },
		{ &B::ptHistory, NOTHING, 0, true },
		{ &B::ptEmitters, NOTHING, 0, true },
		{ &B::ptTemporal, NOTHING, 0, true },
		{ &B::ptFilter, NOTHING, 0, true },
		{ &B::ptAux, NOTHING, 0, true },
		{ &B::ptSparse, NOTHING, 0, true },
		{ &B::ptSpecular, NOTHING, 0, true },
	};
}

void uf::graph::initialize( pod::Graph::Storage& storage, size_t initialElements ) {
	static const uint32_t nothing[32] = {};
	if ( !storage.scene ) storage.scene = uf::renderer::createScene();
	for ( const auto& entry : ::entries ) {
	#if !UF_USE_VULKAN
		if ( entry.vulkan ) continue;
	#endif
		auto& buffer = storage.buffers.*entry.buffer;
		if ( buffer.buffer ) continue;
		switch ( entry.kind ) {
			case UNIFORM: buffer.initialize( (const void*) nullptr, entry.bytes, uf::renderer::enums::Buffer::UNIFORM ); break;
			case SIZED: buffer.initialize( (const void*) nullptr, entry.bytes * initialElements, uf::renderer::enums::Buffer::STORAGE ); break;
			case NOTHING: buffer.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE ); break;
			case READABLE: buffer.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE | uf::renderer::enums::Buffer::TRANSFER_SRC ); break;
		}
	}
}

#if UF_USE_VULKAN
void uf::graph::aliasBuffers( uf::renderer::Shader& shader, pod::Graph::Storage& storage, bool camera ) {
	using A = uf::renderer::SceneArray;
	struct Plain { A array; const char* name; };
	struct Array { A array; const char* name; const char* variable; };
	struct Bound { Member buffer; const char* name; const char* variable; };
	static const Plain plain[] = {
		{ A::DRAW_COMMANDS, "drawCommands" }, { A::INSTANCES, "instance" }, { A::ADDRESSES, "addresses" }, { A::OBJECTS, "object" },
		{ A::MATERIALS, "material" }, { A::TEXTURES, "texture" }, { A::LIGHTS, "light" },
	};
	static const Array arrays[] = { { A::JOINTS, "joint", "joints" }, { A::JOINTS_PREVIOUS, "jointPrevious", "jointsPrevious" } };
	static const Bound bound[] = {
		{ &B::giPages, "giPages", "giPages" }, { &B::giVoxels, "giVoxels", "giVoxels" }, { &B::giRadiance, "giRadiance", "giRadiance" }, { &B::giLattice, "giLattice", "giLattice" }, { &B::giSurface, "giSurface", "giSurface" },
		{ &B::giCascades, "giCascades", "giCascades" }, { &B::giDynDraws, "giDynDraws", "giDynDraws" }, { &B::giDynamic, "giDynamic", "giDynamic" }, { &B::giDynRadiance, "giDynRadiance", "giDynRadiance" }, { &B::giScreen, "giScreen", "giScreen" },
		{ &B::giLightMask, "giLightMask", "giLightMask" },
		{ &B::ptHistory, "ptHistory", "ptHistory" }, { &B::ptTemporal, "ptTemporal", "ptTemporal" }, { &B::ptAux, "ptAux", "ptAux" }, { &B::ptEmitters, "ptEmitters", "ptEmitters" }, { &B::ptSparse, "ptSparse", "ptSparse" }, { &B::ptSpecular, "ptSpecular", "ptSpecular" },
	};
	shader.metadata.aliases.buffers.clear();
	if ( camera ) shader.aliasBuffer( "camera", uf::renderer::sceneArray( storage.scene, A::CAMERA ) );
	for ( const auto& a : plain ) shader.aliasBuffer( a.name, uf::renderer::sceneArray( storage.scene, a.array ) );
	for ( const auto& a : arrays ) if ( shader.hasStorage( a.variable ) ) shader.aliasBuffer( a.name, uf::renderer::sceneArray( storage.scene, a.array ) );
	for ( const auto& a : bound ) if ( shader.hasStorage( a.variable ) ) shader.aliasBuffer( a.name, storage.buffers.*a.buffer );
}
#endif

void uf::graph::destroy( bool soft ) {
	return uf::graph::destroy( uf::scene::getCurrentScene(), soft );
}
void uf::graph::destroy( uf::Object& object, bool soft ) {
	auto& storage = uf::graph::getStorage( object );
	return uf::graph::destroy( storage, soft );
}
void uf::graph::destroy( pod::Graph::Storage& storage, bool soft ) {
	forgetPending( storage );
	storage.drawLayout.layout.reset();
	// cleanup graphic handles
	for ( auto& pair : storage.images.map ) {
		pair.second.data.clear();
		uf::renderer::destroyTexture( pair.second.texture );
		pair.second.texture = 0;
	}
	for ( auto& t : storage.shadow2Ds ) t.destroy();
	for ( auto& t : storage.shadowCubes ) t.destroy();

	for ( auto& pair : storage.atlases.map ) pair.second.clear();
	for ( auto& pair : storage.meshes.map ) pair.second.destroy();

	// cleanup storage cache
	storage.primitives.clear();
	storage.meshes.clear();
	storage.images.clear();
	storage.materials.clear();
	storage.textures.clear();
	storage.samplers.clear();
	storage.skins.clear();
	storage.animations.clear();
	storage.atlases.clear();
	storage.joints.clear();
	storage.entities.clear();
	storage.shadow2Ds.clear();
	storage.shadowCubes.clear();

	// cleanup storage buffers (its renderer scene's are freed by the renderer when the frames in flight are done with them)
	uf::renderer::destroyScene( storage.scene );
	storage.scene = 0;
	for ( const auto& entry : ::entries ) (storage.buffers.*entry.buffer).destroy(true);
	storage.buffers.depthPyramid.destroy(true);
	storage.tickCache.uploadedValid = false;

	uf::renderer::states::rebuild = true;
}

const pod::Graph::Flags& uf::graph::flags( pod::Graph& graph ) {
	if ( graph.flags.revision != graph.metadataRevision ) {
		graph.flags.skinned = graph.metadata["renderer"]["skinned"].as<bool>();
		graph.flags.drawArmature = graph.metadata["debug"]["draw"]["armature"].as<bool>(false);
		graph.flags.revision = graph.metadataRevision;
	}
	return graph.flags;
}

uf::stl::string uf::graph::getMaterialName( pod::Graph& graph, size_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	if ( !(0 <= materialID && materialID < storage.materials.keys.size() ) ) return "";
	return storage.materials.keys[materialID];
}
pod::Material uf::graph::getMaterial( pod::Graph& graph, size_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	auto key = uf::graph::getMaterialName( graph, materialID );
	// looked for, not made: `map[key]` of a missing id inserts an entry with no key
	auto found = storage.materials.map.find( key );
	return found == storage.materials.map.end() ? pod::Material{} : found->second;
}

pod::Primitive uf::graph::getPrimitive( pod::Graph& graph, size_t primitiveID ) {
	auto& storage = uf::graph::getStorage( graph );
	if ( !(0 <= primitiveID && primitiveID < storage.flattenedPrimitives.size() ) ) return {};
	return storage.flattenedPrimitives[primitiveID];
}
pod::Instance uf::graph::getInstance( pod::Graph& graph, size_t instanceID ) {
	auto primitive = uf::graph::getPrimitive( graph, instanceID );
	return primitive.instance;
}
