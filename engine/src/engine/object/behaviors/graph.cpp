#include <uf/engine/object/behaviors/graph.h>
#include <uf/engine/description/description.h>

#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/string/hash.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/debug/draw.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/object/behavior.h>
#include <limits>
#include <mutex>


UF_BEHAVIOR_REGISTER_CPP(uf::GraphBehavior)
UF_BEHAVIOR_TRAITS_CPP(uf::GraphBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void uf::GraphBehavior::initialize( uf::Object& self ) {	
	// (its graph's settings are its properties: `graph.*`, bound below, a change of one makes again what it is made into)
	this->addHook( "animation:Set.%UID%", [&](ext::json::Value& json){
		auto name = json["name"].as<uf::stl::string>();
		auto loop = json["loop"].as<bool>();
		auto speed = json["speed"].as<float>();

		pod::payloads::QueueAnimationPayload payload;
		payload.name = name;
		payload.loop = loop;
		payload.speed = speed;
		this->callHook( "animation:Set.%UID%", payload );
	});
	this->addHook( "animation:Set.%UID%", [&](pod::payloads::QueueAnimationPayload& payload){

		if ( !this->hasComponent<pod::Graph>() ) return;
		auto& graph = this->getComponent<pod::Graph>();

		graph.settings.animations.loop = payload.loop;
		uf::graph::animate( graph, payload.name, payload.speed );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::GRAPH ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );
		auto& graph = payload.asComponent ? this->getComponent<pod::Graph>() : uf::asset::get<pod::Graph>( payload );

		if ( !payload.asComponent ) {
			auto userdata = uf::asset::release( payload.filename );
			this->moveComponent<pod::Graph>( userdata );
		}

		// bind graph's root entity to self if different
		if ( graph.root.entity && graph.root.entity != this ) {
			//UF_MSG_DEBUG("binding root transform to self");
			auto& transform = this->getComponent<pod::Transform<>>();
			auto& root = *graph.root.entity;
			root.getComponent<pod::Transform<>>().reference = &transform;
			this->addChild(root.as<uf::Entity>());
		}

		uf::graph::initialize( graph );

		// a box of no size given: its model's, now that it is in (and the model's own mass, asked for and said)
		if ( uf::ObjectBehavior::fitsItsModel( self ) ) {
			const auto bounds = uf::graph::bounds( graph, uf::matrix::inverse( uf::transform::model( this->getComponent<pod::Transform<>>(), true ) ) ); // (in its own space)
			auto& physics = this->getComponent<uf::ObjectBehavior::Metadata>().physics;
			if ( bounds.min.x <= bounds.max.x ) {
				physics.center = ( bounds.min + bounds.max ) * 0.5f;
				physics.extent = ( bounds.max - bounds.min ) * 0.5f;
				physics.min = bounds.min;
				physics.max = bounds.max;
			}
			if ( physics.modelMass ) {
				float mass = 0.0f; // (a Source model says it: its header's)
				for ( const auto& [ name, model ] : graph.made.models ) mass += model.mass;
				if ( mass > 0.0f ) physics.mass = mass;
			}
			uf::ObjectBehavior::body( self );
		}

		// what it is said to play
		const auto& said = graph.settings.animations.said;
		if ( uf::graph::skinned( graph ) && !said.animation.empty() ) uf::graph::animate( graph, said.animation, said.speed );
	});
}
void uf::GraphBehavior::destroy( uf::Object& self ) {}
void uf::GraphBehavior::tick( uf::Object& self ) {
	const auto token = this->wakeToken();
	this->stayAwake( uf::scene::SLEEP_GRAPH );
	if ( !this->hasComponent<pod::Graph>() ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& graph = this->getComponent<pod::Graph>();
	if ( !graph.root.entity || !graph.root.entity->isValid() ) return; // not ready: looks again next frame
	if ( !graph.settings.debug.drawArmature ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& storage = uf::graph::getStorage( graph );
	for ( auto& node : graph.nodes ) {
		if ( node.skin < 0 || node.mesh < 0 ) continue;
		auto bones = uf::graph::collectBones( graph, node );
		auto bounds = uf::graph::obbFromSkin( graph, node );
		auto& skinName = graph.skins[node.skin];
		auto& skin = storage.skins[skinName];
		for ( auto bone : bones ) {
			bone.start = uf::transform::apply( transform, bone.start );
			bone.end = uf::transform::apply( transform, bone.end );

			uf::debug::drawLine( bone.start, bone.end, pod::Vector4f{ 0, 1, 0, 1 } );
		}
		for ( auto i = 0; i < skin.joints.size(); ++i ) {
			auto nodeID = skin.joints[i];
			auto& obb = bounds[i];
			auto& bone = bones[nodeID];
			if ( obb.extent.x < 0 ) continue;
			auto bindMatrix = uf::matrix::inverse( skin.inverseBindMatrices[i] );
			auto modelMatrix = uf::transform::model( transform );
			auto finalMatrix = modelMatrix * bindMatrix;
			auto t = uf::transform::fromMatrix( finalMatrix );
			uf::debug::drawShape( obb, t );
		}
	}
}
void uf::GraphBehavior::render( uf::Object& self ) {}
#undef this
// the scene skips this tick while it is asleep (uf::scene::registerSleeper)
static uf::StaticInitialization GraphBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::GraphBehavior::tick, uf::scene::SLEEP_GRAPH ); } );

