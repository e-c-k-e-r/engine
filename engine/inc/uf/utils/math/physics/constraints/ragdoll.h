#pragma once

#include "../structs.h"

namespace impl {
	void solveRagdollConstraint( pod::Constraint& constraint, float dt );
	void solveRagdollPosition( pod::Constraint& constraint );
	void drawRagdoll( const pod::Constraint& constraint );
}

namespace uf {
	namespace physics {
		// B is held to A at `joint` (a point in the world) and may turn from its rest pose by `lower` to `upper` (radians) about each of its own axes: as the components of the rotation vector, so a
		// turn about one axis is exactly that angle. Where the two are equal the axis is locked. The rest pose is where B is, from A, now, unless it is given (B's orientation in A's frame: a joint made
		// while the bodies are not in the pose its limits are about, a ragdoll that starts in a pose)
		pod::Constraint& UF_API constrainRagdoll( pod::Constraint& constraint, const pod::Vector3f& joint, const pod::Vector3f& lower, const pod::Vector3f& upper, const pod::Quaternion<>* rest = NULL );
	}
}