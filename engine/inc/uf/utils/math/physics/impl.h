#pragma once

#include <uf/config.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/quant.h>

#include "structs.h"
#include "narrowphase.h"
#include "constraints.h"

namespace uf {
	namespace physics {
		void UF_API initialize();
		void UF_API initialize( uf::Object& );
		void UF_API initialize( pod::World& );
		
		// the engine's frame loop calls tick() at the start of the frame; with settings.async the steps run between dispatch() (after the scene tick) and join() (after the renderer tick) instead
		void UF_API tick();
		void UF_API tick( uf::Object& );
		void UF_API dispatch();
		void UF_API join();

		void UF_API tick( float );
		void UF_API tick( uf::Object&, float );
		void UF_API tick( pod::World&, float );

		void UF_API terminate();
		void UF_API terminate( uf::Object& );
		void UF_API terminate( pod::World& );

		void UF_API sync( pod::World& ); // adopts what the engine did to the bodies' transforms since the last present() (main thread, no step running)
		void UF_API present( pod::World& ); // writes the interpolated poses into the bodies' transforms and draws debug (main thread, no step running)
		void UF_API step( pod::World&, float dt );
		void UF_API substep( pod::World&, float dt, int substeps );

		void UF_API setMass( pod::PhysicsBody& body, float mass = 0.0f );
		void UF_API setColliderCategory( pod::PhysicsBody&, uint32_t category = pod::Collider::CATEGORY_ALL );
		void UF_API setColliderCategory( pod::PhysicsBody&, const uf::stl::string& );
		void UF_API setColliderMask( pod::PhysicsBody&, uint32_t mask = pod::Collider::MASK_ALL );
		void UF_API setColliderMask( pod::PhysicsBody&, const uf::stl::string& );
		// puts the body in a group, as its `index`th (0 to 63), that does not collide with those of the group whose bit is in `ignores` (see pod::Collider)
		void UF_API setColliderGroup( pod::PhysicsBody&, uint32_t group, uint32_t index, uint64_t ignores = 0 );
		void UF_API setGravity( pod::PhysicsBody&, const pod::Vector3f& = { NAN, NAN, NAN } );
		pod::Vector3f UF_API getGravity( pod::PhysicsBody& );

		void UF_API update( pod::PhysicsBody& body );
		void UF_API updateInertia( pod::PhysicsBody& body );

		void UF_API applyForce( pod::PhysicsBody& body, const pod::Vector3f& force );
		void UF_API applyForceAtPoint( pod::PhysicsBody& body, const pod::Vector3f& force, const pod::Vector3f& point );
		void UF_API applyImpulse( pod::PhysicsBody& body, const pod::Vector3f& impulse );
		void UF_API applyTorque( pod::PhysicsBody& body, const pod::Vector3f& torque );

		void UF_API setVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void UF_API applyVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		
		void UF_API setAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void UF_API setAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt = 0 );
		void UF_API applyAngularVelocity( pod::PhysicsBody& body, const pod::Vector3f& velocity );
		void UF_API applyAngularVelocity( pod::PhysicsBody& body, const pod::Quaternion<>& q, float dt = 0 );

		void UF_API applyRotation( pod::PhysicsBody& body, const pod::Quaternion<>& q );
		void UF_API applyRotation( pod::PhysicsBody& body, const pod::Vector3f& axis, float angle );

		pod::World& UF_API getWorld();
		const pod::CollisionEvent::events_t& UF_API getCollisionEvents( const pod::World& world );
		pod::CollisionEvent::events_t UF_API getCollisionEvents( const pod::PhysicsBody& body );
		uf::stl::vector<size_t> UF_API getTouching( const pod::PhysicsBody& body ); // the uids of the objects of the other bodies in its events (what a trigger asks, without a table of events to read them from)
		bool UF_API hasCollisionEvents( const pod::PhysicsBody& body ); // whether getCollisionEvents( body ) is not empty, without building the list (what an idle trigger asks every frame)
		uf::stl::string UF_API getCollisionMaterialName( const pod::CollisionEvent& event );

		pod::PhysicsBody& UF_API create( uf::Object&, float mass = 0.0f, const pod::Vector3f& = {}, const pod::Quaternion<>& = {0,0,0,1} );
		pod::PhysicsBody& UF_API create( pod::World&, uf::Object&, float mass = 0.0f, const pod::Vector3f& = {}, const pod::Quaternion<>& = {0,0,0,1} );
		void UF_API destroy( uf::Object& );
		void UF_API destroy( pod::PhysicsBody& );
		void UF_API queueDestroy( uf::Object& ); // for an entity that is queued for deletion: its bodies leave the world at the next sync() (callable from any thread, never waits for a step)
	}
}