#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/time/time.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/camera/camera.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/behaviors/graph.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>
#include <uf/engine/io/io.h>

namespace {
	ext::json::Value upgraded( const ext::json::Value& );
	const uf::property::Table& bodyTable();
	void remade( uf::Object&, uint32_t changes );
}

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
	// its file changed: what it says now, read by each of its behaviors (uf::Object::reload)
	this->addHook( "object:Reload.%UID%", [&](ext::json::Value& json){
		this->callHook("object:Deserialize.%UID%", json);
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

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);

	uf::ObjectBehavior::media( self );

	// a box of no size given on what loads a model of its own waits for it (GraphBehavior fits it to it)
	if ( !uf::ObjectBehavior::fitsItsModel( self ) ) uf::ObjectBehavior::body( self );

	// its name, links and ID in its scene's (uf::io)
	uf::io::attach( self );
}
// what the entity is a volume of: water that holds a body up and slows it, or a ladder (see pod::Medium), in the world
void uf::ObjectBehavior::media( uf::Object& self ) {
	for ( const auto& said : this->getComponent<uf::ObjectBehavior::Metadata>().medium ) {
		pod::Medium medium;
		medium.kind = said.kind;
		medium.min = said.min;
		medium.max = said.max;
		medium.surface = uf::property::unsaid( said.surface ) ? said.max.y : said.surface;
		medium.density = said.density;
		medium.drag = said.drag;
		medium.angularDrag = said.angularDrag;
		medium.flow = said.flow;
		medium.fog = said.fog;
		medium.fogEnd = said.fogEnd;
		medium.normal = said.normal;
		uf::physics::addMedium( *this, medium );
	}
}
// its body made again from its metadata's `physics` (as it is now): a shape's by body(); a mesh's or a hull's (a graph's node's, its mesh's) by its
// graph, which reads it from here (physicsOf); its node keeps its mesh for it while it is one
void uf::ObjectBehavior::rebody( uf::Object& self ) {
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	pod::Graph* graph = NULL;
	auto* node = uf::graph::nodeOf( self, &graph );
	if ( node && graph && node->entity == &self ) node->meshBody = metadata.physics.ofItsMesh();
	if ( metadata.physics.type == NONE ) {
		uf::physics::destroy( self );
		return;
	}
	if ( metadata.physics.ofItsMesh() ) {
		if ( !node || !graph ) return;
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
	const auto& physics = this->getComponent<uf::ObjectBehavior::Metadata>().physics;
	if ( physics.type == NONE ) return;
	const auto said = []( const pod::Vector3f& v, const pod::Vector3f& otherwise ) { return uf::vector::isValid( v ) ? v : otherwise; };

	auto& body = this->getComponent<pod::PhysicsBody>();
	if ( !body.world ) uf::physics::create( *this, physics.mass, physics.offset );
	switch ( physics.type ) {
		case OBB: {
			// (recentred: about its origin, whatever its centre says)
			const pod::Vector3f center = physics.recenter ? pod::Vector3f{} : said( physics.center, pod::Vector3f{} );
			const pod::Vector3f extent = said( physics.extent, pod::Vector3f{ 0.5f, 0.5f, 0.5f } );
		#if OBB_EXTENT_CENTER
			uf::physics::initialize( body, pod::OBB{ .extent = extent, .center = center } );
		#else
			uf::physics::initialize( body, pod::OBB{ .center = center, .extent = extent } );
		#endif
		} break;
		case AABB: {
			pod::Vector3f min = said( physics.min, pod::Vector3f{ -0.5f, -0.5f, -0.5f } );
			pod::Vector3f max = said( physics.max, pod::Vector3f{ 0.5f, 0.5f, 0.5f } );
			if ( physics.recenter ) {
				const pod::Vector3f extents = ( max - min ) * 0.5f;
				min = -extents;
				max = extents;
			}
			uf::physics::initialize( body, pod::AABB{ .min = min, .max = max } );
		} break;
		case PLANE: uf::physics::initialize( body, pod::Plane{ physics.direction, physics.distance } ); break;
		case SPHERE: uf::physics::initialize( body, pod::Sphere{ physics.radius } ); break;
		case CAPSULE: {
			auto up = physics.up;
			if ( physics.height > 0.0f ) up *= physics.height * 0.5f;
			uf::physics::initialize( body, pod::Capsule{ physics.radius, up } );
		} break;
		default: break; // a mesh or a hull: its graph's (of the mesh it is drawn as, or the collision model of it, uf::graph::reload)
	}

	if ( !physics.category.empty() ) uf::physics::setColliderCategory( body, physics.category );
	if ( !physics.mask.empty() ) uf::physics::setColliderMask( body, physics.mask );
	body.velocity = physics.velocity;
	body.angularVelocity = physics.angularVelocity;
	uf::ObjectBehavior::configure( body, physics );
	body.linearFactor = physics.linearFactor;
	body.angularFactor = physics.angularFactor;
	body.activity.allowSleep = physics.allowSleep;
}
// its gravity, material and damping, and whether it turns, as said (what the graph gives a mesh's body too)
void uf::ObjectBehavior::configure( pod::PhysicsBody& body, const uf::ObjectBehavior::Metadata::Physics& physics ) {
	if ( uf::vector::isValid( physics.gravity ) ) uf::physics::setGravity( body, physics.gravity );
	auto& material = body.material;
	material.staticFriction = physics.friction;
	material.dynamicFriction = physics.dynamicFriction;
	material.rollingFriction = physics.rollingFriction;
	material.spinningFriction = physics.spinningFriction;
	material.restitution = physics.restitution;
	material.frictionCombine = (pod::CombineMode) physics.frictionCombine;
	material.restitutionCombine = (pod::CombineMode) physics.restitutionCombine;
	body.linearDamping = physics.linearDamping;
	body.angularDamping = physics.angularDamping;
	if ( !physics.inertia ) body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
}
// its body's description, as its first load would read it while it has not had one
const uf::ObjectBehavior::Metadata::Physics& uf::ObjectBehavior::physicsOf( uf::Object& self ) {
	auto& metadata = this->getComponent<uf::ObjectBehavior::Metadata>();
	if ( !metadata.deserialized && this->hasComponent<uf::Serializer>() ) uf::property::load( ::bodyTable(), &metadata, ::upgraded( this->getComponent<uf::Serializer>() ) );
	return metadata.physics;
}
// a box (or an AABB) of no size given, on what loads a model of its own and has no body yet: fitted to the model once it is in
bool uf::ObjectBehavior::fitsItsModel( uf::Object& self ) {
	const auto& physics = this->getComponent<uf::ObjectBehavior::Metadata>().physics;
	if ( physics.type != OBB && physics.type != AABB ) return false;
	if ( uf::vector::isValid( physics.extent ) || uf::vector::isValid( physics.center ) || uf::vector::isValid( physics.min ) || uf::vector::isValid( physics.max ) ) return false;
	if ( this->hasComponent<pod::PhysicsBody>() && this->getComponent<pod::PhysicsBody>().world ) return false;
	pod::Behavior graph; graph.type = TYPE(uf::GraphBehavior::Metadata);
	return this->hasBehavior( graph );
}
void uf::ObjectBehavior::destroy( uf::Object& self ) {
	// (its hooks are gone already: Behaviors::destroy, uid or not)
	uf::io::detach( self );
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
		graphBusy = uf::graph::skinned( graph ) || graph.settings.stream.enabled || uf::graph::getStorage( graph ).shouldRebind;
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

const uf::property::Table& uf::ObjectBehavior::Metadata::properties() {
	using Self = uf::ObjectBehavior::Metadata;
	static const auto combine = { uf::property::Name{ "average", 0 }, uf::property::Name{ "min", 1 }, uf::property::Name{ "multiply", 2 }, uf::property::Name{ "max", 3 } };
	static const auto table = uf::property::table<Self>( "object", {
		UF_PROPERTY( physics.type, "physics.type", "its body's shape (none: it has none)" ).named( { { "none", NONE }, { "obb", OBB }, { "bounding box", OBB }, { "box", OBB }, { "aabb", AABB },
			{ "plane", PLANE }, { "sphere", SPHERE }, { "capsule", CAPSULE }, { "mesh", MESH }, { "hull", HULL } } ).effects( BODY ),
		UF_PROPERTY( physics.mass, "physics.mass", "how heavy it is, kg (0: it does not move)" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.modelMass, "physics.model mass", "its model's own mass, when its model says one" ),
		UF_PROPERTY( physics.recenter, "physics.recenter", "a box about its origin, whatever its centre says" ).effects( BODY ),
		UF_PROPERTY( physics.offset, "physics.offset", "where its body is from it" ).effects( BODY ),
		UF_PROPERTY( physics.center, "physics.center", "an OBB's centre (not said: its model's)" ).effects( BODY ),
		UF_PROPERTY( physics.extent, "physics.extent", "an OBB's half size (not said: its model's)" ).effects( BODY ),
		UF_PROPERTY( physics.min, "physics.min", "an AABB's least corner (not said: its model's)" ).effects( BODY ),
		UF_PROPERTY( physics.max, "physics.max", "an AABB's greatest corner (not said: its model's)" ).effects( BODY ),
		UF_PROPERTY( physics.direction, "physics.direction", "a plane's normal" ).effects( BODY ),
		UF_PROPERTY( physics.distance, "physics.distance", "a plane's distance along its normal" ).effects( BODY ),
		UF_PROPERTY( physics.radius, "physics.radius", "a sphere's or a capsule's radius" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.up, "physics.up", "a capsule's axis" ).effects( BODY ),
		UF_PROPERTY( physics.height, "physics.height", "a capsule's length between its ends' centres (0: its axis's)" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.gravity, "physics.gravity", "its gravity (not said: the world's)" ).effects( BODY ),
		UF_PROPERTY( physics.category, "physics.category", "what it is to what collides (static, dynamic, player, trigger, ...; not said: as its mass says)" ).effects( BODY ),
		UF_PROPERTY( physics.mask, "physics.mask", "what it collides with (not said: as its mass says)" ).effects( BODY ),
		UF_PROPERTY( physics.velocity, "physics.velocity", "how it moves as it is made" ).effects( BODY ),
		UF_PROPERTY( physics.angularVelocity, "physics.angularVelocity", "how it turns as it is made" ).effects( BODY ),
		UF_PROPERTY( physics.inertia, "physics.inertia", "it turns (false: never)" ).effects( BODY ),
		UF_PROPERTY( physics.linearFactor, "physics.linearFactor", "how much it moves along each axis" ).effects( BODY ),
		UF_PROPERTY( physics.angularFactor, "physics.angularFactor", "how much it turns about each axis" ).effects( BODY ),
		UF_PROPERTY( physics.allowSleep, "physics.allowSleep", "it rests when still" ).effects( BODY ),
		UF_PROPERTY( physics.friction, "physics.friction", "its static friction (a player's: how it slows on the floor)" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.dynamicFriction, "physics.dynamicFriction", "its friction while it slides" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.rollingFriction, "physics.rollingFriction", "how it slows as it rolls" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.spinningFriction, "physics.spinningFriction", "how it slows as it spins on a point" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.restitution, "physics.restitution", "how it bounces (0: not at all)" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.frictionCombine, "physics.frictionCombine", "how its friction and another's are one" ).named( combine ).effects( BODY ),
		UF_PROPERTY( physics.restitutionCombine, "physics.restitutionCombine", "how its bounce and another's are one" ).named( combine ).effects( BODY ),
		UF_PROPERTY( physics.linearDamping, "physics.linearDamping", "how it slows, a second" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( physics.angularDamping, "physics.angularDamping", "how its turning slows, a second" ).min( 0 ).effects( BODY ),
		UF_PROPERTY( medium, "medium", "the volumes it is, in the world: water, or a ladder" ).effects( MEDIA ),
		UF_PROPERTY( transform.trackParent, "system.transform.track", "it follows its parent where it was from it" ).effects( WAKE ),
		UF_PROPERTY( system.hotReload.enabled, "system.hot reload.enabled", "its file is read again when it changes" ).effects( WAKE ),
	} );
	return table;
}
const uf::property::Table& uf::ObjectBehavior::Medium::properties() {
	using Self = uf::ObjectBehavior::Medium;
	static const auto table = uf::property::table<Self>( "medium", {
		UF_PROPERTY( kind, "kind", "what it is: water, or a ladder" ).named( { { "water", 1 }, { "climb", 2 }, { "ladder", 2 } } ),
		UF_PROPERTY( min, "min", "its box's least corner, in the world" ),
		UF_PROPERTY( max, "max", "its box's greatest corner" ),
		UF_PROPERTY( surface, "surface", "its water's top (not said: its box's)" ),
		UF_PROPERTY( density, "density", "its water's, kg / m^3" ).min( 0 ),
		UF_PROPERTY( drag, "drag", "how it slows what moves in it" ).min( 0 ),
		UF_PROPERTY( angularDrag, "angularDrag", "how it slows what turns in it" ).min( 0 ),
		UF_PROPERTY( flow, "flow", "how it carries what is in it, metres a second" ),
		UF_PROPERTY( fog, "fog", "its colour, seen from within" ),
		UF_PROPERTY( fogEnd, "fogEnd", "how far is seen within it, metres" ).min( 0 ),
		UF_PROPERTY( normal, "normal", "a ladder's face, outwards" ),
	} );
	return table;
}
namespace {
	// its body's properties (`physics.*`): what a node's delta says it with, and what has none says nothing of
	const uf::property::Table& bodyTable() {
		static const auto table = []{
			auto t = uf::ObjectBehavior::Metadata::properties();
			t.name = "physics";
			t.properties.erase( std::remove_if( t.properties.begin(), t.properties.end(), []( const uf::property::Property& p ){ return p.path.empty() || p.path[0] != "physics"; } ), t.properties.end() );
			return t;
		}();
		return table;
	}
	// what an older file says, as the table reads it: a plane's offset as a number (its distance), its inertia as a vector (none: all zero), the one
	// volume it is as an object, and what it follows as a name ("parent")
	ext::json::Value upgraded( const ext::json::Value& json ) {
		ext::json::Value out = json;
		if ( !out.is_object() ) return out;
		if ( out.contains( "physics" ) && out["physics"].is_object() ) {
			auto& physics = out["physics"];
			if ( physics.contains( "offset" ) && physics["offset"].is_number() ) {
				physics["distance"] = physics["offset"].as<float>( 0.0f );
				( (ext::json::base_value&) physics ).erase( "offset" );
			}
			if ( physics.contains( "inertia" ) && physics["inertia"].is_array() ) {
				bool turns = false;
				for ( size_t i = 0; i < physics["inertia"].size(); ++i ) turns = turns || physics["inertia"][i].as<float>( 0.0f ) != 0.0f;
				physics["inertia"] = turns;
			}
		}
		if ( out.contains( "medium" ) && out["medium"].is_object() ) {
			ext::json::Value list;
			list.emplace_back( out["medium"] );
			out["medium"] = list;
		}
		if ( out.contains( "system" ) && out["system"].is_object() && out["system"].contains( "transform" ) && out["system"]["transform"].is_object() && out["system"]["transform"].contains( "track" ) && out["system"]["transform"]["track"].is_string() ) {
			out["system"]["transform"]["track"] = out["system"]["transform"]["track"].as<uf::stl::string>( "" ) == "parent";
		}
		return out;
	}
	// what a change of its properties makes again: its body, its volumes, its tick
	void remade( uf::Object& self, uint32_t changes ) {
		if ( changes & uf::ObjectBehavior::BODY ) uf::ObjectBehavior::rebody( self );
		if ( changes & uf::ObjectBehavior::MEDIA ) { uf::physics::removeMedia( self ); uf::ObjectBehavior::media( self ); }
		if ( changes & uf::ObjectBehavior::WAKE ) self.wake();
	}
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<uf::ObjectBehavior::Metadata>();
		// (where it is from its parent: where it is now, when it starts to follow it)
		if ( metadata.transform.trackParent && &property == uf::ObjectBehavior::Metadata::properties().find( "system.transform.track" ) ) metadata.transform.initial = self.getComponent<pod::Transform<>>();
		::remade( self.as<uf::Object>(), property.changes );
	}
	static uf::StaticInitialization objectProperties( []{ uf::property::bind<uf::ObjectBehavior::Metadata>( ::changed ); } );
}
// written out as its table says (all of it, but what has no body or volume says nothing of one), read in from what is said (an older file's keys as the
// table reads them; no `physics` is no body, no `medium` no volume); after its first load, what changed makes again what it is made into
void uf::ObjectBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {
	uf::property::save( properties(), this, serializer, true );
	if ( physics.type == NONE ) uf::property::save( ::bodyTable(), this, serializer );
	if ( medium.empty() && serializer.contains( "medium" ) ) ( (ext::json::base_value&) serializer ).erase( "medium" );
}
void uf::ObjectBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {
	const auto json = ::upgraded( serializer );
	if ( !transform.trackParent ) transform.initial = self.getComponent<pod::Transform<>>();
	uint32_t changes = 0;
	const bool says = json.is_object(); // (what is not one says nothing)
	if ( says && ( !json.contains( "physics" ) || !json["physics"].is_object() ) ) {
		if ( physics.type != NONE ) changes |= BODY;
		physics = {};
	} else if ( says && json["physics"].contains( "type" ) && json["physics"]["type"].is_string() ) {
		// (a shape it does not know is not taken: said)
		const auto type = uf::string::lowercase( json["physics"]["type"].as<uf::stl::string>( "" ) );
		bool known = false;
		for ( const auto& name : properties().find( "physics.type" )->names ) known = known || type == name.name;
		if ( !known ) UF_MSG_ERROR( "unregistered physics type '{}' of {}", type, self.getName() );
	}
	if ( says && !json.contains( "medium" ) && !medium.empty() ) {
		medium.clear();
		changes |= MEDIA;
	}
	if ( !deserialized ) uf::property::load( properties(), this, json );
	else uf::property::load( properties(), this, json, [&]( const uf::property::Property& property ){ changes |= property.changes; } );
#if UF_ENV_DREAMCAST
	system.hotReload.enabled = false;
#endif
	if ( deserialized && changes ) ::remade( self, changes );
	deserialized = true;
	self.wake();
}
UF_BEHAVIOR_ENTITY_CPP_END(Object)
// the scene skips this tick while it is asleep (uf::scene::registerSleeper)
static uf::StaticInitialization ObjectBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::ObjectBehavior::tick, uf::scene::SLEEP_OBJECT ); } );