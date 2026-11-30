#pragma once

#include "structs.h"

#include "constraints/contact.h"
#include "constraints/ballSocket.h"
#include "constraints/hinge.h"
#include "constraints/coneTwist.h"
#include "constraints/ragdoll.h"
#include "constraints/slider.h"
#include "constraints/distance.h"
#include "constraints/weld.h"
#include "constraints/spring.h"
#include "constraints/pin.h"
#include "constraints/motor.h"

namespace impl {
	void solveConstraint( pod::Constraint& constraint, float dt );
	void solveConstraintPosition( pod::Constraint& constraint ); // the position solver's half of solveConstraint, for the joints whose velocity solve leaves their errors to it
	void prepareConstraints( uf::stl::vector<pod::Constraint*>& constraint );
	void solveConstraints( uf::stl::vector<pod::Constraint*>& constraint, float dt );
	void solveIsland( uf::stl::vector<pod::Manifold>& manifolds, uf::stl::vector<pod::Constraint*>& constraints, float dt );
}
	
namespace uf {
	namespace physics {
		pod::Constraint& UF_API constrain( pod::PhysicsBody&, pod::PhysicsBody& );		
		void UF_API unconstrain( pod::PhysicsBody& );

		void UF_API setConstraintLimits( pod::Constraint& constraint, float lower, float upper );
	}
}