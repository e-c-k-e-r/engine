#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/solvers/iterativeImpulse.h>

void impl::iterativeImpulseSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Contact& contact, float dt ) {
	auto rA = contact.point - impl::getPosition( a, true );
	auto rB = contact.point - impl::getPosition( b, true );

	float invMassN = impl::computeEffectiveMass(a, b, rA, rB, contact.normal);

	// normal impulse
	{
		auto vA = a.velocity + uf::vector::cross(a.angularVelocity, rA);
		auto vB = b.velocity + uf::vector::cross(b.angularVelocity, rB);
		auto rv = vB - vA;

		float velAlongNormal = uf::vector::dot(rv, contact.normal);

		float jN = (contact.restitutionVelocity - velAlongNormal) / invMassN;
		impl::applyImpulseTo(a, b, rA, rB, contact.normal, jN, contact.accumulatedNormalImpulse, 0 );
	}
	// pseudo impulse
	if ( !uf::physics::settings.ngsPositionSolver ) {
		float penetrationBias = std::max(contact.penetration - uf::physics::settings.baumgarteCorrectionSlop, 0.0f) * (uf::physics::settings.baumgarteCorrectionPercent / dt);
		penetrationBias = std::min(penetrationBias, uf::physics::settings.maxLinearCorrection / dt);

		auto pseudoVa = a.pseudoVelocity + uf::vector::cross(a.pseudoAngularVelocity, rA);
		auto pseudoVb = b.pseudoVelocity + uf::vector::cross(b.pseudoAngularVelocity, rB);
		float pseudoVelAlongNormal = uf::vector::dot(pseudoVb - pseudoVa, contact.normal);

		float jP = (penetrationBias - pseudoVelAlongNormal) / invMassN;
		impl::applyPseudoImpulseTo(a, b, rA, rB, contact.normal, jP, contact.accumulatedPseudoImpulse, 0 );
	}
	// tangent friction
	impl::solveFriction( a, b, rA, rB, contact );
}

// the velocity a pair is to separate with is decided once, from the velocity it arrived with: read from the current velocity on every pass instead, the first pass bounced the
// pair and the second saw it already leaving and took the bounce back out, so nothing with restitution ever left a contact it had been detected in on time
void impl::prepareRestitution( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Contact& contact, float dt ) {
	contact.restitutionVelocity = 0.0f;
	contact.approach = 0.0f;
	if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) return; // (nothing moves: and a body that meets a static one bounces off it, as one does off a floor)

	auto rA = contact.point - impl::getPosition( a, true );
	auto rB = contact.point - impl::getPosition( b, true );
	auto vA = a.velocity + uf::vector::cross( a.angularVelocity, rA );
	auto vB = b.velocity + uf::vector::cross( b.angularVelocity, rB );
	float velAlongNormal = uf::vector::dot( vB - vA, contact.normal );
	if ( velAlongNormal < 0.0f ) contact.approach = -velAlongNormal;

	float e = impl::combineMaterial( a.material.restitutionCombine, b.material.restitutionCombine, a.material.restitution, b.material.restitution );
	if ( e <= 0.0f ) return;

	// what gravity gives a body in a step is not an impact, and neither is a body settling: nothing bounces that closes slower than the threshold
	auto gA = uf::physics::getGravity( a );
	auto gB = uf::physics::getGravity( b );
	float vSlop = std::sqrt( std::max( uf::vector::magnitude( gA ), uf::vector::magnitude( gB ) ) ) * dt;
	if ( velAlongNormal < -std::max( vSlop, uf::physics::settings.restitutionThreshold ) ) contact.restitutionVelocity = -e * velAlongNormal;
}

