#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/narrowphase.h>

pod::SolverBodyContext impl::solverBodyContext( const pod::PhysicsBody& body ) {
	return { body.inverseMass == 0.0f ? 0.0f : body.inverseMass, impl::computeWorldInverseInertia( body ) };
}

float impl::computeEffectiveMass( const pod::SolverBodyContext& a, const pod::SolverBodyContext& b, const pod::JacobianRow& row ) {
	float inverseMass = a.invM + b.invM;
	float angularTerm = 0.0f;

	if ( a.invM > 0.0f ) {
		auto crossA = uf::vector::cross(row.rA, row.n);
		auto I_crossA = uf::matrix::multiply(a.invI, crossA);
		angularTerm += uf::vector::dot(uf::vector::cross(I_crossA, row.rA), row.n);
	}
	if ( b.invM > 0.0f ) {
		auto crossB = uf::vector::cross(row.rB, row.n);
		auto I_crossB = uf::matrix::multiply(b.invI, crossB);
		angularTerm += uf::vector::dot(uf::vector::cross(I_crossB, row.rB), row.n);
	}

	return inverseMass + angularTerm;
}
// to-do: convert below to just use the above
float impl::computeEffectiveMass( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& n ) {
	auto ctxA = impl::solverBodyContext( a );
	auto ctxB = impl::solverBodyContext( b );
	auto row = pod::JacobianRow{ rA, rB, n };
	return impl::computeEffectiveMass( ctxA, ctxB, row );
}

float impl::computeMassMatrixLine( const pod::SolverBodyContext& a, const pod::SolverBodyContext& b, const pod::JacobianRow& rowI, const pod::JacobianRow& rowJ ) {
	float termLinear = (a.invM + b.invM) * uf::vector::dot(rowI.n, rowJ.n);
	float angularTerm = 0.0f;

	if ( a.invM > 0.0f ) {
		pod::Vector3f raXnj = uf::vector::cross(rowJ.rA, rowJ.n);
		pod::Vector3f Ia_raXnj = uf::matrix::multiply( a.invI, raXnj );
		pod::Vector3f crossA = uf::vector::cross(Ia_raXnj, rowI.rA);
		angularTerm += uf::vector::dot(rowI.n, crossA);
	}

	if ( b.invM > 0.0f ) {
		pod::Vector3f rbXnj = uf::vector::cross(rowJ.rB, rowJ.n);
		pod::Vector3f Ib_rbXnj = uf::matrix::multiply( b.invI, rbXnj );
		pod::Vector3f crossB = uf::vector::cross(Ib_rbXnj, rowI.rB);
		angularTerm += uf::vector::dot(rowI.n, crossB);
	}

	return termLinear + angularTerm;
}
float impl::computeAngularMassMatrixLine( const pod::SolverBodyContext& a, const pod::SolverBodyContext& b, const pod::Vector3f& n_i, const pod::Vector3f& n_j ) {
	float kVal = 0.0f;
	if ( a.invM > 0.0f ) kVal += uf::vector::dot(n_i, uf::matrix::multiply(a.invI, n_j));
	if ( b.invM > 0.0f ) kVal += uf::vector::dot(n_i, uf::matrix::multiply(b.invI, n_j));
	return kVal;
}

void impl::applyImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) {
		a.velocity -= impulse * a.inverseMass;
		pod::Matrix3f invIa = impl::computeWorldInverseInertia( a );
		a.angularVelocity -= uf::matrix::multiply( invIa, uf::vector::cross(rA, impulse) );
	}
	if ( b.inverseMass != 0.0f ) {
		b.velocity += impulse * b.inverseMass;
		pod::Matrix3f invIb = impl::computeWorldInverseInertia( b );
		b.angularVelocity += uf::matrix::multiply( invIb, uf::vector::cross(rB, impulse) );
	}
}
namespace {
	// turns a body by a rotation vector about its centre of mass (see rotateAboutCenter)
	void turn( pod::PhysicsBody& body, const pod::Vector3f& rotation ) {
		float angle2 = uf::vector::magnitude( rotation );
		if ( angle2 <= EPS2 ) return;
		float angle = std::sqrt( angle2 );
		impl::rotateAboutCenter( body, uf::quaternion::axisAngle( rotation / angle, angle ) );
	}
}
void impl::applyPositionImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) {
		auto ctx = impl::solverBodyContext( a );
		a.transform->position -= impulse * ctx.invM;
		turn( a, uf::matrix::multiply( ctx.invI, uf::vector::cross( rA, -impulse ) ) );
	}
	if ( b.inverseMass != 0.0f ) {
		auto ctx = impl::solverBodyContext( b );
		b.transform->position += impulse * ctx.invM;
		turn( b, uf::matrix::multiply( ctx.invI, uf::vector::cross( rB, impulse ) ) );
	}
}
void impl::applyAngularPositionImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) turn( a, uf::matrix::multiply( impl::solverBodyContext( a ).invI, -impulse ) );
	if ( b.inverseMass != 0.0f ) turn( b, uf::matrix::multiply( impl::solverBodyContext( b ).invI, impulse ) );
}

