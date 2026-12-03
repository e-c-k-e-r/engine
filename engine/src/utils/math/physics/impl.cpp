#include <uf/utils/math/physics/impl.h>

#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/narrowphase.h>
#include <uf/utils/math/physics/broadphase.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/solvers.h>
#include <uf/utils/math/physics/constraints.h>

#include <uf/engine/scene/scene.h>
#include <uf/engine/ext.h>
#include <uf/engine/graph/graph.h>

#include <future>
#include <mutex>
#include <optional>
#include <uf/utils/debug/profile.h>
#include <memory>


namespace {
	// The step is profiled with the engine's profiler (`profile start`, `profile summary`): stage() ends the previous stage's zone and begins the next one
	struct Stages {
		std::optional<uf::profile::Zone> zone;
		void next( const char* name ) { zone.reset(); zone.emplace( name ); }
		void end() { zone.reset(); }
	};
}

pod::PhysicsSettings uf::physics::settings;

// Bindings
void uf::physics::initialize() {
	uf::physics::initialize( uf::scene::getCurrentScene() );
}
void uf::physics::initialize( uf::Object& object ) {
	uf::physics::initialize( object.getComponent<pod::World>() );
}
void uf::physics::initialize( pod::World& world ) {
	// to-do: any additional initialization (since it's not needed right now)
}
void uf::physics::tick() {
	uf::physics::tick( uf::scene::getCurrentScene() );
}
void uf::physics::tick( uf::Object& scene ) {
	uf::physics::time::previous = uf::physics::time::current;
	uf::physics::time::current = uf::physics::time::timer.elapsed();

	uf::physics::time::delta = uf::physics::time::current - uf::physics::time::previous;
	if ( uf::physics::time::delta > uf::physics::time::clamp ) {
		uf::physics::time::delta = uf::physics::time::clamp;
	}

	// async: the steps run later in the frame, see dispatch() / join()
	if ( uf::physics::settings.async ) return;
	uf::physics::tick( scene, uf::physics::time::delta );
}
namespace {
	// bodies are created and destroyed from loader threads and the main thread while a step may be running: a step holds worldMutex for its whole duration.
	// create() never waits for it (loader tasks run on the same workers a step's islands need, so waiting could deadlock): when a step is running the new body goes
	// into `pending` and sync() inserts it before the next step, which also means a step never sees a body whose collider is still being set up.
	// destroy() does wait (nothing may be left pointing at a freed body); it is only called from the main thread, outside the step.
	// An entity that is queued for deletion (from any thread, scripts do it) is not touched until sync(): queueDestroy() only records it.
	std::mutex worldMutex;
	std::mutex pendingMutex;
	uf::stl::vector<std::pair<pod::World*, pod::PhysicsBody*>> pendingBodies;
	uf::stl::vector<uf::Object*> pendingReleases; // objects queued for deletion: their bodies leave the world in sync() (or in destroy(), if the object is freed first)

	void insertBody( pod::World& world, pod::PhysicsBody& body ) { // worldMutex held
		if ( std::find( world.bodies.begin(), world.bodies.end(), &body ) == world.bodies.end() ) { world.bodies.emplace_back( &body ); ++world.bodiesRevision; }
		( body.inverseMass == 0.0f ? world.staticBvh : world.dynamicBvh ).dirty = true;
	}

	// the body no longer takes part in anything the world does (worldMutex held); it frees nothing
	void detach( pod::PhysicsBody& body ) {
		auto& world = *body.world;
		{
			std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
			pendingBodies.erase( std::remove_if( pendingBodies.begin(), pendingBodies.end(), [&]( const auto& pair ) { return pair.second == &body; } ), pendingBodies.end() );
		}
		// whatever was resting on it, hanging from it or touching it has lost that, and a sleeping island does not look: wake it (before the pairs that say so are erased)
		auto wakeOther = [&]( pod::PhysicsBody* other ) { if ( other && other != &body && other->inverseMass != 0.0f ) impl::wakeBody( *other ); };
		for ( auto& pair : world.activeCollisions ) { if ( pair.a == &body ) wakeOther( pair.b ); else if ( pair.b == &body ) wakeOther( pair.a ); }
		for ( auto* constraint : world.constraints ) { if ( constraint->a == &body ) wakeOther( constraint->b ); else if ( constraint->b == &body ) wakeOther( constraint->a ); }
		uf::physics::unconstrain( body );

		// remove from the world (this body, not whichever body of the object comes first: a compound object has a chain of them)
		auto it = std::find( world.bodies.begin(), world.bodies.end(), &body );
		if ( it != world.bodies.end() ) world.bodies.erase( it );
		++world.bodiesRevision;
		world.staticBvh.dirty = world.dynamicBvh.dirty = true; // both index into world.bodies, so every body after this one just changed index

		// nothing the world keeps may point at it any more
		for ( auto* other : world.bodies ) {
			if ( other->activity.referenceFrame == &body ) other->activity.referenceFrame = NULL;
			if ( other->parent == &body ) { other->parent = NULL; other->parentSeen = NULL; } // (a body whose entity was parented under this one is looked up again)
		}
		auto references = [&]( const auto& pair ) { return pair.a == &body || pair.b == &body; };
		world.activeCollisions.erase( std::remove_if( world.activeCollisions.begin(), world.activeCollisions.end(), references ), world.activeCollisions.end() );
		world.previousCollisions.erase( std::remove_if( world.previousCollisions.begin(), world.previousCollisions.end(), references ), world.previousCollisions.end() );
		world.collisionEvents.erase( std::remove_if( world.collisionEvents.begin(), world.collisionEvents.end(), references ), world.collisionEvents.end() );
		world.eventIndex.valid = false;
	}
	// remove any pointered collider data
	void freeCollider( pod::PhysicsBody& body ) {
		switch ( body.collider.type ) {
			case pod::ShapeType::MESH:
			case pod::ShapeType::CONVEX_HULL: {
				if ( body.collider.mesh.bvh && body.collider.mesh.ownsBvh ) delete body.collider.mesh.bvh;
				body.collider.mesh.bvh = NULL;
				body.collider.mesh.mesh = NULL;
			} break;
		}
	}
	// every body of an object (worldMutex held). The first one is a component of the object, the others of a compound are heap allocated and go with it; destroyed bodies have no world
	void destroyChain( uf::Object& object ) {
		if ( !object.hasComponent<pod::PhysicsBody>() ) return;
		auto& root = object.getComponent<pod::PhysicsBody>();
		auto* current = &root;
		while ( current ) {
			auto* next = current->next;
			if ( current->world ) {
				detach( *current );
				freeCollider( *current );
				current->world = NULL;
			}
			if ( current != &root ) delete current;
			current = next;
		}
		root.next = NULL;
	}

	// a body that was not simulated this step: asleep, or static and not being moved (a pair of two of them has not been looked at, so it has not changed)
	bool resting( const pod::PhysicsBody& body ) {
		return body.inverseMass == 0.0f ? !body.activity.kinematic : !body.activity.awake;
	}
	// what gameplay calling into the physics does to a body: it wakes, and it is not about to fall asleep again for the full sleep time
	void activate( pod::PhysicsBody& body ) {
		impl::wakeBody( body );
		body.activity.sleepTimer = 0.0f;
	}

