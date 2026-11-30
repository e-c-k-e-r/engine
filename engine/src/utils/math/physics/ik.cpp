#include <uf/utils/math/physics/ik.h>
#include <algorithm>
#include <cmath>

namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;
	const float epsilon = 1.0e-6f;

	inline Quat mul( const Quat& a, const Quat& b ) { return uf::quaternion::multiply( a, b ); }
	inline Quat conj( const Quat& q ) { return { -q.x, -q.y, -q.z, q.w }; }
	inline float dot( const Vec& a, const Vec& b ) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline float length( const Vec& v ) { return std::sqrt( dot( v, v ) ); }
	inline Vec scaled( const Vec& v, float s ) { return { v.x * s, v.y * s, v.z * s }; }
	inline Vec sum( const Vec& a, const Vec& b ) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline Vec difference( const Vec& a, const Vec& b ) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline Vec rotated( const Quat& q, const Vec& v ) { return uf::quaternion::rotate( q, v ); }
	Quat normalized( const Quat& q ) {
		const float n = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w );
		if ( n < 1.0e-12f ) return { 0, 0, 0, 1 };
		return { q.x / n, q.y / n, q.z / n, q.w / n };
	}
	// the turn that takes one direction to another by the shortest way
	Quat turn( const Vec& from, const Vec& to ) { return uf::quaternion::unitVectors( from, to ); }
	// (the shortest way: of q and -q, the one that is nearer)
	Quat nlerp( const Quat& a, const Quat& b, float t ) {
		const float sign = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -1.0f : 1.0f;
		return normalized( Quat{ a.x + ( b.x * sign - a.x ) * t, a.y + ( b.y * sign - a.y ) * t, a.z + ( b.z * sign - a.z ) * t, a.w + ( b.w * sign - a.w ) * t } );
	}

	// where the joints are and how they are turned, in the space the chain is in, kept as the solvers change one joint after another
	struct Pose {
		uf::stl::vector<Vec> position;
		uf::stl::vector<Quat> rotation;
	};
	void refresh( const pod::IKChain& chain, Pose& pose, size_t from ) {
		const size_t count = chain.joints.size();
		pose.position.resize( count );
		pose.rotation.resize( count );
		for ( size_t i = from; i < count; ++i ) {
			auto& joint = chain.joints[i];
			if ( i == 0 ) {
				pose.position[0] = joint.position;
				pose.rotation[0] = joint.rotation;
			} else {
				pose.position[i] = sum( pose.position[i - 1], rotated( pose.rotation[i - 1], joint.position ) );
				pose.rotation[i] = normalized( mul( pose.rotation[i - 1], joint.rotation ) );
			}
		}
	}
	// turns joint `i` to be at this rotation in the space of the chain (as far as its limits let it), and the joints after it with it
	void place( pod::IKChain& chain, Pose& pose, size_t i, const Quat& world ) {
		const Quat parent = i > 0 ? pose.rotation[i - 1] : Quat{ 0, 0, 0, 1 };
		chain.joints[i].rotation = uf::physics::ik::limit( chain.joints[i], normalized( mul( conj( parent ), world ) ) );
		refresh( chain, pose, i );
	}

	// the weight and the rotation of the end: what the solvers do once the end is where it goes
	void finish( pod::IKChain& chain, Pose& pose, const uf::stl::vector<Quat>& original, const uf::physics::ik::Options& options ) {
		const size_t count = chain.joints.size();
		if ( options.tipRotation && count > 0 ) {
			const Quat parent = count > 1 ? pose.rotation[count - 2] : Quat{ 0, 0, 0, 1 };
			const Quat wanted = normalized( mul( conj( parent ), *options.tipRotation ) );
			chain.joints[count - 1].rotation = uf::physics::ik::limit( chain.joints[count - 1], nlerp( chain.joints[count - 1].rotation, wanted, std::clamp( options.tipWeight, 0.0f, 1.0f ) ) );
		}
		if ( options.weight < 1.0f ) {
			const float weight = std::clamp( options.weight, 0.0f, 1.0f );
			for ( size_t i = 0; i + 1 < count; ++i ) chain.joints[i].rotation = nlerp( original[i], chain.joints[i].rotation, weight );
		}
		refresh( chain, pose, 0 );
	}
	uf::stl::vector<Quat> rotationsOf( const pod::IKChain& chain ) {
		uf::stl::vector<Quat> rotations( chain.joints.size() );
		for ( size_t i = 0; i < rotations.size(); ++i ) rotations[i] = chain.joints[i].rotation;
		return rotations;
	}
}

