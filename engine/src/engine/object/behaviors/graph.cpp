#include <uf/engine/object/behaviors/graph.h>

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

namespace {
	// its model's bounds in its own space: every mesh node's, through the node's place
	pod::AABB boundsOf( uf::Object& self, pod::Graph& graph ) {
		constexpr float big = std::numeric_limits<float>::max();
		pod::AABB out{ .min = { big, big, big }, .max = { -big, -big, -big } };
		auto& storage = uf::graph::getStorage( graph );
		const auto toSelf = uf::matrix::inverse( uf::transform::model( self.getComponent<pod::Transform<>>(), true ) );
		std::lock_guard<std::mutex> lock( *storage.mutex );
		for ( auto& node : graph.nodes ) {
			if ( node.mesh < 0 || node.mesh >= (int32_t) graph.primitives.size() || !node.entity ) continue;
			auto found = storage.primitives.map.find( graph.primitives[node.mesh] );
			if ( found == storage.primitives.map.end() ) continue;
			const auto into = uf::matrix::multiply( toSelf, uf::transform::model( node.entity->getComponent<pod::Transform<>>(), true ) );
			for ( const auto& primitive : found->second ) {
				const auto& b = primitive.instance.bounds;
				if ( b.min.x > b.max.x ) continue;
				for ( int i = 0; i < 8; ++i ) {
					const auto p = uf::matrix::multiply( into, pod::Vector3f{ i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z } );
					out.min = uf::vector::min( out.min, p ); out.max = uf::vector::max( out.max, p );
				}
			}
		}
		return out;
	}
}

UF_BEHAVIOR_REGISTER_CPP(uf::GraphBehavior)
UF_BEHAVIOR_TRAITS_CPP(uf::GraphBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void uf::GraphBehavior::initialize( uf::Object& self ) {	
	auto& metadata = this->getComponent<uf::Serializer>();
	// a change to its metadata's `graph`: the graph has its own copy (made at its load), so what changed is put there too, and what is made from it made
	// again (its flags, its rig, its animation)
	this->addHook( "object:MetadataChanged.%UID%", [&]( ext::json::Value& payload ){
		auto& path = payload["path"];
		if ( !this->hasComponent<pod::Graph>() || path.size() < 2 || path[0].as<uf::stl::string>( "" ) != "graph" ) return;
		auto& graph = this->getComponent<pod::Graph>();
		const ext::json::Value* from = &(const ext::json::Value&) metadata;
		ext::json::Value* to = &graph.metadata;
		for ( size_t i = 0; i < path.size(); ++i ) {
			const auto key = path[i].as<uf::stl::string>( "" );
			if ( !from->contains( key ) ) return;
			from = &(*from)[key];
			if ( i > 0 ) to = &(*to)[key];
		}
		*to = *from;
		uf::graph::metadataChanged( graph );
		const auto second = path[1].as<uf::stl::string>( "" );
		if ( second == "renderer" || second == "shaders" ) uf::graph::redraw( graph ); // (not `baking`: a bake of draws made again after the load faults the GPU; a bake is asked for as the scene loads, uf::graph::requestBake)
		if ( path[1].as<uf::stl::string>( "" ) == "animations" && graph.metadata["renderer"]["skinned"].as<bool>() ) {
			uf::graph::animate( graph, graph.metadata["animations"]["animation"].as<uf::stl::string>(), graph.metadata["animations"]["speed"].as<float>( 1.0f ) );
		}
	});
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
			const auto bounds = ::boundsOf( self, graph );
			auto& physics = metadata["physics"];
			if ( bounds.min.x <= bounds.max.x ) {
				physics["center"] = uf::vector::encode( ( bounds.min + bounds.max ) * 0.5f );
				physics["extent"] = uf::vector::encode( ( bounds.max - bounds.min ) * 0.5f );
				physics["min"] = uf::vector::encode( bounds.min );
				physics["max"] = uf::vector::encode( bounds.max );
			}
			if ( physics["model mass"].as<bool>( false ) ) {
				float mass = 0.0f; // (a Source model says it: its header's)
				ext::json::forEach( graph.metadata["valve"]["models"], [&]( const uf::stl::string&, const ext::json::Value& model ) { mass += model["mass"].as<float>( 0.0f ); } );
				if ( mass > 0.0f ) physics["mass"] = mass;
			}
			uf::ObjectBehavior::body( self );
		}

		if ( graph.metadata["renderer"]["skinned"].as<bool>() ) {
			if ( ext::json::isObject( metadata["graph"]["animations"] ) ) {
				uf::graph::animate( graph, metadata["graph"]["animations"]["animation"].as<uf::stl::string>(), metadata["graph"]["animations"]["speed"].as<float>( 1.0f ) );
			}
		}
	});
}
void uf::GraphBehavior::destroy( uf::Object& self ) {}
void uf::GraphBehavior::tick( uf::Object& self ) {
	const auto token = this->wakeToken();
	this->stayAwake( uf::scene::SLEEP_GRAPH );
	if ( !this->hasComponent<pod::Graph>() ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
	auto& graph = this->getComponent<pod::Graph>();
	if ( !graph.root.entity || !graph.root.entity->isValid() ) return; // not ready: looks again next frame
	if ( !uf::graph::flags( graph ).drawArmature ) return this->sleepAt( uf::scene::SLEEP_GRAPH, token );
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
void uf::GraphBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {}
void uf::GraphBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {}
#undef this
// the scene skips this tick while it is asleep (uf::scene::registerSleeper)
static uf::StaticInitialization GraphBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::GraphBehavior::tick, uf::scene::SLEEP_GRAPH ); } );