	// THE BRIDGE between the engine's transforms and the simulation's. A step works on each body's `sim` transform (world space, `body.transform` points at it) and never reads or writes an
	// entity's transform, so there is nothing to flatten and unflatten per step and a step may run while the engine uses its entities (async). The entity's transform (local, with its
	// reference chain) and the pose (also local: what the entity was last given and what it holds) are the other side, and four steps carry things across, always in this order:
	//   sync()       main thread, before the steps: adopts what the engine wrote to a transform since the pose was last presented (a teleport, a look rotation, an animation), and derives
	//                the sim transform from the pose for the bodies that have to follow it (importBody)
	//   latch()      before each fixed step: prev = curr
	//   capture()    after each fixed step: derives the pose from the sim transform for the bodies the step moved (captureBody)
	//   present()    main thread, after the steps: gives the entity lerp(prev, curr, alpha), alpha being 1 when not interpolating
	// The parent of a transform is the sim transform of its body when it is a body, which makes a chain of bodies (a ragdoll: every limb is simulated on its own, in world space, within
	// its constraints) consistent at one point in time, and the flattened entity chain when it is not. A dynamic body's sim transform is its own: it follows nothing but what the engine
	// wrote to its transform, where a static or kinematic body parented under something that moves moves with it.
	bool interpolating() {
		return uf::physics::settings.interpolate;
	}
	bool same( const pod::Vector3f& a, const pod::Vector3f& b ) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2]; }
	bool same( const pod::Quaternion<>& a, const pod::Quaternion<>& b ) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]; }

	// the bodies of one object share its pose and sim transform (compound colliders form a chain through `next`); the first of the chain, the object's component, owns them
	bool bridged( const pod::PhysicsBody& body ) { return body.entityTransform && body.owner == &body; }
	uint32_t bridgePass = 0; // (under worldMutex)

	// the body whose entity transform `body`'s is parented under, when there is one
	pod::PhysicsBody* parentOf( pod::World& world, pod::PhysicsBody& body ) {
		const pod::Transform<>* reference = body.entityTransform->reference;
		const bool stale = reference != body.parentSeen || ( !body.parent && reference && body.parentRevision != world.bodiesRevision ); // (a parent that was not a body may have become one)
		if ( stale ) {
			body.parent = NULL;
			body.parentSeen = reference;
			body.parentRevision = world.bodiesRevision;
			if ( reference ) {
				auto& index = world.bodyIndex;
				if ( index.revision != world.bodiesRevision ) {
					index.map.clear();
					for ( auto* other : world.bodies ) if ( bridged( *other ) ) index.map[other->entityTransform] = other;
					index.revision = world.bodiesRevision;
				}
				auto found = index.map.find( reference );
				if ( found != index.map.end() && found->second != &body ) body.parent = found->second;
			}
		}
		return body.parent;
	}
	// a transform given in the space of `parent` (what the engine makes of a transform that has one), and the inverse of it
	pod::Transform<> toWorld( const pod::Transform<>& parent, const pod::Transform<>& local ) {
		pod::Transform<> combined = local;
		combined.reference = NULL;
		combined.position = parent.position + uf::quaternion::rotate( parent.orientation, local.position * parent.scale );
		combined.orientation = uf::quaternion::multiply( parent.orientation, local.orientation );
		combined.scale = local.scale * parent.scale;
		return combined;
	}
	void toLocal( const pod::Transform<>& parent, const pod::Vector3f& worldPosition, const pod::Quaternion<>& worldOrientation, pod::Vector3f& position, pod::Quaternion<>& orientation ) {
		position = impl::applyInverse( parent, worldPosition );
		orientation = uf::quaternion::multiply( uf::quaternion::inverse( parent.orientation ), worldOrientation );
	}

	// sync(): adopt what the engine wrote to the entity's transform, and derive the sim transform from the pose where the sim has to follow it. The parent's body comes first
	void importBody( pod::World& world, pod::PhysicsBody& body ) {
		auto& pose = body.pose;
		if ( pose.pass == bridgePass ) return;
		pose.pass = bridgePass;
		auto& transform = *body.entityTransform;
		pod::PhysicsBody* parent = transform.reference ? parentOf( world, body ) : NULL;
		if ( parent ) importBody( world, *parent );

		const bool first = !pose.valid;
		bool adopted = false;
		if ( first ) {
			pose.prevPosition = pose.currPosition = pose.presentedPosition = transform.position;
			pose.prevOrientation = pose.currOrientation = pose.presentedOrientation = transform.orientation;
			pose.valid = true;
		} else {
			// position axis by axis, orientation as a whole: gameplay that only turns a body (look rotation) or only changes one coordinate must not make it lose
			// the interpolated part of the movement it did not touch
			for ( int axis = 0; axis < 3; ++axis ) {
				if ( transform.position[axis] == pose.presentedPosition[axis] ) continue;
				pose.prevPosition[axis] = pose.currPosition[axis] = pose.presentedPosition[axis] = transform.position[axis];
				adopted = true;
			}
			if ( !same( transform.orientation, pose.presentedOrientation ) ) {
				pose.prevOrientation = pose.currOrientation = pose.presentedOrientation = transform.orientation;
				adopted = true;
			}
		}
		if ( adopted ) activate( body ); // something moved it (a teleport, a look rotation): a sleeping body is no longer where it fell asleep

		// the simulation's side was written to between steps (applyRotation, which a door that turns on its hinge calls every tick): that is the newer one, the pose follows it. Without
		// this a static or kinematic body under a reference, whose `sim` is made from the pose at every sync, would lose every such write
		const bool touched = body.simTouched && !first && !adopted;
		body.simTouched = false;
		if ( touched ) {
			if ( !transform.reference ) { pose.currPosition = body.sim.position; pose.currOrientation = body.sim.orientation; }
			else toLocal( parent ? parent->sim : uf::transform::flatten( *transform.reference ), body.sim.position, body.sim.orientation, pose.currPosition, pose.currOrientation );
		}

		if ( first || adopted || ( !touched && transform.reference && body.inverseMass == 0.0f ) ) {
			pod::Transform<> local = transform;
			local.position = pose.currPosition;
			local.orientation = pose.currOrientation;
			if ( !transform.reference ) { body.sim = local; body.sim.reference = NULL; }
			else body.sim = toWorld( parent ? parent->sim : uf::transform::flatten( *transform.reference ), local );
		}
	}
	// the state at the start of a fixed step is what the presented pose interpolates from
	void latch( pod::World& world ) {
		if ( !interpolating() ) return;
		for ( auto* body : world.bodies ) {
			if ( !bridged( *body ) ) continue;
			auto& pose = body->pose;
			pose.prevPosition = pose.currPosition;
			pose.prevOrientation = pose.currOrientation;
		}
	}
	// after a fixed step: the pose of a body that was simulated is what its sim transform is, in the space of the entity's parent. A body that did not move has nothing to hand over,
	// unless it is a dynamic one under a parent: its sim transform is its own, so when the parent moves what the entity holds has to change for it to stay where it is
	void capture( pod::World& world ) {
		for ( auto* pointer : world.bodies ) {
			auto& body = *pointer;
			if ( !bridged( body ) || !body.pose.valid ) continue;
			auto& pose = body.pose;
			auto& transform = *body.entityTransform;
			if ( !body.activity.awake && !( transform.reference && body.inverseMass != 0.0f ) ) continue;
			if ( !transform.reference ) {
				pose.currPosition = body.sim.position;
				pose.currOrientation = body.sim.orientation;
				continue;
			}
			pod::PhysicsBody* parent = parentOf( world, body );
			toLocal( parent ? parent->sim : uf::transform::flatten( *transform.reference ), body.sim.position, body.sim.orientation, pose.currPosition, pose.currOrientation );
		}
	}

