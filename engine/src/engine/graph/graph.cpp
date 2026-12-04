#include <uf/engine/graph/graph.h>
#include <uf/engine/gi/static.h>
#include <uf/ext/gltf/gltf.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/material.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/mesh/grid.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"

using namespace graphdetail;

size_t uf::graph::initialBufferElements = 1024;

uint32_t uf::graph::storageMode = pod::Graph::Storage::SCENE;
pod::Graph::Storage uf::graph::globalStorage;

UF_VERTEX_DESCRIPTOR(uf::graph::mesh::Base,
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base, R32G32B32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base, R32G32_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base, R8G8B8A8_UNORM, color)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base, R32G32_SFLOAT, st)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base, R32G32B32_SFLOAT, normal)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base, R32G32B32A32_SFLOAT, tangent)
);
// it'd be super sugoi if I could somehow macro this annoyance
UF_VERTEX_INTERPOLATE(uf::graph::mesh::Base, {
	return {
		uf::vector::lerp( p1.position, p2.position, t ),
		uf::vector::lerp( p1.uv, p2.uv, t ),
		t < 0.5 ? p1.color : p2.color,
		uf::vector::lerp( p1.st, p2.st, t ),
		uf::vector::lerp( p1.normal, p2.normal, t ),
		uf::vector::lerp( p1.tangent, p2.tangent, t ),
	};
})

UF_VERTEX_DESCRIPTOR(uf::graph::mesh::Skinned,
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R32G32B32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R32G32_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R8G8B8A8_UNORM, color)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R32G32_SFLOAT, st)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R32G32B32_SFLOAT, normal)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R32G32B32A32_SFLOAT, tangent)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R16G16B16A16_UINT, joints)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned, R32G32B32A32_SFLOAT, weights)
);
UF_VERTEX_INTERPOLATE(uf::graph::mesh::Skinned, {
	return {
		uf::vector::lerp( p1.position, p2.position, t ),
		uf::vector::lerp( p1.uv, p2.uv, t ),
		t < 0.5 ? p1.color : p2.color,
		uf::vector::lerp( p1.st, p2.st, t ),
		uf::vector::lerp( p1.normal, p2.normal, t ),
		uf::vector::lerp( p1.tangent, p2.tangent, t ),
		t < 0.5 ? p1.joints : p2.joints,
		uf::vector::lerp( p1.weights, p2.weights, t ),
	};
})

#if UF_USE_FLOAT16
UF_VERTEX_DESCRIPTOR(uf::graph::mesh::Base_16f,
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_16f, R16G16B16_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_16f, R16G16_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_16f, R8G8B8A8_UNORM, color)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_16f, R16G16_SFLOAT, st)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_16f, R16G16B16_SFLOAT, normal)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_16f, R16G16B16A16_SFLOAT, tangent)
);
UF_VERTEX_INTERPOLATE(uf::graph::mesh::Base_16f, {
	return t < 0.5 ? p1 : p2;
})

UF_VERTEX_DESCRIPTOR(uf::graph::mesh::Skinned_16f,
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16B16_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R8G8B8A8_UNORM, color)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16_SFLOAT, st)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16B16_SFLOAT, normal)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16B16A16_SFLOAT, tangent)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16B16A16_UINT, joints)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_16f, R16G16B16A16_SFLOAT, weights)
);
UF_VERTEX_INTERPOLATE(uf::graph::mesh::Skinned_16f, {
	return t < 0.5 ? p1 : p2;
})
#endif

UF_VERTEX_DESCRIPTOR(uf::graph::mesh::Base_u16q,
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_u16q, R16G16B16_UINT, position)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_u16q, R16G16_UINT, uv)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_u16q, R8G8B8A8_UNORM, color)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_u16q, R16G16_UINT, st)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_u16q, R16G16B16_UINT, normal)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Base_u16q, R16G16B16A16_UINT, tangent)
);
UF_VERTEX_INTERPOLATE(uf::graph::mesh::Base_u16q, {
	return t < 0.5 ? p1 : p2;
})

UF_VERTEX_DESCRIPTOR(uf::graph::mesh::Skinned_u16q,
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16B16_UINT, position)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16_UINT, uv)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R8G8B8A8_UNORM, color)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16_UINT, st)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16B16_UINT, normal)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16B16A16_UINT, tangent)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16B16A16_UINT, joints)
	UF_VERTEX_DESCRIPTION(uf::graph::mesh::Skinned_u16q, R16G16B16A16_UINT, weights)
);

