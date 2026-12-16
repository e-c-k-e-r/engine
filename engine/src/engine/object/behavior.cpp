#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/time/time.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/material.h>
#include <uf/utils/camera/camera.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/behaviors/graph.h>
#include <uf/utils/singletons/pre_main.h>

UF_BEHAVIOR_ENTITY_CPP_BEGIN(uf::Object)
UF_BEHAVIOR_TRAITS_CPP(uf::ObjectBehavior, ticks = true, renders = false, thread = "") // segfaults @  engine/src/ext/lua/lua.cpp:298 `auto result = state.safe_script_file( s.file, s.env, sol::script_pass_on_error );`
#define this (&self)
void uf::ObjectBehavior::initialize( uf::Object& self ) {
	if ( !this->isValid() ) this->setUid();

	auto& scene = uf::scene::getCurrentScene();
//	auto& assetLoader = scene.getComponent<uf::asset>();
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	auto& transform = this->getComponent<pod::Transform<>>();

	// 
	{
		size_t assets = metadataJson["system"]["assets"].size();
		
		if ( metadata.system.load.ignore ) assets = 0;

		metadata.system.load.progress = 0;
		metadata.system.load.total = assets;

		if ( assets == 0 )  {
			auto& parent = this->getParent().as<uf::Object>();

			pod::payloads::assetLoad payload;
			payload.object = this->resolvable<>();
			parent.lazyCallHook("asset:Parsed.%UID%", payload);
		}
	}

	this->addHook( "object:TransformReferenceController.%UID%", [&](ext::json::Value& json){
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& controller = scene.getPlayer();
		if ( json["target"].as<uf::stl::string>() == "camera" ) {
			auto& camera = controller.getComponent<uf::Camera>();
			transform.reference = &camera.getTransform();
		} else {
			transform.reference = &controller.getComponent<pod::Transform<>>();
		}
	});
	this->addHook( "object:Reload.%UID%", [&](ext::json::Value& json){
		this->callHook("object:Deserialize.%UID%", json);
	});
	this->addHook( "object:Deserialize.%UID%", [&](ext::json::Value& json){	
		if ( ext::json::isNull( json ) ) return;

		if ( json["type"].as<uf::stl::string>() == "merge" ) metadataJson.merge(json["value"], true);
		else if ( json["type"].as<uf::stl::string>() == "import" ) metadataJson.import(json["value"]);
		else if ( json["path"].is<uf::stl::string>() ) metadataJson.path(json["path"].as<uf::stl::string>()) = json["value"];
	//	else metadataJson.merge(json, true);
	});
	this->addHook( "asset:QueueLoad.%UID%", [&](pod::payloads::assetLoad& payload){
		auto callback = this->formatHookName("asset:FinishedLoad.%UID%");
		payload.object = this->resolvable<>();
		if ( payload.async ) {
			uf::asset::load( callback, payload );
		} else {
			if ( uf::asset::load( payload ) != "" ) this->queueHook( callback, payload );
		}
	});
	this->addHook( "asset:FinishedLoad.%UID%", [&](pod::payloads::assetLoad& payload){
		this->queueHook("asset:Load.%UID%", payload);
		this->queueHook("asset:Parsed.%UID%", payload);
	});	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::JSON ) ) return;

		uf::Serializer json;
		if ( !json.readFromFile(payload.filename) ) return;

		json["root"] = uf::io::directory(payload.filename);
		json["source"] = payload.filename;
		json["hot reload"]["mtime"] = uf::io::mtime( payload.filename ) + 10;

		if ( this->loadChildUid(json, payload.initialize) == -1 ) return;
	});
	this->addHook( "asset:Parsed.%UID%", [&](pod::payloads::assetLoad& payload){	
		int portion = 1;
		auto& total = metadata.system.load.total;
		metadata.system.load.progress += portion;
		if ( metadata.system.load.progress == metadata.system.load.total ) {
			auto& parent = this->getParent().as<uf::Object>();
			payload.object = this->resolvable<>();
			parent.lazyCallHook("asset:Parsed.%UID%", payload);
		}
	});

	uf::ObjectBehavior::media( self );

	// a box of no size given on what loads a model of its own waits for it (GraphBehavior fits it to it)
	if ( !uf::ObjectBehavior::fitsItsModel( self ) ) uf::ObjectBehavior::body( self );

	// what its metadata built (its body, the volumes it is) made again when what it was built from is changed (the editor's property section)
	this->addHook( "object:MetadataChanged.%UID%", [&]( ext::json::Value& payload ){
		const auto first = payload["path"].size() > 0 ? payload["path"][0].as<uf::stl::string>( "" ) : uf::stl::string( "" );
		if ( first.empty() || first == "physics" ) uf::ObjectBehavior::rebody( self );
		if ( first.empty() || first == "medium" ) { uf::physics::removeMedia( self ); uf::ObjectBehavior::media( self ); }
	});

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
// what the entity is a volume of: water that holds a body up and slows it, or a ladder (see pod::Medium); `medium` is one or a list, in the world
void uf::ObjectBehavior::media( uf::Object& self ) {
	auto& metadataJson = this->getComponent<uf::Serializer>();
	if ( !metadataJson.contains( "medium" ) ) return;
	auto addMedium = [&]( ext::json::Value& v ) {
		if ( !ext::json::isObject( v ) ) return;
		pod::Medium medium;
		const auto kind = uf::string::lowercase( v["kind"].as<uf::stl::string>( "water" ) );
		medium.kind = ( kind == "climb" || kind == "ladder" ) ? pod::Medium::CLIMB : pod::Medium::WATER;
		medium.min = uf::vector::decode( v["min"], pod::Vector3f{} );
		medium.max = uf::vector::decode( v["max"], pod::Vector3f{} );
		medium.surface = v["surface"].as<float>( medium.max.y );
		medium.density = v["density"].as<float>( medium.density );
		medium.drag = v["drag"].as<float>( medium.drag );
		medium.angularDrag = v["angularDrag"].as<float>( medium.angularDrag );
		medium.flow = uf::vector::decode( v["flow"], pod::Vector3f{} );
		medium.fog = uf::vector::decode( v["fog"], medium.fog );
		medium.fogEnd = v["fogEnd"].as<float>( medium.fogEnd );
		medium.normal = uf::vector::decode( v["normal"], pod::Vector3f{} );
		uf::physics::addMedium( *this, medium );
	};
	auto& metadataJsonMedium = metadataJson["medium"];
	if ( ext::json::isArray( metadataJsonMedium ) ) ext::json::forEach( metadataJsonMedium, addMedium );
	else addMedium( metadataJsonMedium );
}
// its body made again from its metadata's `physics` (as it is now): a shape's by body(); a mesh's or a hull's (a graph's node's, its mesh's) by its
// graph, from the node's tag, which is what the graph reads it from
void uf::ObjectBehavior::rebody( uf::Object& self ) {
	auto& metadataJson = this->getComponent<uf::Serializer>();
	if ( !metadataJson.contains( "physics" ) || !ext::json::isObject( metadataJson["physics"] ) ) {
		uf::physics::destroy( self );
		return;
	}
	const auto type = metadataJson["physics"]["type"].as<uf::stl::string>( "" );
	if ( type == "mesh" || type == "hull" ) {
		pod::Graph* graph = NULL;
		auto* node = uf::graph::nodeOf( self, &graph );
		if ( !node || !graph ) return;
		if ( ext::json::isObject( node->metadata["tag"]["physics"] ) ) node->metadata["tag"]["physics"] = metadataJson["physics"];
		uf::physics::destroy( self );
		this->deleteComponent<pod::PhysicsBody>(); // (the graph makes one where there is none)
		uf::graph::reload( *graph, *node );
		return;
	}
	uf::physics::destroy( self );
	uf::ObjectBehavior::body( self );
}
// its body from its metadata's `physics`
void uf::ObjectBehavior::body( uf::Object& self ) {
	auto& metadataJson = this->getComponent<uf::Serializer>();
	if ( ext::json::isObject(metadataJson["physics"]) ) {
		auto& metadataJsonPhysics = metadataJson["physics"];
		auto type = metadataJsonPhysics["type"].as<uf::stl::string>();
		float mass = metadataJsonPhysics["mass"].as<float>(0.0f);

		bool recenter = metadataJsonPhysics["recenter"].as<bool>();
		auto offset = uf::vector::decode( metadataJsonPhysics["offset"], pod::Vector3f{} );
	//	if ( offset == pod::Vector3f{} ) recenter = true;

		auto& body = this->getComponent<pod::PhysicsBody>();
		if ( !body.world ) uf::physics::create( *this, mass, offset );
		if ( type == "bounding box" || type == "box" || type == "obb" ) {
			pod::Vector3f center = uf::vector::decode( metadataJsonPhysics["center"], pod::Vector3f{0.0f, 0.0f, 0.0f} );
			pod::Vector3f extent = uf::vector::decode( metadataJsonPhysics["extent"], pod::Vector3f{0.5f, 0.5f, 0.5f} );
			
			if ( recenter ) {
				offset = center;
				center = {};
			}
		#if OBB_EXTENT_CENTER
			uf::physics::initialize( body, pod::OBB{ .extent = extent, .center = center } );
		#else
			uf::physics::initialize( body, pod::OBB{ .center = center, .extent = extent } );
		#endif
		} else if ( type == "aabb" ) {
			pod::Vector3f min = uf::vector::decode( metadataJsonPhysics["min"], pod::Vector3f{-0.5f, -0.5f, -0.5f} );
			pod::Vector3f max = uf::vector::decode( metadataJsonPhysics["max"], pod::Vector3f{0.5f, 0.5f, 0.5f} );

			if ( recenter ) {
				pod::Vector3f center = (max + min) * 0.5f;
				pod::Vector3f extents = (max - min) * 0.5f;

				min = -extents;
				max =  extents;
				offset = center;
			}

			uf::physics::initialize( body, pod::AABB{ .min = min, .max = max } );
		} else if ( type == "plane" ) {
			pod::Vector3f direction = uf::vector::decode( metadataJsonPhysics["direction"], pod::Vector3f{} );
			float o = metadataJsonPhysics["offset"].as<float>();

			uf::physics::initialize( body, pod::Plane{ direction, o } );
		} else if ( type == "sphere" ) {
			float radius = metadataJsonPhysics["radius"].as<float>();
			
			uf::physics::initialize( body, pod::Sphere{ radius } );
		} else if ( type == "capsule" ) {
			float radius = metadataJsonPhysics["radius"].as<float>();
			auto up = uf::vector::decode( metadataJsonPhysics["up"], pod::Vector3f{0,1,0} );
			if ( metadataJsonPhysics["height"].is<float>() ) {
				up *= metadataJsonPhysics["height"].as<float>() * 0.5f;
			}
			
			uf::physics::initialize( body, pod::Capsule{ radius, up } );
		} else if ( type == "mesh" || type == "hull" ) {
			// (its graph's: of the mesh it is drawn as, or the collision model of it, uf::graph::reload)
		} else {
			UF_EXCEPTION("unregistered physics type '{}' of {}: {}", type, self.getName(), metadataJsonPhysics.dump());
		}
		
		auto gravity = uf::vector::decode( metadataJsonPhysics["gravity"], body.gravity );
		if ( metadataJsonPhysics["category"].is<uf::stl::string>() ){
			uf::physics::setColliderCategory( body, metadataJsonPhysics["category"].as<uf::stl::string>() );
		}
		if ( metadataJsonPhysics["mask"].is<uf::stl::string>() ){
			uf::physics::setColliderMask( body, metadataJsonPhysics["mask"].as<uf::stl::string>() );
		}
		uf::physics::setGravity( body, gravity );

		body.velocity = uf::vector::decode( metadataJsonPhysics["velocity"], body.velocity );
		body.angularVelocity = uf::vector::decode( metadataJsonPhysics["angularVelocity"], body.angularVelocity );
		uf::physics::configureMaterial( body, metadataJsonPhysics );
		if ( metadataJsonPhysics["inertia"].is<bool>() && !metadataJsonPhysics["inertia"].as<bool>() ) {
			body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
		}

		body.linearFactor = uf::vector::decode( metadataJsonPhysics["linearFactor"], body.linearFactor );
		body.angularFactor = uf::vector::decode( metadataJsonPhysics["angularFactor"], body.angularFactor );
		if ( metadataJsonPhysics["allowSleep"].is<bool>() ) body.activity.allowSleep = metadataJsonPhysics["allowSleep"].as<bool>();
	}
}
// a box (or an AABB) of no size given, on what loads a model of its own and has no body yet: fitted to the model once it is in
bool uf::ObjectBehavior::fitsItsModel( uf::Object& self ) {
	auto& metadataJson = this->getComponent<uf::Serializer>();
	if ( !ext::json::isObject( metadataJson["physics"] ) ) return false;
	auto& physics = metadataJson["physics"];
	const auto type = physics["type"].as<uf::stl::string>();
	if ( type != "bounding box" && type != "box" && type != "obb" && type != "aabb" ) return false;
	if ( !ext::json::isNull( physics["extent"] ) || !ext::json::isNull( physics["center"] ) || !ext::json::isNull( physics["min"] ) || !ext::json::isNull( physics["max"] ) ) return false;
	if ( this->hasComponent<pod::PhysicsBody>() && this->getComponent<pod::PhysicsBody>().world ) return false;
	pod::Behavior graph; graph.type = TYPE(uf::GraphBehavior::Metadata);
	return this->hasBehavior( graph );
}
void uf::ObjectBehavior::destroy( uf::Object& self ) {
	// (its hooks are gone already: Behaviors::destroy, uid or not)
	if ( this->hasComponent<pod::AudioSource>() ) {
		auto& audio = this->getComponent<pod::AudioSource>();
		uf::audio::destroy( audio );
	//	this->deleteComponent<pod::AudioSource>();
	}
	// the world mustn't point at a body about to be freed (no-op if queueDeletion() already did)
	uf::physics::destroy( self );
	uf::physics::removeMedia( self ); // nor at the volumes it was
	if ( this->hasComponent<uf::AudioEmitter>() ) {
		auto& audio = this->getComponent<uf::AudioEmitter>();
		audio.cleanup(true);
	//	this->deleteComponent<uf::AudioEmitter>();
	}
	if ( this->hasComponent<pod::Drawable>() ) {
		auto& drawable = this->getComponent<pod::Drawable>();
		uf::renderer::removeDrawable( drawable.id ); // (the renderer frees it when the frames that may draw it are done)
		drawable = {};
	}
	if ( this->hasComponent<pod::Graph>() ) {
		auto& graph = this->getComponent<pod::Graph>();
		uf::graph::release( graph );
	//	this->deleteComponent<pod::Graph>();
	}
	if ( this->hasComponent<uf::Atlas>() ) {
		auto& atlas = this->getComponent<uf::Atlas>();
		atlas.clear();
	//	this->deleteComponent<uf::Atlas>();
	}

	// what is still under it (it was freed, not taken out) is taken out as anything is, and freed a frame later: destroyed here, it never was
	auto children = this->getChildren();
	for ( uf::Entity* kv : children ) kv->queueDeletion();
	if ( this->hasParent() ) this->getParent().removeChild(*this);
}
void uf::ObjectBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	// components to look after, asked when the set changes, not every frame
	if ( metadata.components.revision != this->componentRevision() ) {
		metadata.components.audioSource = this->hasComponent<pod::AudioSource>();
		metadata.components.audioEmitter = this->hasComponent<uf::AudioEmitter>();
		metadata.components.graph = this->hasComponent<pod::Graph>();
		metadata.components.revision = this->componentRevision();
	}
	// flattened transform walks the parents, so only compute it for the few entities that make sound
	const bool hasSource = metadata.components.audioSource;
	const bool hasEmitter = metadata.components.audioEmitter;
	if ( hasSource || hasEmitter ) {
		auto flattened = uf::transform::flatten( this->getComponent<pod::Transform<>>() );
		if ( hasSource ) {
			auto& source = this->getComponent<pod::AudioSource>();
			uf::audio::update( source, flattened.position, flattened.orientation );
		}
		if ( hasEmitter ) {
			auto& audio = this->getComponent<uf::AudioEmitter>();
			audio.update( flattened.position, flattened.orientation );
			audio.cleanup();
		}
	}
	bool graphBusy = false;
	if ( metadata.components.graph ) {
		auto& graph = this->getComponent<pod::Graph>();
		uf::graph::update( graph );
		graphBusy = uf::graph::flags( graph ).skinned || graph.settings.stream.enabled || uf::graph::getStorage( graph ).shouldRebind;
	}

	// listen for metadata file changes
