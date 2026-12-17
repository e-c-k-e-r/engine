#include <uf/utils/math/physics/ik.h>
#include <algorithm>
#include <cmath>

namespace {
	using Vec = pod::Vector3f;
	using Quat = pod::Quaternion<>;
	const float epsilon = 1.0e-6f;


	// joint positions and turns in the chain's space, kept as the solvers change one at a time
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
				pose.position[i] = pose.position[i - 1] + uf::quaternion::rotate( pose.rotation[i - 1], joint.position );
				pose.rotation[i] = uf::quaternion::normalize( uf::quaternion::multiply( pose.rotation[i - 1], joint.rotation ) );
			}
		}
	}
	void place( pod::IKChain& chain, Pose& pose, size_t i, const Quat& world ) {
		const Quat parent = i > 0 ? pose.rotation[i - 1] : Quat{ 0, 0, 0, 1 };
		chain.joints[i].rotation = uf::physics::ik::limit( chain.joints[i], uf::quaternion::normalize( uf::quaternion::multiply( uf::quaternion::conjugate( parent ), world ) ) );
		refresh( chain, pose, i );
	}

	// the weight and the rotation of the end: what the solvers do once the end is where it goes
	void finish( pod::IKChain& chain, Pose& pose, const uf::stl::vector<Quat>& original, const uf::physics::ik::Options& options ) {
		const size_t count = chain.joints.size();
		if ( options.tipRotation && count > 0 ) {
			const Quat parent = count > 1 ? pose.rotation[count - 2] : Quat{ 0, 0, 0, 1 };
			const Quat wanted = uf::quaternion::normalize( uf::quaternion::multiply( uf::quaternion::conjugate( parent ), *options.tipRotation ) );
			chain.joints[count - 1].rotation = uf::physics::ik::limit( chain.joints[count - 1], uf::quaternion::nlerp( chain.joints[count - 1].rotation, wanted, std::clamp( options.tipWeight, 0.0f, 1.0f ) ) );
		}
		if ( options.weight < 1.0f ) {
			const float weight = std::clamp( options.weight, 0.0f, 1.0f );
			for ( size_t i = 0; i + 1 < count; ++i ) chain.joints[i].rotation = uf::quaternion::nlerp( original[i], chain.joints[i].rotation, weight );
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
	Quat q = uf::quaternion::normalize( rotation );
	if ( q.w < 0.0f ) q = { -q.x, -q.y, -q.z, -q.w }; // the turn that is less than half of one
	const float s = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z );
	if ( s < 1.0e-8f ) return { q.x * 2.0f, q.y * 2.0f, q.z * 2.0f };
	const float angle = 2.0f * std::atan2( s, q.w );
	return { q.x * angle / s, q.y * angle / s, q.z * angle / s };
}

pod::Quaternion<> uf::physics::ik::fromRotationVector( const pod::Vector3f& vector ) {
	const float angle = uf::vector::norm( vector );
	if ( angle < 1.0e-8f ) return uf::quaternion::normalize( Quat{ vector.x * 0.5f, vector.y * 0.5f, vector.z * 0.5f, 1.0f } );
	const float half = angle * 0.5f, s = std::sin( half ) / angle;
	return { vector.x * s, vector.y * s, vector.z * s, std::cos( half ) };
}