void impl::prepareFriction( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Contact& contact ) {
	const auto& n = contact.normal;

	// the friction constraint is two impulses accumulated along two fixed directions and kept inside a cone together, which only means anything if the directions do not change
	// between iterations and steps: they used to be rebuilt from the instantaneous sliding direction every iteration, so the accumulated scalar was re-read along a different
	// direction each time (a velocity overshoot flipped it, near-zero slip made it noise), and a body on a slope never got the friction it was owed
	auto t1 = contact.tangent - n * uf::vector::dot( n, contact.tangent );
	float t1Length2 = uf::vector::magnitude( t1 );
	if ( t1Length2 < 0.25f ) {
		// a new contact, or one whose normal turned away from its old directions: start along the way it slides, so the one constraint that matters is the one that is solved best
		auto rA = contact.point - impl::getPosition( a, true );
		auto rB = contact.point - impl::getPosition( b, true );
		auto vA = a.velocity + uf::vector::cross( a.angularVelocity, rA );
		auto vB = b.velocity + uf::vector::cross( b.angularVelocity, rB );
		auto rv = vB - vA;
		t1 = rv - n * uf::vector::dot( rv, n );
		t1Length2 = uf::vector::magnitude( t1 );
		t1 = t1Length2 > EPS2 ? t1 / std::sqrt( t1Length2 ) : impl::computeTangent( n );
		contact.tangent2 = {};
		contact.accumulatedTangentImpulse = 0.0f;
		contact.accumulatedTangentImpulse2 = 0.0f;
		contact.accumulatedRollingImpulse = 0.0f;
		contact.accumulatedRollingImpulse2 = 0.0f;
		contact.accumulatedSpinImpulse = 0.0f;
	} else {
		t1 = t1 / std::sqrt( t1Length2 );
	}
	// the second direction follows the old one (a flipped normal must not flip it, the impulse accumulated along it keeps its sign)
	auto t2 = contact.tangent2 - n * uf::vector::dot( n, contact.tangent2 ) - t1 * uf::vector::dot( t1, contact.tangent2 );
	float t2Length2 = uf::vector::magnitude( t2 );
	if ( t2Length2 < 0.25f ) {
		t2 = uf::vector::cross( n, t1 );
		contact.accumulatedTangentImpulse2 = 0.0f;
		contact.accumulatedRollingImpulse2 = 0.0f;
	} else {
		t2 = t2 / std::sqrt( t2Length2 );
	}
	contact.tangent = t1;
	contact.tangent2 = t2;
}

