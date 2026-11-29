#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/constraints.h>

namespace {
	// where the joint stands against its limits: the axis each is turned about, and how far past it is (0 if it is inside), clamped to what may be corrected in one go
	struct Limits {
		pod::Vector3f swingAxis;
		pod::Vector3f twistAxis;
		float swingError = 0.0f;
		float twistError = 0.0f;
		bool swingActive = false;
		bool twistActive = false;
	};
	Limits measure( pod::Constraint& constraint ) {
		auto& joint = constraint.coneTwist;
		auto& a = *constraint.a;
		auto& b = *constraint.b;

		Limits limits;

		auto tA = impl::getTransform( a );
		auto tB = impl::getTransform( b );

		auto taA = uf::quaternion::rotate( tA.orientation, joint.localTwistAxisA );
		auto taB = uf::quaternion::rotate( tB.orientation, joint.localTwistAxisB );

		auto raA = uf::quaternion::rotate( tA.orientation, joint.localReferenceAxisA );
		auto raB = uf::quaternion::rotate( tB.orientation, joint.localReferenceAxisB );

		// swing
		auto swingAxis = uf::vector::cross( taA, taB );
		float swingLength2 = uf::vector::dot( swingAxis, swingAxis );
		if ( swingLength2 > EPS2 ) {
			limits.swingAxis = swingAxis / std::sqrt( swingLength2 );
			float dot = uf::vector::dot( taA, taB );
			float swingAngle = std::atan2( std::sqrt(swingLength2), dot );

			if ( swingAngle > joint.swingLimit ) {
				limits.swingError = std::min( swingAngle - joint.swingLimit, uf::physics::settings.maxAngularCorrection );
				limits.swingActive = true;
			}
		}

		// twist
		limits.twistAxis = taA;
		float proj = uf::vector::dot( raB, limits.twistAxis );
		pod::Vector3f refB_projected = raB - (limits.twistAxis * proj);

		float refBLength2 = uf::vector::dot(refB_projected, refB_projected);
		if ( refBLength2 > EPS2 ) {
			refB_projected = refB_projected / std::sqrt(refBLength2);
			pod::Vector3f crossRef = uf::vector::cross( raA, refB_projected );
			float sinTheta = uf::vector::dot( crossRef, limits.twistAxis );
			float cosTheta = uf::vector::dot( raA, refB_projected );
			float twistAngle = std::atan2( sinTheta, cosTheta );

			if ( twistAngle > joint.twistLimit ) {
				limits.twistError = std::min( twistAngle - joint.twistLimit, uf::physics::settings.maxAngularCorrection );
				limits.twistActive = true;
			} else if ( twistAngle < -joint.twistLimit ) {
				limits.twistError = std::max( twistAngle + joint.twistLimit, -uf::physics::settings.maxAngularCorrection );
				limits.twistActive = true;
			}
		}
		return limits;
	}
}

