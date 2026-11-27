#include <uf/utils/math/physics/impl.h>
#include <uf/utils/math/physics/common.h>
#include <uf/utils/math/physics/narrowphase.h>

namespace {
	float extentOf( const pod::OBB& box, int axis ) { return axis == 0 ? box.extent.x : ( axis == 1 ? box.extent.y : box.extent.z ); }

	// keeps what is on the inner side of a plane: dot(normal, p) <= offset
	int clipToPlane( const pod::Vector3f* in, int count, const pod::Vector3f& normal, float offset, pod::Vector3f* out ) {
		int outCount = 0;
		for ( int i = 0; i < count; ++i ) {
			const auto& a = in[i];
			const auto& b = in[(i + 1) % count];
			float da = uf::vector::dot( normal, a ) - offset;
			float db = uf::vector::dot( normal, b ) - offset;
			if ( da <= 0.0f ) out[outCount++] = a;
			if ( ( da < 0.0f && db > 0.0f ) || ( da > 0.0f && db < 0.0f ) ) out[outCount++] = a + ( b - a ) * ( da / ( da - db ) );
		}
		return outCount;
	}
}

namespace impl {
	// The contacts of two oriented boxes, in world space. SAT finds the way out: a face of one of them or an edge of each. A face contact is a manifold (the other box's face most
	// facing the reference face, clipped to the reference face's sides, whatever is behind it is a contact: four points for a box lying flat, which is what it takes to resist
	// tipping), two edges are one point (where the edges are closest). It used to be one point, in the middle of A's face whatever the contact was, so a box could not rest
	// on a box (or tip over an edge for a stack to stand), and a stack of them never settled or went to sleep. The normal is from A towards B.
	bool boxBox( const pod::OBB& boxA, const pod::OBB& boxB, const pod::Vector3f* axesA, const pod::Vector3f* axesB, pod::Manifold& manifold ) {
		const pod::Vector3f delta = boxB.center - boxA.center;
		auto overlapOn = [&]( const pod::Vector3f& axis ) -> float {
			return impl::projectExtents( boxA, axis, axesA ) + impl::projectExtents( boxB, axis, axesB ) - std::fabs( uf::vector::dot( delta, axis ) );
		};

		enum { FACE_A, FACE_B, EDGES } type = FACE_A;
		int index = 0, indexB = 0;
		float best = FLT_MAX;
		pod::Vector3f bestAxis = axesA[0];

		for ( int i = 0; i < 3; ++i ) {
			float o = overlapOn( axesA[i] );
			if ( o < 0.0f ) return false;
			if ( o < best ) { best = o; type = FACE_A; index = i; bestAxis = axesA[i]; }
		}
		for ( int i = 0; i < 3; ++i ) {
			float o = overlapOn( axesB[i] );
			if ( o < 0.0f ) return false;
			if ( o < best - 1.0e-4f ) { best = o; type = FACE_B; index = i; bestAxis = axesB[i]; }
		}
		// an edge pair has to be clearly the way out to be taken over a face (they tie for boxes that are almost aligned, and then a face is the better manifold)
		const float bestFace = best;
		for ( int i = 0; i < 3; ++i ) for ( int j = 0; j < 3; ++j ) {
			auto axis = uf::vector::cross( axesA[i], axesB[j] );
			float length2 = uf::vector::magnitude( axis );
			if ( length2 < 1.0e-6f ) continue; // parallel edges
			axis = axis / std::sqrt( length2 );
			float o = overlapOn( axis );
			if ( o < 0.0f ) return false;
			if ( o < bestFace * 0.95f - 0.005f && o < best ) { best = o; type = EDGES; index = i; indexB = j; bestAxis = axis; }
		}

		// from A to B
		const pod::Vector3f n = uf::vector::dot( bestAxis, delta ) < 0.0f ? -bestAxis : bestAxis;

		if ( type == EDGES ) {
			pod::Vector3f pA = boxA.center, pB = boxB.center;
			for ( int k = 0; k < 3; ++k ) {
				if ( k != index ) pA += axesA[k] * ( extentOf( boxA, k ) * ( uf::vector::dot( axesA[k], n ) > 0.0f ? 1.0f : -1.0f ) );
				if ( k != indexB ) pB += axesB[k] * ( extentOf( boxB, k ) * ( uf::vector::dot( axesB[k], n ) > 0.0f ? -1.0f : 1.0f ) );
			}
			const auto& dA = axesA[index];
			const auto& dB = axesB[indexB];
			auto r = pA - pB;
			float b = uf::vector::dot( dA, dB ), c = uf::vector::dot( dA, r ), f = uf::vector::dot( dB, r );
			float denominator = 1.0f - b * b;
			float sA = denominator > 1.0e-6f ? ( b * f - c ) / denominator : 0.0f;
			float sB = denominator > 1.0e-6f ? ( f - b * c ) / denominator : f;
			manifold.points.emplace_back( pod::Contact{ ( ( pA + dA * sA ) + ( pB + dB * sB ) ) * 0.5f, n, best } );
			return true;
		}

		const bool refIsA = type == FACE_A;
		const pod::OBB& ref = refIsA ? boxA : boxB;
		const pod::OBB& inc = refIsA ? boxB : boxA;
		const pod::Vector3f* refAxes = refIsA ? axesA : axesB;
		const pod::Vector3f* incAxes = refIsA ? axesB : axesA;
		const pod::Vector3f refNormal = refIsA ? n : -n; // out of the reference box, towards the other

		// the face of the other box that is most against it
		int incIndex = 0;
		float mostAligned = 0.0f;
		for ( int k = 0; k < 3; ++k ) {
			float d = std::fabs( uf::vector::dot( incAxes[k], refNormal ) );
			if ( d > mostAligned ) { mostAligned = d; incIndex = k; }
		}
		const pod::Vector3f incNormal = uf::vector::dot( incAxes[incIndex], refNormal ) > 0.0f ? -incAxes[incIndex] : incAxes[incIndex];
		const pod::Vector3f incCenter = inc.center + incNormal * extentOf( inc, incIndex );
		const int u = ( incIndex + 1 ) % 3, v = ( incIndex + 2 ) % 3;
		pod::Vector3f bufferA[16], bufferB[16];
		bufferA[0] = incCenter + incAxes[u] * extentOf( inc, u ) + incAxes[v] * extentOf( inc, v );
		bufferA[1] = incCenter - incAxes[u] * extentOf( inc, u ) + incAxes[v] * extentOf( inc, v );
		bufferA[2] = incCenter - incAxes[u] * extentOf( inc, u ) - incAxes[v] * extentOf( inc, v );
		bufferA[3] = incCenter + incAxes[u] * extentOf( inc, u ) - incAxes[v] * extentOf( inc, v );
		int count = 4;

		// clipped to the sides of the reference face
		const int s1 = ( index + 1 ) % 3, s2 = ( index + 2 ) % 3;
		count = clipToPlane( bufferA, count, refAxes[s1], extentOf( ref, s1 ) + uf::vector::dot( refAxes[s1], ref.center ), bufferB );
		if ( count > 0 ) count = clipToPlane( bufferB, count, -refAxes[s1], extentOf( ref, s1 ) - uf::vector::dot( refAxes[s1], ref.center ), bufferA );
		if ( count > 0 ) count = clipToPlane( bufferA, count, refAxes[s2], extentOf( ref, s2 ) + uf::vector::dot( refAxes[s2], ref.center ), bufferB );
		if ( count > 0 ) count = clipToPlane( bufferB, count, -refAxes[s2], extentOf( ref, s2 ) - uf::vector::dot( refAxes[s2], ref.center ), bufferA );

		// whatever is behind the reference face is in contact with it
		const float refOffset = uf::vector::dot( refNormal, ref.center ) + extentOf( ref, index );
		for ( int i = 0; i < count; ++i ) {
			float depth = refOffset - uf::vector::dot( refNormal, bufferA[i] );
			if ( depth < -1.0e-4f ) continue;
			depth = std::max( depth, 0.0f );
			manifold.points.emplace_back( pod::Contact{ bufferA[i] + refNormal * ( depth * 0.5f ), n, depth } );
		}
		if ( manifold.points.empty() ) { // (only for a sliver of an overlap)
			manifold.points.emplace_back( pod::Contact{ boxA.center + n * impl::projectExtents( boxA, n, axesA ), n, best } );
		}
		return true;
	}
}