UF_VERTEX_INTERPOLATE(uf::graph::mesh::Skinned_u16q, {
	return t < 0.5 ? p1 : p2;
})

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
void uf::graph::initialize( pod::Graph::Storage& storage, size_t initialElements ) {
	if ( !storage.buffers.camera.buffer ) storage.buffers.camera.initialize( (const void*) nullptr, sizeof(pod::Camera::Viewports), uf::renderer::enums::Buffer::UNIFORM );
	// to-do: check if opengl really needs these
	if ( !storage.buffers.drawCommands.buffer ) storage.buffers.drawCommands.initialize( (const void*) nullptr, sizeof(pod::DrawCommand)  * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.instance.buffer ) storage.buffers.instance.initialize( (const void*) nullptr, sizeof(pod::Instance) * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.addresses.buffer ) storage.buffers.addresses.initialize( (const void*) nullptr, sizeof(pod::Instance::Addresses) * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.lodMetadata.buffer ) storage.buffers.lodMetadata.initialize( (const void*) nullptr, sizeof(pod::LODMetadata) * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.joint.buffer ) storage.buffers.joint.initialize( (const void*) nullptr, sizeof(pod::Matrix4f) * initialElements, uf::renderer::enums::Buffer::STORAGE );
#if UF_USE_VULKAN
	if ( !storage.buffers.jointPrevious.buffer ) storage.buffers.jointPrevious.initialize( (const void*) nullptr, sizeof(pod::Matrix4f) * initialElements, uf::renderer::enums::Buffer::STORAGE );
#endif
	if ( !storage.buffers.object.buffer ) storage.buffers.object.initialize( (const void*) nullptr, sizeof(pod::Instance::Object) * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.material.buffer ) storage.buffers.material.initialize( (const void*) nullptr, sizeof(pod::Material) * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.texture.buffer ) storage.buffers.texture.initialize( (const void*) nullptr, sizeof(pod::Texture) * initialElements, uf::renderer::enums::Buffer::STORAGE );
	if ( !storage.buffers.light.buffer ) storage.buffers.light.initialize( (const void*) nullptr, sizeof(pod::Light) * initialElements, uf::renderer::enums::Buffer::STORAGE );
#if UF_USE_VULKAN
	// (what is read of the static grid when there is none says so: the first word, 0, is that there is no grid)
	{
		static const uint32_t nothing[32] = {};
		if ( !storage.buffers.giPages.buffer ) storage.buffers.giPages.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giVoxels.buffer ) storage.buffers.giVoxels.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giRadiance.buffer ) storage.buffers.giRadiance.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giLattice.buffer ) storage.buffers.giLattice.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giSurface.buffer ) storage.buffers.giSurface.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giCascades.buffer ) storage.buffers.giCascades.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giDynDraws.buffer ) storage.buffers.giDynDraws.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giDynamic.buffer ) storage.buffers.giDynamic.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giDynRadiance.buffer ) storage.buffers.giDynRadiance.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giLightMask.buffer ) storage.buffers.giLightMask.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.giScreen.buffer ) storage.buffers.giScreen.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.ptHistory.buffer ) storage.buffers.ptHistory.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.ptEmitters.buffer ) storage.buffers.ptEmitters.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE ); // (no draw that glows: the first word, 0, says so)
		if ( !storage.buffers.ptTemporal.buffer ) storage.buffers.ptTemporal.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.ptFilter.buffer ) storage.buffers.ptFilter.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
		if ( !storage.buffers.ptAux.buffer ) storage.buffers.ptAux.initialize( (const void*) nothing, sizeof(nothing), uf::renderer::enums::Buffer::STORAGE );
	}
#endif
}

void uf::graph::initialize( pod::Graph& graph ) {
	if ( graph.metadata["baking"]["enabled"].as<bool>() ) {
		auto& metadataJson = graph.root.entity->getComponent<uf::Serializer>();
		metadataJson["baking"] = graph.metadata["baking"];
		metadataJson["baking"]["root"] = uf::io::directory( graph.name );
		uf::instantiator::bind( "BakingBehavior", *graph.root.entity );
	}

	if ( !graph.root.entity->isValid() ) graph.root.entity->initialize();
	graph.root.entity->process([&]( uf::Entity* entity ) {
		if ( !entity->isValid() ) entity->initialize();
	});

	auto& graphMetadataJson = graph.metadata;
	for ( auto& node : graph.nodes ) {
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		auto& tag = node.metadata["tag"];
		if ( ext::json::isNull( tag["physics"] ) ) tag["physics"] = graphMetadataJson["physics"]; // (the tag of a node is an object by now, with a null physics when nothing matched it)
		if ( tag["physics"]["ragdoll"].as<bool>(false) ) {
			uf::graph::rigRagdoll( graph, node );
		}
	}

	auto& scene = uf::scene::getCurrentScene();
	scene.invalidateGraph();
}

namespace {
	// A graph that is neither animated nor streamed is not ticked (ObjectBehavior::tick sleeps it) except for one thing update() does: rebind its buffers when they were
	// reallocated. This is what tells the graphs that use `storage` about it
	void wakeGraphs( pod::Graph::Storage& storage ) {
		auto graph = uf::scene::getCurrentScene().getGraph();
		for ( auto* entity : graph ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			if ( &uf::graph::getStorage( entity->getComponent<pod::Graph>() ) == &storage ) entity->wake();
		}
	}
}

void uf::graph::tick() {
	auto& scene = uf::scene::getCurrentScene();

	// tick only one graph if scene/global
	switch ( uf::graph::storageMode ) {
		case pod::Graph::Storage::GLOBAL: {
			auto& storage = uf::graph::globalStorage;
			storage.shouldRebind = uf::graph::tick( storage );
			if ( storage.shouldRebind ) ::wakeGraphs( storage );
			return;
		} break;
		case pod::Graph::Storage::SCENE:{
			return uf::graph::tick( scene );
		} break;
	}

	// tick per entity
	auto graph = scene.getGraph();
	for ( auto entity : graph ) {
		if ( !entity->hasComponent<pod::Graph>() ) continue;
		uf::graph::tick( *entity );
	}
}
void uf::graph::tick( uf::Object& object ) {
	auto& storage = uf::graph::getStorage( object );
	// ! NOTE ! additionally, uncommenting these out also breaks things
//	if ( !object.hasComponent<pod::Graph>() ) return;
//	auto& graph = object.getComponent<pod::Graph>();
//	if ( !graph.root.entity || !graph.root.entity->isValid() ) return;
	storage.shouldRebind = uf::graph::tick( storage );
	if ( storage.shouldRebind ) ::wakeGraphs( storage );
}
bool uf::graph::changedWithin( pod::Graph::Storage& storage, const pod::Vector4f& sphere ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	if ( storage.changed.all ) return true;
	for ( const auto& s : storage.changed.spheres ) {
		const float dx = s.x - sphere.x, dy = s.y - sphere.y, dz = s.z - sphere.z, reach = s.w + sphere.w;
		if ( dx * dx + dy * dy + dz * dz <= reach * reach ) return true;
	}
	return false;
}
#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
// The draws that glow (a material with an emission, that is not of the sky, nor skinned: where its triangles are is not known to the paths, which are of the bind pose, so what moves with a skin is found by chance only), for the paths
// that pick one to light a place by (see `ptEmitterSample` in pt.slangh). The first of the 16 bytes is how many there are, and the weight of them all (the sum of what each triangle gives); each of them is its instance, its triangles, the
// weight of it and of those before it (the weight of a triangle is the luminance of what it glows with). A scene has few of them: the most that are kept is `EMITTERS`. True when the buffer had to be made again
static constexpr size_t EMITTERS = 4096;
static bool updateEmitters( pod::Graph::Storage& storage, const uf::stl::vector<pod::Instance>& instances, const uf::stl::vector<uint32_t>& triangles, const uf::stl::vector<pod::Material>& materials, const uf::stl::vector<pod::Instance::Object>& objects ) {
	struct Emitter { uint32_t instance, triangles; float cumulative, weight; };
	uf::stl::vector<Emitter> list( 1, Emitter{ 0, 0, 0.0f, 0.0f } );
	float total = 0.0f;
	for ( size_t i = 0; i < instances.size() && i < triangles.size() && list.size() <= EMITTERS; ++i ) {
		const auto& instance = instances[i];
		if ( triangles[i] == 0 || instance.jointID >= 0 || instance.materialID >= materials.size() ) continue;
		if ( instance.objectID < objects.size() && objects[instance.objectID].sky != 0 ) continue;
		const auto& e = materials[instance.materialID].colorEmissive;
		const float weight = 0.2126f * e.x + 0.7152f * e.y + 0.0722f * e.z;
		if ( !( weight > 0.0f ) || !std::isfinite( weight ) ) continue;
		total += weight * float( triangles[i] );
		list.push_back( Emitter{ uint32_t( i ), triangles[i], total, weight } );
	}
	if ( !uf::config["engine"]["scenes"]["rt"]["emitters"].as<bool>( true ) ) { list.resize( 1 ); total = 0.0f; } // (`rt.emitters` false: what glows is found by chance only, as a way by the lobes meets it)
	list[0] = Emitter{ uint32_t( list.size() - 1 ), 0, total, 0.0f };
	return storage.buffers.ptEmitters.update( (const void*) list.data(), list.size() * sizeof(Emitter) );
}
#endif
bool uf::graph::tick( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock(*storage.mutex);
	bool rebuild = false;

	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance>, instances);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance::Addresses>, addresses);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::LODMetadata>, lodMetadata);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Matrix4f>, joints);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Material>, materials);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Texture>, textures);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::DrawCommand>, drawCommands);
	STATIC_THREAD_LOCAL(uf::stl::vector<uint32_t>, emitterTriangles); // (the triangles of each instance, for what glows)

	// (what this tick changes of what is drawn is made again each tick: whoever reads it, reads it before the next)
	storage.changed.spheres.clear();
	storage.changed.all = false;
	std::mutex changedMutex; // (the workers that move the objects add to it)

	{ UF_PROFILE_ZONE("graph tick: joints");
	for ( auto& key : storage.joints.keys ) {
		joints.insert( joints.end(), storage.joints.map[key].begin(), storage.joints.map[key].end() );
	}
	}

	// the lightmaps that change when their lights do
