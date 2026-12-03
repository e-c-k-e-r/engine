#pragma once

#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/math/shapes.h>
#include <uf/utils/math/transform.h>

#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/stack.h>

#include <uf/engine/object/object.h>
#include <uf/utils/mesh/mesh.h>

#include <cfloat>
#include <atomic>
#include <mutex>

#define ASSERT_COLLIDER_TYPES( A, B ) UF_ASSERT( a.collider.type == pod::ShapeType::A && b.collider.type == pod::ShapeType::B );

#define REORIENT_NORMALS_ON_FETCH 0
#define REORIENT_NORMALS_ON_CONTACT 0

#define REVERSE_COLLIDER( a, b, fun )\
	auto start = manifold.points.size();\
	if ( !::fun( b, a, manifold ) ) return false;\
	for ( auto i = start; i < manifold.points.size(); ++i ) manifold.points[i].normal = -manifold.points[i].normal;\
	return true;

// Forward declates
namespace pod {
	struct World;
	struct PhysicsBody; 
}

// GJK
namespace pod {
	struct SupportPoint {
		pod::Vector3f p;
		pod::Vector3f pA;
		pod::Vector3f pB;
	};

	struct Simplex {
		uf::stl::vector<pod::SupportPoint> pts;
	};

	struct Face {
		pod::SupportPoint a, b, c;
		pod::Vector3f normal;
		float distance;
	};
}

// Constraints
namespace pod {
	enum class ConstraintType {
		BALL_AND_SOCKET,
		HINGE,
		CONE_TWIST,
		RAGDOLL,
		SLIDER,
		DISTANCE,
		WELD,
		SPRING,
		PIN,
		//CONTACT
	};

	// cannot provide default initialization values as that makes them non-trivial for unions
	struct BallSocket {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
	};

	struct Hinge {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
		pod::Vector2f accumulatedAngularImpulse;

		pod::Vector3f localAxisA;
		pod::Vector3f localAxisB;
	};
	
	struct ConeTwist {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
		pod::Vector3f accumulatedAngularImpulse;

		pod::Vector3f localTwistAxisA;
		pod::Vector3f localTwistAxisB;

		pod::Vector3f localReferenceAxisA;
		pod::Vector3f localReferenceAxisB;

		float swingLimit; // M_PI / 4.0f;
		float twistLimit; // M_PI / 8.0f;
	};

	// a ball and socket whose turn is limited about each of three axes of its own, as Source's ragdoll constraints are (the limits of a knee are about one axis only, an arm has all three)
	struct Ragdoll {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedImpulse;
		pod::Vector3f accumulatedAngularImpulse; // about each axis of B

		pod::Quaternion<> restRelative; // where B is, from A, in the pose the joint was made in: the turn is measured from there, about B's axes
		pod::Vector3f lower; // radians
		pod::Vector3f upper;
	};

	struct Slider {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector2f accumulatedLinearImpulse;
		pod::Vector3f accumulatedAngularImpulse;

		pod::Vector3f localAxisA;
		pod::Vector3f localAxisB;

		pod::Vector3f localReferenceAxisA;
		pod::Vector3f localReferenceAxisB;

		float lowerLimit;
		float upperLimit;
		float accumulatedLimitImpulse;
	};

	struct Distance {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		float accumulatedImpulse;
		float targetDistance;
		bool isRope; // to-do: rename to something more generic
	};

	struct Weld {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;

		pod::Vector3f accumulatedLinearImpulse;
		pod::Vector3f accumulatedAngularImpulse;

		pod::Vector3f localAxisA;
		pod::Vector3f localAxisB;

		pod::Vector3f localReferenceAxisA;
		pod::Vector3f localReferenceAxisB;
	};

	struct Spring {
		pod::Vector3f localAnchorA;
		pod::Vector3f localAnchorB;
		
		float accumulatedImpulse;

		float restLength;
		float stiffness;
		float damping;
	};

