#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/constraints.h>

void impl::prepareConstraints( uf::stl::vector<pod::Constraint*>& constraints ) {
	// accumulated impulses are step-local, reset them before solving
	// (limit/motor impulses are clamped against the accumulated value, so a stale value saturates them after the first step)
	for ( auto* constraint : constraints ) {
		switch ( constraint->type ) {
			case pod::ConstraintType::BALL_AND_SOCKET: {
				constraint->ballSocket.accumulatedImpulse = {};
			} break;
			case pod::ConstraintType::HINGE: {
				constraint->hinge.accumulatedImpulse = {};
				constraint->hinge.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::CONE_TWIST: {
				constraint->coneTwist.accumulatedImpulse = {};
				constraint->coneTwist.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::RAGDOLL: {
				constraint->ragdoll.accumulatedImpulse = {};
				constraint->ragdoll.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::SLIDER: {
				constraint->slider.accumulatedLinearImpulse = {};
				constraint->slider.accumulatedAngularImpulse = {};
				constraint->slider.accumulatedLimitImpulse = 0.0f;
			} break;
			case pod::ConstraintType::DISTANCE: {
				constraint->distance.accumulatedImpulse = 0.0f;
			} break;
			case pod::ConstraintType::WELD: {
				constraint->weld.accumulatedLinearImpulse = {};
				constraint->weld.accumulatedAngularImpulse = {};
			} break;
			case pod::ConstraintType::SPRING: {
				constraint->spring.accumulatedImpulse = 0.0f;
			} break;
			case pod::ConstraintType::PIN: {
				constraint->pin.accumulatedImpulse = {};
			} break;
		}
		constraint->motor.accumulatedMotorImpulse = 0.0f;
	}
}
void impl::solveConstraints( uf::stl::vector<pod::Constraint*>& constraints, float dt ) {
	impl::prepareConstraints( constraints );
	for ( uint32_t i = 0; i < uf::physics::settings.solverIterations; ++i ) {
		for ( auto* constraint : constraints ) impl::solveConstraint( *constraint, dt );
	}
}
// an island's contacts and constraints are solved together: every iteration satisfies the joints and then the contacts, so each sees what the other did. They used to be solved
// one after the other (all the contacts' iterations, then all the joints'), which leaves the joints the last word on velocity: a limb held on the floor by its contacts and
// pulled off it by its joint (a ragdoll lying on its side) never agreed, and kept the velocity of the argument
void impl::solveIsland( uf::stl::vector<pod::Manifold>& manifolds, uf::stl::vector<pod::Constraint*>& constraints, float dt ) {
	impl::prepareManifolds( manifolds, dt );
	impl::prepareConstraints( constraints );
	for ( uint32_t i = 0; i < uf::physics::settings.solverIterations; ++i ) {
		for ( auto* constraint : constraints ) impl::solveConstraint( *constraint, dt );
		for ( auto& manifold : manifolds ) impl::resolveManifold( *manifold.a, *manifold.b, manifold, dt );
	}
	// the joints' errors, which their velocity solves leave to this (then the contacts', which come after: a limb is not held inside a floor by its joint)
	if ( uf::physics::settings.ngsPositionSolver && uf::physics::settings.baumgarteCorrectionPercent > 0.0f ) {
		for ( uint32_t i = 0; i < 4; ++i ) for ( auto* constraint : constraints ) impl::solveConstraintPosition( *constraint );
	}
}
void impl::solveConstraintPosition( pod::Constraint& constraint ) {
	switch ( constraint.type ) {
		case pod::ConstraintType::BALL_AND_SOCKET:
		case pod::ConstraintType::HINGE:
		case pod::ConstraintType::WELD: {
			// (the hinge and the weld hold their anchors together through the ball and socket, and correct the rest in their own way)
			return impl::solveBallSocketPosition( constraint );
		} break;
		case pod::ConstraintType::CONE_TWIST: {
			return impl::solveConeTwistPosition( constraint );
		} break;
		case pod::ConstraintType::RAGDOLL: {
			return impl::solveRagdollPosition( constraint );
		} break;
		default: break;
	}
}
void impl::solveConstraint( pod::Constraint& constraint, float dt ) {
	switch ( constraint.type ) {
		case pod::ConstraintType::BALL_AND_SOCKET: {
			return impl::solveBallSocketConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::HINGE: {
			return impl::solveHingeConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::CONE_TWIST: {
			return impl::solveConeTwistConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::RAGDOLL: {
			return impl::solveRagdollConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::SLIDER: {
			return impl::solveSliderConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::DISTANCE: {
			return impl::solveDistanceConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::WELD: {
			return impl::solveWeldConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::SPRING: {
			return impl::solveSpringConstraint( constraint, dt );
		} break;
		case pod::ConstraintType::PIN: {
			return impl::solvePinConstraint( constraint, dt );
		} break;
	}
}

void uf::physics::setConstraintLimits( pod::Constraint& constraint, float lower, float upper ) {
	switch ( constraint.type ) {
		case pod::ConstraintType::SLIDER:
			constraint.slider.lowerLimit = lower;
			constraint.slider.upperLimit = upper;
		break;
		case pod::ConstraintType::CONE_TWIST:
			constraint.coneTwist.swingLimit = lower;
			constraint.coneTwist.twistLimit = upper;
		break;
	}
}

pod::Constraint& uf::physics::constrain( pod::PhysicsBody& a, pod::PhysicsBody& b ) {
	auto& world = *a.world;
	// allocate constraint struct (pointer cringe because the vector WILL resize)
	auto* pointer = world.constraints.emplace_back(new pod::Constraint);
	auto& constraint = *pointer;
	constraint.a = &a;
	constraint.b = &b;
	++a.activity.constraints;
	++b.activity.constraints;
	return constraint;
}

void uf::physics::unconstrain( pod::PhysicsBody& body ) {
	if ( !body.world ) return;
	auto& world = *body.world;
	auto& constraints = world.constraints;
	// remove all constraints that reference this body
	for ( auto it = constraints.begin(); it != constraints.end(); ) {
		auto* constraint = *it;
		if ( constraint->a == &body || constraint->b == &body ) {
			if ( constraint->a->activity.constraints ) --constraint->a->activity.constraints;
			if ( constraint->b->activity.constraints ) --constraint->b->activity.constraints;
			it = constraints.erase(it);
			delete constraint;
		} else {
			++it;
		}
	}
}