void impl::solveConeTwistConstraint( pod::Constraint& constraint, float dt ) {
	auto& joint = constraint.coneTwist;
	auto& a = *constraint.a;
	auto& b = *constraint.b;

	// solve linearly
	impl::solveBallSocketConstraint( constraint, dt );
	
	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );

	auto relAngularVel = b.angularVelocity - a.angularVelocity;

	auto limits = measure( constraint );
	auto swingAxis = limits.swingAxis;
	auto twistAxis = limits.twistAxis;
	bool swingActive = limits.swingActive;
	bool twistActive = limits.twistActive;
	// (with the position solver an exceeded limit is corrected there, and the velocity only has to stop the joint going further: see solveConeTwistPosition)
	float correction = uf::physics::settings.ngsPositionSolver ? 0.0f : uf::physics::settings.baumgarteCorrectionPercent / dt;
	float swingError = limits.swingError;
	float twistError = limits.twistError;
	if ( !swingActive ) joint.accumulatedAngularImpulse.x = 0.0f;
	if ( !twistActive ) joint.accumulatedAngularImpulse.y = 0.0f;

	// block solve
	if ( swingActive && twistActive ) {
		pod::Vector3f axes[2] = { swingAxis, twistAxis };
		pod::Matrix2f K = {};
		for ( auto i = 0; i < 2; ++i ) {
			for ( auto j = 0; j < 2; ++j ) {
				K(i, j) = impl::computeAngularMassMatrixLine( ctxA, ctxB, axes[i], axes[j]);
			}
			K(i,i) += uf::physics::settings.jointCFM * ( 1.0f + ctxA.invM + ctxB.invM );
		}

		pod::Matrix2f Kinv = uf::matrix::inverse( K );
		pod::Vector2f rhs = {
			-(uf::vector::dot(relAngularVel, swingAxis) + (correction * swingError)),
			-(uf::vector::dot(relAngularVel, twistAxis) + (correction * twistError)),
		};
		pod::Vector2f impulse = uf::matrix::multiply( Kinv, rhs );

		float unconstrainedSwing = joint.accumulatedAngularImpulse.x + impulse[0];
		float unconstrainedTwist = joint.accumulatedAngularImpulse.y + impulse[1];

		bool swingValid = ( unconstrainedSwing <= 0.0f );
		bool twistValid = ( twistError > 0.0f ) ? ( unconstrainedTwist <= 0.0f ) : ( unconstrainedTwist >= 0.0f );

		if ( swingValid && twistValid ) {
			float swingDelta = unconstrainedSwing - joint.accumulatedAngularImpulse.x;
			float twistDelta = unconstrainedTwist - joint.accumulatedAngularImpulse.y;

			joint.accumulatedAngularImpulse.x = unconstrainedSwing;
			joint.accumulatedAngularImpulse.y = unconstrainedTwist;

			auto impulseVector = (swingAxis * swingDelta) + (twistAxis * twistDelta);
			if ( a.inverseMass != 0.0f ) a.angularVelocity -= uf::matrix::multiply( ctxA.invI, impulseVector );
			if ( b.inverseMass != 0.0f ) b.angularVelocity += uf::matrix::multiply( ctxB.invI, impulseVector );

			return;
		}
	}

	// swing fallback: solve 1D
	if ( swingActive ) {
		float invMassN = impl::computeAngularMassMatrixLine( ctxA, ctxB, swingAxis, swingAxis );
		if ( invMassN > EPS ) { // (a body whose rotation is locked has no angular mass: nothing to solve, and it used to abort the engine)

			float bias = correction * swingError;
			float j = -(uf::vector::dot(relAngularVel, swingAxis) + bias) / invMassN;
			auto impulse = swingAxis * impl::accumulateImpulseTo( j, joint.accumulatedAngularImpulse.x, -FLT_MAX, 0.0f );
			if ( a.inverseMass != 0.0f ) a.angularVelocity -= uf::matrix::multiply( ctxA.invI, impulse );
			if ( b.inverseMass != 0.0f ) b.angularVelocity += uf::matrix::multiply( ctxB.invI, impulse );
		}
	}

	// twist fallback: solve 1D
	if ( twistActive ) {
		float invMassN = impl::computeAngularMassMatrixLine( ctxA, ctxB, twistAxis, twistAxis );
		if ( invMassN > EPS ) { // (a body whose rotation is locked has no angular mass: nothing to solve, and it used to abort the engine)

			float bias = correction * twistError;
			float j = -(uf::vector::dot(relAngularVel, twistAxis) + bias) / invMassN;
			float min = (twistError > 0.0f) ? -FLT_MAX : 0.0f;
			float max = (twistError > 0.0f) ? 0.0f : FLT_MAX;
			auto impulse = twistAxis * impl::accumulateImpulseTo( j, joint.accumulatedAngularImpulse.y, min, max );
			if ( a.inverseMass != 0.0f ) a.angularVelocity -= uf::matrix::multiply( ctxA.invI, impulse );
			if ( b.inverseMass != 0.0f ) b.angularVelocity += uf::matrix::multiply( ctxB.invI, impulse );
		}
	}
}

