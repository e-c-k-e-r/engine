// graph entry points of the frame: initialize, tick, render

#include <uf/engine/graph/graph.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/graph/residency.h>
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

#include "graph_internal.h"

using namespace graphdetail;

// to-do: fix LOD1+ breaking

size_t uf::graph::initialBufferElements = 1024;

uint32_t uf::graph::storageMode = pod::Graph::Storage::SCENE;
pod::Graph::Storage uf::graph::globalStorage;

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
		if ( ext::json::isNull( tag["physics"] ) ) tag["physics"] = graphMetadataJson["physics"];
		if ( tag["physics"]["ragdoll"].as<bool>(false) ) {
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

#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
namespace {
	// `engine.scenes.gi.reach` makes the static grid follow the eye, the world ring tells it, else it's saved once
	void followEye( uf::Scene& scene ) {
		if ( uf::gi::reach() <= 0.0f ) return;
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
#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
	followEye( scene );
#endif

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
	// no graph component check, the scene ticks the shared storage
	storage.shouldRebind = uf::graph::tick( storage );
	if ( storage.shouldRebind ) ::wakeGraphs( storage );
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
	// previous frame's eye in the fifth view, for culling against its depth, none on the first frames and cuts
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
			else { slot.view = pod::Matrix4f{}; slot.projection = pod::Matrix4f{}; } // all zeros: the shader takes it for none
		}
	}
	{ const float time[4] = { float( uf::physics::time::current ), uf::physics::time::delta, float( uf::time::frame & 0xFFFFFF ), 0.0f }; if ( storage.buffers.time.buffer ) storage.buffers.time.update( (const void*) time, sizeof(time) ); }
	if ( renderMode->hasBuffer("camera") ) {
		auto& buffer = renderMode->getBuffer("camera");
		buffer.update( (const void*) &viewport, sizeof(pod::Camera::Viewports) );
	} else
#endif
		storage.buffers.camera.update( (const void*) &viewport, sizeof(pod::Camera::Viewports) );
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
	if ( graph.settings.stream.enabled && graph.settings.stream.hash != 0 && uf::time::current - graph.settings.stream.lastUpdate > graph.settings.stream.every ) {
		graph.settings.stream.lastUpdate = uf::time::current;
		uf::graph::reload( graph );
	}

	{ UF_PROFILE_ZONE("graph: animation");
		uf::graph::updateAnimation( graph, delta );
	}
}
