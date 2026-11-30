#include <uf/utils/math/physics/ik.h>
#include <uf/utils/math/physics/spring.h>

// What runs on a skeleton after its animation has put the nodes where it has them, and before their joints' matrices are made from them: chains of joints that are turned to reach a target (inverse kinematics), and bones
// with a mass at their tips that lag and swing (spring bones: jiggle). A model's importer describes them in the graph's metadata, by the names of the nodes (`graph.metadata["ik"]`, `["springs"]`: see rig.cpp), whatever the
// format the model was in, and the stage reads that again when the metadata changes.
namespace pod {
	struct World;

	struct UF_API Rig {
		// a chain of joints, from the root, each one the child of the one before. It does nothing until it is given a target (uf::graph::ikTarget)
		struct Chain {
			uf::stl::string name;
			uf::stl::vector<int32_t> joints; // the nodes
			uf::stl::vector<pod::IKJoint> limits; // for each joint, what it may do (its position and its rotation are the node's, as it is solved)
			pod::Vector3f pole = {}; // the way the middle bends, as the root joint has it (a zero one keeps the side it bends to)
			// what is asked of it now, in the world
			bool targeted = false;
			pod::Vector3f target = {};
			float weight = 1.0f;
			bool rotated = false;
			pod::Quaternion<> rotation = { 0, 0, 0, 1 };
			float rotationWeight = 1.0f;
			uf::stl::vector<size_t> driven; // the entries of `Rig::driven` of its joints
			// a foot (see `Ground`): how high above the sole of the foot its end joint is, and what the ground under it asks of it now
			float sole = 0.0f;
			bool grounded = false;
			pod::Vector3f groundTarget = {};
			pod::Quaternion<> groundRotation = { 0, 0, 0, 1 };
			float groundWeight = 0.0f; // of the turn of the foot to the ground's slope
			float lift = 0.0f; // how far up (down) it is put, which is kept from one frame to the next so that the foot does not jump
			pod::Vector3f normal = { 0, 1, 0 };
			// a foot lock (see `Ground::lock`): the place in the world the foot was put down at, while the animation has it on the ground
			bool latched = false;
			pod::Vector3f latch = {};
		};

		// Where an animation has a chain on the ground (or fixed in the world): in cycles of it (0 to 1; past 1 is the next cycle) where its hold starts (the foot is not yet down), is full (down) and lets go
		struct Rule {
			size_t chain = 0; // of `chains`
			int32_t type = 3;
			float start = 0.0f, peak = 0.0f, tail = 1.0f, end = 1.0f;
		};

		// Feet on uneven ground: each foot chain it names is put on the ground under it (a ray cast down from the foot the animation has), as far as the animation has the foot on the ground, and turned to the slope; the body is
		// lowered to the lowest of them so the legs reach. `graph.metadata["rig"]["ground"]`: { "feet": ["rfoot", "lfoot"], "body": node (the node the legs hang from when it is not said), "probe": 0.5 (m above and below the
		// foot that the ground is looked for), "margin": 0.15 (m above the floor that a foot is still on the ground, and the animation's is let go of over it), "rate": 12 (a second: how fast it follows the ground), "floor": 0 (how far
		// under the entity the floor is that the animation was made on), "align": true, "lock": false }
		struct Ground {
			bool enabled = false;
			bool lock = false; // a foot the animation has on the ground stays where it was put down (in the world) for as long as it has it there, as the animation's `rig.rules` say: no sliding when the entity goes a different pace than the animation
			uf::stl::vector<size_t> feet; // entries of `chains`
			int32_t body = -1;
			size_t bodyDriven = 0;
			float probe = 0.5f, margin = 0.15f, rate = 12.0f, floor = 0.0f;
			bool align = true;
			float drop = 0.0f; // how far the body is lowered, kept from frame to frame
			const pod::World* world = NULL; // the physics world the ground is in (the engine's when it is not given)
		};

		struct Spring {
			int32_t node = -1;
			pod::SpringBone bone;
			pod::SpringState state;
			size_t driven = 0; // its entry of `Rig::driven`
			// where the bone's goal was last time: a goal that has jumped is a bone that was moved somewhere (a teleport), not one that swung there; and a bone that has been still for a while, with its goal as it was,
			// is where it was (`delta`, `offset`: what it did to its node), and is not simulated until the goal moves
			pod::SpringFrame lastGoal;
			bool hasLast = false;
			int stillFrames = 0;
			pod::Quaternion<> delta = { 0, 0, 0, 1 };
			pod::Vector3f offset = {};
			uf::stl::vector<size_t> colliders; // what its tip is kept out of (entries of `Rig::colliders`)
		};

		// A shape that spring bones are kept out of (or in), on a node: a head, a chest. `local` is in the node's own space, `world` is where it is this tick
		struct Collider {
			uf::stl::string name;
			int32_t node = -1;
			pod::SpringCollider local, world;
		};

		// A group of spring bones of the kind VRM has (Verlet), parents before children: each bone is turned to point at its tail, which is where its first child is (or a short way on from it when it has none)
		struct Group {
			struct Bone {
				int32_t node = -1;
				pod::SpringLink link;
				pod::SpringTail tail;
				pod::Vector3f axis = { 0, 1, 0 }; // toward the tail, in the bone's own axes
				float length = 0.07f; // to it, in the graph's units
				size_t driven = 0;
				pod::Quaternion<> delta = { 0, 0, 0, 1 }; // what the simulation turned it by, in the world, in the last step
			};
			uf::stl::string name;
			uf::stl::vector<Bone> bones;
			uf::stl::vector<size_t> colliders;
			float accumulated = 0.0f; // time not yet simulated (in steps of a sixtieth of a second)
			pod::Vector3f lastRoot = {};
			bool hasLast = false;
		};

		// A node that this takes control of, and what the animation had it at: the animation puts a node back where it has it every frame it is animating, and a node it does not animate keeps what this
		// left in it, so before each stage a node that is still as this left it is put back (and one that is not has been animated, and is what it is)
		struct Driven {
			int32_t node = -1;
			pod::Quaternion<> base = { 0, 0, 0, 1 }, written = { 0, 0, 0, 1 };
			pod::Vector3f basePosition = {}, writtenPosition = {};
			bool valid = false;
		};

		uint32_t revision = (uint32_t) -1; // of the graph's metadata this was made from
		uf::stl::vector<Chain> chains;
		uf::stl::vector<Spring> springs;
		uf::stl::vector<Collider> colliders;
		uf::stl::vector<Group> groups;
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<Rule>> rules; // by the name of the animation (`graph.metadata["rig"]["rules"]`: [{ "chain", "type", "start", "peak", "tail", "end" }])
		Ground ground;
		uf::stl::vector<Driven> driven;
		bool active = false; // the stage changed a node this tick, so the joints are not what the animation alone makes of them
	};
}