pod::Vector3f uf::physics::ik::rotationVector( const pod::Quaternion<>& rotation ) {
	Quat q = normalized( rotation );
	if ( q.w < 0.0f ) q = { -q.x, -q.y, -q.z, -q.w }; // (the turn that is less than half of one)
	const float s = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z );
	if ( s < 1.0e-8f ) return { q.x * 2.0f, q.y * 2.0f, q.z * 2.0f };
	const float angle = 2.0f * std::atan2( s, q.w );
	return { q.x * angle / s, q.y * angle / s, q.z * angle / s };
}

pod::Quaternion<> uf::physics::ik::fromRotationVector( const pod::Vector3f& vector ) {
	const float angle = length( vector );
	if ( angle < 1.0e-8f ) return normalized( Quat{ vector.x * 0.5f, vector.y * 0.5f, vector.z * 0.5f, 1.0f } );
	const float half = angle * 0.5f, s = std::sin( half ) / angle;
	return { vector.x * s, vector.y * s, vector.z * s, std::cos( half ) };
}

pod::Quaternion<> uf::physics::ik::limit( const pod::IKJoint& joint, const pod::Quaternion<>& rotation ) {
	if ( !joint.limited ) return rotation;
	Vec rv = uf::physics::ik::rotationVector( mul( conj( joint.rest ), rotation ) );
	rv.x = std::clamp( rv.x, joint.minimum.x, joint.maximum.x );
	rv.y = std::clamp( rv.y, joint.minimum.y, joint.maximum.y );
	rv.z = std::clamp( rv.z, joint.minimum.z, joint.maximum.z );
	return normalized( mul( joint.rest, uf::physics::ik::fromRotationVector( rv ) ) );
}

void uf::physics::ik::forward( const pod::IKChain& chain, uf::stl::vector<pod::Vector3f>& positions, uf::stl::vector<pod::Quaternion<>>& rotations ) {
	Pose pose;
	refresh( chain, pose, 0 );
	positions = std::move( pose.position );
	rotations = std::move( pose.rotation );
}

