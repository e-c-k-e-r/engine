#pragma once

#include "../structs.h"

namespace impl {
	void iterativeImpulseSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Contact& contact, float dt );
	// friction: once per step before warm starting, give the contact its two tangent directions (kept from the last step if it still has them), then solve it every iteration
	void prepareFriction( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Contact& contact );
	void prepareRestitution( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Contact& contact, float dt );
	void solveFriction( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& rA, const pod::Vector3f& rB, pod::Contact& contact );
	void applyAngularImpulseTo( pod::PhysicsBody& a, pod::PhysicsBody& b, const pod::Vector3f& angularImpulse ); // a angular impulse on b, the opposite on a (what rolling resistance applies)
}