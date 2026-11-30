#include <uf/utils/math/physics/ik.h>
#include <uf/utils/math/physics/spring.h>

// runs after the animation, before the joint matrices: ik chains and spring bones (jiggle)
namespace pod {
	struct World;

	struct UF_API Rig {
		struct Chain {
			uf::stl::string name;
			uf::stl::vector<int32_t> joints; // the nodes
			uf::stl::vector<pod::IKJoint> limits;
			pod::Vector3f pole = {};
			// what is asked of it now, in the world
			bool targeted = false;
			pod::Vector3f target = {};
			float weight = 1.0f;
			bool rotated = false;
			pod::Quaternion<> rotation = { 0, 0, 0, 1 };
			float rotationWeight = 1.0f;
			uf::stl::vector<size_t> driven;
			// foot: end joint height above the sole, and what the ground asks of it
			float sole = 0.0f;
			bool grounded = false;
			pod::Vector3f groundTarget = {};
			pod::Quaternion<> groundRotation = { 0, 0, 0, 1 };
			float groundWeight = 0.0f;
			float lift = 0.0f;
			pod::Vector3f normal = { 0, 1, 0 };
			// where the foot was put down, while the animation has it grounded
			bool latched = false;
			pod::Vector3f latch = {};
		};

		// where an animation has a chain on the ground, in cycles (0 to 1): hold starts, is full, lets go
		struct Rule {
			size_t chain = 0; // of `chains`
			int32_t type = 3;
			float start = 0.0f, peak = 0.0f, tail = 1.0f, end = 1.0f;
		};

		// feet on uneven ground: ray down from each foot, body lowered to the lowest
		struct Ground {
			bool enabled = false;
			bool lock = false;
			uf::stl::vector<size_t> feet; // entries of `chains`
			int32_t body = -1;
			size_t bodyDriven = 0;
			float probe = 0.5f, margin = 0.15f, rate = 12.0f, floor = 0.0f;
			bool align = true;
			float drop = 0.0f;
			const pod::World* world = NULL;
		};

		struct Spring {
			int32_t node = -1;
			pod::SpringBone bone;
			pod::SpringState state;
			size_t driven = 0; // its entry of `Rig::driven`
			// where the bone's goal was last time: a jump is a teleport not a swing, and a still bone isn't simulated
			pod::SpringFrame lastGoal;
			bool hasLast = false;
			int stillFrames = 0;
			pod::Quaternion<> delta = { 0, 0, 0, 1 };
			pod::Vector3f offset = {};
			uf::stl::vector<size_t> colliders;
		};

		// a shape spring bones are kept out of or in, `local` in the node's space, `world` this tick
		struct Collider {
			uf::stl::string name;
			int32_t node = -1;
			pod::SpringCollider local, world;
		};

		struct Group {
			struct Bone {
				int32_t node = -1;
				pod::SpringLink link;
				pod::SpringTail tail;
				pod::Vector3f axis = { 0, 1, 0 }; // toward the tail, in the bone's own axes
				float length = 0.07f; // to it, in the graph's units
				size_t driven = 0;
				pod::Quaternion<> delta = { 0, 0, 0, 1 };
			};
			uf::stl::string name;
			uf::stl::vector<Bone> bones;
			uf::stl::vector<size_t> colliders;
			float accumulated = 0.0f;
			pod::Vector3f lastRoot = {};
			bool hasLast = false;
		};

		// a node this controls and what the animation had it at, put back before each stage if untouched
		struct Driven {
			int32_t node = -1;
			pod::Quaternion<> base = { 0, 0, 0, 1 }, written = { 0, 0, 0, 1 };
			pod::Vector3f basePosition = {}, writtenPosition = {};
			bool valid = false;
		};

		uint32_t revision = (uint32_t) -1;
		uf::stl::vector<Chain> chains;
		uf::stl::vector<Spring> springs;
		uf::stl::vector<Collider> colliders;
		uf::stl::vector<Group> groups;
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Rule>> rules;
		Ground ground;
		uf::stl::vector<Driven> driven;
		bool active = false;
	};
}