uf::physics::ik::Result uf::physics::ik::solveTwoBone( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const uf::physics::ik::Options& options ) {
	if ( chain.joints.size() != 3 ) return uf::physics::ik::solveCCD( chain, target, options );

	Result result;
	const auto original = rotationsOf( chain );
	Pose pose;
	refresh( chain, pose, 0 );

	const float l1 = length( chain.joints[1].position ), l2 = length( chain.joints[2].position );
	const Vec root = pose.position[0];
	const Vec toTarget = difference( target, root );
	const float distance = length( toTarget );
	if ( l1 > epsilon && l2 > epsilon && distance > epsilon ) {
		const Vec direction = scaled( toTarget, 1.0f / distance );
		// (a target nearer than the difference of the two bones, or further than their sum, cannot be had: it is the nearest one that can)
		const float low = std::fabs( l1 - l2 ), high = l1 + l2;
		const float reach = std::max( std::clamp( distance, low, high ), 1.0e-5f );
		const float along = ( l1 * l1 - l2 * l2 + reach * reach ) / ( 2.0f * reach );
		const float height = std::sqrt( std::max( 0.0f, l1 * l1 - along * along ) );

		// the side the middle goes to: the pole's part that is not along the way to the target; failing that the side it is on now, and failing that, any
		Vec bend = length( pole ) > epsilon ? pole : difference( pose.position[1], root );
		bend = difference( bend, scaled( direction, dot( bend, direction ) ) );
		if ( length( bend ) < 1.0e-5f ) {
			const Vec axis = std::fabs( direction.y ) < 0.9f ? Vec{ 0, 1, 0 } : Vec{ 1, 0, 0 };
			bend = difference( axis, scaled( direction, dot( axis, direction ) ) );
		}
		bend = scaled( bend, 1.0f / length( bend ) );

		const Vec middle = sum( sum( root, scaled( direction, along ) ), scaled( bend, height ) );
		const Vec goal = sum( root, scaled( direction, reach ) );

		// (each joint is turned to aim its bone where the next is to be: from where the first ended up, since a limit can keep it from where it was asked to)
		place( chain, pose, 0, mul( turn( difference( pose.position[1], root ), difference( middle, root ) ), pose.rotation[0] ) );

		// A middle joint that is a hinge (a knee, an elbow: limited, with two of its axes locked) can only bend about the one axis, which has to be at right angles to the plane the three joints are in. The first
		// joint is turned about its own bone, the way a hip rolls, until it is: the twist it had was the animation's, which a pole that is not the hinge's own does not know of
		const auto& hinge = chain.joints[1];
		int free = -1, locked = 0;
		if ( hinge.limited ) for ( int axis = 0; axis < 3; ++axis ) {
			const float range = ( axis == 0 ? hinge.maximum.x - hinge.minimum.x : axis == 1 ? hinge.maximum.y - hinge.minimum.y : hinge.maximum.z - hinge.minimum.z );
			if ( range < 1.0e-3f ) ++locked; else free = axis;
		}
		if ( locked == 2 && free >= 0 ) {
			const Vec bone = difference( pose.position[1], root ), next = difference( goal, pose.position[1] );
			const Vec normal = { bone.y * next.z - bone.z * next.y, bone.z * next.x - bone.x * next.z, bone.x * next.y - bone.y * next.x };
			if ( length( bone ) > epsilon && length( normal ) > 1.0e-5f * length( bone ) * length( next ) ) {
				const Vec k = scaled( bone, 1.0f / length( bone ) );
				const float low = free == 0 ? hinge.minimum.x : free == 1 ? hinge.minimum.y : hinge.minimum.z, high = free == 0 ? hinge.maximum.x : free == 1 ? hinge.maximum.y : hinge.maximum.z;
				// the hinge's axis in the first joint's frame, where it is now, and where it has to be: the plane's normal, the side of it that the hinge bends towards
				const Vec axisLocal = free == 0 ? Vec{ 1, 0, 0 } : free == 1 ? Vec{ 0, 1, 0 } : Vec{ 0, 0, 1 };
				const Vec now = rotated( pose.rotation[0], rotated( hinge.rest, axisLocal ) );
				const Vec wanted = scaled( normal, ( low + high > 0.0f ? 1.0f : -1.0f ) / length( normal ) );
				const Vec a = difference( now, scaled( k, dot( now, k ) ) ), b = difference( wanted, scaled( k, dot( wanted, k ) ) );
				if ( length( a ) > epsilon && length( b ) > epsilon ) {
					const Vec c = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
					const float roll = std::atan2( dot( c, k ), dot( a, b ) );
					place( chain, pose, 0, mul( uf::quaternion::axisAngle( k, roll ), pose.rotation[0] ) );
				}
			}
		}
		place( chain, pose, 1, mul( turn( difference( pose.position[2], pose.position[1] ), difference( goal, pose.position[1] ) ), pose.rotation[1] ) );
	}
	finish( chain, pose, original, options );
	result.error = length( difference( target, pose.position[2] ) );
	result.iterations = 1;
	result.reached = result.error <= options.tolerance;
	return result;
}

uf::physics::ik::Result uf::physics::ik::solveCCD( pod::IKChain& chain, const pod::Vector3f& target, const uf::physics::ik::Options& options ) {
	Result result;
	const size_t count = chain.joints.size();
	const auto original = rotationsOf( chain );
	Pose pose;
	refresh( chain, pose, 0 );
	if ( count >= 2 ) {
		int iteration = 0;
		for ( ; iteration < options.iterations; ++iteration ) {
			if ( length( difference( target, pose.position[count - 1] ) ) <= options.tolerance ) break;
			for ( size_t i = count - 1; i-- > 0; ) {
				const Vec toEnd = difference( pose.position[count - 1], pose.position[i] ), toTarget = difference( target, pose.position[i] );
				if ( length( toEnd ) < epsilon || length( toTarget ) < epsilon ) continue;
				place( chain, pose, i, mul( turn( toEnd, toTarget ), pose.rotation[i] ) );
			}
		}
		result.iterations = iteration;
	}
	finish( chain, pose, original, options );
	result.error = count > 0 ? length( difference( target, pose.position[count - 1] ) ) : 0.0f;
	result.reached = result.error <= options.tolerance;
	return result;
}

uf::physics::ik::Result uf::physics::ik::solve( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const uf::physics::ik::Options& options ) {
	return chain.joints.size() == 3 ? uf::physics::ik::solveTwoBone( chain, target, pole, options ) : uf::physics::ik::solveCCD( chain, target, options );
}