void impl::applyPseudoImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, const pod::Vector3f& impulse ) {
	if ( a.inverseMass != 0.0f ) {
		a.pseudoVelocity -= impulse * a.inverseMass;
		pod::Matrix3f invIa = impl::computeWorldInverseInertia( a );
		a.pseudoAngularVelocity -= uf::matrix::multiply( invIa, uf::vector::cross(rA, impulse) );
	}
	if ( b.inverseMass != 0.0f ) {
		b.pseudoVelocity += impulse * b.inverseMass;
		pod::Matrix3f invIb = impl::computeWorldInverseInertia( b );
		b.pseudoAngularVelocity += uf::matrix::multiply( invIb, uf::vector::cross(rB, impulse) );
	}
}


// accumulates then applies the change in impulse given an impulse direction and magnitude
void impl::applyImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& direction, float magnitude,
	float& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( magnitude, accumulatedImpulse, minLimit, maxLimit );
	impl::applyImpulseTo( a, b, rA, rB, direction * j );
}

// accumulates then applies the change in impulse given an impulse vector
void impl::applyImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& impulse, pod::Vector3f& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( impulse, accumulatedImpulse, minLimit, maxLimit );
	impl::applyImpulseTo( a, b, rA, rB, j );
}

void impl::applyPseudoImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& direction, float magnitude,
	float& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( magnitude, accumulatedImpulse, minLimit, maxLimit );
	impl::applyPseudoImpulseTo( a, b, rA, rB, direction * j );
}

void impl::applyPseudoImpulseTo(
	pod::PhysicsBody& a, pod::PhysicsBody& b,
	const pod::Vector3f& rA, const pod::Vector3f& rB,
	const pod::Vector3f& impulse, pod::Vector3f& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto j = accumulateImpulseTo( impulse, accumulatedImpulse, minLimit, maxLimit );
	impl::applyPseudoImpulseTo( a, b, rA, rB, j );
}

// accumulates an scalar impulse
float impl::accumulateImpulseTo(
	float magnitude, float& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto jOld = accumulatedImpulse;
	auto jNew = std::clamp( jOld + magnitude, minLimit, maxLimit );
	auto jDelta = jNew - jOld;
	accumulatedImpulse = jNew;

	return jDelta;
}
// accumulates an impulse vector
pod::Vector3f impl::accumulateImpulseTo(
	const pod::Vector3f& impulse, pod::Vector3f& accumulatedImpulse,
	float minLimit, float maxLimit
) {
	auto jOld = accumulatedImpulse;
	auto jNew = uf::vector::clamp( jOld + impulse, minLimit, maxLimit );
	auto jDelta = jNew - jOld;
	accumulatedImpulse = jNew;

	return jDelta;
}

// per-body damping (what a body loses in the air as much as on the ground): v *= 1 - damping * dt. Rolling resistance, which is a property of a contact, is solved with the
// contacts (solveFriction); this used to be a hard-coded angular damping of 0.02 under that name
void impl::applyDamping( pod::PhysicsBody& body, float dt ) {
	if ( body.inverseMass == 0.0f ) return;
	if ( body.linearDamping > 0.0f ) body.velocity *= std::max( 0.0f, 1.0f - body.linearDamping * dt );
	if ( body.angularDamping > 0.0f && uf::vector::magnitude( body.angularVelocity ) >= EPS2 ) body.angularVelocity *= std::max( 0.0f, 1.0f - body.angularDamping * dt );
}

// snap velocity for grounded bodies
void impl::snapVelocity( pod::PhysicsBody& body, float dt, float threshold ) {
	if ( !body.activity.grounded || !body.activity.awake || body.inverseMass == 0.0f ) return;

	float threshold2 = threshold * threshold;
	// snap velocity if body is grounded and nearly still
	float linSpeed2 = uf::vector::magnitude( body.velocity );
	float angSpeed2 = uf::vector::magnitude( body.angularVelocity );

	// cancel out vertical component (|vy| is not squared, compare against the unsquared threshold)
	if ( fabs(body.velocity.y) < threshold ) body.velocity.y = 0.0f;
	// cancel out velocity entirely
	if ( linSpeed2 < threshold2 ) body.velocity = {};
	// cancel out rotational velocity entirely
	if ( angSpeed2 < threshold2 ) body.angularVelocity = {};
}

