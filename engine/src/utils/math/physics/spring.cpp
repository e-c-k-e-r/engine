#include <uf/utils/math/physics/spring.h>
#include <algorithm>
#include <cmath>

namespace {
	using Vec = pod::Vector3f;
	inline float dot( const Vec& a, const Vec& b ) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	inline float length( const Vec& v ) { return std::sqrt( dot( v, v ) ); }
	inline Vec scaled( const Vec& v, float s ) { return { v.x * s, v.y * s, v.z * s }; }
	inline Vec sum( const Vec& a, const Vec& b ) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline Vec difference( const Vec& a, const Vec& b ) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline Vec cross( const Vec& a, const Vec& b ) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	inline Vec normalized( const Vec& v, const Vec& fallback ) { const float n = length( v ); return n > 1.0e-9f ? scaled( v, 1.0f / n ) : fallback; }
	// the vector in the goal's axes: sideways, up and along
	inline Vec local( const pod::SpringFrame& goal, const Vec& v ) { return { dot( goal.left, v ), dot( goal.up, v ), dot( goal.forward, v ) }; }
}

void uf::physics::spring::reset( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale ) {
	state = pod::SpringState{};
	state.initialized = true;
	state.tip = sum( goal.position, scaled( goal.forward, bone.length * scale ) );
	state.base = state.baseLast = goal.position;
}

bool uf::physics::spring::still( const pod::SpringState& state, float tolerance ) {
	return state.initialized && length( state.tipVelocity ) < tolerance && length( state.baseVelocity ) < tolerance;
}