#if !UF_ENV_DREAMCAST
	if ( uf::graph::updateLightmaps( storage ) > 0 ) uf::gi::fieldTouched(); // (what the field is lit by: see uf::gi::fieldIdle)
#else
	uf::graph::updateLightmaps( storage );
#endif

	auto& tickCache = storage.tickCache;
	bool uploadObjects = false;
	bool jointsChanged = false; // (with what moved and what came or went: whether the volume of what moves, which is made from them, is to be made again, see uf::gi::dynamicFrozen)
	const bool wasStale = storage.stale;
	{ UF_PROFILE_ZONE("graph tick: objects");
		// The model of every object, from its entity's transform. It walked the keys, looked each up in two string-keyed maps and in the entity's components (three times, one of them
		// unused), and built a matrix from the flattened transform, every frame, for objects that almost never move: the slots are found when the maps change, the transform when the
		// entity's components do, and the matrix is only built when the flattened transform is not the one the last was made from. An object that did not move is not written, copied
		// or compared with what was uploaded (that was most of what a frame cost for the ones that never move: ~150 bytes each, read and written a few times over). Big graphs go to
		// the workers.
		auto& cache = tickCache;
		bool resync = !cache.uploadedValid; // (the buffer was written by someone else, or never: start from what the storage has)
		if ( cache.entitiesRevision != storage.entities.revision || cache.objectsRevision != storage.objects.revision || cache.keys != storage.objects.keys.size() ) {
			cache.items.clear();
			cache.items.reserve( storage.objects.keys.size() );
			for ( auto& key : storage.objects.keys ) {
				auto& item = cache.items.emplace_back();
				item.entity = &storage.entities.map[key];
				item.object = &storage.objects.map[key];
				item.follows = storage.ambientFollowers.count( key ) > 0;
			}
			cache.entitiesRevision = storage.entities.revision; cache.objectsRevision = storage.objects.revision; cache.keys = storage.objects.keys.size();
			resync = true;
		}
		const size_t count = cache.items.size();
		if ( cache.objects.size() != count ) { cache.objects.resize( count ); resync = true; }
		if ( resync ) for ( size_t i = 0; i < count; ++i ) cache.objects[i] = *cache.items[i].object;
		auto& out = cache.objects;
		std::atomic<bool> anyMoved{ false };
		auto tick = [&]( size_t i ) {
			auto& item = cache.items[i];
			uf::Entity* entity = *item.entity;
			if ( !entity ) return;
			if ( item.revision != entity->componentRevision() ) {
				item.transform = const_cast<pod::Transform<>*>( static_cast<const uf::Component*>( entity )->getComponentPointer<pod::Transform<>>() ); // (the const one: it does not add what is not there)
				item.revision = entity->componentRevision();
			}
			if ( !item.transform ) return;
			auto flat = uf::transform::flatten( *item.transform );
			// (field by field: they are aligned to 16, there is padding between them)
			const bool moved = !item.flatValid || std::memcmp( &flat.position, &item.flat.position, sizeof(flat.position) ) != 0 || std::memcmp( &flat.orientation, &item.flat.orientation, sizeof(flat.orientation) ) != 0 || std::memcmp( &flat.scale, &item.flat.scale, sizeof(flat.scale) ) != 0;
			if ( !moved && !item.prevStale ) return;
			auto& object = *item.object;
			object.previous = object.model; // (what the last frame drew: the motion vectors are the difference)
			if ( moved ) {
				object.model = uf::transform::model( *item.transform );
				item.flat = flat; item.flatValid = true;
				// (where it was and where it is: what a shadow map holds of it is wrong in both, as the one is where it was drawn and the other where it should be)
				if ( i < cache.bounds.size() && cache.bounds[i].w >= 0.0f ) {
					const auto& local = cache.bounds[i];
					const pod::Vector3f centre = { local.x, local.y, local.z };
					const auto sphereOf = [&]( const pod::Matrix4f& model ) {
						const float scale = std::max( { uf::vector::magnitude( uf::matrix::multiply( model, pod::Vector3f{ 1, 0, 0 }, 0.0f ) ), uf::vector::magnitude( uf::matrix::multiply( model, pod::Vector3f{ 0, 1, 0 }, 0.0f ) ), uf::vector::magnitude( uf::matrix::multiply( model, pod::Vector3f{ 0, 0, 1 }, 0.0f ) ) } );
						const pod::Vector3f world = uf::matrix::multiply( model, centre, 1.0f );
						return pod::Vector4f{ world.x, world.y, world.z, local.w * scale };
					};
					std::lock_guard<std::mutex> guard( changedMutex );
					storage.changed.spheres.emplace_back( sphereOf( object.previous ) );
					storage.changed.spheres.emplace_back( sphereOf( object.model ) );
				} else storage.changed.all = true;
				// (what it is lit by, of the light about the place it is in)
				if ( item.follows ) uf::graph::followAmbient( storage.ambientProbes, flat.position, item.ambientAt, item.ambientValid, object );
			}
			item.prevStale = moved;
			out[i] = object;
			anyMoved.store( true, std::memory_order_relaxed );
		};
		constexpr size_t chunk = 128;
		if ( count >= chunk * 4 && uf::thread::workers > 0 ) {
			std::atomic<size_t> next{ 0 };
			auto work = [&]{ for ( size_t begin = next.fetch_add( chunk ); begin < count; begin = next.fetch_add( chunk ) ) for ( size_t i = begin; i < std::min( begin + chunk, count ); ++i ) tick( i ); };
			auto tasks = uf::thread::schedule( true, false );
			for ( size_t i = 0, workers = std::min<size_t>( uf::thread::workers, count / chunk ); i < workers; ++i ) tasks.queue( work );
			auto tracker = uf::thread::execute( tasks );
			work(); // (this thread takes its share)
			uf::thread::wait( tracker );
		} else for ( size_t i = 0; i < count; ++i ) tick( i );
		uploadObjects = resync || anyMoved.load( std::memory_order_relaxed );
		if ( resync ) storage.changed.all = true;
	}

	{ UF_PROFILE_ZONE("graph tick: upload");
	if ( !joints.empty() ) {
		rebuild = storage.buffers.joint.update( (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild;

	#if UF_USE_VULKAN
		// the previous ones are the tick before's: given when these differ from them (what the buffer is to hold is what `last` is), and once more when they stop differing (it then holds the
		// ones before those). A skinned model that stands still costs the compare
		auto& last = tickCache.joints;
		const bool same = last.size() == joints.size() && std::memcmp( last.data(), joints.data(), joints.size() * sizeof(pod::Matrix4f) ) == 0;
		if ( !same ) {
			const auto& previous = last.size() == joints.size() ? last : joints; // (a graph came or went, the ids moved: nothing to compare with)
			rebuild = storage.buffers.jointPrevious.update( (const void*) previous.data(), previous.size() * sizeof(pod::Matrix4f) ) || rebuild;
			last = joints;
			tickCache.jointsSettled = false;
			jointsChanged = true;
		} else if ( !tickCache.jointsSettled ) {
			rebuild = storage.buffers.jointPrevious.update( (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild;
			tickCache.jointsSettled = true;
			jointsChanged = true;
		}
	#endif
	}
	// (what has joints, and whose joints changed, is somewhere about where it was made: bigger than the pose it was made in)
	if ( jointsChanged ) for ( size_t i = 0; i < tickCache.skinned.size() && i < tickCache.bounds.size(); ++i ) {
		if ( !tickCache.skinned[i] ) continue;
		const auto& local = tickCache.bounds[i];
		if ( local.w < 0.0f ) { storage.changed.all = true; continue; }
		const pod::Vector3f world = uf::matrix::multiply( tickCache.objects[i].model, pod::Vector3f{ local.x, local.y, local.z }, 1.0f );
		storage.changed.spheres.emplace_back( pod::Vector4f{ world.x, world.y, world.z, local.w * 2.0f + 1.0f } );
	}
	if ( uploadObjects ) {
		rebuild = storage.buffers.object.update( (const void*) tickCache.objects.data(), tickCache.objects.size() * sizeof(pod::Instance::Object) ) || rebuild;
		tickCache.uploadedValid = true;
	}
	}

	if ( storage.stale ) {
		storage.flattenedPrimitives.clear();
		uf::stl::vector<uint32_t> dynamicInstances, dynamicTriangles; // (the instances of what moves, and the triangles of each)
		// The box of what each draw draws, from its vertices. The importers give a box that is not always one: a slice of the world has the box of its cell, and its triangles are of the cell by their middle, so what a large one has
		// is beyond it. Whatever tests a draw against a view or against what was in front of it (the culling) would leave out what is outside the box that is in the frame. Done once for a draw (a mark in the box's padding)
		for ( auto& key : storage.primitives.keys ) {
			auto& primitives = storage.primitives.map[key];
			auto& grouped = storage.instances.map[key];
			if ( primitives.empty() || grouped.size() < primitives.size() ) continue;
			auto& mesh = storage.meshes.map[key];
			if ( mesh.buffer_views.size() < primitives.size() ) continue;
			const size_t instancesOf = grouped.size() / primitives.size();
			for ( size_t drawID = 0; drawID < primitives.size(); ++drawID ) {
				if ( grouped[drawID].bounds.padding1 == 1.0f ) continue;
				const auto& view = mesh.buffer_views[drawID];
				if ( !view.has( "position" ) || !view["position"].valid() || view.vertex.count == 0 ) continue; // (what is not loaded yet: a graph that streams)
				pod::Vector3f lo = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, hi = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
				for ( size_t v = 0; v < view.vertex.count; ++v ) {
					const pod::Vector3f p = uf::mesh::fetchVertex( view, view["position"], v );
					lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
				}
				if ( !( lo.x <= hi.x && lo.y <= hi.y && lo.z <= hi.z ) ) continue;
				for ( size_t i = 0; i < instancesOf; ++i ) {
					auto& bounds = grouped[i * primitives.size() + drawID].bounds;
					bounds.min = lo; bounds.max = hi;
					bounds.center = ( lo + hi ) * 0.5f; bounds.extent = uf::vector::abs( hi - lo ) * 0.5f;
					bounds.padding1 = 1.0f; // (made from the vertices)
				}
			}
		}
		// where what each object draws is (the box of its instances, as a sphere), for where what moves was: see `changed`
		tickCache.bounds.assign( storage.objects.keys.size(), pod::Vector4f{ 0, 0, 0, -1 } );
		tickCache.skinned.assign( storage.objects.keys.size(), 0 );
		{
			uf::stl::vector<pod::Vector3f> lo( storage.objects.keys.size(), pod::Vector3f{ 1.0e30f, 1.0e30f, 1.0e30f } ), hi( storage.objects.keys.size(), pod::Vector3f{ -1.0e30f, -1.0e30f, -1.0e30f } );
			uf::stl::vector<uint8_t> unknown( storage.objects.keys.size(), 0 ); // (an instance whose box is not one: nothing is known of where the object is)
			for ( auto& key : storage.primitives.keys ) for ( auto& instance : storage.instances.map[key] ) {
				if ( instance.objectID >= lo.size() ) continue;
				const auto& b = instance.bounds;
				const float span = b.max.x - b.min.x + b.max.y - b.min.y + b.max.z - b.min.z;
				if ( !( b.min.x <= b.max.x && b.min.y <= b.max.y && b.min.z <= b.max.z ) || !std::isfinite( span ) || span > 1.0e6f ) { unknown[instance.objectID] = 1; continue; }
				for ( int a = 0; a < 3; ++a ) { lo[instance.objectID][a] = std::min( lo[instance.objectID][a], b.min[a] ); hi[instance.objectID][a] = std::max( hi[instance.objectID][a], b.max[a] ); }
				if ( instance.jointID >= 0 ) tickCache.skinned[instance.objectID] = 1;
			}
			for ( size_t i = 0; i < lo.size(); ++i ) {
				if ( unknown[i] || lo[i].x > hi[i].x ) continue;
				const pod::Vector3f centre = { 0.5f * ( lo[i].x + hi[i].x ), 0.5f * ( lo[i].y + hi[i].y ), 0.5f * ( lo[i].z + hi[i].z ) };
				tickCache.bounds[i] = pod::Vector4f{ centre.x, centre.y, centre.z, 0.5f * uf::vector::magnitude( pod::Vector3f{ hi[i].x - lo[i].x, hi[i].y - lo[i].y, hi[i].z - lo[i].z } ) };
			}
		}

		for ( auto& key : storage.primitives.keys ) {
			auto& primitives = storage.primitives.map[key];
			auto& grouped = storage.instances.map[key];

			auto& mesh = storage.meshes.map[key];
			pod::DrawCommand* commands = nullptr;

			if ( mesh.indirect.count > 0 ) {
				auto& attr = mesh.indirect.attributes.front();
				commands = (pod::DrawCommand*) mesh.buffers[attr.buffer].data();
			}

			size_t count = primitives.empty() ? 0 : grouped.size() / primitives.size();
			for ( size_t drawID = 0; drawID < primitives.size(); ++drawID ) {
				auto& primitive = primitives[drawID];

				primitive.drawCommand.instanceID = instances.size();
				primitive.drawCommand.instances = count;
				primitive.drawCommand.total = count; // (what the culling gives it back when it is seen)

				if ( commands ) {
					commands[drawID].instanceID = primitive.drawCommand.instanceID;
					commands[drawID].instances = primitive.drawCommand.instances;
					commands[drawID].total = primitive.drawCommand.total;
				}

				drawCommands.emplace_back( primitive.drawCommand );
				lodMetadata.emplace_back( primitive.lod );

				for ( size_t i = 0; i < count; ++i ) {
					size_t strideIndex = (i * primitives.size()) + drawID;

				#if !UF_ENV_DREAMCAST
					// (what moves is every instance that is not of the static world, the nodes that are `worldspawn` or say `gi.static`: they are voxelized each frame, see uf::gi::dynamics)
					if ( 3 <= primitive.drawCommand.indices ) {
						auto entityIt = storage.entities.map.find( keyedID( grouped[strideIndex].objectID ) );
						if ( entityIt != storage.entities.map.end() && entityIt->second ) {
							auto& entity = *entityIt->second;
							if ( !( entity.getName() == "worldspawn" || entity.getName() == "skybox" || entity.getComponent<uf::Serializer>()["gi"]["static"].as<bool>( false ) ) ) {
								dynamicInstances.emplace_back( uint32_t( instances.size() ) );
								dynamicTriangles.emplace_back( primitive.drawCommand.indices / 3 );
							}
						}
					}
				#endif

					auto& p = storage.flattenedPrimitives.emplace_back( primitive );
					p.instance = instances.emplace_back( grouped[strideIndex] );
					emitterTriangles.emplace_back( primitive.drawCommand.indices / 3 );
					addresses.emplace_back( primitive.addresses );
				}
			}

		#if UF_USE_VULKAN
			if ( commands && !grouped.empty() ) {
				uf::stl::unordered_set<uf::Object*> updatedGraphics;

				for ( auto& instance : grouped ) {
					auto objectKeyName = keyedID(instance.objectID);
					if ( storage.entities.map.count(objectKeyName) == 0 ) continue;
					auto& entity = *storage.entities.map[objectKeyName];
					if ( !entity.hasComponent<uf::renderer::Graphic>() ) continue;
					if ( updatedGraphics.find(&entity) != updatedGraphics.end() ) continue;

					auto& graphic = entity.getComponent<uf::renderer::Graphic>();
					auto& attr = mesh.indirect.attributes.front();

					graphic.updateBuffer( (const void*) attr.pointer, attr.length, graphic.metadata.buffers["indirect["+attr.descriptor.name+"]"] );

					updatedGraphics.insert(&entity);
				}
			}
		#endif
		}

		for ( auto& key : storage.textures.keys ) textures.emplace_back( storage.textures.map[key] );

		for ( auto& key : storage.materials.keys ) materials.emplace_back( storage.materials.map[key] );

		rebuild = storage.buffers.instance.update( (const void*) instances.data(), instances.size() * sizeof(pod::Instance) ) || rebuild;
		rebuild = storage.buffers.addresses.update( (const void*) addresses.data(), addresses.size() * sizeof(pod::Instance::Addresses) ) || rebuild;
		rebuild = storage.buffers.drawCommands.update( (const void*) drawCommands.data(), drawCommands.size() * sizeof(pod::DrawCommand) ) || rebuild;
		rebuild = storage.buffers.lodMetadata.update( (const void*) lodMetadata.data(), lodMetadata.size() * sizeof(pod::LODMetadata) ) || rebuild;
		rebuild = storage.buffers.material.update( (const void*) materials.data(), materials.size() * sizeof(pod::Material) ) || rebuild;
		rebuild = storage.buffers.texture.update( (const void*) textures.data(), textures.size() * sizeof(pod::Texture) ) || rebuild;
#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
		rebuild = updateEmitters( storage, instances, emitterTriangles, materials, tickCache.objects ) || rebuild;
#endif
#if !UF_ENV_DREAMCAST
		rebuild = uf::gi::upload( storage ) || rebuild;
		rebuild = uf::gi::dynamics( storage, dynamicInstances, dynamicTriangles ) || rebuild;
#endif

		storage.stale = false;
	}

#if !UF_ENV_DREAMCAST
	if ( wasStale || rebuild ) storage.changed.all = true;
	if ( storage.changed.all || !storage.changed.spheres.empty() ) ++storage.changed.version;
	if ( uploadObjects || jointsChanged || wasStale || rebuild ) uf::gi::dynamicTouched();
#endif

#if !UF_ENV_DREAMCAST
	// (a scene with more lights than the masks of the grid have room for, spawned in: the buffer is made bigger, and bound again like any that is)
	rebuild = uf::gi::growLightMasks( storage ) || rebuild;
#endif

	if ( rebuild ) {
		UF_MSG_DEBUG_IN(Graph, "Graph buffers requesting renderer update");
		uf::renderer::states::rebuild = true;

	#if UF_USE_VULKAN
		if ( uf::renderer::hasRenderMode("", true) ) {
			auto& renderMode = uf::renderer::getRenderMode("", true);
			auto& blitter = renderMode.getBlitter();
			for ( const char* shaderName : { "deferred", "deferred-gi", "gi" } ) if ( blitter.material.hasShader("compute", shaderName) || blitter.material.hasShader("fragment", shaderName) ) {
				auto& shader = blitter.material.getShader(blitter.material.hasShader("compute", shaderName) ? "compute" : "fragment", shaderName);

				shader.metadata.aliases.buffers.clear();

				shader.aliasBuffer( "drawCommands", storage.buffers.drawCommands );
				shader.aliasBuffer( "instance", storage.buffers.instance );
				shader.aliasBuffer( "addresses", storage.buffers.addresses );
				shader.aliasBuffer( "object", storage.buffers.object );
				shader.aliasBuffer( "material", storage.buffers.material );
				shader.aliasBuffer( "texture", storage.buffers.texture );
				shader.aliasBuffer( "light", storage.buffers.light );
				// (buffers are matched to bindings by order: a shader gets the ones it declares, in the order of their bindings: the joints 26 and the previous joints 27)
				if ( shader.hasStorageAt( 26 ) ) shader.aliasBuffer( "joint", storage.buffers.joint );
				if ( shader.hasStorageAt( 27 ) ) shader.aliasBuffer( "jointPrevious", storage.buffers.jointPrevious );
				if ( shader.hasStorageAt( 28 ) ) shader.aliasBuffer( "giPages", storage.buffers.giPages );
				if ( shader.hasStorageAt( 29 ) ) shader.aliasBuffer( "giVoxels", storage.buffers.giVoxels );
				if ( shader.hasStorageAt( 30 ) ) shader.aliasBuffer( "giRadiance", storage.buffers.giRadiance );
				if ( shader.hasStorageAt( 31 ) ) shader.aliasBuffer( "giLattice", storage.buffers.giLattice );
				if ( shader.hasStorageAt( 32 ) ) shader.aliasBuffer( "giSurface", storage.buffers.giSurface );
				if ( shader.hasStorageAt( 33 ) ) shader.aliasBuffer( "giCascades", storage.buffers.giCascades );
				if ( shader.hasStorageAt( 34 ) ) shader.aliasBuffer( "giDynDraws", storage.buffers.giDynDraws );
				if ( shader.hasStorageAt( 35 ) ) shader.aliasBuffer( "giDynamic", storage.buffers.giDynamic );
				if ( shader.hasStorageAt( 36 ) ) shader.aliasBuffer( "giDynRadiance", storage.buffers.giDynRadiance );
				if ( shader.hasStorageAt( 37 ) ) shader.aliasBuffer( "giScreen", storage.buffers.giScreen );
				// (in the order of the bindings: the buffers are matched to them by it)
				if ( shader.hasStorageAt( 38 ) ) shader.aliasBuffer( "giLightMask", storage.buffers.giLightMask );
				if ( shader.hasStorageAt( 39 ) ) shader.aliasBuffer( "ptHistory", storage.buffers.ptHistory );
				if ( shader.hasStorageAt( 40 ) ) shader.aliasBuffer( "ptTemporal", storage.buffers.ptTemporal );
				if ( shader.hasStorageAt( 41 ) ) shader.aliasBuffer( "ptAux", storage.buffers.ptAux );
				if ( shader.hasStorageAt( 42 ) ) shader.aliasBuffer( "ptEmitters", storage.buffers.ptEmitters );
			}
		}
	#endif
	}

	return rebuild;
}

void uf::graph::aggregate() {
	return uf::graph::aggregate( uf::scene::getCurrentScene(), uf::graph::globalStorage );
}
void uf::graph::aggregate( uf::Object& object, pod::Graph::Storage& storage ) {
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance>, instances);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance::Addresses>, addresses);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::LODMetadata>, lodMetadata);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Matrix4f>, joints);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Instance::Object>, objects);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Material>, materials);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::Texture>, textures);
	STATIC_THREAD_LOCAL(uf::stl::vector<pod::DrawCommand>, drawCommands);
	STATIC_THREAD_LOCAL(uf::stl::vector<uint32_t>, emitterTriangles);

	auto entities = object.as<uf::Scene>().getGraph();
	for ( auto entity : entities ) {
		if ( !entity->hasComponent<pod::Graph>() || !entity->hasComponent<pod::Graph::Storage>() ) continue;

		auto& storage = entity->getComponent<pod::Graph::Storage>();

		uint32_t offsetInstances = instances.size();
		uint32_t offsetObjects   = objects.size();
		uint32_t offsetMaterials = materials.size();
		uint32_t offsetTextures  = textures.size();
		int32_t  offsetJoints	 = joints.size();

		for ( auto& key : storage.objects.keys ) {
			objects.emplace_back( storage.objects.map[key] );
		}

		for ( auto& key : storage.textures.keys ) {
			auto& tex = storage.textures.map[key];
			textures.emplace_back( tex );
		}

		for ( auto& key : storage.materials.keys ) {
			auto mat = storage.materials.map[key];
			if ( mat.indexAlbedo >= 0 ) mat.indexAlbedo += offsetTextures;
			if ( mat.indexNormal >= 0 ) mat.indexNormal += offsetTextures;
			if ( mat.indexEmissive >= 0 ) mat.indexEmissive += offsetTextures;
			if ( mat.indexOcclusion >= 0 ) mat.indexOcclusion += offsetTextures;
			if ( mat.indexMetallicRoughness >= 0 ) mat.indexMetallicRoughness += offsetTextures;
			if ( mat.indexTransmission >= 0 ) mat.indexTransmission += offsetTextures;
			materials.emplace_back( mat );
		}

		for ( auto& key : storage.joints.keys ) {
			joints.insert( joints.end(), storage.joints.map[key].begin(), storage.joints.map[key].end() );
		}

		for ( auto& key : storage.primitives.keys ) {
			for ( auto primitive : storage.primitives.map[key] ) {
				primitive.instance.materialID += offsetMaterials;
				primitive.instance.objectID += offsetObjects;

				if ( primitive.instance.jointID >= 0 ) primitive.instance.jointID += offsetJoints;
				if ( primitive.instance.lightmapID >= 0 ) primitive.instance.lightmapID += offsetTextures;

				primitive.drawCommand.instanceID += offsetInstances;

				drawCommands.emplace_back( primitive.drawCommand );
				instances.emplace_back( primitive.instance );
				emitterTriangles.emplace_back( primitive.drawCommand.indices / 3 );
				lodMetadata.emplace_back( primitive.lod );
				addresses.emplace_back( primitive.addresses );
			}
		}
	}

	bool rebuild = false;
	rebuild = storage.buffers.instance.update( (const void*) instances.data(), instances.size() * sizeof(pod::Instance) ) || rebuild;
	rebuild = storage.buffers.addresses.update( (const void*) addresses.data(), addresses.size() * sizeof(pod::Instance::Addresses) ) || rebuild;
	rebuild = storage.buffers.drawCommands.update( (const void*) drawCommands.data(), drawCommands.size() * sizeof(pod::DrawCommand) ) || rebuild;
	rebuild = storage.buffers.lodMetadata.update( (const void*) lodMetadata.data(), lodMetadata.size() * sizeof(pod::LODMetadata) ) || rebuild;
	rebuild = storage.buffers.material.update( (const void*) materials.data(), materials.size() * sizeof(pod::Material) ) || rebuild;
	rebuild = storage.buffers.texture.update( (const void*) textures.data(), textures.size() * sizeof(pod::Texture) ) || rebuild;
	rebuild = storage.buffers.object.update( (const void*) objects.data(), objects.size() * sizeof(pod::Instance::Object) ) || rebuild;
