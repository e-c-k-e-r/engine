#pragma once

#include "../structs.h"

namespace impl {
	void solvePinConstraint( pod::Constraint& constraint, float dt );
}

namespace uf {
	namespace physics {
		// Holds a point of the body (given in the world, where it is now) at a point of the world, softly: as a spring of `frequency` (a second) and `damping` (1: no overshoot) for a body of `mass` (0: its own, which
		// is what to give when the body is a limb that drags a whole ragdoll by its joints: the ragdoll's), pulling with `maxForce` at most. `pinTarget` moves the point it is held at (and wakes the body)
		pod::Constraint& UF_API pin( pod::PhysicsBody& body, const pod::Vector3f& point, float frequency = 6.0f, float damping = 1.0f, float mass = 0.0f, float maxForce = FLT_MAX );
		void UF_API pinTarget( pod::Constraint& constraint, const pod::Vector3f& target );
		pod::Constraint* UF_API findPin( pod::PhysicsBody& body ); // the body's pin, if it has one
		void UF_API unpin( pod::PhysicsBody& body );
	}
}