	// holds a point of a body at a point in the world, softly (a spring of a frequency and a damping ratio, that pulls with `maxForce` at most): what has a limb of a ragdoll go where a hand is wanted. Both ends of the
	// constraint are the body, so the islands and the sleeping see the body, and the world is the other end
	struct Pin {
		pod::Vector3f localAnchor;
		pod::Vector3f target;
		pod::Vector3f accumulatedImpulse;
		float frequency;
		float damping;
		float maxForce;
		float mass; // the mass the spring is made for (what is to be pulled: more than the body's when the body drags others by joints)
	};

	struct Motor {
		bool enabled = false;
		float targetVelocity = 0.0f;
		union {
			float maxMotorForce;
			float maxMotorTorque;
		};
		float accumulatedMotorImpulse = 0.0f;
	};

	// this /could/ mirror the above joint-based constraints
	// but a lot of the code initializes contact structs as Contact{ point, normal, depth }, which would not easily align with the above structs
	// (every member has a value: a contact that the narrowphase builds one member at a time, as the clipping of hulls does, had friction directions that were whatever the stack held, and the first
	// step of a new contact read them: a NaN or an infinity there is a NaN direction, a NaN impulse and a body that is no longer a number, in a build whose stack held such a value and not in another)
	struct Contact {
		pod::Vector3f point = {};
		pod::Vector3f normal = {};
		float penetration = 0.0f;

		pod::Vector3f localA = {};
		pod::Vector3f localB = {};

		// warm-start cached values
		int lifetime = 0;
		pod::Vector3f tangent = {}; // friction acts in the plane of (tangent, tangent2), two directions that stay put for as long as the contact does (see prepareFriction)
		pod::Vector3f tangent2 = {};
		float accumulatedNormalImpulse = 0.0f;
		float accumulatedTangentImpulse = 0.0f; // along tangent
		float accumulatedTangentImpulse2 = 0.0f; // along tangent2
		float accumulatedRollingImpulse = 0.0f; // angular impulse about tangent (rolling resistance)
		float accumulatedRollingImpulse2 = 0.0f; // ...and about tangent2
		float accumulatedSpinImpulse = 0.0f; // angular impulse about the normal (spinning friction)
		float accumulatedPseudoImpulse = 0.0f;
		float approach = 0.0f; // how fast the two were closing along the normal when the step began: what an impact is (prepareRestitution), which the impulse of a contact is not (it is what the solve gave, a share of it a point)
		float restitutionVelocity = 0.0f; // the normal velocity the pair is to leave with: set once a step from the velocity it arrived with (see prepareRestitution)
	
		uint32_t featureA = (uint32_t)(-1);
		uint32_t featureB = (uint32_t)(-1);
	};

	struct Manifold {
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;
		uf::stl::vector<pod::Contact> points;
		uint32_t primaryContactID = 0;
	};

	struct Constraint {
		pod::ConstraintType type = {};
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;

		union {
			pod::BallSocket ballSocket;
			pod::Hinge hinge;
			pod::ConeTwist coneTwist;
			pod::Ragdoll ragdoll;
			pod::Slider slider;
			pod::Distance distance;
			pod::Weld weld;
			pod::Spring spring;
			pod::Pin pin;
		};
		pod::Motor motor;
	};

	struct SolverBodyContext {
		float invM = 0;
		pod::Matrix3f invI = {};
	};

	struct JacobianRow {
		pod::Vector3f rA;
		pod::Vector3f rB;
		pod::Vector3f n;
	};

	struct AcousticBounce {
		bool valid = false;
		float totalDistance = 0.0f;
		float retainedEnergy = 1.0f;
		pod::Vector3f hitPoint;
	};
}

namespace pod {
	struct RayQuery {
		bool hit = false;
		const pod::PhysicsBody* body = NULL;
		const pod::PhysicsBody* invoker = NULL;
		pod::Contact contact = { pod::Vector3f{}, pod::Vector3f{}, FLT_MAX };
	};
	
	struct PairState {
		size_t pairKey;
		pod::PhysicsBody* a;
		pod::PhysicsBody* b;
		// the last contact the pair had, so that a pair whose bodies are both asleep can keep reporting as touching without being re-simulated
		pod::Vector3f point = {};
		pod::Vector3f normal = {};
		uint32_t featureA = (uint32_t)(-1);
		uint32_t featureB = (uint32_t)(-1);

		bool operator<(const PairState& other) const {
			return pairKey < other.pairKey;
		}
	};
}