void impl::solveFriction( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, pod::Contact& contact ) {
	auto vA = a.velocity + uf::vector::cross( a.angularVelocity, rA );
	auto vB = b.velocity + uf::vector::cross( b.angularVelocity, rB );
	auto rv = vB - vA;

	float invMass1 = impl::computeEffectiveMass( a, b, rA, rB, contact.tangent );
	float invMass2 = impl::computeEffectiveMass( a, b, rA, rB, contact.tangent2 );
	if ( invMass1 <= 0.0f || invMass2 <= 0.0f ) return; // nothing here can move

	// what the accumulated friction would have to be to stop the slip along each direction...
	float next1 = contact.accumulatedTangentImpulse - uf::vector::dot( rv, contact.tangent ) / invMass1;
	float next2 = contact.accumulatedTangentImpulse2 - uf::vector::dot( rv, contact.tangent2 ) / invMass2;

	// ...kept inside Coulomb's cone: up to mu_s * N it holds (static friction), past that the contact slips and kinetic friction, mu_d * N, is all there is
	// (the coefficients of a contact are the bodies' combined by their materials' modes: average by default, as in PhysX and Unity; it was the geometric mean of the two)
	float mu_s = impl::combineMaterial( a.material.frictionCombine, b.material.frictionCombine, a.material.staticFriction, b.material.staticFriction );
	float mu_d = std::min( mu_s, impl::combineMaterial( a.material.frictionCombine, b.material.frictionCombine, a.material.dynamicFriction, b.material.dynamicFriction ) );
	float normalImpulse = contact.accumulatedNormalImpulse;
	float length = std::sqrt( next1 * next1 + next2 * next2 );
	if ( length > mu_s * normalImpulse ) {
		float scale = length > 0.0f ? mu_d * normalImpulse / length : 0.0f;
		next1 *= scale;
		next2 *= scale;
	}

	float delta1 = next1 - contact.accumulatedTangentImpulse;
	float delta2 = next2 - contact.accumulatedTangentImpulse2;
	contact.accumulatedTangentImpulse = next1;
	contact.accumulatedTangentImpulse2 = next2;
	impl::applyImpulseTo( a, b, rA, rB, contact.tangent * delta1 + contact.tangent2 * delta2 );

	// Rolling resistance (Bullet's, Box2D's): the relative angular velocity about the two directions across the normal is resisted by an angular impulse that is accumulated like
	// the friction's and kept to at most mu_r times this contact's normal impulse, so a ball on a floor with a rolling friction stops rolling, one without keeps going.
	// The contact takes the larger of the two bodies' coefficients: it is the rolling body's, the floor says 0.
	float mu_r = std::max( a.material.rollingFriction, b.material.rollingFriction );
	if ( mu_r > 0.0f || contact.accumulatedRollingImpulse != 0.0f || contact.accumulatedRollingImpulse2 != 0.0f ) {
		auto ctxA = impl::solverBodyContext( a );
		auto ctxB = impl::solverBodyContext( b );
		const pod::Vector3f* axes[2] = { &contact.tangent, &contact.tangent2 };
		float* accumulated[2] = { &contact.accumulatedRollingImpulse, &contact.accumulatedRollingImpulse2 };
		float limit = mu_r * normalImpulse;
		for ( int i = 0; i < 2; ++i ) {
			const auto& axis = *axes[i];
			float invMass = impl::computeAngularMassMatrixLine( ctxA, ctxB, axis, axis );
			if ( invMass <= EPS ) { *accumulated[i] = 0.0f; continue; } // nothing here can roll
			float relative = uf::vector::dot( b.angularVelocity - a.angularVelocity, axis );
			float next = std::clamp( *accumulated[i] - relative / invMass, -limit, limit );
			float delta = next - *accumulated[i];
			*accumulated[i] = next;
			impl::applyAngularImpulseTo( a, b, axis * delta );
		}
	}

	// Spinning friction (Bullet's; PhysX's torsional friction): the same for the relative angular velocity about the normal, which neither of the above touches (a ball spinning
	// on the spot has no slip at its contact point). Limited to mu_spin times the normal impulse; zero by default, which is how a body keeps turning on a smooth floor.
	float mu_spin = std::max( a.material.spinningFriction, b.material.spinningFriction );
	if ( mu_spin > 0.0f || contact.accumulatedSpinImpulse != 0.0f ) {
		auto ctxA = impl::solverBodyContext( a );
		auto ctxB = impl::solverBodyContext( b );
		float invMass = impl::computeAngularMassMatrixLine( ctxA, ctxB, contact.normal, contact.normal );
		if ( invMass <= EPS ) {
			contact.accumulatedSpinImpulse = 0.0f; // nothing here can spin
		} else {
			float limit = mu_spin * normalImpulse;
			float relative = uf::vector::dot( b.angularVelocity - a.angularVelocity, contact.normal );
			float next = std::clamp( contact.accumulatedSpinImpulse - relative / invMass, -limit, limit );
			float delta = next - contact.accumulatedSpinImpulse;
			contact.accumulatedSpinImpulse = next;
			impl::applyAngularImpulseTo( a, b, contact.normal * delta );
		}
	}
}

void impl::applyAngularImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& angularImpulse ) {
	if ( a.inverseMass != 0.0f ) a.angularVelocity -= uf::matrix::multiply( impl::computeWorldInverseInertia( a ), angularImpulse );
	if ( b.inverseMass != 0.0f ) b.angularVelocity += uf::matrix::multiply( impl::computeWorldInverseInertia( b ), angularImpulse );
}
