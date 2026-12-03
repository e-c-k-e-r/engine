#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/integration.h>
#include <uf/utils/math/physics/solvers.h>

namespace {
	// one pass of position correction over the contacts: `percent` of what is beyond the slop, to at most `limit` of it, `heldOnly` for the contacts with what does not move
	void correct( uf::stl::vector<pod::Manifold>& manifolds, float percent, float limit, bool heldOnly ) {
		for ( auto& manifold : manifolds ) {
			auto& a = *manifold.a;
			auto& b = *manifold.b;

			if ( (a.collider.category & pod::Collider::CATEGORY_TRIGGER) || (b.collider.category & pod::Collider::CATEGORY_TRIGGER) ) continue;
			
			auto tA = impl::getTransform( a );
			auto tB = impl::getTransform( b );

			auto& aT = *a.transform;
			auto& bT = *b.transform;

			if ( a.inverseMass == 0.0f && b.inverseMass == 0.0f ) continue;
			if ( heldOnly && a.inverseMass != 0.0f && b.inverseMass != 0.0f ) continue;

			for ( auto& c : manifold.points ) {
				auto ctxA = impl::solverBodyContext( a );
				auto ctxB = impl::solverBodyContext( b );

				auto rA = uf::quaternion::rotate( tA.orientation, c.localA * tA.scale );
				auto rB = uf::quaternion::rotate( tB.orientation, c.localB * tB.scale );

				auto pA = tA.position + rA;
				auto pB = tB.position + rB;
				
				auto row = pod::JacobianRow{ rA, rB, c.normal };

				float penetration = uf::vector::dot( pA - pB, c.normal );

				float C = std::clamp( penetration - uf::physics::settings.baumgarteCorrectionSlop, 0.0f, limit );
				if ( C <= 0.0f ) continue;

				float invMassN = impl::computeEffectiveMass( ctxA, ctxB, row );
				float lambda = (C / invMassN) * percent;
				pod::Vector3f P = c.normal * lambda;

				// apply impulses directly
				if ( ctxA.invM > 0.0f ) {
					pod::Vector3f translation = P * ctxA.invM;
					aT.position -= translation;
					tA.position -= translation;

					pod::Vector3f deltaAngleA = uf::matrix::multiply(ctxA.invI, uf::vector::cross(rA, -P));
					float angleA2 = uf::vector::magnitude( deltaAngleA );
					if ( angleA2 > EPS2 ) {
						float angleA = std::sqrt( angleA2 );
						pod::Quaternion<> dq = uf::quaternion::axisAngle(deltaAngleA / angleA, angleA);
						impl::rotateAboutCenter( a, dq );
						tA.orientation = uf::quaternion::multiply(dq, tA.orientation);
					}	
				}

				if ( ctxB.invM > 0.0f ) {
					pod::Vector3f translation = P * ctxB.invM;
					bT.position += translation;
					tB.position += translation;

					pod::Vector3f deltaAngleB = uf::matrix::multiply(ctxB.invI, uf::vector::cross(rB, P));
					float angleB2 = uf::vector::magnitude( deltaAngleB );
					if ( angleB2 > EPS2 ) {
						float angleB = std::sqrt( angleB2 );
						pod::Quaternion<> dq = uf::quaternion::axisAngle(deltaAngleB / angleB, angleB);
						impl::rotateAboutCenter( b, dq );
						tB.orientation = uf::quaternion::multiply(dq, tB.orientation);
					}
				}
			}
		}
	}
}

void impl::solvePositions( uf::stl::vector<pod::Manifold>& manifolds, float dt, uint32_t iterations ) {
	if ( !uf::physics::settings.ngsPositionSolver ) return;
	if ( uf::physics::settings.baumgarteCorrectionPercent <= 0 ) return;
	for ( uint32_t i = 0; i < iterations; ++i ) ::correct( manifolds, uf::physics::settings.baumgarteCorrectionPercent, uf::physics::settings.maxLinearCorrection, false );
	// what does not move has the last word, in full: the corrections between bodies that do (the weight of a player on a prop) are of the depth the one is in the other, and a prop that is pressed down by one
	// has the floor correct it by the little the floor was pushed in, so it sank, and a box that is over half its height under a floor is pushed out through the other side of it
	::correct( manifolds, 1.0f, 0.5f, true );
}