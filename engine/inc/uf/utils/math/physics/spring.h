#pragma once

#include <uf/config.h>
#include <uf/utils/math/vector.h>

// Spring bones: a bone with a mass at its tip that lags behind the animation the way a tassel, a tail, hair, a sac of web or a breast does, and swings back. It knows no skeleton: it is given the place the animation
// puts the bone (the goal: its origin and its three axes, in the world) and gives the place the simulated bone is in, so a skeleton's stage posts the result as it likes, and a model's description of one
// (a Source `$jigglebone`, a VRM spring bone) is a `SpringBone`.
// The model is the one of Source's own jiggle bones (Turtle Rock's): the tip is a point mass that the goal pulls on with a spring in each of the bone's three axes (sideways, up and along it) with its own damping, under
// gravity; it can be kept within an angle of the goal, between a yaw and a pitch, or at the bone's length, and the bone's base can have a spring of its own (the whole bone sliding, within limits, about where the animation has it)
namespace pod {
	struct UF_API SpringBone {
		static constexpr uint32_t FLEXIBLE = 0x01; // the tip is pulled to the goal by springs
		static constexpr uint32_t RIGID = 0x02; // the tip is not pulled (it still falls and is constrained)
		static constexpr uint32_t YAW = 0x04; // between `minYaw` and `maxYaw`
		static constexpr uint32_t PITCH = 0x08; // between `minPitch` and `maxPitch`
		static constexpr uint32_t ANGLE = 0x10; // within `angleLimit` of the goal
		static constexpr uint32_t LENGTH = 0x20; // the tip stays at `length` from the base (and the spring along the bone is not used)
		static constexpr uint32_t BASE = 0x40; // the base has a spring

		uint32_t flags = FLEXIBLE;
		// the bone's own axes (in the space of the bone: what its node turns), sideways, up and along it, that the tip and its constraints are measured on. They are three unit vectors that are at right angles; if they make a
		// left handed set they are what a mirrored model's bone has, and the bone is built with that
		pod::Vector3f left = { 1, 0, 0 }, up = { 0, 1, 0 }, forward = { 0, 0, 1 };
		float length = 0.1f; // from the base to the tip, along the bone, in metres
		float gravity = 0.0f; // how fast the tip falls, in metres a second squared
		// (stiffness is a rate squared and damping a rate, so neither depends on the units)
		float yawStiffness = 100.0f, yawDamping = 5.0f;
		float pitchStiffness = 100.0f, pitchDamping = 5.0f;
		float alongStiffness = 100.0f, alongDamping = 5.0f;
		float angleLimit = 0.0f; // radians
		float minYaw = -3.14159265f, maxYaw = 3.14159265f; // radians, about the bone's up
		float minPitch = -3.14159265f, maxPitch = 3.14159265f; // radians, about the bone's left
		// the base's spring: how fast it falls, its stiffness and damping, and how far it can go along the bone's axes (left, up, forward, in metres) with a friction for the two it is not moving along
		float baseGravity = 0.0f, baseStiffness = 0.0f, baseDamping = 0.0f;
		pod::Vector3f baseMinimum = {}, baseMaximum = {}, baseFriction = {};
	};

	struct UF_API SpringState {
		bool initialized = false;
		pod::Vector3f tip = {}, tipVelocity = {};
		pod::Vector3f base = {}, baseVelocity = {}, baseLast = {}, baseAcceleration = {};
	};

	// a bone's place: its origin, and the directions of its left, up and forward in the world (unit vectors, at right angles)
	struct UF_API SpringFrame {
		pod::Vector3f position = {}, left = { 1, 0, 0 }, up = { 0, 1, 0 }, forward = { 0, 0, 1 };
	};
}

// What a spring bone can touch: spheres and capsules (a head, a body's limbs), kept out of, or inside of, in the world
namespace pod {
	struct UF_API SpringCollider {
		bool capsule = false; // a sphere at `head`, or a capsule from `head` to `tail`
		bool inside = false; // the point is kept inside it instead of out of it
		pod::Vector3f head = {}, tail = {};
		float radius = 0.0f;
	};

	// A bone of a chain of the kind VRM has (Verlet): its tail is a point that keeps its speed (less its drag), is pulled back along where the animation has the bone pointing, falls, and is held at the
	// bone's length from its origin and out of the colliders. The bone is turned to point at the tail
	struct UF_API SpringLink {
		float stiffness = 1.0f; // how far a second the tail is pulled back along the animation's direction (a speed, in metres a second)
		float drag = 0.4f; // the part of the tail's speed that is lost each step, 0 to 1
		float gravity = 0.0f; // how far a second it falls along `gravityDirection`
		pod::Vector3f gravityDirection = { 0, -1, 0 };
		float radius = 0.0f; // how thick the tail is, for the colliders
	};

	struct UF_API SpringTail {
		bool initialized = false;
		pod::Vector3f current = {}, previous = {};
	};
}

namespace uf {
	namespace physics {
		namespace spring {
			// Pushes a point of a radius out of the colliders (or into the ones it is to stay inside of), nearest way. True if it moved; `normal`, when given, is the way it was pushed (of the last collider that did)
			bool UF_API collide( pod::Vector3f& point, float radius, const pod::SpringCollider* colliders, size_t count, pod::Vector3f* normal = NULL );
			void UF_API reset( pod::SpringTail& tail, const pod::Vector3f& at );
			// One Verlet step of a bone's tail: `origin` is where the bone is, `direction` the unit vector the animation has it pointing along, `length` how long it is (all in the world's units). `dt` is a step of about a sixtieth of a second, which is
			// what the stiffness, drag and gravity of the models that exist were made for. Returns the new tail
			pod::Vector3f UF_API step( const pod::SpringLink& link, pod::SpringTail& tail, const pod::Vector3f& origin, const pod::Vector3f& direction, float length, const pod::SpringCollider* colliders, size_t count, float dt );
		}
	}
}

namespace uf {
	namespace physics {
		namespace spring {
			// puts the bone at rest at the goal (what a bone that has been left alone for a while, or was moved to somewhere else, starts from). `scale` is how long a metre of the bone is in the world's
			void UF_API reset( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale = 1.0f );
			// Goes `dt` seconds (a small one: a step of a hundredth is where the springs of the models that exist are stable) and gives the place the bone is in now. `down` is the way things fall
			// `colliders` (in the world, for the tip: a bone's tip is out of them, and what it was moving into is stopped)
			pod::SpringFrame UF_API step( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale, const pod::Vector3f& down, float dt, const pod::SpringCollider* colliders = NULL, size_t count = 0 );
			// whether the bone is at rest (the tip is still): its place does not change from one step to the next until the goal moves
			bool UF_API still( const pod::SpringState& state, float tolerance = 1.0e-4f );
		}
	}
}