#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
	rebuild = updateEmitters( storage, instances, emitterTriangles, materials, objects ) || rebuild;
#endif
	storage.tickCache.uploadedValid = false; // (the tick compares with what it uploaded: this wrote the buffer behind its back)

	if ( !joints.empty() ) {
		rebuild = storage.buffers.joint.update( (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild;
	#if UF_USE_VULKAN
		rebuild = storage.buffers.jointPrevious.update( (const void*) joints.data(), joints.size() * sizeof(pod::Matrix4f) ) || rebuild; // (nothing moved yet)
		storage.tickCache.joints = joints;
		storage.tickCache.jointsSettled = true;
	#endif
	}

	if ( rebuild ) {
		uf::renderer::states::rebuild = true;
	}
}

void uf::graph::render() {
	auto& scene = uf::scene::getCurrentScene();

	// render only one graph if scene/global
	switch ( uf::graph::storageMode ) {
		case pod::Graph::Storage::GLOBAL: {
			auto& storage = uf::graph::globalStorage;
			uf::graph::render( storage );
			return;
		} break;
		case pod::Graph::Storage::SCENE: {
			return uf::graph::render( scene );
		} break;
	}

	// render per entity
	auto graph = scene.getGraph();
	for ( auto entity : graph ) {
		if ( !entity->hasComponent<pod::Graph>() ) continue;
		uf::graph::render( *entity );
	}
}
void uf::graph::render( uf::Object& object ) {
	auto& storage = uf::graph::getStorage( object );
	return uf::graph::render( storage );
}
void uf::graph::render( pod::Graph::Storage& storage ) {	
	auto* renderMode = uf::renderer::getCurrentRenderMode();

	if ( renderMode->getName() == "Gui" ) return;

	auto& scene = uf::scene::getCurrentScene();
	auto& controller = scene.getController();
	auto& camera = scene.getCamera( controller );

	auto viewport = camera.data().viewport;
#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
	if ( ext::fsr::initialized && renderMode->getType() == "Deferred" ) {
		auto jitter = ext::fsr::getJitterMatrix();
		for ( auto i = 0; i < uf::camera::maxViews; ++i ) {
			viewport.matrices[i].projection = jitter * viewport.matrices[i].projection;
		}
	}
#endif

#if UF_USE_VULKAN
	// The eye of the frame before, in the fifth view of the frame's (the views are the eyes, then the sky's, and the sixth is for a second eye): the culling tests the draws against the depth that frame made, from where it saw it. None
	// (0) the first frames, and when the camera jumped (a cut, a teleport): what is behind what was in front of the eye in another place is not hidden
	if ( renderMode->getType() == "Deferred" ) {
		struct Eyes { pod::Matrix4f view[2], projection[2]; bool valid = false; };
		static Eyes now, before;
		static size_t frame = size_t( -1 ), frames = 0;
		if ( frame != uf::time::frame ) {
			frame = uf::time::frame; before = now;
			for ( size_t eye = 0; eye < 2; ++eye ) { now.view[eye] = viewport.matrices[eye].view; now.projection[eye] = viewport.matrices[eye].projection; }
			now.valid = true;
			frames = before.valid ? frames + 1 : 0;
			if ( frames > 0 ) {
				const auto place = [&]( const pod::Matrix4f& view ) { return uf::matrix::multiply( uf::matrix::inverse( view ), pod::Vector3f{ 0, 0, 0 }, 1.0f ); };
				const auto ahead = [&]( const pod::Matrix4f& view ) { return uf::matrix::multiply( uf::matrix::inverse( view ), pod::Vector3f{ 0, 0, 1 }, 0.0f ); };
				const bool jumped = uf::vector::magnitude( place( now.view[0] ) - place( before.view[0] ) ) > 2.0f || uf::vector::dot( uf::vector::normalize( ahead( now.view[0] ) ), uf::vector::normalize( ahead( before.view[0] ) ) ) < 0.94f;
				if ( jumped ) frames = 0;
			}
		}
		for ( size_t eye = 0; eye < 2; ++eye ) {
			auto& slot = viewport.matrices[4 + eye];
			if ( frames > 1 ) { slot.view = before.view[eye]; slot.projection = before.projection[eye]; }
			else { slot.view = pod::Matrix4f{}; slot.projection = pod::Matrix4f{}; } // (all zeros: the shader takes it for none)
		}
	}
	if ( renderMode->hasBuffer("camera") ) {
		auto& buffer = renderMode->getBuffer("camera");
		buffer.update( (const void*) &viewport, sizeof(pod::Camera::Viewports) );
	} else
#endif
		storage.buffers.camera.update( (const void*) &viewport, sizeof(pod::Camera::Viewports) );
}
void uf::graph::destroy( bool soft ) {
	soft = false;
	return uf::graph::destroy( uf::scene::getCurrentScene(), soft );
}
void uf::graph::destroy( uf::Object& object, bool soft ) {
	soft = false;
	auto& storage = uf::graph::getStorage( object );
	return uf::graph::destroy( storage, soft );
}
void uf::graph::destroy( pod::Graph::Storage& storage, bool soft ) {
	soft = false;
#if UF_USE_VULKAN
/*
	for ( auto& texture : uf::renderer::gc::textures ) {
		texture.destroy( false );
	}
	uf::renderer::gc::textures.clear();
*/
#endif

	// cleanup graphic handles
	for ( auto pair : storage.images.map ) {
		pair.second.data.clear();
		pair.second.handle.destroy();
	}
	for ( auto& t : storage.shadow2Ds ) t.destroy();
	for ( auto& t : storage.shadowCubes ) t.destroy();

	for ( auto pair : storage.atlases.map ) pair.second.clear();
	for ( auto pair : storage.meshes.map ) pair.second.destroy();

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
	if ( !soft ) {
		storage.buffers.camera.destroy(true);
		storage.buffers.drawCommands.destroy(true);
		storage.buffers.lodMetadata.destroy(true);
		storage.buffers.instance.destroy(true);
		storage.buffers.addresses.destroy(true);
		storage.buffers.joint.destroy(true);
	#if UF_USE_VULKAN
		storage.buffers.jointPrevious.destroy(true);
	#endif
		storage.buffers.object.destroy(true);
		storage.tickCache.uploadedValid = false;
		storage.buffers.material.destroy(true);
		storage.buffers.texture.destroy(true);
		storage.buffers.light.destroy(true);
		storage.buffers.giPages.destroy(true);
		storage.buffers.giVoxels.destroy(true);
		storage.buffers.giRadiance.destroy(true);
		storage.buffers.giLattice.destroy(true);
		storage.buffers.giSurface.destroy(true);
		storage.buffers.giCascades.destroy(true);
		storage.buffers.giDynDraws.destroy(true);
		storage.buffers.giDynamic.destroy(true);
		storage.buffers.giLightMask.destroy(true);
		storage.buffers.giScreen.destroy(true);
		storage.buffers.ptHistory.destroy(true);
		storage.buffers.ptTemporal.destroy(true);
		storage.buffers.ptFilter.destroy(true);
		storage.buffers.ptAux.destroy(true);
		storage.buffers.ptEmitters.destroy(true);
		storage.buffers.giDynRadiance.destroy(true);
		storage.buffers.depthPyramid.destroy(true);
	}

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
void uf::graph::update( pod::Graph& graph ) {
	return update( graph, uf::physics::time::delta );
}
void uf::graph::update( pod::Graph& graph, float delta ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );

	// rebuild
	if ( storage.shouldRebind ) {
		for ( auto& node : graph.nodes ) {
			if ( !(0 <= node.mesh && node.mesh < graph.meshes.size()) ) continue;
			if ( !node.entity ) continue;

			auto& entity = node.entity->as<uf::Object>();

			if ( !entity.hasComponent<uf::renderer::Graphic>() ) continue;

			auto& graphic = entity.getComponent<uf::renderer::Graphic>();
			auto& mesh = storage.meshes.map[graph.meshes[node.mesh]];
			auto& primitives = storage.primitives.map[graph.primitives[node.mesh]];

			bindBuffers( graph, graphic, mesh );
			bindAddresses( graph, graphic, mesh, primitives );
		}
		//storage.shouldRebind = false;
	}

	// get last update time
	if ( graph.settings.stream.enabled && graph.settings.stream.hash != 0 && uf::physics::time::current - graph.settings.stream.lastUpdate > graph.settings.stream.every ) {
		graph.settings.stream.lastUpdate = uf::physics::time::current;
		uf::graph::reload( graph );
	}

	{ UF_PROFILE_ZONE("graph: animation");
		uf::graph::updateAnimation( graph, delta );
	}
}

uf::stl::string uf::graph::getMaterialName( pod::Graph& graph, size_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	if ( !(0 <= materialID && materialID < storage.materials.keys.size() ) ) return "";
	return storage.materials.keys[materialID];
}
pod::Material uf::graph::getMaterial( pod::Graph& graph, size_t materialID ) {
	auto& storage = uf::graph::getStorage( graph );
	auto key = uf::graph::getMaterialName( graph, materialID );
	return storage.materials.map[key];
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