void impl::integrateKinematic( pod::PhysicsBody& body, float dt ) {
	if ( !body.activity.awake || body.inverseMass != 0.0f ) return;

	auto& transform = *body.transform;

	transform.position += body.velocity * dt;

	float angularSpeed2 = uf::vector::magnitude( body.angularVelocity );
	if ( angularSpeed2 > EPS2 ) {
		float angularSpeed = std::sqrt( angularSpeed2 );
		pod::Quaternion<> dq = uf::quaternion::axisAngle( body.angularVelocity / angularSpeed, angularSpeed * dt );
		uf::transform::rotate( transform, dq );
	}
}

void impl::integrate( pod::PhysicsBody& body, float dt ) {
	// only integrate awake and dynamic bodies
	if ( !body.activity.awake || body.inverseMass == 0.0f ) return;

	auto& world = *body.world;
	auto& transform = *body.transform;
	auto fT = uf::transform::flatten( transform );
	auto gravity = uf::physics::getGravity( body );

	// (a body held by joints is left alone: the joints correct their errors with velocity, and an upward velocity thrown away here was an error that was never corrected, a
	// limb lying on the floor with its joint pulling it up kept the velocity of the pull for good and never slept)
	if ( body.activity.referenceFrame && !body.activity.constraints ) {
		auto ref = body.activity.referenceFrame->velocity;
		if ( body.velocity.y > ref.y + 1.0f ) {
			body.activity.referenceFrame = NULL;
		} else if ( body.velocity.y > ref.y ) body.velocity.y = ref.y;
	}


	// The body moves with the velocity the last step's solve left it with, and only then picks up this step's acceleration, for the solver to cancel again. It used to move with the
	// velocity that already had gravity added: the solver then zeroed it, but the position had gone, so a body that friction held perfectly still on a slope still crept down it
	// by g sin(theta) dt^2 every step (2 mm a step at 45 degrees, centimetres before it went to sleep) and one resting on a floor sank by g dt^2 each step for the position
	// correction to undo
	const auto previousVelocity = body.velocity;
	const auto previousAngularVelocity = body.angularVelocity;

	// linear integration
	pod::Vector3f acceleration = (body.forceAccumulator * body.inverseMass);
	acceleration += gravity; // apply gravity
	acceleration *= body.linearFactor;

	body.velocity += acceleration * dt;
	body.velocity = body.velocity * body.linearFactor;

	// angular integration
	{
		pod::Matrix3f R = uf::quaternion::matrix3( fT.orientation );
		pod::Vector3f localTorque = uf::matrix::multiply( uf::matrix::transpose(R), body.torqueAccumulator );

		pod::Vector3f localAngAccel = (localTorque * body.inverseInertiaTensor) * body.angularFactor;
		body.angularVelocity += uf::matrix::multiply( R, localAngAccel ) * dt;
		body.angularVelocity = body.angularVelocity * body.angularFactor;
	}

	// update position
	transform.position += previousVelocity * dt;

	// update orientation
	float angularSpeed2 = uf::vector::magnitude( previousAngularVelocity );
	if ( angularSpeed2 > EPS2 ) {
		float angularSpeed = std::sqrt( angularSpeed2 );
		pod::Quaternion<> dq = uf::quaternion::axisAngle( previousAngularVelocity / angularSpeed, angularSpeed * dt);
		impl::rotateAboutCenter( body, dq );
	}

	// pseudo-impulse position correction
	if ( !uf::physics::settings.ngsPositionSolver ) {
		transform.position += body.pseudoVelocity * dt;

		float pseudoAngularSpeed2 = uf::vector::magnitude( body.pseudoAngularVelocity );
		if ( pseudoAngularSpeed2 > EPS ) {
			float pseudoAngularSpeed = std::sqrt( pseudoAngularSpeed2 );
			pod::Vector3f axis = body.pseudoAngularVelocity / pseudoAngularSpeed;

			float clampedSpeed = std::min(pseudoAngularSpeed, (2.0f * M_PI / 180.0f) / dt);
			pod::Quaternion<> dq = uf::quaternion::axisAngle( axis, clampedSpeed * dt );
			impl::rotateAboutCenter( body, dq );
		}
		
		// reset
		body.pseudoAngularVelocity = {};
		body.pseudoVelocity = {};
	}

	// reset accumulators
	body.forceAccumulator = {};
	body.torqueAccumulator = {};

	// damping
	impl::applyDamping( body, dt );

	// update activity state
	impl::updateActivity( body, dt );
}