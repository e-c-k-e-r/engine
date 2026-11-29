#pragma once

#include "../structs.h"

namespace impl {
	void solveRagdollConstraint( pod::Constraint& constraint, float dt );
	void solveRagdollPosition( pod::Constraint& constraint );
	void drawRagdoll( const pod::Constraint& constraint );
}

namespace uf {
	namespace physics {
		// B is held to A at `joint` (a point in the world) and may turn from the pose it is in now by `lower` to `upper` (radians) about each of its own axes: as the components of the rotation vector, so a
		// turn about one axis is exactly that angle. Where the two are equal the axis is locked
		pod::Constraint& UF_API constrainRagdoll( pod::Constraint& constraint, const pod::Vector3f& joint, const pod::Vector3f& lower, const pod::Vector3f& upper );
	}
}