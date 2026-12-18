// a graph or node given back to its storage, shared things go with the last user, holes are left

#include <uf/engine/graph/graph.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/object/behavior.h>
#include <uf/utils/memory/unordered_set.h>

#include <atomic>
#include <mutex>
#include <unordered_map>

#include "graph_internal.h"

using namespace graphdetail;

namespace {
	std::mutex pendingMutex;
	uf::stl::unordered_map<pod::Graph::Storage*, uf::stl::vector<uf::stl::string>>& pending() {
		static auto* map = new uf::stl::unordered_map<pod::Graph::Storage*, uf::stl::vector<uf::stl::string>>;
		return *map;
	}

	bool markedForDeletion( uf::Entity* entity ) {
		auto* object = static_cast<uf::Object*>( entity );
		return object->hasComponent<uf::ObjectBehavior::Metadata>() && object->getComponent<uf::ObjectBehavior::Metadata>().system.markedForDeletion;
	}

	// graph that has an entity as a node, and the node
	bool nodeOf( uf::Object* entity, pod::Graph*& graph, pod::Node*& node ) {
		for ( uf::Object* e = entity; e; e = e->hasParent() ? &e->getParent() : nullptr ) {
			if ( !e->hasComponent<pod::Graph>() ) continue;
			auto& candidate = e->getComponent<pod::Graph>();
			for ( auto& n : candidate.nodes ) {
				if ( n.entity != entity ) continue;
				graph = &candidate; node = &n;
				return true;
			}
		}
		return false;
	}

	template<typename Map, typename Before>
	void giveBack( Map& map, const uf::stl::vector<uf::stl::string>& names, Before&& before ) {
		for ( auto& name : names ) {
			if ( !map.unshare( name ) ) continue;
			auto found = map.map.find( name );
			if ( found == map.map.end() ) continue;
			map.erase( name, before( name, found->second ) );
		}
	}
	template<typename Map>
	void giveBack( Map& map, const uf::stl::vector<uf::stl::string>& names ) {
		using T = typename decltype( Map::map )::mapped_type;
		giveBack( map, names, []( const uf::stl::string&, T& ) { return T{}; } );
	}

	// gives back the objects of a graph (or of the one given): entities, joints, instances in the draws
	// draws that the first object of is left with others are put in `orphaned`; returns how many, storage is locked
	size_t giveBackObjects( pod::Graph& graph, pod::Graph::Storage& storage, pod::Node* only, uf::stl::vector<uf::stl::string>& orphaned ) {
		uf::stl::unordered_set<uint32_t> objects;
		uf::stl::vector<uint32_t> inOrder;
		for ( auto& node : graph.nodes ) {
			if ( only && &node != only ) continue;
			if ( node.object < 0 ) continue;
			auto found = storage.entities.map.find( keyedID( node.object ) );
			if ( found == storage.entities.map.end() || found->second != node.entity ) continue;
			objects.insert( node.object );
			inOrder.emplace_back( node.object );
		}
		if ( inOrder.empty() ) return 0;

		// their instances in the draws, whole per object
		for ( auto& name : graph.primitives ) {
			auto found = storage.instances.map.find( name );
			if ( found == storage.instances.map.end() ) continue;
			auto& rows = found->second;
			const bool ownerGoes = !rows.empty() && objects.count( rows.front().objectID ) > 0;
			const size_t before = rows.size();
			std::erase_if( rows, [&]( const pod::Instance& row ) { return objects.count( row.objectID ) > 0; } );
			if ( rows.size() != before ) uf::graph::touch( storage, name );
			if ( ownerGoes && !rows.empty() ) orphaned.emplace_back( name );
		}

		for ( auto& node : graph.nodes ) if ( ( !only || &node == only ) && node.object >= 0 && objects.count( node.object ) > 0 ) node.object = OBJECT_GIVEN_BACK;
		for ( auto id : inOrder ) {
			const auto key = keyedID( id );
			storage.entities.erase( key );
			storage.objects.erase( key );
			auto joints = storage.joints.map.find( key );
			// the room of its joints stays as large as it was, the skins after are placed by the sum before them
			if ( joints != storage.joints.map.end() ) storage.joints.erase( key, uf::stl::vector<pod::Matrix4f>( joints->second.size(), uf::matrix::identity() ) );
			storage.ambientFollowers.erase( key );
		}
		if ( storage.drawLayout.layout ) for ( auto id : inOrder ) storage.drawLayout.layout->hidden.erase( (uint32_t) id );
		storage.stale = true;
		return inOrder.size();
	}