namespace {
	// the events of a tick are those of all of the steps it made, not of the last: a tick is several steps (substeps, and a step for each fixed timestep that a slow frame spans), and what touched in an earlier of them and
	// had stopped by the last (a body that arrived and was stopped, a knock) was gone before a script was told, whatever it was, three times in four with four substeps. Only advance() asks for it: a step on its own clears
	// them, as it always did
	bool keepEvents = false;
}
	// the simulation proper: only touches the world and its bodies' own state (sim transforms, poses, velocities, BVHs), never an entity's transform
	void advance( pod::World& world, float dt ) {
		std::lock_guard<std::mutex> lock( worldMutex );
		if ( !uf::physics::settings.fixedStep ) {
			latch( world );
			if ( uf::physics::settings.substeps > 0 ) uf::physics::substep( world, dt, uf::physics::settings.substeps );
			else uf::physics::step( world, dt );
			capture( world );
			world.timeAccumulator = 0.0f;
			return;
		}
		float timestep = uf::physics::settings.timestep;
		world.timeAccumulator += dt;
		keepEvents = false; // (the first step of the tick clears the events of the one before)
		while ( world.timeAccumulator >= timestep ) {
			UF_PROFILE_ZONE("physics: fixed step");
			latch( world );
			if ( uf::physics::settings.substeps > 0 ) uf::physics::substep( world, timestep, uf::physics::settings.substeps );
			else uf::physics::step( world, timestep );
			capture( world );
			world.timeAccumulator -= timestep;
			keepEvents = true; // (and the ones after it keep what it made)
		}
		keepEvents = false;
	}

	struct {
		std::future<void> future;
		pod::World* world = NULL;
		float dt = 0;
	} inFlight;
}
void uf::physics::sync( pod::World& world ) {
	std::lock_guard<std::mutex> lock( ::worldMutex );
	{
		uf::stl::vector<uf::Object*> releases;
		{
			std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
			for ( auto it = pendingBodies.begin(); it != pendingBodies.end(); ) {
				if ( it->first != &world ) { ++it; continue; }
				insertBody( world, *it->second );
				it = pendingBodies.erase( it );
			}
			releases.swap( pendingReleases );
		}
		for ( auto* object : releases ) destroyChain( *object );
	}
	++::bridgePass;
	for ( auto* body : world.bodies ) if ( ::bridged( *body ) ) ::importBody( world, *body );
}
void uf::physics::present( pod::World& world ) {
	const float alpha = ::interpolating() && uf::physics::settings.fixedStep ? std::clamp( world.timeAccumulator / uf::physics::settings.timestep, 0.0f, 1.0f ) : 1.0f;
	for ( auto* pointer : world.bodies ) {
		auto& body = *pointer;
		if ( !::bridged( body ) || !body.pose.valid ) continue;
		auto& pose = body.pose;
		auto& transform = *body.entityTransform;
		// (a body that is not moving has nothing to interpolate: prev is curr)
		const bool lerped = alpha < 1.0f && ( !::same( pose.prevPosition, pose.currPosition ) || !::same( pose.prevOrientation, pose.currOrientation ) );
		auto position = lerped ? uf::vector::lerp( pose.prevPosition, pose.currPosition, (double) alpha ) : pose.currPosition;
		auto orientation = lerped ? uf::quaternion::slerp( pose.prevOrientation, pose.currOrientation, alpha ) : pose.currOrientation;
		if ( !::same( transform.position, position ) ) transform.position = position;
		if ( !::same( transform.orientation, orientation ) ) transform.orientation = orientation;
		pose.presentedPosition = position;
		pose.presentedOrientation = orientation;
	}
	if ( uf::physics::settings.fixedStep && uf::physics::settings.debugDraw.mask != pod::Collider::CATEGORY_NONE ) impl::draw( world, uf::physics::time::delta );
}
void uf::physics::dispatch() {
	if ( !uf::physics::settings.async || uf::scene::scenes.empty() ) return;
	uf::physics::join();
	auto& world = uf::physics::getWorld();
	uf::physics::sync( world );
	// the steps only touch the world's own state, so they can run while the renderer ticks; join() waits for them before anything reads the result
	auto promise = std::make_shared<std::promise<void>>();
	inFlight.future = promise->get_future();
	inFlight.world = &world;
	float dt = uf::physics::time::delta;
	uf::thread::queue( "Physics", [&world, dt, promise](){
		advance( world, dt );
		promise->set_value();
	});
}
void uf::physics::join() {
	if ( !inFlight.world ) return;
	inFlight.future.wait();
	auto* world = inFlight.world;
	inFlight.world = NULL;
	uf::physics::present( *world );
}
void uf::physics::tick( float dt ) {
	uf::physics::tick( uf::scene::getCurrentScene(), dt );
}
void uf::physics::tick( uf::Object& object, float dt ) {
	uf::physics::tick( object.getComponent<pod::World>(), dt );
}
namespace {
	// a body that is not where a world can have it (not a number, or kilometres under it) is said once, with what was left of the world: it was not otherwise to be seen what became of it, only that it was gone.
	// Looked for every few seconds, not every frame
	void watch( pod::World& world ) {
		static std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
		static uf::stl::unordered_set<const pod::PhysicsBody*> said;
		const auto now = std::chrono::steady_clock::now();
		if ( now - last < std::chrono::seconds( 4 ) ) return;
		last = now;
		size_t awake = 0, dynamic = 0;
		for ( auto* body : world.bodies ) { if ( body->inverseMass == 0.0f ) continue; ++dynamic; if ( body->activity.awake ) ++awake; }
		for ( auto* body : world.bodies ) {
			if ( !body || body->inverseMass == 0.0f || said.count( body ) ) continue;
			const auto& p = body->sim.position; const auto& v = body->velocity;
			const bool finite = std::isfinite( p.x ) && std::isfinite( p.y ) && std::isfinite( p.z ) && std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
			if ( finite && p.y > -500.0f ) continue;
			said.insert( body );
			UF_MSG_WARNING( "Physics: `{}` is out of the world, at {:.1f} {:.1f} {:.1f} with velocity {:.1f} {:.1f} {:.1f} ({}, {} of {} dynamic bodies awake, {} bodies)", body->object ? body->object->getName() : uf::stl::string( "?" ), p.x, p.y, p.z, v.x, v.y, v.z, finite ? "finite" : "NOT A NUMBER", awake, dynamic, world.bodies.size() );
		}
	}
}
namespace {
	// where a body's state first stops being a number: after each stage of a step the bodies are looked at, and the first that has gone (a body once, at the first stage that it is seen in) is said, with what it was at: the
	// stage that makes a NaN is the one to look in. `engine.physics.watch` (on) turns it off
	bool checkStage( const char* stage, const uf::stl::vector<pod::PhysicsBody*>& bodies ) {
		static const bool on = uf::config["engine"]["physics"]["watch"].as<bool>( true );
		if ( !on ) return true;
		static uf::stl::unordered_set<const pod::PhysicsBody*> said;
		bool all = true;
		for ( auto* body : bodies ) {
			if ( !body || body->inverseMass == 0.0f ) continue;
			const auto& p = body->sim.position; const auto& q = body->sim.orientation; const auto& v = body->velocity; const auto& w = body->angularVelocity;
			if ( uf::vector::isValid( p ) && uf::vector::isValid( q ) && uf::vector::isValid( v ) && uf::vector::isValid( w ) ) continue;
			all = false;
			if ( !said.insert( body ).second ) continue;
			UF_MSG_WARNING( "Physics: `{}` is not a number after `{}`: position {:.3f} {:.3f} {:.3f}, orientation {:.3f} {:.3f} {:.3f} {:.3f}, velocity {:.3f} {:.3f} {:.3f}, angular velocity {:.3f} {:.3f} {:.3f}, inverse mass {}, awake {}, collider {}", body->object ? body->object->getName() : uf::stl::string( "?" ), stage, p.x, p.y, p.z, q.x, q.y, q.z, q.w, v.x, v.y, v.z, w.x, w.y, w.z, body->inverseMass, body->activity.awake, int( body->collider.type ) );
		}
		return all;
	}
}
void uf::physics::tick( pod::World& world, float dt ) {
	// everything on the calling thread: adopt, simulate, present
	uf::physics::sync( world );
	advance( world, dt );
	uf::physics::present( world );
	watch( world );
}
void uf::physics::terminate() {
	uf::physics::terminate( uf::scene::getCurrentScene() );
}
void uf::physics::terminate( uf::Object& object ) {
	uf::physics::terminate( object.getComponent<pod::World>() );
}
void uf::physics::terminate( pod::World& world ) {
	if ( inFlight.world == &world ) uf::physics::join();
	std::lock_guard<std::mutex> lock( ::worldMutex );
	// a body's storage belongs to its object (the first body of an object is a component of it, the rest of a compound's chain are heap allocated), so go through the objects
	uf::stl::vector<uf::Object*> objects;
	{
		std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
		for ( auto it = pendingBodies.begin(); it != pendingBodies.end(); ) {
			if ( it->first != &world ) { ++it; continue; }
			insertBody( world, *it->second );
			it = pendingBodies.erase( it );
		}
		objects.swap( pendingReleases );
	}
	for ( auto* body : world.bodies ) objects.emplace_back( body->object );
	std::sort( objects.begin(), objects.end() );
	objects.erase( std::unique( objects.begin(), objects.end() ), objects.end() );
	for ( auto* object : objects ) if ( object ) destroyChain( *object );
	world.bodies.clear(); // (bodies that had no object to go through)
	++world.bodiesRevision;
	world.activeCollisions.clear();
	world.previousCollisions.clear();
	world.collisionEvents.clear();
	world.eventIndex.valid = false;
	world.staticBvh.dirty = world.dynamicBvh.dirty = true;
}