pod::SpringFrame uf::physics::spring::step( const pod::SpringBone& bone, pod::SpringState& state, const pod::SpringFrame& goal, float scale, const pod::Vector3f& down, float dt, const pod::SpringCollider* colliders, size_t count ) {
	const Vec goalBase = goal.position;
	const float boneLength = bone.length * scale;
	const Vec goalTip = sum( goalBase, scaled( goal.forward, boneLength ) );
	if ( !state.initialized ) uf::physics::spring::reset( bone, state, goal, scale );

	pod::SpringFrame out = goal;
	if ( dt <= 0.0f ) return out;

	if ( bone.flags & ( pod::SpringBone::FLEXIBLE | pod::SpringBone::RIGID ) ) {
		// gravity, and the springs of the flexible bone, which pull in the bone's own axes
		Vec acceleration = scaled( down, bone.gravity );
		if ( bone.flags & pod::SpringBone::FLEXIBLE ) {
			const Vec error = local( goal, difference( goalTip, state.tip ) );
			const Vec velocity = local( goal, state.tipVelocity );
			const float yaw = bone.yawStiffness * error.x - bone.yawDamping * velocity.x;
			const float pitch = bone.pitchStiffness * error.y - bone.pitchDamping * velocity.y;
			acceleration = sum( acceleration, sum( scaled( goal.left, yaw ), scaled( goal.up, pitch ) ) );
			if ( !( bone.flags & pod::SpringBone::LENGTH ) ) { // (a bone that keeps its length is not pulled along it)
				const float along = bone.alongStiffness * error.z - bone.alongDamping * velocity.z;
				acceleration = sum( acceleration, scaled( goal.forward, along ) );
			}
		}
		state.tipVelocity = sum( state.tipVelocity, scaled( acceleration, dt ) );
		state.tip = sum( state.tip, scaled( state.tipVelocity, dt ) );

		// the constraints: the tip is put back on the plane of the limit it is past, and does not move
		if ( bone.flags & ( pod::SpringBone::YAW | pod::SpringBone::PITCH ) ) {
			Vec along = difference( state.tip, goalBase );
			Vec localAlong = local( goal, along );
			if ( bone.flags & pod::SpringBone::YAW ) {
				const float error = std::atan2( localAlong.x, localAlong.z );
				float limit = 0.0f;
				bool atLimit = false;
				if ( error < bone.minYaw ) { atLimit = true; limit = bone.minYaw; }
				else if ( error > bone.maxYaw ) { atLimit = true; limit = bone.maxYaw; }
				if ( atLimit ) {
					const float s = std::sin( limit ), c = std::cos( limit );
					const Vec limitForward = sum( scaled( goal.left, s ), scaled( goal.forward, c ) );
					// (the plane the limit makes with the bone's up)
					state.tip = sum( goalBase, sum( scaled( goal.up, dot( goal.up, along ) ), scaled( limitForward, dot( limitForward, along ) ) ) );
					state.tipVelocity = {};
					along = difference( state.tip, goalBase );
					localAlong = local( goal, along );
				}
			}
			if ( bone.flags & pod::SpringBone::PITCH ) {
				const float error = std::atan2( localAlong.y, localAlong.z );
				float limit = 0.0f;
				bool atLimit = false;
				if ( error < bone.minPitch ) { atLimit = true; limit = bone.minPitch; }
				else if ( error > bone.maxPitch ) { atLimit = true; limit = bone.maxPitch; }
				if ( atLimit ) {
					const float s = std::sin( limit ), c = std::cos( limit );
					const Vec limitForward = sum( scaled( goal.up, s ), scaled( goal.forward, c ) );
					state.tip = sum( goalBase, sum( scaled( goal.left, dot( goal.left, along ) ), scaled( limitForward, dot( limitForward, along ) ) ) );
					state.tipVelocity = {};
				}
			}
		}

		Vec forward = normalized( difference( state.tip, goalBase ), goal.forward );
		if ( bone.flags & pod::SpringBone::ANGLE ) { // no further from the goal than an angle
			const float cosine = std::clamp( dot( forward, goal.forward ), -1.0f, 1.0f );
			if ( std::acos( cosine ) > bone.angleLimit ) {
				const float farthest = boneLength * std::sin( bone.angleLimit );
				const Vec toGoal = normalized( difference( goalTip, state.tip ), goal.forward );
				state.tip = difference( goalTip, scaled( toGoal, farthest ) );
				forward = normalized( difference( state.tip, goalBase ), goal.forward );
			}
		}
		if ( bone.flags & pod::SpringBone::LENGTH ) { // the tip is where the bone ends, and does not move along it
			state.tip = sum( goalBase, scaled( forward, boneLength ) );
			state.tipVelocity = difference( state.tipVelocity, scaled( forward, dot( state.tipVelocity, forward ) ) );
		}

		if ( count > 0 ) { // out of what it can touch, and no longer moving into it
			Vec normal = {};
			if ( uf::physics::spring::collide( state.tip, 0.0f, colliders, count, &normal ) ) {
				state.tipVelocity = difference( state.tipVelocity, scaled( normal, std::min( 0.0f, dot( state.tipVelocity, normal ) ) ) );
				forward = normalized( difference( state.tip, goalBase ), goal.forward );
				if ( bone.flags & pod::SpringBone::LENGTH ) state.tip = sum( goalBase, scaled( forward, boneLength ) );
			}
		}

		// the bone, pointed at the tip. A frame that is a mirror image of the right handed one (the axes of a mirrored model's bones) is built the other way round
		const bool mirrored = dot( cross( bone.up, bone.forward ), bone.left ) < 0.0f;
		Vec left = mirrored ? cross( forward, goal.up ) : cross( goal.up, forward );
		left = normalized( left, goal.left );
		const Vec up = mirrored ? cross( left, forward ) : cross( forward, left );
		out.left = left; out.up = up; out.forward = forward;
	}

	// the base's spring pulls the bone's origin to where the animation has it, and it is kept inside what it may go to
	if ( bone.flags & pod::SpringBone::BASE ) {
		state.baseAcceleration = sum( state.baseAcceleration, scaled( down, bone.baseGravity ) );
		Vec error = difference( goalBase, state.base );
		state.baseAcceleration = sum( state.baseAcceleration, difference( scaled( error, bone.baseStiffness ), scaled( state.baseVelocity, bone.baseDamping ) ) );
		state.baseVelocity = sum( state.baseVelocity, scaled( state.baseAcceleration, dt ) );
		state.base = sum( state.base, scaled( state.baseVelocity, dt ) );
		state.baseAcceleration = {};

		Vec offset = local( goal, difference( state.base, goalBase ) );
		const Vec velocity = local( goal, state.baseVelocity );
		auto clampAxis = [&]( float& value, float low, float high, float friction, const Vec& a, float va, const Vec& b, float vb ) {
			if ( value < low || value > high ) {
				value = value < low ? low : high;
				state.baseAcceleration = difference( state.baseAcceleration, scaled( sum( scaled( a, va ), scaled( b, vb ) ), friction ) ); // (what it slides along the limit against)
			}
		};
		clampAxis( offset.x, bone.baseMinimum.x, bone.baseMaximum.x, bone.baseFriction.x, goal.up, velocity.y, goal.forward, velocity.z );
		clampAxis( offset.y, bone.baseMinimum.y, bone.baseMaximum.y, bone.baseFriction.y, goal.left, velocity.x, goal.forward, velocity.z );
		clampAxis( offset.z, bone.baseMinimum.z, bone.baseMaximum.z, bone.baseFriction.z, goal.left, velocity.x, goal.up, velocity.y );
		state.base = sum( goalBase, sum( scaled( goal.left, offset.x ), sum( scaled( goal.up, offset.y ), scaled( goal.forward, offset.z ) ) ) );

		state.baseVelocity = scaled( difference( state.base, state.baseLast ), 1.0f / dt );
		state.baseLast = state.base;
		out.position = state.base;
	}
	return out;
}