	size_t forgetLightLevels( pod::LightLayers& lights ) {
		const size_t before = lights.levels.size();
		if ( lights.atlases.empty() ) {
			lights.levels.clear(); lights.changed.clear(); lights.presetStyles = false;
			return before;
		}
		uf::stl::unordered_set<int32_t> used;
		for ( auto& pair : lights.atlases ) for ( auto& tile : pair.second ) for ( auto& layer : tile.layers ) used.insert( layer.id );
		std::erase_if( lights.levels, [&]( const auto& pair ) { return used.count( pair.first ) == 0; } );
		std::erase_if( lights.changed, [&]( int32_t id ) { return used.count( id ) == 0; } );
		return before - lights.levels.size();
	}

	void queueHandOver( pod::Graph::Storage& storage, const uf::stl::vector<uf::stl::string>& names ) {
		if ( names.empty() ) return;
		std::lock_guard<std::mutex> lock( pendingMutex );
		auto& list = pending()[&storage];
		for ( auto& name : names ) if ( std::find( list.begin(), list.end(), name ) == list.end() ) list.emplace_back( name );
	}
}

uint32_t uf::graph::tokenOf( pod::Graph& graph ) {
	static std::atomic<uint32_t> last{ 0 };
	if ( graph.token == 0 ) graph.token = ++last;
	return graph.token;
}

bool uf::graph::release( pod::Graph& graph ) {
	if ( graph.released || !graph.home ) return false;
	auto alive = graph.homeAlive.lock();
	if ( !alive ) return false;
	graph.released = true;
	graph.source.reset();
	auto& storage = *graph.home;

	uf::stl::vector<uf::stl::string> orphaned;
	size_t given = 0, probes = 0, slices = 0, levels = 0;
	{
		std::lock_guard<std::mutex> lock( *alive );
		given = giveBackObjects( graph, storage, NULL, orphaned );

		// what it named
		giveBack( storage.materials, graph.materials );
		giveBack( storage.textures, graph.textures );
		giveBack( storage.samplers, graph.samplers );
		giveBack( storage.skins, graph.skins );
		giveBack( storage.animations, graph.animations );
		giveBack( storage.meshes, graph.meshes, [&]( const uf::stl::string& name, uf::Mesh& mesh ) {
			auto& meshIds = graphdetail::layoutOf( storage ).meshIds;
			if ( auto id = meshIds.find( name ); id != meshIds.end() ) { uf::renderer::destroyMesh( id->second ); meshIds.erase( id ); } // (its drawables went with their entities)
			mesh.destroy(); storage.bvhs.erase( name ); return uf::Mesh{};
		} );
		giveBack( storage.meshes, graph.colliders, [&]( const uf::stl::string& name, uf::Mesh& mesh ) { mesh.destroy(); storage.bvhs.erase( name ); return uf::Mesh{}; } );
		giveBack( storage.primitives, graph.primitives );
		for ( auto& name : graph.primitives ) {
			auto found = storage.instances.map.find( name );
			if ( found != storage.instances.map.end() && found->second.empty() ) storage.instances.erase( name );
		}
		// a removed image leaves the empty texture of its kind, so later slots keep their place
		giveBack( storage.images, graph.images, [&]( const uf::stl::string&, pod::ImageTexture& image ) {
			uf::renderer::destroyTexture( image.texture );
			image.data.clear();
			pod::ImageTexture hole;
			hole.kind = image.kind;
			return hole;
		} );
		size_t layered = 0;
		for ( auto& name : graph.images ) {
			if ( storage.images.map.count( name ) > 0 ) continue;
			layered += storage.lightLayers.atlases.erase( name );
			storage.atlases.erase( name );
		}
		if ( !storage.sky.empty() && storage.images.map.count( storage.sky ) == 0 ) storage.sky.clear();

		// what it made that the storage has no name for: tagged with its token
		probes = storage.ambientProbes.remove( graph.token );
		if ( layered > 0 ) levels = forgetLightLevels( storage.lightLayers );
	#if !UF_ENV_DREAMCAST
		slices = uf::gi::dropSlices( storage, graph.token );
		if ( probes > 0 ) uf::gi::fieldTouched();
	#endif

		storage.stale = true;
	}
	uf::renderer::states::rebuild = true;
	queueHandOver( storage, orphaned );
	UF_MSG_DEBUG_IN( Graph, "Released {}: {} of {} nodes' objects, {} draws that others are in still, {} ambient probes, {} slices of the static grid, {} levels of lightmap lights", graph.name, given, graph.nodes.size(), orphaned.size(), probes, slices, levels );
	return true;
}

