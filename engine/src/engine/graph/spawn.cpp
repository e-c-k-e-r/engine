// A node of a graph taken out of the scene and put back (see uf/engine/graph/spawn.h)

#include <uf/engine/graph/spawn.h>
#include <uf/engine/object/freeze.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/matrix.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/io/io.h>

#include <mutex>
#include <unordered_set>

#include "graph_internal.h"

namespace {
	void subtree( pod::Graph& graph, int32_t index, uf::stl::vector<int32_t>& out ) {
		if ( index < 0 || index >= (int32_t) graph.nodes.size() ) return;
		out.push_back( index );
		for ( int32_t child : graph.nodes[index].children ) if ( child != index ) subtree( graph, child, out );
	}
	bool flagged( pod::Graph& graph, int32_t index ) {
		return 0 <= index && index < (int32_t) graph.nodes.size() && graph.nodes[index].despawned;
	}
}

bool uf::graph::despawned( pod::Graph& graph, int32_t index ) {
	return flagged( graph, index );
}

size_t uf::graph::despawn( pod::Graph& graph, int32_t index ) {
	if ( graph.released || !graph.home ) return 0;
	uf::stl::vector<int32_t> nodes;
	subtree( graph, index, nodes );
	size_t had = 0;
	for ( int32_t node : nodes ) {
		had += graph.nodes[node].entity != NULL;
		graphdetail::releaseNode( graph, graph.nodes[node], false );
	}
	{
		std::unordered_set<uf::Entity*> owned;
		for ( int32_t node : nodes ) if ( graph.nodes[node].entity ) owned.insert( graph.nodes[node].entity );
		auto& scene = uf::scene::getCurrentScene();
		uf::Entity* controller = scene.getPlayer().getUid() != scene.getUid() ? &scene.getPlayer() : NULL;
		uf::stl::vector<uf::Entity*> survivors;
		for ( int32_t node : nodes ) {
			auto* top = graph.nodes[node].entity;
			if ( !top ) continue;
			top->process( [&]( uf::Entity* entity ) {
				if ( entity == top || owned.count( entity ) ) return;
				if ( entity == controller || uf::object::persists( entity->as<uf::Object>() ) ) survivors.push_back( entity );
			});
		}
		auto* root = graph.root.entity;
		for ( auto* survivor : survivors ) {
			bool below = false;
			for ( auto* above = survivor->hasParent() ? &survivor->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) below = std::find( survivors.begin(), survivors.end(), above ) != survivors.end();
			if ( below || !root || !survivor->hasComponent<pod::Transform<>>() || !root->hasComponent<pod::Transform<>>() ) continue;
			const auto world = uf::transform::model( survivor->getComponent<pod::Transform<>>(), true );
			root->moveChild( *survivor );
			auto& rootTransform = root->getComponent<pod::Transform<>>();
			auto& transform = survivor->getComponent<pod::Transform<>>();
			transform = uf::transform::fromMatrix( uf::matrix::inverse( uf::transform::model( rootTransform, true ) ) * world );
			transform.reference = &rootTransform;
		}
	}

	// what is sent to them while they are away is kept for them (uf::io); despawned before they go (what goes otherwise the game took out)
	for ( int32_t node : nodes ) if ( auto* entity = graph.nodes[node].entity ) uf::io::away( *entity );
	for ( int32_t node : nodes ) graph.nodes[node].despawned = true;
	// the entities that are not below another that goes (the ones below go with it)
	for ( int32_t node : nodes ) {
		auto* entity = graph.nodes[node].entity;
		if ( !entity ) continue;
		bool below = false;
		for ( auto* above = entity->hasParent() ? &entity->getParent() : nullptr; above && !below; above = above->hasParent() ? &above->getParent() : nullptr ) {
			for ( int32_t other : nodes ) if ( other != node && graph.nodes[other].entity == above ) { below = true; break; }
		}
		if ( !below ) entity->queueDeletion();
	}
	for ( int32_t node : nodes ) {
		graph.nodes[node].entity = NULL;
		graph.nodes[node].despawned = true;
	}
	return had;
}

size_t uf::graph::spawn( pod::Graph& graph, int32_t index ) {
	if ( graph.released || !graph.home || !flagged( graph, index ) ) return 0;
	// topmost despawned node is made a child of its parent's entity, with what is below it
	while ( graph.nodes[index].parent >= 0 && graph.nodes[index].parent != index && flagged( graph, graph.nodes[index].parent ) ) index = graph.nodes[index].parent;
	auto& node = graph.nodes[index];
	uf::Object* parent = NULL;
	if ( node.parent >= 0 && node.parent < (int32_t) graph.nodes.size() && node.parent != index && graph.nodes[node.parent].entity ) parent = &graph.nodes[node.parent].entity->as<uf::Object>();
	else if ( graph.root.entity ) parent = &graph.root.entity->as<uf::Object>();
	if ( !parent ) return 0;

	auto& storage = uf::graph::getStorage( graph );
	uf::stl::vector<int32_t> nodes;
	subtree( graph, index, nodes );
	{
		std::lock_guard<std::mutex> lock( *storage.mutex );
		uf::graph::process( graph, index, *parent );
	}
	size_t made = 0;
	if ( node.entity ) {
		node.entity->process( []( uf::Entity* entity ) { if ( !entity->isValid() ) entity->initialize(); } );
	}
	for ( int32_t each : nodes ) {
		auto& n = graph.nodes[each];
		n.despawned = false;
		if ( !n.entity ) continue;
		++made;
		if ( 0 <= n.mesh && n.mesh < (int32_t) graph.primitives.size() ) {
			uf::graph::touch( storage, graph.primitives[n.mesh] );
			uf::graph::reload( graph, n );
		}
	}
	storage.stale = true;
	uf::renderer::states::rebuild = true;
	uf::scene::getCurrentScene().invalidateGraph();
	return made;
}