// Colliders
namespace pod {
	enum class ShapeType {
		AABB,
		OBB,
		SPHERE,
		PLANE,
		CAPSULE,
		TRIANGLE,
		MESH,
		CONVEX_HULL,
	};

	struct MeshBVH {
		pod::BVH* bvh;
		const uf::Mesh* mesh;
		bool ownsBvh;
	};
	typedef MeshBVH ConvexHullBVH;

	typedef uint32_t CollisionMask;
	struct Collider {
		// what it is
		enum CategoryMask : uint32_t {
			CATEGORY_NONE			= 0,
			CATEGORY_STATIC			= 1 << 0,
			CATEGORY_DYNAMIC		= 1 << 1,
			CATEGORY_PLAYER			= 1 << 2,
			CATEGORY_NPC			= 1 << 3,
			CATEGORY_TRIGGER		= 1 << 4,
			CATEGORY_PROJECTILE		= 1 << 5,
			CATEGORY_INTERACTABLE	= 1 << 6,
			CATEGORY_RAGDOLL		= 1 << 7, // the limbs of a ragdoll: they collide with the world and with other ragdolls, and with each other where their group says
			CATEGORY_CHARACTER		= CATEGORY_PLAYER | CATEGORY_NPC,
			CATEGORY_ALL			= 0xFFFFFFFF
		};
		// what it collides with
		enum CollisionMask : uint32_t {
			MASK_NONE 				= 0,
			MASK_STATIC				= CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_PROJECTILE | CATEGORY_RAGDOLL,
			MASK_DYNAMIC			= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_TRIGGER | CATEGORY_INTERACTABLE | CATEGORY_RAGDOLL,
			MASK_RAGDOLL			= MASK_DYNAMIC,
			MASK_PLAYER				= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_NPC | CATEGORY_PROJECTILE | CATEGORY_TRIGGER | CATEGORY_INTERACTABLE | CATEGORY_RAGDOLL,
			MASK_NPC				= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_PROJECTILE | CATEGORY_TRIGGER | CATEGORY_RAGDOLL,
			MASK_TRIGGER			= CATEGORY_PLAYER | CATEGORY_NPC,
			MASK_PROJECTILE			= CATEGORY_STATIC | CATEGORY_DYNAMIC | CATEGORY_PLAYER | CATEGORY_NPC | CATEGORY_RAGDOLL,
			MASK_CHARACTER			= MASK_PLAYER | MASK_NPC,
			MASK_ALL				= 0xFFFFFFFF,
			
			MASK_PHYSICAL			= MASK_ALL & ~CATEGORY_TRIGGER,
		};

		pod::ShapeType type;
		pod::CollisionMask category = Collider::CATEGORY_ALL;
		pod::CollisionMask mask = Collider::MASK_ALL;

		// Bodies that share a group (the limbs of one ragdoll: any 0 is no group) collide with each other, by their categories and masks, unless the group says not to: `groupIgnores` has a bit for the
		// `groupIndex` (0 to 63) of each of the others it does not collide with. Setting it up is uf::physics::setColliderGroup
		uint32_t group = 0;
		uint32_t groupIndex = 0;
		uint64_t groupIgnores = 0;

		union {
			pod::AABB aabb;
			pod::OBB obb;
			pod::Sphere sphere;
			pod::Plane plane;
			pod::Capsule capsule;
			pod::TriangleWithNormal triangle;
			pod::MeshBVH mesh;
			pod::ConvexHullBVH convexHull;
		};
	};

	// How the two bodies of a contact turn their coefficients into the contact's (PhysX's rule): each material says how, and when the two disagree the one further down this list wins
	enum class CombineMode : uint8_t { AVERAGE, MIN, MULTIPLY, MAX };

	struct PhysicsMaterial {
		float restitution = 0.2f;
		float staticFriction = 0.5f;
		float dynamicFriction = 0.3f;
		float spinningFriction = 0.0f; // in meters, like rollingFriction: what resists spinning about the contact normal (a top, a puck) is a torque of at most this times the normal force (Bullet's spinning friction, PhysX's torsional patch radius times mu)
		float rollingFriction = 0.0f; // in meters: what resists rolling is a torque of at most this times the normal force (a ball's rolling resistance coefficient times its radius). The contact takes the larger of the two.
		pod::CombineMode frictionCombine = pod::CombineMode::AVERAGE; // PhysX and Unity's default (Box2D takes the geometric mean, Bullet the product: say MULTIPLY for that)
		pod::CombineMode restitutionCombine = pod::CombineMode::MIN; // what it always was here
	};
	