// Implementation
void uf::physics::substep( pod::World& world, float dt, int substeps ) {
	float h = dt / substeps;
	const bool kept = keepEvents;
	for ( auto i = 0; i < substeps; ++i ) {
		if ( i > 0 ) keepEvents = true;
		uf::physics::step( world, h );
	}
	keepEvents = kept;
}
void uf::physics::step( pod::World& world, float dt ) {
	Stages stage;
	stage.next("physics: integrate");
	auto& bodies = world.bodies;
	auto& constraints = world.constraints;
	auto& dynamicBvh = world.dynamicBvh;
	auto& staticBvh = world.staticBvh;
	auto& activeCollisions = world.activeCollisions;
	auto& collisionEvents = world.collisionEvents;

	auto& previousCollisions = world.previousCollisions;
	std::swap( previousCollisions, activeCollisions );
	// events describe the most recent tick: scripts read them as "what is touching me right now", so a tick without a step keeps the last step's
	if ( !keepEvents ) collisionEvents.clear();
	world.eventIndex.valid = false;

	if ( bodies.empty() ) {
		// nothing can be colliding; do not keep pointers to bodies that are gone
		previousCollisions.clear();
		activeCollisions.clear();
		return;
	}

	++uf::physics::settings.frameCounter;

	activeCollisions.reserve(previousCollisions.size());

	uf::profile::count( "physics: bodies", bodies.size() );
	uf::profile::count( "physics: steps" );

	checkStage( "the start of a step (what was adopted from the entities, and what the step before left)", bodies );
	for ( auto* body : bodies ) impl::integrateKinematic( *body, dt );
	for ( auto* body : bodies ) impl::integrate( *body, dt );
	checkStage( "integrating the velocities", bodies );
	// a body without mass that moves (scripts drive doors and lifts through setVelocity) would invalidate the static BVH on every step it moves, so it is kept with the
	// dynamic bodies, which refit, for as long as it does; starting and stopping each cost one rebuild
	bool kinematicMoving = false;
	for ( auto* body : bodies ) {
		if ( body->inverseMass != 0.0f ) continue;
		bool moving = body->activity.awake && ( uf::vector::magnitude( body->velocity ) > 0.0f || uf::vector::magnitude( body->angularVelocity ) > 0.0f );
		kinematicMoving |= moving;
		if ( moving || body->activity.kinematic ) body->bounds = impl::computeAABB( *body ); // nothing else refreshes the bounds of a body that is not simulated
		if ( moving == body->activity.kinematic ) continue;
		body->activity.kinematic = moving;
		staticBvh.dirty = dynamicBvh.dirty = true;
	}
	stage.next("physics: bvh update");

	// rebuild static bvh if dirty
	if ( staticBvh.dirty && uf::physics::settings.useSplitBvhs ) {
		uf::profile::count( "physics: static bvh rebuilds" );
		impl::buildBroadphaseBVH( staticBvh, bodies, uf::physics::settings.broadphaseBvhCapacity, uf::physics::settings.useSplitBvhs, true ); // (re)build
	}

	auto decision = impl::decideBVHUpdate( dynamicBvh, bodies, uf::physics::settings.bvhUpdatePolicy, uf::physics::settings.frameCounter );
	// the policy lets a leaf lag a quarter of its size behind its body, fine for things that fall but not for a door that closes on someone: while one moves, its bounds are exact
	if ( decision == pod::BVH::UpdatePolicy::Decision::NONE && kinematicMoving ) decision = pod::BVH::UpdatePolicy::Decision::REFIT;
	switch ( decision ) {
		case pod::BVH::UpdatePolicy::Decision::REBUILD: {
			uf::profile::count( "physics: dynamic bvh rebuilds" );
			impl::buildBroadphaseBVH( dynamicBvh, bodies, uf::physics::settings.broadphaseBvhCapacity, uf::physics::settings.useSplitBvhs, false ); // (re)build
		} break;
		case pod::BVH::UpdatePolicy::Decision::REFIT: {
			uf::profile::count( "physics: dynamic bvh refits" );
			impl::refitBVH( dynamicBvh, bodies ); // refit
		} break;
		case pod::BVH::UpdatePolicy::Decision::NONE:
		default: {
			// no-op
		} break;
	}

	stage.next("physics: broadphase queries");

	// query for overlaps
	STATIC_THREAD_LOCAL(pod::BVH::pairs_t, pairs); // (kept from step to step, like the islands: queryOverlaps reserved a fresh vector of them every time)
	impl::queryOverlaps( dynamicBvh, pairs );
	if ( uf::physics::settings.useSplitBvhs ) {
		impl::queryOverlaps( dynamicBvh, staticBvh, pairs );
	}

	stage.next("physics: islands");

	// build islands from overlaps
	static thread_local uf::stl::vector<pod::Island> islands; // (not cleared here: buildIslands takes last step's apart for its buffers)
	impl::buildIslands( pairs, bodies, constraints, islands );

	stage.next("physics: narrowphase & solvers");

	if ( uf::physics::settings.warmupSolver ) impl::prepareManifoldCache( uf::physics::settings.manifoldsCache, islands, bodies );

	// iterate islands
	//#pragma omp parallel for schedule(dynamic)
#if UF_ENV_DREAMCAST
	bool multithread = false;
#else
	bool multithread = true;
#endif
	auto tasks = uf::thread::schedule(multithread, true);
	for ( auto& island : islands ) tasks.queue([&]{
		UF_PROFILE_ZONE("physics: island task");
		auto& manifolds = island.manifolds;
		auto& constraints = island.constraints;
		auto& active = island.active;
		auto& events = island.events;
		manifolds.clear();
		active.clear();
		events.clear();

		// sleeping island, skip (asleep islands shouldn't ever be in here)
		if ( !island.awake ) return;

		// pairs of bodies that shouldn't ever collide
		uf::stl::unordered_set<size_t> ignorePairs;
		// mark constraining objects as non-colliding (to-do: add a flag)
		for ( auto& constraint : constraints ) {
			ignorePairs.insert( impl::makePairKey( *constraint->a, *constraint->b ) );
		}

		// iterate overlap pairs
		{
		UF_PROFILE_ZONE("physics: manifolds");
		for ( auto& [ ia, ib ] : island.pairs ) {
			auto& a = *bodies[ia];
			auto& b = *bodies[ib];
			auto pairKey = impl::makePairKey( a, b );

			pod::Manifold manifold;
			// the contacts' buffer comes from last step's manifolds of this island, and goes back to them if this pair turns out not to be in contact: it is not allocated every step
			if ( !island.spareContacts.empty() ) { manifold.points = std::move( island.spareContacts.back() ); island.spareContacts.pop_back(); }
			struct Recycle {
				pod::Island& island; pod::Manifold& manifold;
				~Recycle() { if ( manifold.points.capacity() ) { manifold.points.clear(); island.spareContacts.emplace_back( std::move( manifold.points ) ); } }
			} recycle{ island, manifold };
			// marked as ignored
			if ( ignorePairs.find( pairKey ) != ignorePairs.end() ) continue;
			// did not collide
			if ( !impl::generateManifold( a, b, manifold, dt ) ) continue;

			// (every narrowphase function writes its normals from A towards B, which Narrowphase_NormalsPointFromAToB checks for every shape pair there is a test for. This
			// used to flip any normal with dot(normal, contact point - A's transform origin) < 0: for a floor whose origin is at the surface that is every contact that
			// sinks below it, turned into one pulling the body in, an energy source: a stack of boxes never settled, and a level mesh's origin can be anywhere)
			// compute local points (for reprojection)
			impl::computeLocalManifold( manifold );
			// retrieve accumulated impulses
			if ( uf::physics::settings.warmupSolver ) {
				auto it = uf::physics::settings.manifoldsCache.find( pairKey );
				if ( it != uf::physics::settings.manifoldsCache.end() ) impl::retrieveManifold( manifold, it->second );
			}
			// merge similar contacts from a mesh to ensure continuity
			if ( a.collider.type == pod::ShapeType::MESH || b.collider.type == pod::ShapeType::MESH ) {
				impl::mergeManifold( manifold );
			}
			// keep four most important contacts
			impl::reduceManifold( manifold );
			// no points remained, skip
			if ( manifold.points.empty() ) continue;
			// wake up bodies
			if ( a.activity.awake && !b.activity.awake ) impl::wakeBody( b );
			if ( b.activity.awake && !a.activity.awake ) impl::wakeBody( a );
			// mark as grounded
			bool isTrigger = (a.collider.category & pod::Collider::CATEGORY_TRIGGER) || (b.collider.category & pod::Collider::CATEGORY_TRIGGER);
			if ( !isTrigger ) for ( auto& c : manifold.points ) {
				if ( std::fabs(uf::vector::dot(c.normal, pod::Vector3f{0,1,0})) > uf::physics::settings.groundedThreshold ) {
					// only mark if contact point is below body
					// (and only a body that belongs to this island: a static one is shared by every island that touches it, these run in parallel, and nothing reads a static body's flags)
					if ( a.inverseMass != 0.0f && c.point.y < impl::getPosition(a).y ) {
						a.activity.grounded = true;
						if ( b.inverseMass == 0.0f ) a.activity.referenceFrame = &b;
					}
					if ( b.inverseMass != 0.0f && c.point.y < impl::getPosition(b).y ) {
						b.activity.grounded = true;
						if ( a.inverseMass == 0.0f ) b.activity.referenceFrame = &a;
					}
				}
			}

			// store manifold
			manifolds.emplace_back( std::move( manifold ) );
		}
		}
		// pass manifolds to solver
		{ UF_PROFILE_ZONE("physics: velocity solver"); impl::solveIsland( manifolds, constraints, dt ); }
		// do position correction
		{ UF_PROFILE_ZONE("physics: position solver"); impl::solvePositions( manifolds, dt ); }
		// cache manifold positions
		{ UF_PROFILE_ZONE("physics: manifold cache"); impl::updateManifoldCache( island, previousCollisions, uf::physics::settings.manifoldsCache ); }
	});
	uf::thread::execute( tasks );
	checkStage( "the contacts and the joints (narrowphase, the velocity and position solvers)", bodies );
	stage.next("physics: events");

	{
		activeCollisions.clear();
		size_t totalActive = 0;
		size_t totalEvents = 0;
		for ( const auto& island : islands ) {
			totalActive += island.active.size();
			totalEvents += island.events.size();
		}

		activeCollisions.clear();
		activeCollisions.reserve(totalActive);
		collisionEvents.reserve(collisionEvents.size() + totalEvents);

		for ( auto& island : islands ) {
			activeCollisions.insert(activeCollisions.end(), island.active.begin(), island.active.end());
			collisionEvents.insert(collisionEvents.end(), island.events.begin(), island.events.end());
		}

		std::sort(activeCollisions.begin(), activeCollisions.end());

		

		auto itPrev = previousCollisions.begin();
		auto itAct = activeCollisions.begin();
		STATIC_THREAD_LOCAL(uf::stl::vector<pod::PairState>, carried);

		while ( itPrev != previousCollisions.end() ) {
			// not found this step
			if ( itAct == activeCollisions.end() || itPrev->pairKey < itAct->pairKey ) {
				if ( resting( *itPrev->a ) && resting( *itPrev->b ) ) {
					// neither body was simulated (both asleep, or asleep on something static): the pair has not been looked at, so it has not ended. Sleeping does not end a contact
					// (the engines this is modelled on keep it touching, and without end-touch events): it stays, and keeps being reported as touching, because scripts read the
					// events as "what is touching me now" (a prop that went to sleep inside a trigger used to fire OnEndTouch)
					carried.emplace_back( *itPrev );
					collisionEvents.emplace_back(pod::CollisionEvent{
						.state = pod::CollisionState::SUSTAIN,
						.a = itPrev->a,
						.b = itPrev->b,
						.point = itPrev->point,
						.normal = itPrev->normal,
						.impulse = 0.0f, // (not a stale impulse: nothing is pressing on anything that is asleep)
						.featureA = itPrev->featureA,
						.featureB = itPrev->featureB,
					});
				} else {
					// exiting
					collisionEvents.emplace_back(pod::CollisionEvent{
						.state = pod::CollisionState::EXIT,
						.a = itPrev->a,
						.b = itPrev->b,
					});

					if ( uf::physics::settings.warmupSolver ) uf::physics::settings.manifoldsCache.erase(itPrev->pairKey);
				}
				++itPrev;
			}
			// sustained collision
			else if ( itPrev->pairKey == itAct->pairKey ) {
				++itPrev;
				++itAct;
			}
			// new collision
			else {
				++itAct;
			}
		}
		if ( !carried.empty() ) {
			activeCollisions.insert( activeCollisions.end(), carried.begin(), carried.end() );
			std::sort( activeCollisions.begin(), activeCollisions.end() );
		}
		world.eventIndex.valid = false;
		// whoever is touching something has something to look at: wake the entities (their scripts and behaviors sleep until something does, see uf::scene::registerSleeper)
		for ( auto& event : collisionEvents ) {
			if ( event.a && event.a->object ) event.a->object->wake();
			if ( event.b && event.b->object ) event.b->object->wake();
		}
		//for ( auto& event : collisionEvents ) {
		//	UF_MSG_DEBUG("event: state={}, a={}, b={}, point={}, normal={}, impulse={}", (int) event.state, uf::string::toString( *event.a->object ), uf::string::toString( *event.b->object ), uf::string::toString( event.point ), uf::string::toString( event.normal ), event.impulse );
		//}

	}


	stage.next("physics: snap & unflatten");
	// snap velocities of bodies
	for ( auto* b : bodies ) impl::snapVelocity( *b, dt );
	checkStage( "snapping the velocities", bodies );

	stage.end();
}

