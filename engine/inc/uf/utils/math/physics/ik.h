#pragma once

#include <uf/config.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>

// Inverse kinematics of a chain of joints (an arm: shoulder, elbow, wrist; a leg; a spine; a tail), as the rotations of the joints that put the chain's end where it is asked to be. It knows no skeleton and no
// model: the chain is the pose of its joints in their parents' spaces, which is what a skeleton's nodes hold, and what comes out is those same rotations, so whatever format the chain came from (a Source model's
// `ikchain`, a Dark creature's limb, a glTF's joints named by a metadata) is solved the same way and what the solver does is posing, not simulation. The joints keep their places in their parents (a bone does not stretch): only
// their rotations change, by the smallest turn that does it, so the twist an animation gave a limb stays.
namespace pod {
	struct UF_API IKJoint {
		pod::Vector3f position = {}; // where it is in its parent's space (the first joint's parent is the chain's base)
		pod::Quaternion<> rotation = { 0, 0, 0, 1 }; // how it is turned in its parent's space: what is solved
		// What it is allowed to do. The limits are the components of the rotation vector (the axis, scaled by the angle, in radians) of `rest` to `rotation` about the joint's own axes, as a ragdoll's
		// (`.phy`) are: a hinge, a knee, is one component with a range and the others at zero
		pod::Quaternion<> rest = { 0, 0, 0, 1 };
		pod::Vector3f minimum = {}, maximum = {};
		bool limited = false;
	};

	struct UF_API IKChain {
		uf::stl::vector<pod::IKJoint> joints; // from the root to the end: the end is the joint that is put at the target, and it is not turned to do it
	};
}

namespace uf {
	namespace physics {
		namespace ik {
			struct UF_API Options {
				float weight = 1.0f; // how much of the solution is used: 0 leaves the joints as they were, 1 is the solution
				int iterations = 32; // (of the general solver: the turns of the chain from its end to its root)
				float tolerance = 1.0e-4f; // how near the end has to be to the target, in the chain's units, to have reached it
				const pod::Quaternion<>* tipRotation = NULL; // when given, the end is turned to be this (in the chain's base space) as far as its limits allow, by `tipWeight`
				float tipWeight = 1.0f;
			};

			struct UF_API Result {
				float error = 0.0f; // how far the end is from the target (the part the chain could not reach)
				int iterations = 0;
				bool reached = false;
			};

			// where the joints are, and how they are turned, in the chain's base space (its root joint's parent's): `positions` and `rotations` get one for each joint
			void UF_API forward( const pod::IKChain& chain, uf::stl::vector<pod::Vector3f>& positions, uf::stl::vector<pod::Quaternion<>>& rotations );

			// A chain of three joints (a root, a middle and an end: shoulder, elbow, wrist) turned in closed form, so it is exact and does not wander. The middle bends toward `pole`, a direction in the base space (a
			// zero one keeps the side it bends to now); a target that is out of reach has the chain straight at it
			Result UF_API solveTwoBone( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const ik::Options& options = ik::Options{} );
			// A chain of any length, by turning each joint from the end towards the root so that the end is nearer, again and again (cyclic coordinate descent), with each joint's limits applied as it goes
			Result UF_API solveCCD( pod::IKChain& chain, const pod::Vector3f& target, const ik::Options& options = ik::Options{} );
			// The closed form for three joints and the general one for the rest
			Result UF_API solve( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole = {}, const ik::Options& options = ik::Options{} );

			// puts a rotation inside the joint's limits (a joint with none is as it was)
			pod::Quaternion<> UF_API limit( const pod::IKJoint& joint, const pod::Quaternion<>& rotation );
			pod::Vector3f UF_API rotationVector( const pod::Quaternion<>& rotation ); // (and back)
			pod::Quaternion<> UF_API fromRotationVector( const pod::Vector3f& vector );
		}
	}
}