namespace {
	// its graph's settings, at its entity's paths (`graph.renderer.skinned`)
	const uf::property::Table& entityTable() { static const auto table = uf::property::prefixed( pod::Graph::Settings::properties(), "graph", "graph" ); return table; }
	// what its graph's import and export are told (`graph.baking.unwrap.padding`, `graph.exporter.pack`: read as it is loaded, not written back)
	const uf::property::Table& importerTable() { static const auto table = uf::property::prefixed( pod::Graph::Importer::properties(), "graph", "importer" ); return table; }
	const uf::property::Table& exporterTable() { static const auto table = uf::property::prefixed( uf::graph::Exporter::ofGraph(), "graph", "exporter" ); return table; }
	// what an older file says, as the importer's table reads it: a model's animations as a name or a list of them (its sequences)
	void upgrade( ext::json::Value& json ) {
		if ( !json.is_object() || !json.contains( "graph" ) || !json["graph"].is_object() || !json["graph"].contains( "valve" ) || !json["graph"]["valve"].is_object() ) return;
		auto& valve = json["graph"]["valve"];
		if ( !valve.contains( "animations" ) ) return;
		auto& animations = valve["animations"];
		if ( !animations.is_string() && !animations.is_array() ) return;
		if ( !valve.contains( "sequences" ) ) {
			if ( animations.is_string() ) valve["sequences"].emplace_back( animations );
			else valve["sequences"] = animations;
		}
		( (ext::json::base_value&) valve ).erase( "animations" );
	}
	// what a change of one makes again: its drawables, its rig, what it plays, its tick
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		using Settings = pod::Graph::Settings;
		if ( !self.hasComponent<pod::Graph>() ) return;
		auto& graph = self.getComponent<pod::Graph>();
		auto& settings = graph.settings;
		const auto changes = property.changes;
		if ( changes & Settings::BAKE ) settings.baking.active = settings.baking.enabled; // (said now: whatever its lightmaps made it)
		if ( changes & Settings::RIG ) graph.rig.stale = true;
		if ( changes & ( Settings::REDRAW | Settings::BAKE ) ) uf::graph::redraw( graph );
		const auto& said = settings.animations.said;
		if ( ( changes & ( Settings::SKIN | Settings::ANIMATE ) ) && uf::graph::skinned( graph ) && !said.animation.empty() ) {
			uf::graph::animate( graph, said.animation, said.speed );
			settings.animations.speed = said.speed; // (what plays already is not played again: only its speed is set)
		}
		if ( changes & ( Settings::WAKE | Settings::RIG | Settings::ANIMATE ) ) self.wake();
	}
	// (a graph's description, made of its model too: not what a record of its entity keeps)
	uf::property::Binding unrecorded( uf::property::Binding binding ) { binding.recorded = false; return binding; }
	static uf::StaticInitialization graphProperties( []{
		uf::property::bind( ::unrecorded( { &::entityTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().settings : nullptr; }, ::changed } ) );
		uf::property::bind( ::unrecorded( { &::importerTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().importer : nullptr; }, nullptr, ::upgrade } ) );
		uf::property::bind( ::unrecorded( { &::exporterTable(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<pod::Graph>() ? (void*) &entity.getComponent<pod::Graph>().exporter : nullptr; }, nullptr } ) );
	} );
}