	struct Activity {
		bool awake = true;
		bool grounded = false;
		bool allowSleep = true; // false: never put to sleep (what a body that is driven from outside every frame may want)
		bool kinematic = false; // a body without mass that is moving (a door, a lift): the broadphase keeps it with the dynamic bodies for as long as it moves, so it does not rebuild the static BVH every step
		pod::PhysicsBody* referenceFrame = NULL;
		uint16_t constraints = 0; // how many joints hold the body (constrain / unconstrain keep the count): a body held by joints cannot have its velocity edited behind the solver's back (see integrate)
		float sleepTimer = 0.0f;
		int32_t islandID = -1;
		static constexpr float sleepThreshold = 0.5f; // seconds
		static constexpr float linearSleepEpsilon = 0.2f; // m/s
		static constexpr float angularSleepEpsilon = 0.2f; // rad/s		
	};

	enum class CollisionState {
		ENTER,
		SUSTAIN,
		EXIT
	};

	struct CollisionEvent {
		typedef std::pair<pod::PhysicsBody*, pod::PhysicsBody*> pairs_t;
		typedef uf::stl::vector<pod::CollisionEvent> events_t;
		typedef uf::stl::unordered_map<uint64_t, pod::CollisionEvent::pairs_t> map_t;
		typedef uf::stl::vector<PairState> array_t;

		pod::CollisionState state = {};
		pod::PhysicsBody* a = NULL;
		pod::PhysicsBody* b = NULL;

		pod::Vector3f point = {};
		pod::Vector3f normal = {};
		float impulse = 0;
		float approach = 0; // the greatest speed any of the contact's points had towards the other body as the step began (0 for a contact that was carried through sleep)

		uint32_t featureA = (uint32_t)(-1);
		uint32_t featureB = (uint32_t)(-1);
	};

	struct Island {
		bool awake = true;
		uf::stl::vector<uint32_t> indices;
		pod::BVH::pairs_t pairs;

		uf::stl::vector<pod::Manifold> manifolds;
		uf::stl::vector<pod::Constraint*> constraints;
		uf::stl::vector<pod::PairState> active;
		uf::stl::vector<pod::CollisionEvent> events;
		uf::stl::vector<uf::stl::vector<pod::Contact>> spareContacts; // the contact buffers of last step's manifolds, handed to this step's (an island is reused from step to step: nothing in it is allocated again)
	};
}
	
namespace pod {
	struct PhysicsBody {
		pod::World* world = NULL;
		uf::Object* object = NULL;
		pod::Transform<>* transform = NULL; // what the simulation reads and writes: this body's `sim`, in world space (the bodies of a compound share the first one's). A body made by hand points it at a transform of its own and is not bridged
		pod::PhysicsBody* next = NULL;

		float inverseMass = 0.0f;
		int32_t viewIndex = -1; // -1 means it's not an aliased view

		pod::Vector3f offsetPosition = {};
		pod::Quaternion<> offsetOrientation = { 0, 0, 0, 1 };

		pod::Vector3f velocity = {};
		pod::Vector3f forceAccumulator = {};

		pod::Vector3f angularVelocity = {};
		pod::Vector3f torqueAccumulator = {};

		pod::Vector3f pseudoVelocity = {};
		pod::Vector3f pseudoAngularVelocity = {};

		pod::Vector3f linearFactor = { 1.0f, 1.0f, 1.0f }; // probably better to just have a bitmask for these.......
		pod::Vector3f angularFactor = { 1.0f, 1.0f, 1.0f };
		pod::Vector3f inverseInertiaTensor = { 1, 1, 1 };
		float linearDamping = 0.0f; // per second: velocity *= 1 - damping * dt each step (PhysX, Unity: drag)
		float angularDamping = 0.02f; // (what was a hard-coded 0.02 under the name rolling resistance; PhysX and Unity default to 0.05)

