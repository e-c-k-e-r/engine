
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

pod::Graph::Storage& uf::graph::getStorage( pod::Graph& graph ) {
	if ( graph.storage ) return *graph.storage; // just fetch it if it already exists

	switch ( uf::graph::storageMode ) {
		case pod::Graph::Storage::OBJECT: {
			if ( !graph.root.entity ) {
				UF_EXCEPTION("Graph root entity is null in OBJECT storage mode.");
			}

			uf::Object* entity = graph.root.entity;
			while ( entity ) {
				if ( entity->hasComponent<pod::Graph::Storage>() ) {
					return entity->getComponent<pod::Graph::Storage>();
				}
				entity = entity->hasParent() ? &entity->getParent() : nullptr;
			}
			UF_EXCEPTION("Failed to find pod::Graph::Storage in entity hierarchy.");
		}
		case pod::Graph::Storage::GRAPH: {
			if ( !graph.storage ) graph.storage = new pod::Graph::Storage();
			return *graph.storage;
		}
		case pod::Graph::Storage::SCENE: {
			return uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
		}
		case pod::Graph::Storage::GLOBAL:
		default: {
			return uf::graph::globalStorage;
		}
	}
}

pod::Graph::Storage& uf::graph::getStorage( uf::Object& object ) {
	switch ( uf::graph::storageMode ) {
		case pod::Graph::Storage::OBJECT: {
			// Assume the object itself or one of its parents holds the storage
			uf::Object* current = &object;
			while ( current ) {
				if ( current->hasComponent<pod::Graph::Storage>() ) {
					return current->getComponent<pod::Graph::Storage>();
				}
				current = current->hasParent() ? &current->getParent() : nullptr;
			}
			// fall back to scene, since it's more than likely trying to grab the scene anyways
			if ( uf::scene::getCurrentScene().as<uf::Object>() == object.as<uf::Object>() ) {
				return object.getComponent<pod::Graph::Storage>();
			}
			UF_EXCEPTION("No storage component found on object or its parents.");
		}
		case pod::Graph::Storage::GRAPH: {
			// Safely fetch graph and its storage
			auto& graph = object.getComponent<pod::Graph>();
			if ( !graph.storage ) graph.storage = new pod::Graph::Storage();
			return *graph.storage;
		}
		case pod::Graph::Storage::SCENE: {
			return uf::scene::getCurrentScene().getComponent<pod::Graph::Storage>();
		}
		case pod::Graph::Storage::GLOBAL:
		default: {
			return uf::graph::globalStorage;
		}
	}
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
		{ &B::camera, UNIFORM, sizeof(pod::Camera::Viewports), false },
		{ &B::time, UNIFORM, sizeof(float) * 4, false },
		// to-do: check if opengl really needs these
		{ &B::drawCommands, SIZED, sizeof(pod::DrawCommand), false },
		{ &B::instance, SIZED, sizeof(pod::Instance), false },
		{ &B::addresses, SIZED, sizeof(pod::Instance::Addresses), false },
		{ &B::lodMetadata, SIZED, sizeof(pod::LODMetadata), false },
		{ &B::joint, SIZED, sizeof(pod::Matrix4f), false },
		{ &B::jointPrevious, SIZED, sizeof(pod::Matrix4f), true },
		{ &B::object, SIZED, sizeof(pod::Instance::Object), false },
		{ &B::material, SIZED, sizeof(pod::Material), false },
		{ &B::texture, SIZED, sizeof(pod::Texture), false },
		{ &B::light, SIZED, sizeof(pod::Light), false },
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
	struct Plain { Member buffer; const char* name; };
	struct Bound { Member buffer; const char* name; const char* variable; };
	static const Plain plain[] = {
		{ &B::drawCommands, "drawCommands" }, { &B::instance, "instance" }, { &B::addresses, "addresses" }, { &B::object, "object" },
		{ &B::material, "material" }, { &B::texture, "texture" }, { &B::light, "light" },
	};
	static const Bound bound[] = {
		{ &B::joint, "joint", "joints" }, { &B::jointPrevious, "jointPrevious", "jointsPrevious" },
		{ &B::giPages, "giPages", "giPages" }, { &B::giVoxels, "giVoxels", "giVoxels" }, { &B::giRadiance, "giRadiance", "giRadiance" }, { &B::giLattice, "giLattice", "giLattice" }, { &B::giSurface, "giSurface", "giSurface" },
		{ &B::giCascades, "giCascades", "giCascades" }, { &B::giDynDraws, "giDynDraws", "giDynDraws" }, { &B::giDynamic, "giDynamic", "giDynamic" }, { &B::giDynRadiance, "giDynRadiance", "giDynRadiance" }, { &B::giScreen, "giScreen", "giScreen" },
		{ &B::giLightMask, "giLightMask", "giLightMask" },
		{ &B::ptHistory, "ptHistory", "ptHistory" }, { &B::ptTemporal, "ptTemporal", "ptTemporal" }, { &B::ptAux, "ptAux", "ptAux" }, { &B::ptEmitters, "ptEmitters", "ptEmitters" }, { &B::ptSparse, "ptSparse", "ptSparse" }, { &B::ptSpecular, "ptSpecular", "ptSpecular" },
	};
	shader.metadata.aliases.buffers.clear();
	if ( camera ) shader.aliasBuffer( "camera", storage.buffers.camera );
	for ( const auto& a : plain ) shader.aliasBuffer( a.name, storage.buffers.*a.buffer );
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
		pair.second.handle.destroy();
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

	// cleanup storage buffers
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