// turns the bodies back inside the limits, a fraction of the way each time it is called (the anchors are brought together by solveBallSocketPosition)
void impl::solveConeTwistPosition( pod::Constraint& constraint ) {
	auto& a = *constraint.a;
	auto& b = *constraint.b;
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return;

	impl::solveBallSocketPosition( constraint );

	auto limits = measure( constraint );
	for ( auto pass = 0; pass < 2; ++pass ) {
		bool active = pass == 0 ? limits.swingActive : limits.twistActive;
		if ( !active ) continue;
		// (the swing axis turns B's axis towards A's side of the limit when B turns the other way about it, and the twist error carries the sign of the side it is past)
		auto axis = pass == 0 ? limits.swingAxis : limits.twistAxis;
		float error = pass == 0 ? limits.swingError : limits.twistError;
		float invMassN = impl::computeAngularMassMatrixLine( impl::solverBodyContext( a ), impl::solverBodyContext( b ), axis, axis );
		if ( invMassN <= EPS ) continue;
		impl::applyAngularPositionImpulseTo( a, b, axis * ( -error * uf::physics::settings.baumgarteCorrectionPercent / invMassN ) );
	}
}

pod::Constraint& uf::physics::constrainConeTwist( pod::Constraint& constraint, const pod::Vector3f& p, const pod::Vector3f& a, float swingLimit, float twistLimit ) {
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto axis = uf::vector::normalize( a );
	auto tangent = uf::vector::normalize( impl::computeTangent( axis ) );

	auto invqA = uf::quaternion::inverse( tA.orientation );
	auto invqB = uf::quaternion::inverse( tB.orientation );

	auto& joint = constraint.coneTwist;
	constraint.type = pod::ConstraintType::CONE_TWIST;
	joint.localAnchorA = impl::applyInverse( tA, p );
	joint.localAnchorB = impl::applyInverse( tB, p );
	
	joint.accumulatedImpulse = {};
	joint.accumulatedAngularImpulse = {};

	joint.localTwistAxisA = uf::quaternion::rotate( invqA, axis );
	joint.localTwistAxisB = uf::quaternion::rotate( invqB, axis );

	joint.localReferenceAxisA = uf::quaternion::rotate( invqA, tangent );
	joint.localReferenceAxisB = uf::quaternion::rotate( invqB, tangent );

	joint.swingLimit = swingLimit;
	joint.twistLimit = twistLimit;

	return constraint;
}


void impl::drawConeTwist( const pod::Constraint& constraint ) {
	if ( !constraint.a || !constraint.b ) return;

	const auto& joint = constraint.coneTwist;
	auto tA = impl::getTransform( *constraint.a );
	auto tB = impl::getTransform( *constraint.b );

	auto pA = impl::apply( tA, joint.localAnchorA );
	auto pB = impl::apply( tB, joint.localAnchorB );

	auto taA = uf::quaternion::rotate( tA.orientation, joint.localTwistAxisA );
	auto taB = uf::quaternion::rotate( tB.orientation, joint.localTwistAxisB );

	auto raA = uf::quaternion::rotate( tA.orientation, joint.localReferenceAxisA );
	auto raB = uf::quaternion::rotate( tB.orientation, joint.localReferenceAxisB );

	uf::debug::drawLine( pA, pB, pod::Vector4f{ 1, 1, 0, 1 } ); // yellow

	float axisLength = 0.5f;
	uf::debug::drawLine( pA, pA + taA * axisLength, pod::Vector4f{ 1, 0, 1, 1 } ); // pink
	uf::debug::drawLine( pB, pB + taB * axisLength, pod::Vector4f{ 1, 0, 1, 1 } );

	float refLength = 0.25f;
	uf::debug::drawLine( pA, pA + raA * refLength, pod::Vector4f{ 0, 1, 1, 1 } ); // cyan
	uf::debug::drawLine( pB, pB + raB * refLength, pod::Vector4f{ 0, 1, 1, 1 } );
}