void uf::physics::setMass( pod::PhysicsBody& body, float mass ) {
	body.inverseMass = 1.0f / mass;
	uf::physics::updateInertia( body );
}

void uf::physics::setColliderCategory( pod::PhysicsBody& body, uint32_t category ) {
	body.collider.category = category;
}
void uf::physics::setColliderCategory( pod::PhysicsBody& body, const uf::stl::string& category ) {
	auto c = uf::string::uppercase( category );
	if ( c == "NONE" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_NONE );
	if ( c == "STATIC" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_STATIC );
	if ( c == "DYNAMIC" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_DYNAMIC );
	if ( c == "PLAYER" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_PLAYER );
	if ( c == "NPC" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_NPC );
	if ( c == "TRIGGER" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_TRIGGER );
	if ( c == "PROJECTILE" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_PROJECTILE );
	if ( c == "INTERACTABLE" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_INTERACTABLE );
	if ( c == "CHARACTER" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_CHARACTER );
	if ( c == "ALL" ) return uf::physics::setColliderCategory( body, pod::Collider::CATEGORY_ALL );
}
void uf::physics::setColliderMask( pod::PhysicsBody& body, uint32_t mask ) {
	body.collider.mask = mask;
}
void uf::physics::setColliderGroup( pod::PhysicsBody& body, uint32_t group, uint32_t index, uint64_t ignores ) {
	body.collider.group = group;
	body.collider.groupIndex = index & 63;
	body.collider.groupIgnores = ignores;
}
void uf::physics::setColliderMask( pod::PhysicsBody& body, const uf::stl::string& mask ) {
	auto m = uf::string::uppercase( mask );
	if ( m == "NONE" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_NONE );
	if ( m == "STATIC" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_STATIC );
	if ( m == "DYNAMIC" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_DYNAMIC );
	if ( m == "PLAYER" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_PLAYER );
	if ( m == "NPC" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_NPC );
	if ( m == "TRIGGER" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_TRIGGER );
	if ( m == "PROJECTILE" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_PROJECTILE );
	if ( m == "CHARACTER" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_CHARACTER );
	if ( m == "PHYSICAL" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_PHYSICAL );
	if ( m == "ALL" ) return uf::physics::setColliderMask( body, pod::Collider::MASK_ALL );
}
void uf::physics::setGravity( pod::PhysicsBody& body, const pod::Vector3f& gravity ) {
	body.gravity = gravity;
}
pod::Vector3f uf::physics::getGravity( pod::PhysicsBody& body ) {
	return uf::vector::isValid( body.gravity ) ? body.gravity : ( body.world ? body.world->gravity : pod::Vector3f{} );
}