pod::Quaternion<> uf::physics::ik::limit( const pod::IKJoint& joint, const pod::Quaternion<>& rotation ) {
	if ( !joint.limited ) return rotation;
	Vec rv = uf::physics::ik::rotationVector( uf::quaternion::multiply( uf::quaternion::conjugate( joint.rest ), rotation ) );
	rv.x = std::clamp( rv.x, joint.minimum.x, joint.maximum.x );
	rv.y = std::clamp( rv.y, joint.minimum.y, joint.maximum.y );
	rv.z = std::clamp( rv.z, joint.minimum.z, joint.maximum.z );
	return uf::quaternion::normalize( uf::quaternion::multiply( joint.rest, uf::physics::ik::fromRotationVector( rv ) ) );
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

	const float l1 = uf::vector::norm( chain.joints[1].position ), l2 = uf::vector::norm( chain.joints[2].position );
	const Vec root = pose.position[0];
	const Vec toTarget = target - root;
	const float distance = uf::vector::norm( toTarget );
	if ( l1 > epsilon && l2 > epsilon && distance > epsilon ) {
		const Vec direction = toTarget * ( 1.0f / distance );
		const float low = std::fabs( l1 - l2 ), high = l1 + l2;
		const float reach = std::max( std::clamp( distance, low, high ), 1.0e-5f );
		const float along = ( l1 * l1 - l2 * l2 + reach * reach ) / ( 2.0f * reach );
		const float height = std::sqrt( std::max( 0.0f, l1 * l1 - along * along ) );

		// the side the middle goes to: the pole's part not along the way to the target, else the side it's on, else any
		Vec bend = uf::vector::norm( pole ) > epsilon ? pole : pose.position[1] - root;
		bend = bend - direction * uf::vector::dot( bend, direction );
		if ( uf::vector::norm( bend ) < 1.0e-5f ) {
			const Vec axis = std::fabs( direction.y ) < 0.9f ? Vec{ 0, 1, 0 } : Vec{ 1, 0, 0 };
			bend = axis - direction * uf::vector::dot( axis, direction );
		}
		bend = bend * ( 1.0f / uf::vector::norm( bend ) );

		const Vec middle = root + direction * along + bend * height;
		const Vec goal = root + direction * reach;

		place( chain, pose, 0, uf::quaternion::multiply( uf::quaternion::unitVectors( pose.position[1] - root, middle - root ), pose.rotation[0] ) );

		// a hinge (knee, elbow) bends about one axis, at right angles to the plane of the joints
		const auto& hinge = chain.joints[1];
		int free = -1, locked = 0;
		if ( hinge.limited ) for ( int axis = 0; axis < 3; ++axis ) {
			const float range = ( axis == 0 ? hinge.maximum.x - hinge.minimum.x : axis == 1 ? hinge.maximum.y - hinge.minimum.y : hinge.maximum.z - hinge.minimum.z );
			if ( range < 1.0e-3f ) ++locked; else free = axis;
		}
		if ( locked == 2 && free >= 0 ) {
			const Vec bone = pose.position[1] - root, next = goal - pose.position[1];
			const Vec normal = { bone.y * next.z - bone.z * next.y, bone.z * next.x - bone.x * next.z, bone.x * next.y - bone.y * next.x };
			if ( uf::vector::norm( bone ) > epsilon && uf::vector::norm( normal ) > 1.0e-5f * uf::vector::norm( bone ) * uf::vector::norm( next ) ) {
				const Vec k = bone * ( 1.0f / uf::vector::norm( bone ) );
				const float low = free == 0 ? hinge.minimum.x : free == 1 ? hinge.minimum.y : hinge.minimum.z, high = free == 0 ? hinge.maximum.x : free == 1 ? hinge.maximum.y : hinge.maximum.z;
				// hinge axis in the first joint's frame now and wanted: the plane normal and the side the hinge bends toward
				const Vec axisLocal = free == 0 ? Vec{ 1, 0, 0 } : free == 1 ? Vec{ 0, 1, 0 } : Vec{ 0, 0, 1 };
				const Vec now = uf::quaternion::rotate( pose.rotation[0], uf::quaternion::rotate( hinge.rest, axisLocal ) );
				const Vec wanted = normal * ( ( low + high > 0.0f ? 1.0f : -1.0f ) / uf::vector::norm( normal ) );
				const Vec a = now - k * uf::vector::dot( now, k ), b = wanted - k * uf::vector::dot( wanted, k );
				if ( uf::vector::norm( a ) > epsilon && uf::vector::norm( b ) > epsilon ) {
					const Vec c = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
					const float roll = std::atan2( uf::vector::dot( c, k ), uf::vector::dot( a, b ) );
					place( chain, pose, 0, uf::quaternion::multiply( uf::quaternion::axisAngle( k, roll ), pose.rotation[0] ) );
				}
			}
		}
		place( chain, pose, 1, uf::quaternion::multiply( uf::quaternion::unitVectors( pose.position[2] - pose.position[1], goal - pose.position[1] ), pose.rotation[1] ) );
	}
	finish( chain, pose, original, options );
	result.error = uf::vector::norm( target - pose.position[2] );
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
			if ( uf::vector::norm( target - pose.position[count - 1] ) <= options.tolerance ) break;
			for ( size_t i = count - 1; i-- > 0; ) {
				const Vec toEnd = pose.position[count - 1] - pose.position[i], toTarget = target - pose.position[i];
				if ( uf::vector::norm( toEnd ) < epsilon || uf::vector::norm( toTarget ) < epsilon ) continue;
				place( chain, pose, i, uf::quaternion::multiply( uf::quaternion::unitVectors( toEnd, toTarget ), pose.rotation[i] ) );
			}
		}
		result.iterations = iteration;
	}
	finish( chain, pose, original, options );
	result.error = count > 0 ? uf::vector::norm( target - pose.position[count - 1] ) : 0.0f;
	result.reached = result.error <= options.tolerance;
	return result;
}

uf::physics::ik::Result uf::physics::ik::solve( pod::IKChain& chain, const pod::Vector3f& target, const pod::Vector3f& pole, const uf::physics::ik::Options& options ) {
	return chain.joints.size() == 3 ? uf::physics::ik::solveTwoBone( chain, target, pole, options ) : uf::physics::ik::solveCCD( chain, target, options );
}
