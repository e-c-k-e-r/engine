#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/solvers/block.h>
#include <uf/utils/math/physics/solvers/iterativeImpulse.h>

namespace impl {
	template<size_t N, typename T = float>
	bool blockNxNSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
		auto ctxA = impl::solverBodyContext( a );
		auto ctxB = impl::solverBodyContext( b );

		auto pA = impl::getPosition( a, true );
		auto pB = impl::getPosition( b, true );

		pod::Matrix<T,N> K = {};
		for ( auto i = 0; i < N; i++ ) {
			auto& cI = manifold.points[i];
			auto rowI = pod::JacobianRow{ cI.point - pA, cI.point - pB, cI.normal };

			for ( auto j = 0; j < N; j++ ) {
				auto& cJ = manifold.points[j];
				auto rowJ = pod::JacobianRow{ cJ.point - pA, cJ.point - pB, cJ.normal };
				K(i,j) = impl::computeMassMatrixLine( ctxA, ctxB, rowI, rowJ );
			}

			K(i,i) += uf::physics::settings.contactCFM * ( 1.0f + ctxA.invM + ctxB.invM );
		}

		pod::Vector<T,N> rhs = {};
		pod::Vector<T,N> K_lambda = {};

		for ( auto i = 0; i < N; i++ ) {
			auto& contact = manifold.points[i];

			pod::Vector3f vA = a.velocity + uf::vector::cross( a.angularVelocity, contact.point - pA );
			pod::Vector3f vB = b.velocity + uf::vector::cross( b.angularVelocity, contact.point - pB );
			float vRel = uf::vector::dot((vB - vA), contact.normal);

			rhs[i] = -vRel + contact.restitutionVelocity;
			K_lambda[i] = contact.accumulatedNormalImpulse;
		}

		pod::Matrix<T,N> Kinv = uf::matrix::inverse( K );

		// the change in impulse that takes the relative normal velocities (which already have what has been accumulated so far applied) to their targets. It used to solve for
		// K^-1 (rhs - K lambda), i.e. the new total minus the old one a second time: every pass took the support impulse a resting body had been given back out of it, so a
		// body on four contacts was dropped and caught again every step (a stack of boxes flew apart; with one contact per pair the block solver almost never ran)
		pod::Vector<T,N> dLambda = uf::matrix::multiply( Kinv, rhs );

		// the solve is looked at before it is used: K of the contacts of a face is nearly singular (points in a plane with one normal have as many degrees of freedom as the plane has, and what keeps the matrix from being singular is the
		// small constant added to its diagonal: condition numbers of thousands, one eigenvalue of ten and two of a few thousandths). The exact solution of such a system is impulses of opposite signs a hundred times the velocities they are for,
		// and the inverse is of cofactors in floats, which loses that by the condition number (a residual of a twentieth to a third of the velocities, for a limb of a ragdoll lying on a floor). K dLambda is rhs, or the sequential
		// impulses solve the contact one point at a time, which is what a contact with no good block solution is given (and a result that is not a number is never applied)
		{
			float residual = 0.0f, scale = 1.0f;
			bool finite = true;
			for ( auto i = 0; i < N; i++ ) {
				float row = 0.0f;
				for ( auto j = 0; j < N; j++ ) row += K(i,j) * dLambda[j];
				finite = finite && std::isfinite( row ) && std::isfinite( dLambda[i] );
				residual = std::max( residual, std::fabs( row - rhs[i] ) );
				scale = std::max( scale, std::fabs( rhs[i] ) );
			}
			if ( !finite || residual > 0.05f * scale ) return false;
		}

		// check if contacts are all valid
		int invalidContactIndex = -1;
		for ( auto i = 0; i < N; i++ ) {
			if ( K_lambda[i] + dLambda[i] < 0.0f ) {
				invalidContactIndex = i;
				break;
			}
		}
		// invalid contact found
		if ( invalidContactIndex != -1 ) {
			bool success = false;
			// reduce the manifold
			if ( uf::physics::settings.resolveBlockContact && N > 1 ) {
			#if 1
				pod::Manifold reducedManifold = manifold;
				reducedManifold.points.erase( reducedManifold.points.begin() + invalidContactIndex );
				// re-solve
				success = impl::blockSolver( a, b, reducedManifold, dt );
				// copy back to original manifold
				if ( success ) manifold = reducedManifold;
			#else
				pod::Manifold reducedManifold = manifold;
				reducedManifold.points.erase( reducedManifold.points.begin() + invalidContactIndex );
				manifold.points[invalidContactIndex].accumulatedNormalImpulse = 0.0f;
				manifold.points[invalidContactIndex].accumulatedTangentImpulse = 0.0f;

				// re-solve
				success = impl::blockSolver( a, b, reducedManifold, dt );
				// copy back to original manifold
				for ( size_t i = 0, r = 0; i < N; i++ ) {
					if ( i != invalidContactIndex ) {
						manifold.points[i] = reducedManifold.points[r++];
					}
				}
			#endif
			}
			return success;
		}

		for ( auto i = 0; i < N; i++ ) {
			auto& contact = manifold.points[i];
			pod::Vector3f rA = contact.point - pA;
			pod::Vector3f rB = contact.point - pB;

			// normal impulse
			{
				float jN = dLambda[i];
				impl::applyImpulseTo( a, b, rA, rB, contact.normal, jN, contact.accumulatedNormalImpulse );
			}
			// pseudo impulse
			if ( !uf::physics::settings.ngsPositionSolver ) {
				float penetrationBias = std::max(contact.penetration - uf::physics::settings.baumgarteCorrectionSlop, 0.0f) * (uf::physics::settings.baumgarteCorrectionPercent / dt);
				penetrationBias = std::min(penetrationBias, uf::physics::settings.maxLinearCorrection / dt);

				pod::Vector3f pseudoVa = a.pseudoVelocity + uf::vector::cross(a.pseudoAngularVelocity, rA);
				pod::Vector3f pseudoVb = b.pseudoVelocity + uf::vector::cross(b.pseudoAngularVelocity, rB);
				float pseudoVelAlongNormal = uf::vector::dot(pseudoVb - pseudoVa, contact.normal);

				float invMassN = impl::computeEffectiveMass(a, b, rA, rB, contact.normal);
				float jP = (penetrationBias - pseudoVelAlongNormal) / invMassN;
				impl::applyPseudoImpulseTo(a, b, rA, rB, contact.normal, jP, contact.accumulatedPseudoImpulse, 0 );
			}
			// tangent friction
			impl::solveFriction( a, b, rA, rB, contact );
		}

		return true;
	}
}

bool impl::block2x2Solver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	return impl::blockNxNSolver<2>( a, b, manifold, dt );
}
bool impl::block3x3Solver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	return impl::blockNxNSolver<3>( a, b, manifold, dt );
}
bool impl::block4x4Solver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	return impl::blockNxNSolver<4>( a, b, manifold, dt );
}
bool impl::blockSolver( pod::PhysicsBody& a, pod::PhysicsBody& b, pod::Manifold& manifold, float dt ) {
	if ( manifold.points.size() == 2 ) return impl::block2x2Solver( a, b, manifold, dt );
	if ( manifold.points.size() == 3 ) return impl::block3x3Solver( a, b, manifold, dt );
	if ( manifold.points.size() == 4 ) return impl::block4x4Solver( a, b, manifold, dt );
	return false;
}