void uf::physics::update( pod::PhysicsBody& body ) {
	body.bounds = impl::computeAABB( body );
	uf::physics::updateInertia( body );

	if ( !body.world ) return; // destroyed
	if ( body.inverseMass == 0.0f ) {
		body.world->staticBvh.dirty = true;
	} else {
		body.world->dynamicBvh.dirty = true;
	}
}
void uf::physics::updateInertia( pod::PhysicsBody& body ) {
	if ( body.inverseMass == 0.0f ) {
		body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
		return;
	}

	float mass = 1.0f / body.inverseMass;
	pod::Vector3f inertiaTensor = {};
	switch ( body.collider.type ) {
		case pod::ShapeType::AABB: {
			pod::Vector3f dims = (body.collider.aabb.max - body.collider.aabb.min);
			pod::Vector3f dimsSq = dims * dims;
			inertiaTensor = pod::Vector3f{ dimsSq.y + dimsSq.z, dimsSq.x + dimsSq.z, dimsSq.x + dimsSq.y } * (mass / 12.0f);
			inertiaTensor = uf::vector::max( inertiaTensor, { EPS, EPS, EPS } );
			body.inverseInertiaTensor = 1.0f / inertiaTensor;
		} break;
		case pod::ShapeType::OBB: {
			pod::Vector3f dims = body.collider.obb.extent * 2.0f;
			pod::Vector3f dimsSq = dims * dims;
			inertiaTensor = pod::Vector3f{ dimsSq.y + dimsSq.z, dimsSq.x + dimsSq.z, dimsSq.x + dimsSq.y } * (mass / 12.0f);
			inertiaTensor = uf::vector::max( inertiaTensor, { EPS, EPS, EPS } );
			body.inverseInertiaTensor = 1.0f / inertiaTensor;
		} break;
		case pod::ShapeType::SPHERE: {
			float I = 0.4f * mass * body.collider.sphere.radius * body.collider.sphere.radius;
			float invI = 1.0f / I;
			inertiaTensor = { I, I, I };
			body.inverseInertiaTensor = { invI, invI, invI };
		} break;
		case pod::ShapeType::CAPSULE: {
			float r = body.collider.capsule.radius;
			float h = uf::vector::norm( body.collider.capsule.up ) * 2.0f; // full cyl height

			float Ixx = 0.25f * mass * r * r + (1.0f/12.0f) * mass * h * h;
			float Iyy = 0.5f * mass * r * r;
			float Izz = Ixx;

			inertiaTensor = { Ixx, Iyy, Izz };
			body.inverseInertiaTensor = { 1.0f/Ixx, 1.0f/Iyy, 1.0f/Izz };
		} break;
		case pod::ShapeType::MESH:
		case pod::ShapeType::CONVEX_HULL: {
			const auto& bvh = *body.collider.mesh.bvh;

		#if 1
			// use local-space bounds (body.bounds is world-space and depends on the body's rotation)
			pod::Vector3f dims = (bvh.rootBounds.max - bvh.rootBounds.min);
			pod::Vector3f dimsSq = dims * dims;
			inertiaTensor = pod::Vector3f{ dimsSq.y + dimsSq.z, dimsSq.x + dimsSq.z, dimsSq.x + dimsSq.y } * (mass / 12.0f);
			inertiaTensor = uf::vector::max( inertiaTensor, { EPS, EPS, EPS } );
			body.inverseInertiaTensor = 1.0f / inertiaTensor;
		#else
			pod::Matrix3f inertia = {};
			float totalVolume = 0.0f;

			// compute total volume
			for ( size_t i = 0; i < bvh.nodes.size(); ++i ) {
				if ( bvh.nodes[i].getCount() == 0 ) continue;
				const auto& box = bvh.bounds[i];

				auto extents = box.max - box.min;
				totalVolume += extents.x * extents.y * extents.z;
			}

			if ( totalVolume < EPS ) {
				inertiaTensor = { FLT_MAX, FLT_MAX, FLT_MAX };
				body.inverseInertiaTensor = { 0.0f, 0.0f, 0.0f };
			} else {
				// accumulate inertia
				for ( size_t i = 0; i < bvh.nodes.size(); ++i ) {
					if ( bvh.nodes[i].getCount() == 0 ) continue;
					const auto& box = bvh.bounds[i];

					auto extents = box.max - box.min;
					float mass = mass * extents.x * extents.y * extents.z / totalVolume;

					// inertia tensor of a box about its center
					float x2 = extents.x * extents.x;
					float y2 = extents.y * extents.y;
					float z2 = extents.z * extents.z;

					pod::Matrix3f Ibox;
					Ibox(0,0) = (1.0f/12.0f) * mass * (y2 + z2);
					Ibox(1,1) = (1.0f/12.0f) * mass * (x2 + z2);
					Ibox(2,2) = (1.0f/12.0f) * mass * (x2 + y2);

					// parallel axis theorem
					pod::Vector3f center = (box.min + box.max) * 0.5f;
					pod::Vector3f d = center; // relative to mesh COM (assume COM at origin for now)
					float dist2 = uf::vector::magnitude( d );

					pod::Matrix3f pat = uf::matrix::identityi<pod::Matrix3f>() * (mass * dist2);
					pat -= uf::matrix::outerProduct(d, d) * mass;

					inertia += Ibox + pat;
				}
				
				inertiaTensor = { inertia(0,0), inertia(1,1), inertia(2,2) };
				body.inverseInertiaTensor = 1.0f / inertiaTensor;
			}
		#endif
		} break;
		// to-do: add others
		default: {
		} break;
	}
}
void uf::physics::applyForce( pod::PhysicsBody& body, const pod::Vector3f& force ) {
	if ( body.inverseMass == 0.0f ) return;
	::activate( body );
	body.forceAccumulator += force;
}
void uf::physics::applyForceAtPoint( pod::PhysicsBody& body, const pod::Vector3f& force, const pod::Vector3f& point ) {
	if ( body.inverseMass == 0.0f ) return;
	::activate( body );
	// linear force
	body.forceAccumulator += force;
	// angular force
	pod::Vector3f r = point - impl::getPosition( body );
	body.torqueAccumulator += uf::vector::cross( r, force );
}
void uf::physics::applyImpulse( pod::PhysicsBody& body, const pod::Vector3f& impulse ) {
	if ( body.inverseMass == 0.0f ) return; ::activate( body );
	body.velocity += impulse * body.inverseMass;
}
void uf::physics::applyTorque( pod::PhysicsBody& body, const pod::Vector3f& torque ) {
	if ( body.inverseMass == 0.0f ) return; ::activate( body );
	body.torqueAccumulator += torque;
}
void uf::physics::setVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.velocity = v;
}
void uf::physics::applyVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.velocity += v;
}
void uf::physics::setAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.angularVelocity = v;
}
void uf::physics::setAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt ) {
	if ( !dt ) dt = uf::physics::time::delta;
	auto nq = uf::quaternion::normalize( q );
	// use |w| so the rotation takes the short way around (w < 0 would give an angle > PI)
	float angle = 2.0f * std::acos( std::clamp( std::fabs( nq.w ), 0.0f, 1.0f ) );
	float sinHalfAngle = std::sqrt( std::max( 0.0f, 1.0f - nq.w * nq.w ) );

	pod::Vector3f axis{ 0, 0, 0 };
	if ( sinHalfAngle > EPS ) {
		axis.x = nq.x / sinHalfAngle;
		axis.y = nq.y / sinHalfAngle;
		axis.z = nq.z / sinHalfAngle;
	}

	::activate( body );
	body.angularVelocity = axis * ( angle / dt );
}
void uf::physics::applyAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& v ) {
	::activate( body );
	body.angularVelocity += v;
}
void uf::physics::applyAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt ) {
	if ( !dt ) dt = uf::physics::time::delta;
	auto nq = uf::quaternion::normalize( q );
	// use |w| so the rotation takes the short way around (w < 0 would give an angle > PI)
	float angle = 2.0f * std::acos( std::clamp( std::fabs( nq.w ), 0.0f, 1.0f ) );
	float sinHalfAngle = std::sqrt( std::max( 0.0f, 1.0f - nq.w * nq.w ) );

	pod::Vector3f axis{ 0, 0, 0 };
	if ( sinHalfAngle > EPS ) {
		axis.x = nq.x / sinHalfAngle;
		axis.y = nq.y / sinHalfAngle;
		axis.z = nq.z / sinHalfAngle;
	}

	::activate( body );
	body.angularVelocity += axis * ( angle / dt );
}
void uf::physics::applyRotation( pod::PhysicsBody& body, const pod::Quaternion<>& q ) {
	::activate( body );
	uf::transform::rotate( *body.transform, q );
	( body.owner ? body.owner : &body )->simTouched = true; // (the owner is the body that keeps the pose and the sim transform of a compound)
}
void uf::physics::applyRotation( pod::PhysicsBody& body, const pod::Vector3f& axis, float angle ) {
	uf::physics::applyRotation( body, uf::quaternion::axisAngle( axis, angle ) );
}
pod::World& uf::physics::getWorld() {
	auto& scene = uf::scene::getCurrentScene();
	return scene.getComponent<pod::World>();
}
const pod::CollisionEvent::events_t& uf::physics::getCollisionEvents( const pod::World& world ) {
	return world.collisionEvents;
}
namespace {
	// the entries of `body` in the world's event index (built first if the events changed since): [first, last), valid while `index.mutex` is held
	template<typename F> void withEventsOf( const pod::PhysicsBody& body, F&& fun ) {
		const auto& world = *body.world;
		const auto& events = uf::physics::getCollisionEvents( world );
		auto& index = world.eventIndex;
		std::lock_guard<std::mutex> lock( index.mutex );
		if ( !index.valid || index.data != events.data() || index.size != events.size() ) {
			index.entries.clear();
			index.entries.reserve( events.size() * 2 );
			for ( uint32_t i = 0; i < events.size(); ++i ) {
				index.entries.emplace_back( events[i].a, i );
				if ( events[i].b != events[i].a ) index.entries.emplace_back( events[i].b, i );
			}
			std::sort( index.entries.begin(), index.entries.end() );
			index.data = events.data(); index.size = events.size(); index.valid = true;
		}
		const pod::PhysicsBody* key = &body;
		auto first = std::lower_bound( index.entries.begin(), index.entries.end(), key, []( const auto& entry, const pod::PhysicsBody* body ) { return entry.first < body; } );
		auto last = first;
		while ( last != index.entries.end() && last->first == key ) ++last;
		fun( events, first, last );
	}
}
bool uf::physics::hasCollisionEvents( const pod::PhysicsBody& body ) {
	if ( !body.world ) return false; // destroyed
	bool any = false;
	withEventsOf( body, [&]( const auto& events, auto first, auto last ) { any = first != last; } );
	return any;
}
pod::CollisionEvent::events_t uf::physics::getCollisionEvents( const pod::PhysicsBody& body ) {
	pod::CollisionEvent::events_t res;
	if ( !body.world ) return res; // destroyed
	withEventsOf( body, [&]( const auto& events, auto first, auto last ) {
		res.reserve( last - first ); // (one allocation, not the 1, 2, 4... of growing it)
		for ( ; first != last; ++first ) res.emplace_back( events[first->second] );
	});
	return res;
}
uf::stl::vector<size_t> uf::physics::getTouching( const pod::PhysicsBody& body ) {
	uf::stl::vector<size_t> res;
	if ( !body.world ) return res; // destroyed
	withEventsOf( body, [&]( const auto& events, auto first, auto last ) {
		res.reserve( last - first );
		for ( ; first != last; ++first ) {
			const auto& event = events[first->second];
			const pod::PhysicsBody* other = event.a == &body ? event.b : event.a;
			if ( other && other != &body && other->object ) res.emplace_back( other->object->getUid() );
		}
	});
	return res;
}
uf::stl::string uf::physics::getCollisionMaterialName( const pod::CollisionEvent& event ) {
	// featureA belongs to body a and featureB to body b, use the one from the mesh body
	auto* mesh = event.a->collider.type == pod::ShapeType::MESH ? event.a : event.b;
	auto triID = ( mesh == event.a ) ? event.featureA : event.featureB;
	return impl::getMaterialName( *mesh, triID );
}