bool impl::obbObb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, OBB );

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto boxA = a.collider.obb;
	auto boxB = b.collider.obb;

	boxA.center = impl::apply( tA, boxA.center );
	boxB.center = impl::apply( tB, boxB.center );

	pod::Vector3f axesA[3];
	pod::Vector3f axesB[3];
	impl::boxAxes( axesA, tA );
	impl::boxAxes( axesB, tB );

	return impl::boxBox( boxA, boxB, axesA, axesB, manifold );
}


bool impl::obbAabb( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, AABB );

	auto tA = impl::getTransform( a );
	auto tB = impl::getTransform( b );

	auto boxA = a.collider.obb;
	auto boxB = impl::aabbToObb( b.bounds );
	boxA.center = impl::apply( tA, boxA.center );

	pod::Vector3f axesA[3];
	pod::Vector3f axesB[3];
	impl::boxAxes( axesA, tA );
	impl::boxAxes( axesB );

	return impl::boxBox( boxA, boxB, axesA, axesB, manifold );
}

bool impl::obbSphere( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, SPHERE );

	auto tA = impl::getTransform( a );
	auto box = a.collider.obb; // (its center stays in the body's local space here: the sphere is brought into that space, not the other way around)

	auto sphereCenter = impl::getPosition( b );
	float radius = b.collider.sphere.radius;

	// this used to subtract the *world* center of the box from a *local* point, which is only the same thing for a box at the world origin: anywhere else a sphere that was
	// inside or touching the box was reported as a miss (or with the wrong depth)
	auto localP = impl::applyInverse( tA, sphereCenter ) - box.center;
	auto closestLocal = uf::vector::clamp( localP, -box.extent, box.extent );

	auto deltaLocal = localP - closestLocal;
	float distSq = uf::vector::dot( deltaLocal, deltaLocal );

	if ( distSq > radius * radius ) return false;

	auto closestWorld = impl::apply( tA, closestLocal + box.center );
	float dist = std::sqrt( distSq );

	pod::Vector3f normal;
	float penetration;

	if ( dist < EPS ) {
		float minDist = FLT_MAX;
		int axis = 0;
		float sign = 1.0f;

		FOR_EACH(3, {
			float distToMax = box.extent[i] - localP[i];
			float distToMin = localP[i] - (-box.extent[i]);
			if (distToMax < minDist) { minDist = distToMax; axis = i; sign = 1.0f; }
			if (distToMin < minDist) { minDist = distToMin; axis = i; sign = -1.0f; }
		});

		pod::Vector3f localNormal = {0,0,0};
		localNormal[axis] = sign;
		normal = uf::quaternion::rotate( tA.orientation, localNormal );
		penetration = radius + minDist;
	} else {
		normal = uf::quaternion::rotate( tA.orientation, deltaLocal / dist );
		penetration = radius - dist;
	}

	manifold.points.emplace_back( pod::Contact{ closestWorld, normal, penetration } );
	return true;
}
bool impl::obbPlane( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, PLANE );

	auto tA = impl::getTransform( a );
	auto box = a.collider.obb;
	box.center = impl::apply( tA, box.center );

	pod::Vector3f axesA[3];
	impl::boxAxes( axesA, tA );

	pod::Vector3f normal = b.collider.plane.normal;
	float offset = b.collider.plane.offset;

	// every corner behind the plane is a contact (a box lying flat is four of them, which is what resting takes: the deepest corner alone used to be the whole manifold, and a box
	// on one point tips over onto it and rocks), from the box (A) into the plane (B): the plane's normal points the other way
	for ( int sx = -1; sx <= 1; sx += 2 ) for ( int sy = -1; sy <= 1; sy += 2 ) for ( int sz = -1; sz <= 1; sz += 2 ) {
		auto corner = box.center + axesA[0] * ( box.extent.x * sx ) + axesA[1] * ( box.extent.y * sy ) + axesA[2] * ( box.extent.z * sz );
		float d = uf::vector::dot( normal, corner ) - offset;
		if ( d > 0.0f ) continue;
		manifold.points.emplace_back( pod::Contact{ corner - normal * ( d * 0.5f ), -normal, -d } );
	}
	return !manifold.points.empty();

}
bool impl::obbCapsule( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, CAPSULE );

	auto tA = impl::getTransform( a );
	auto box = a.collider.obb;
	box.center = impl::apply( tA, box.center );

	pod::Vector3f axesA[3];
	impl::boxAxes( axesA, tA );

	auto [p1, p2] = impl::getCapsuleSegment( b );

	pod::Vector3f cB = (p1 + p2) * 0.5f;

	pod::Vector3f segmentHalf = (p2 - p1) * 0.5f;
	float halfHeight = uf::vector::norm(segmentHalf);

	pod::Vector3f capAxis = (halfHeight > EPS2) ? (segmentHalf / halfHeight) : pod::Vector3f{0, 1, 0};

	float radius = b.collider.capsule.radius;

	float minOverlap = FLT_MAX;
	pod::Vector3f bestAxis;

	auto testAxis = [&](const pod::Vector3f& axis) -> bool {
		float mag2 = uf::vector::magnitude(axis);
		if ( mag2 < EPS2 ) return true;
		pod::Vector3f n = axis / std::sqrt( mag2 );

		float pA = uf::vector::dot(box.center, n);
		float rA = impl::projectExtents( box, n, axesA );
		float pB = uf::vector::dot(cB, n);

		float rB = std::fabs(uf::vector::dot(segmentHalf, n)) + radius;

		float dist = std::fabs(pB - pA);
		float overlap = (rA + rB) - dist;

		if ( overlap < 0 ) return false;

		if ( overlap < minOverlap ) {
			minOverlap = overlap;
			bestAxis = n;
		}
		return true;
	};

	if ( !testAxis(capAxis) ) return false;
	for ( auto i = 0; i < 3; ++i ) if ( !testAxis(axesA[i]) ) return false;
	for ( auto i = 0; i < 3; ++i ) if ( !testAxis(uf::vector::cross(axesA[i], capAxis)) ) return false;

	if ( uf::vector::dot(bestAxis, cB - box.center) < 0.0f ) bestAxis = -bestAxis;

	pod::Vector3f contactPoint = cB - bestAxis * radius;

	manifold.points.emplace_back( pod::Contact{ contactPoint, bestAxis, minOverlap } );
	return true;
}
bool impl::obbMesh( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, MESH );
	REVERSE_COLLIDER( a, b, impl::meshObb );
}
bool impl::obbHull( const pod::PhysicsBody& a, const pod::PhysicsBody& b, pod::Manifold& manifold ) {
	ASSERT_COLLIDER_TYPES( OBB, CONVEX_HULL );
	REVERSE_COLLIDER( a, b, impl::hullObb );
}

void impl::drawObb( const pod::PhysicsBody& body ) {
	const auto& obb = body.collider.obb;
	auto transform = impl::getTransform(body);	
#if 1
	uf::debug::drawShape( obb, transform );
#else
	impl::getCorners( pod::aabbToObb( obb ), transform, corners );

	uf::debug::drawLine( corners[0], corners[1] ); uf::debug::drawLine( corners[1], corners[2] );
	uf::debug::drawLine( corners[2], corners[3] ); uf::debug::drawLine( corners[3], corners[0] );

	uf::debug::drawLine( corners[4], corners[5] ); uf::debug::drawLine( corners[5], corners[6] );
	uf::debug::drawLine( corners[6], corners[7] ); uf::debug::drawLine( corners[7], corners[4] );

	uf::debug::drawLine( corners[0], corners[4] ); uf::debug::drawLine( corners[1], corners[5] );
	uf::debug::drawLine( corners[2], corners[6] ); uf::debug::drawLine( corners[3], corners[7] );
#endif
}

pod::PhysicsBody& uf::physics::initialize( pod::PhysicsBody& body, const pod::OBB& obb ) {
	body.collider.type = pod::ShapeType::OBB;
	body.collider.obb = obb;
	uf::physics::update( body );
	return body;
}