bool uf::physics::spring::collide( pod::Vector3f& point, float radius, const pod::SpringCollider* colliders, size_t count, pod::Vector3f* normal ) {
	bool moved = false;
	for ( size_t i = 0; i < count; ++i ) {
		const auto& c = colliders[i];
		// the nearest point of the collider's core: the sphere's centre, or the capsule's segment
		Vec core = c.head;
		if ( c.capsule ) {
			const Vec axis = difference( c.tail, c.head );
			const float lengthSquared = dot( axis, axis );
			const float t = lengthSquared > 1.0e-12f ? std::clamp( dot( difference( point, c.head ), axis ) / lengthSquared, 0.0f, 1.0f ) : 0.0f;
			core = sum( c.head, scaled( axis, t ) );
		}
		const Vec away = difference( point, core );
		const float distance = length( away );
		const float reach = c.radius + radius; // (the tail's own thickness counts against an outside collider, and for an inside one it is what is kept from its wall)
		if ( !c.inside ) {
			if ( distance >= reach ) continue;
			const Vec direction = distance > 1.0e-9f ? scaled( away, 1.0f / distance ) : Vec{ 0, 1, 0 };
			point = sum( core, scaled( direction, reach ) );
			if ( normal ) *normal = direction;
		} else {
			const float inner = std::max( 0.0f, c.radius - radius );
			if ( distance <= inner ) continue;
			const Vec direction = distance > 1.0e-9f ? scaled( away, 1.0f / distance ) : Vec{ 0, 1, 0 };
			point = sum( core, scaled( direction, inner ) );
			if ( normal ) *normal = scaled( direction, -1.0f );
		}
		moved = true;
	}
	return moved;
}

void uf::physics::spring::reset( pod::SpringTail& tail, const pod::Vector3f& at ) {
	tail.initialized = true;
	tail.current = tail.previous = at;
}

pod::Vector3f uf::physics::spring::step( const pod::SpringLink& link, pod::SpringTail& tail, const pod::Vector3f& origin, const pod::Vector3f& direction, float boneLength, const pod::SpringCollider* colliders, size_t count, float dt ) {
	if ( !tail.initialized ) uf::physics::spring::reset( tail, sum( origin, scaled( direction, boneLength ) ) );
	// (the tail keeps what speed it has, is pulled along the animation's direction, and falls)
	Vec next = sum( tail.current, scaled( difference( tail.current, tail.previous ), 1.0f - std::clamp( link.drag, 0.0f, 1.0f ) ) );
	next = sum( next, scaled( direction, link.stiffness * dt ) );
	next = sum( next, scaled( link.gravityDirection, link.gravity * dt ) );
	// the bone's length, the colliders, and the length again (a collider moved it)
	auto keepLength = [&]( Vec& point ) { point = sum( origin, scaled( normalized( difference( point, origin ), direction ), boneLength ) ); };
	keepLength( next );
	if ( count > 0 && uf::physics::spring::collide( next, link.radius, colliders, count ) ) keepLength( next );
	tail.previous = tail.current;
	tail.current = next;
	return next;
}