		pod::Vector3f gravity = { NAN, NAN, NAN }; // an invalid gravity will fallback to world gravity

		pod::AABB bounds;
		pod::Collider collider;
		pod::PhysicsMaterial material;
		pod::Activity activity;

		// What the entity was last given and what it holds, in the entity transform's local space (the bridge at the top of impl.cpp). sync() adopts what the engine wrote to the transform
		// since (a teleport, a look rotation, an animation: a transform that no longer matches `presented`), the fixed step latches `prev` and then derives `curr` from the sim state, and
		// present() writes lerp(prev, curr, alpha) back into the entity transform on the main thread and remembers it as `presented`. alpha is 1 when not interpolating.
		struct Pose {
			bool valid = false;
			uint32_t pass = 0; // the bridge pass that last did this body (a body is done after the body of its parent)
			pod::Vector3f prevPosition = {}, currPosition = {}, presentedPosition = {};
			pod::Quaternion<> prevOrientation = { 0, 0, 0, 1 }, currOrientation = { 0, 0, 0, 1 }, presentedOrientation = { 0, 0, 0, 1 };
		} pose;

		// The simulation's own transform of the body, in world space (`transform` points at it): a step reads and writes it and nothing of the entity's, so it needs no flattening
		// per step and may run while the engine uses the entity. The entity's transform (local, with its reference chain) is the other side of the bridge: sync() reads it, present() writes it
		pod::Transform<> sim;
		bool simTouched = false; // `sim` was written outside a step (applyRotation): sync() takes it as newer than the pose, which it would otherwise re-derive `sim` from (a static or kinematic body under a reference)
		pod::Transform<>* entityTransform = NULL; // the object's transform component (none for a body made by hand)
		pod::PhysicsBody* owner = NULL; // the first body of the object: it keeps the pose and the `sim` of all the bodies of a compound, which share them
		pod::PhysicsBody* parent = NULL; // the body of the entity that `entityTransform->reference` belongs to, when that is a body: what a transform parented under a body is relative to
		const pod::Transform<>* parentSeen = NULL; // the reference `parent` was looked up for (looked up again when it changes, or when the bodies did and none was found)
		uint32_t parentRevision = 0; // World::bodiesRevision at that lookup
	};
}

// Settings
namespace pod {
	struct PhysicsSettings {
		bool warmupSolver = true; // cache manifold data to warm up the solver
		bool blockContactSolver = true; // use BlockNxN solvers (where N = number of contacts for a manifold)
		bool resolveBlockContact = true; // attempts to resolve an invalid BlockNxN solve with an BlockN-1xN-1 solve
		bool useGjk = false; // currently don't have a way to broadphase mesh => narrowphase tri via GJK
		
		bool async = false; // dedicated thread for physics sim: runs the steps (uf::physics::dispatch()) while the renderer ticks, and presents the result in join(), so nothing reads or writes the world while it steps
		bool interpolate = true; // render the fixed-step sim interpolated between its last two steps (needs fixedStep; false gives the entity the newest state every tick)
		float timestep = 1.0f / 60.0f; // timestep for fixed step ticks
		bool fixedStep = true; // run physics simulation with a fixed delta time (with accumulation), rather than rely on actual engine deltatime
		uint32_t substeps = 4; // number of substeps per frame tick
		float restitutionThreshold = 1.0f; // m/s: a pair that closes slower than this does not bounce, whatever its restitution (what a body settling on a floor does is tap it at a fraction of this, and a bounce for each of those is a body that never lies still). Box2D's velocity threshold
		uint32_t reserveCount = 32; // amount of elements to reserve for vectors used in this system, to-do: have it tie to a memory pool allocator

		uint32_t broadphaseBvhCapacity = 1; // number of bodies per leaf node
		uint32_t meshBvhCapacity = 1; // number of triangles per leaf node


		// additionally flattens a BVH for linear iteration, rather than a recursive / stack-based traversal
		bool flattenBvhBodies = true;
		bool flattenBvhMeshes = true;
		
		// use surface area heuristics for building the BVH, rather than naive splits
		bool useBvhSahBodies = true;
		bool useBvhSahMeshes = true;