bool graphdetail::releaseNode( pod::Graph& graph, pod::Node& node, bool say ) {
	if ( graph.released || !graph.home ) return false;
	auto alive = graph.homeAlive.lock();
	if ( !alive ) return false;
	uf::stl::vector<uf::stl::string> orphaned;
	size_t given = 0, slices = 0;
	{
		std::lock_guard<std::mutex> lock( *alive );
		given = giveBackObjects( graph, *graph.home, &node, orphaned );
	#if !UF_ENV_DREAMCAST
		if ( given > 0 ) slices = uf::gi::dropSlices( *graph.home, graph.token, node.index );
	#endif
	}
	if ( given == 0 ) return false;
	uf::renderer::states::rebuild = true;
	queueHandOver( *graph.home, orphaned );
	if ( say ) UF_MSG_DEBUG_IN( Graph, "Released the object of {} of {}, {} draws that others are in still, {} slices of the static grid", node.name, graph.name, orphaned.size(), slices );
	return true;
}

bool uf::graph::release( pod::Graph& graph, pod::Node& node ) {
	return graphdetail::releaseNode( graph, node, true );
}

bool uf::graph::release( uf::Object& entity ) {
	bool gone = false;
	if ( entity.hasComponent<pod::Graph>() ) gone = uf::graph::release( entity.getComponent<pod::Graph>() );
	pod::Graph* graph = NULL; pod::Node* node = NULL;
	if ( ::nodeOf( &entity, graph, node ) ) {
		gone = uf::graph::release( *graph, *node ) || gone;
		node->entity = NULL; // (it goes: what reads its node, a despawn, an update, reads none, not one freed a frame later)
		if ( !node->despawned && !graph->released ) node->gone = true; // (not its region let go of: the game took it out, and it stays out)
	}
	return gone;
}

namespace graphdetail {
	void handOverPending( pod::Graph::Storage& storage ) {
		uf::stl::vector<uf::stl::string> names;
		{
			std::lock_guard<std::mutex> lock( pendingMutex );
			auto found = pending().find( &storage );
			if ( found == pending().end() ) return;
			names = std::move( found->second );
			pending().erase( found );
		}
		for ( auto& name : names ) {
			// the first object of the draw whose entity stays, the draw is made from its entity (see reload)
			pod::Graph* other = NULL; pod::Node* node = NULL;
			{
				std::lock_guard<std::mutex> lock( *storage.mutex );
				auto rows = storage.instances.map.find( name );
				if ( rows == storage.instances.map.end() || rows->second.empty() ) continue;
				auto entity = storage.entities.map.find( keyedID( rows->second.front().objectID ) );
				if ( entity == storage.entities.map.end() || !entity->second || markedForDeletion( entity->second ) ) continue;
				if ( !::nodeOf( static_cast<uf::Object*>( entity->second ), other, node ) || other->home != &storage ) { other = NULL; node = NULL; }
			}
			if ( !other ) {
				UF_MSG_DEBUG_IN( Graph, "The draw of {} has no entity of a graph to be made from, after what drew it went", name );
				continue;
			}
			UF_MSG_DEBUG_IN( Graph, "The draw of {} is made from {} now", name, node->name );
			uf::graph::reload( *other, *node );
		}
	}
	void forgetPending( pod::Graph::Storage& storage ) {
		std::lock_guard<std::mutex> lock( pendingMutex );
		pending().erase( &storage );
	}
	size_t pendingHandOvers( pod::Graph::Storage& storage ) {
		std::lock_guard<std::mutex> lock( pendingMutex );
		auto found = pending().find( &storage );
		return found == pending().end() ? 0 : found->second.size();
	}
}