// body creation
pod::PhysicsBody& uf::physics::create( pod::World& world, uf::Object& object, float mass, const pod::Vector3f& positionOffset, const pod::Quaternion<>& orientationOffset ) {
	auto& root = object.getComponent<pod::PhysicsBody>();
	auto isRoot = !root.world;
	auto& body = isRoot ? root : *(new pod::PhysicsBody);
	// initial initialization
	body.world = &world;
	body.object = &object;
	body.entityTransform = &object.getComponent<pod::Transform<>>();
	body.owner = isRoot ? &body : &root;
	body.transform = &root.sim; // (the bodies of a compound share the first one's sim transform, as they shared the entity's)
	if ( isRoot ) { body.sim = uf::transform::flatten( *body.entityTransform ); body.sim.reference = NULL; }
	body.offsetPosition = positionOffset;
	body.offsetOrientation = orientationOffset;
	body.inverseMass = mass == 0.0f ? 0.0f : 1.0f / mass;
	body.collider.type = {};

	// append next in chain
	int children = 0;
	if ( !isRoot ) {
		auto* current = &root;
		while ( current->next ) {
			++children;
			current = current->next;
		}
		current->next = &body;
	}

	if ( body.inverseMass == 0.0f ) {
		uf::physics::setColliderCategory(body, "STATIC");
		uf::physics::setColliderMask(body, "STATIC");
		world.staticBvh.dirty = true; // mark as dirty
	} else {
		uf::physics::setColliderCategory(body, "DYNAMIC");
		uf::physics::setColliderMask(body, "DYNAMIC");
		world.dynamicBvh.dirty = true; // mark as dirty
	}

	// insert into world if not already inserted
	{
		std::unique_lock<std::mutex> lock( ::worldMutex, std::try_to_lock );
		if ( lock.owns_lock() ) {
			insertBody( world, body );
		} else {
			std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
			pendingBodies.emplace_back( &world, &body );
		}
	}

	return body;
}