		bool useSplitBvhs = true; // creates separate BVHs for static / dynamic objects

		// to-do: find possibly better values for this
		uint32_t solverIterations = 10;
		bool ngsPositionSolver = false;
		float baumgarteCorrectionPercent = 0.2f;
		float baumgarteCorrectionSlop = 0.005f;
		float maxLinearCorrection = 0.2f;
		float maxAngularCorrection = 0.1f; // radians: the most a joint limit that is exceeded asks to be corrected in one step (the push is proportional to the error, and a limb thrown past its limit was thrown back out of it)
		
		float contactCFM = 1e-3f;
		float jointCFM = 1e-4f;

		uf::stl::unordered_map<size_t, pod::Manifold> manifoldsCache;
		uint32_t manifoldCacheLifetime = 0; // 0 = derive from current settings

		uint32_t frameCounter = 0;

		// to-do: tweak this to not be annoying
		pod::BVH::UpdatePolicy bvhUpdatePolicy = {
			// triggers a refit
			.displacementThreshold = 0.25f,
			// triggers a rebuild
			.overlapThreshold = 2.0f,
			.dirtyRatioThreshold = 0.3,
			.maxFramesBeforeRebuild = 60,
		};

		float groundedThreshold = 0.7f; // threshold before marking a body as grounded

		struct {
			pod::CollisionMask mask = pod::Collider::CATEGORY_NONE; // draws wireframe of collision bodies
			bool contacts = false;
			bool constraints = false;
			bool rays = false;
			bool depthTest = true;
		} debugDraw;
	};

	struct World {
		uf::stl::vector<pod::PhysicsBody*> bodies;
		uf::stl::vector<pod::Constraint*> constraints;
	
		float timeAccumulator = 0.0f;
		pod::Vector3f gravity = { 0, -9.81f, 0 };
		pod::BVH dynamicBvh;
		pod::BVH staticBvh;

		pod::CollisionEvent::events_t collisionEvents; // what happened in the most recent step (cleared at the start of each step, so a tick without a step keeps the last one's): ENTER the step a pair starts touching, SUSTAIN while it does, EXIT the step it stops
		pod::CollisionEvent::array_t activeCollisions;
		pod::CollisionEvent::array_t previousCollisions; // the last step's activeCollisions (these used to be thread_local statics: they outlived the world and dangled across scene loads)

		// collisionEvents by body, for uf::physics::getCollisionEvents( body ): scripts ask for one body's events every frame (a trigger each, hundreds in a scene), which was a scan of
		// every event in the world per call. Built when first asked after the events changed (the step invalidates it; it also checks what it was built from), `mutable`: asking is const
		struct EventIndex {
			std::mutex mutex;
			std::atomic<bool> valid{ false };
			const pod::CollisionEvent* data = NULL; // what it was built from
			size_t size = 0;
			uf::stl::vector<std::pair<const pod::PhysicsBody*, uint32_t>> entries; // (body, index into collisionEvents), ordered by body, then by index
			EventIndex() = default;
			EventIndex( const EventIndex& ) {} // (a world is copied into its component: the copy starts without an index)
			EventIndex& operator=( const EventIndex& ) { valid = false; return *this; }
		};
		mutable EventIndex eventIndex;

		// the bodies by the entity transform they belong to: what a transform's `reference` is looked up in to find out whether its parent is a body (made again when the bodies
		// changed, which `bodiesRevision` counts: every insert and removal of a body)
		struct BodyIndex {
			uf::stl::unordered_map<const pod::Transform<>*, pod::PhysicsBody*> map;
			uint32_t revision = (uint32_t) -1;
			BodyIndex() = default;
			BodyIndex( const BodyIndex& ) {} // (a world is copied into its component: the copy starts without)
			BodyIndex& operator=( const BodyIndex& ) { map.clear(); revision = (uint32_t) -1; return *this; }
		};
		BodyIndex bodyIndex;
		uint32_t bodiesRevision = 0;
	};
}

namespace uf {
	namespace physics {
		typedef pod::Math::num_t num_t;
		namespace time = uf::time; // to-do: have separate values from the physics system
		
		//extern UF_API pod::World world;
		extern UF_API pod::PhysicsSettings settings;
	}
}