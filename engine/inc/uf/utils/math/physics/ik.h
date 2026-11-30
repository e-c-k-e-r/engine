#pragma once

#include <uf/config.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>

// inverse kinematics of a joint chain, knows no skeleton: only rotations change, bones do not stretch
namespace pod {
	struct UF_API IKJoint {
		pod::Vector3f position = {};
		pod::Quaternion<> rotation = { 0, 0, 0, 1 };
		// what it may do: limits are the components of the rotation vector (axis scaled by angle, radians) from `rest` to `rotation` about the joint's axes
		// a hinge is one component with a range and the others at zero
		pod::Quaternion<> rest = { 0, 0, 0, 1 };
		pod::Vector3f minimum = {}, maximum = {};
		bool limited = false;
	};

	struct UF_API IKChain {
		uf::stl::vector<pod::IKJoint> joints;
	};
}

namespace uf {
	namespace physics {
		namespace ik {
			struct UF_API Options {
				float weight = 1.0f;
				int iterations = 32;
				float tolerance = 1.0e-4f;
				const pod::Quaternion<>* tipRotation = NULL;
				float tipWeight = 1.0f;
			};

			struct UF_API Result {
				float error = 0.0f;
				int iterations = 0;
				bool reached = false;
			};

			// joint positions and rotations in the chain's base space
			void UF_API forward( const pod::IKChain& chain, uf::stl::vector<pod::Vector3f>& positions, uf::stl::vector<pod::Quaternion<>>& rotations );

			// closed form three joint chain (shoulder, elbow, wrist), middle bends toward `pole`
			Result UF_API solveTwoBone( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const ik::Options& options = ik::Options{} );
			// cyclic coordinate descent, each joint turned toward the root with its limits
			Result UF_API solveCCD( pod::IKChain& chain, const pod::Vector3f& target, const ik::Options& options = ik::Options{} );
			// The closed form for three joints and the general one for the rest
			Result UF_API solve( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole = {}, const ik::Options& options = ik::Options{} );

			// puts a rotation inside the joint's limits (a joint with none is as it was)
			pod::Quaternion<> UF_API limit( const pod::IKJoint& joint, const pod::Quaternion<>& rotation );
			pod::Vector3f UF_API rotationVector( const pod::Quaternion<>& rotation ); // and back
			pod::Quaternion<> UF_API fromRotationVector( const pod::Vector3f& vector );
		}
	}
}