pod::PhysicsBody& uf::physics::create( uf::Object& object, float mass, const pod::Vector3f& positionOffset, const pod::Quaternion<>& orientationOffset ) {
	return create( getWorld(), object, mass, positionOffset, orientationOffset );
}

void uf::physics::destroy( uf::Object& object ) {
	if ( !object.hasComponent<pod::PhysicsBody>() ) return;
	std::lock_guard<std::mutex> lock( ::worldMutex );
	{
		std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
		pendingReleases.erase( std::remove( pendingReleases.begin(), pendingReleases.end(), &object ), pendingReleases.end() );
	}
	destroyChain( object );
}
void uf::physics::destroy( pod::PhysicsBody& body ) {
	if ( !body.world ) return;
	std::lock_guard<std::mutex> lock( ::worldMutex );
	detach( body );
	freeCollider( body );
	body.world = NULL;
}
void uf::physics::queueDestroy( uf::Object& object ) {
	if ( !object.hasComponent<pod::PhysicsBody>() ) return;
	if ( !object.getComponent<pod::PhysicsBody>().world ) return;
	std::lock_guard<std::mutex> pendingLock( ::pendingMutex );
	if ( std::find( pendingReleases.begin(), pendingReleases.end(), &object ) == pendingReleases.end() ) pendingReleases.emplace_back( &object );
}