#if !UF_ENV_DREAMCAST
	if ( metadata.system.hotReload.enabled && metadata.system.hotReload.nextCheck <= uf::physics::time::current ) {
		metadata.system.hotReload.nextCheck = uf::physics::time::current + 0.5 + 0.01 * (double) ( this->getUid() & 15 );
		size_t mtime = uf::io::mtime( metadata.system.filename );
		if ( metadata.system.hotReload.mtime < mtime ) {
			metadata.system.hotReload.mtime = mtime;
			this->reload();
		}
	}
#endif

	if ( metadata.transform.trackParent && this->hasParent() ) {
		auto& parent = this->getParent();
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& parentTransform = parent.getComponent<pod::Transform<>>();
		transform.position = uf::transform::flatten( parentTransform ).position + metadata.transform.initial.position;
	}

	auto& queue = metadata.hooks.queue;
	if ( !queue.empty() ) {
		decltype(metadata.hooks.queue) unprocessed;
		unprocessed.reserve( metadata.hooks.queue.size() );

		decltype(metadata.hooks.queue) executeQueue;
		executeQueue.reserve( metadata.hooks.queue.size() );

		for ( auto& q : queue ) {
			if ( q.timeout < uf::physics::time::current ) executeQueue.emplace_back(q);
			else unprocessed.emplace_back(q);
		}
		size_t queuedBefore = queue.size(); // callbacks run below and queueHook appends to this same vector
		for ( auto& q : executeQueue ) {
			if ( q.hash ) {
				// a hook queued by its hashed name, this was behind a misspelled macro so the "unimplemented" branch was the one compiled
				if ( q.type == 1 ) {
					this->callHook( q.hash, static_cast<const pod::Hook::userdata_t&>(q.userdata) );
				}
				else if ( q.type == -1 ) this->callHook( q.hash, static_cast<const ext::json::Value&>(q.json) );
				else this->callHook( q.hash );
			} else {
				if ( q.type == 1 ) {
					this->callHook( q.name, static_cast<const pod::Hook::userdata_t&>(q.userdata) );
				}
				else if ( q.type == -1 ) this->callHook( q.name, static_cast<const ext::json::Value&>(q.json) );
				else this->callHook( q.name );
			}
		}
		for ( size_t i = MIN(queuedBefore, queue.size()); i < queue.size(); ++i ) unprocessed.emplace_back( std::move(queue[i]) ); // the move below would drop them, and a queued output is a lost button press
		queue = std::move(unprocessed);
	}

	// nothing to do until something wakes the entity, the behavior that starts a sound wakes it
	bool idle = !hasSource && !graphBusy && !metadata.transform.trackParent;
	if ( idle && hasEmitter ) idle = this->getComponent<uf::AudioEmitter>().empty();
	double wakeAt = 0;
	if ( idle && metadata.system.hotReload.enabled ) wakeAt = metadata.system.hotReload.nextCheck;
	if ( idle ) for ( auto& q : queue ) wakeAt = wakeAt > 0 ? MIN( wakeAt, q.timeout ) : q.timeout;
	if ( idle && wakeAt > 0 && wakeAt <= uf::physics::time::current ) idle = false; // due already: the next tick runs it
	// nothing to do, not called again until woken (uf::scene::registerSleeper)
	if ( !idle ) this->stayAwake( uf::scene::SLEEP_OBJECT );
	else if ( wakeAt > 0 ) this->sleepUntil( uf::scene::SLEEP_OBJECT, token, wakeAt );
	else this->sleepAt( uf::scene::SLEEP_OBJECT, token );

}
void uf::ObjectBehavior::render( uf::Object& self ) {}
#undef this

void uf::ObjectBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {
	if ( /*this->*/transform.trackParent ) serializer["system"]["transform"]["track"] = "parent";
}
void uf::ObjectBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {
	if ( !transform.trackParent ) /*this->*/transform.initial = self.getComponent<pod::Transform<>>();
	/*this->*/transform.trackParent = serializer["system"]["transform"]["track"].as<uf::stl::string>(/*this->*/transform.trackParent ? "parent" : "") == "parent";
	self.wake();
}
UF_BEHAVIOR_ENTITY_CPP_END(Object)
// the scene skips this tick while it is asleep (uf::scene::registerSleeper)
static uf::StaticInitialization ObjectBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::ObjectBehavior::tick, uf::scene::SLEEP_OBJECT ); } );