// graph entry points of the frame: initialize, tick, render

#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>
#include "../ext/baking/behavior.h"

#include "graph_internal.h"

using namespace graphdetail;

// to-do: fix LOD1+ breaking

size_t uf::graph::initialBufferElements = 1024;

uint32_t uf::graph::storageMode = pod::Graph::Storage::SCENE;
pod::Graph::Storage uf::graph::globalStorage;

void uf::graph::initialize( pod::Graph& graph ) {
	// its baker's settings: what its description's `baking` says (read into its table, kept on its root entity whether it is baked or not: its entity's
	// `graph.baking.*`), its pages as many as its draws have; baked: its baker is bound to it
	{
		if ( graph.settings.baking.active ) uf::instantiator::bind( "BakingBehavior", *graph.root.entity );
		uf::Serializer said;
		auto& baking = said["baking"];
		baking = graph.metadata.contains( "baking" ) && ext::json::isObject( graph.metadata["baking"] ) ? graph.metadata["baking"] : ext::json::object();
		baking["root"] = uf::io::directory( graph.name );
		baking["layers"] = graph.settings.baking.layers;
		auto& baker = graph.root.entity->getComponent<ext::BakingBehavior::Metadata>();
		uf::description::read( said, baker );
		baker.loaded();
	}

	if ( !graph.root.entity->isValid() ) graph.root.entity->initialize();
	graph.root.entity->process([&]( uf::Entity* entity ) {
		if ( !entity->isValid() ) entity->initialize();
	});

	// a skinned, meshed node's body as its delta says it, else its graph's: a ragdoll
	for ( size_t index = 0; index < graph.nodes.size(); ++index ) {
		auto& node = graph.nodes[index];
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		const auto& delta = uf::graph::deltaOf( graph, "nodes", (int32_t) index );
		const auto& over = ext::json::isObject( delta ) && delta.contains( "metadata" ) ? delta["metadata"] : delta;
		const auto& physics = ext::json::isObject( over ) && over.contains( "physics" ) && ext::json::isObject( over["physics"] ) ? over["physics"] : graph.settings.physics;
		if ( ext::json::isObject( physics ) && physics.contains( "ragdoll" ) && physics["ragdoll"].as<bool>( false ) ) {
			uf::graph::rigRagdoll( graph, node );
		}
	}

	auto& scene = uf::scene::getCurrentScene();
	scene.invalidateGraph();
}

namespace {
	void wakeGraphs( pod::Graph::Storage& storage ) {
		auto graph = uf::scene::getCurrentScene().getGraph();
		for ( auto* entity : graph ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			if ( &uf::graph::getStorage( entity->getComponent<pod::Graph>() ) == &storage ) entity->wake();
		}
	}
}

#if !UF_ENV_DREAMCAST
namespace {
	// `engine.scenes.gi.reach` makes the static grid follow the eye, the world ring tells it, else it's saved once
	void followEye( uf::Scene& scene ) {
		if ( !uf::renderer::caps().gi || uf::gi::reach() <= 0.0f ) return;
		static uf::stl::unordered_map<uint32_t, std::pair<size_t, bool>> known;
		auto& controller = scene.getController();
		if ( !controller.hasComponent<pod::Transform<>>() ) return;
		const pod::Vector3f eye = uf::transform::flatten( controller.getComponent<pod::Transform<>>() ).position;
		for ( auto entity : scene.getGraph() ) {
			if ( !entity->hasComponent<pod::Graph>() ) continue;
			auto& graph = entity->getComponent<pod::Graph>();
			if ( graph.nodes.empty() || graph.released ) continue;
			auto& seen = known[uf::graph::tokenOf( graph )];
			if ( seen.first != graph.nodes.size() ) {
				seen.first = graph.nodes.size(); seen.second = false;
				for ( auto& node : graph.nodes ) if ( 0 <= node.mesh && uf::graph::isStaticWorld( node ) ) { seen.second = true; break; }
			}
			if ( !seen.second ) continue;
			pod::Vector3f at = eye;
			if ( entity->hasComponent<pod::Transform<>>() ) at = at - uf::transform::flatten( entity->getComponent<pod::Transform<>>() ).position;
			uf::gi::follow( graph, at );
		}
	}
}
#endif

void uf::graph::tick() {
	auto& scene = uf::scene::getCurrentScene();
#if !UF_ENV_DREAMCAST
	followEye( scene );
#endif

	return uf::graph::tick( scene ); // (the scene's storage, the one there is)
}
void uf::graph::tick( uf::Object& object ) {
	auto& storage = uf::graph::getStorage( object );
	// no graph component check, the scene ticks the shared storage
	storage.shouldRebind = uf::graph::tick( storage );
	if ( storage.shouldRebind ) ::wakeGraphs( storage );
}

void uf::graph::update( pod::Graph& graph ) {
	return update( graph, uf::physics::time::delta );
}
void uf::graph::update( pod::Graph& graph, float delta ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );

	// get last update time
	if ( graph.settings.stream.enabled && graph.settings.stream.hash != 0 && uf::time::current - graph.settings.stream.lastUpdate > graph.settings.stream.every ) {
		graph.settings.stream.lastUpdate = uf::time::current;
		uf::graph::reload( graph );
	}

	{ UF_PROFILE_ZONE("graph: animation");
		uf::graph::updateAnimation( graph, delta );
	}
}
