#include "behavior.h"
#include <uf/engine/settings/settings.h>
#include "../input/behavior.h"
#include "../movement/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/window.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/audio/audio.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/math/physics.h>
#include <uf/spec/controller/controller.h>
#include <uf/utils/io/inputs.h>

#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

#include "../../scene/behavior.h"

#define ONE_OVER_SIXTY 0.016666f

namespace {
	// the mouse's settings (window.mouse, a block of uf::settings): how far the view turns with it, how much of its last turn a turn keeps
	struct Mouse {
		pod::Vector2f sensitivity = { 50, 50 };
		pod::Vector2f smoothing = { 0.25f, 0.25f };
		static const uf::property::Table& properties() {
			using Self = Mouse;
			static const auto table = uf::property::table<Self>( "mouse", {
				UF_PROPERTY( sensitivity, "sensitivity", "how far the view turns with the mouse ([x, y])" ).effects( uf::settings::MENU ),
				UF_PROPERTY( smoothing, "smoothing", "how much of the view's last turn a turn keeps ([x, y])" ),
			} );
			return table;
		}
	} mouse;
	static uf::StaticInitialization mouseBlock( []{ uf::settings::add( "window.mouse", ::mouse ); } );

	// its camera's projection as its lens says: an ortho's box, or its fov over its size (none: the window's)
	void projected( uf::Object& self ) {
		const auto& lens = self.getComponent<ext::PlayerCameraBehavior::Metadata>().lens;
		auto& camera = self.getComponent<uf::Camera>();
		if ( lens.ortho ) {
			camera.setProjection( uf::matrix::orthographic( lens.left, lens.right, lens.bottom, lens.top, lens.nearPlane, lens.farPlane ) );
		} else {
			float fov = lens.fov * (3.14159265358f / 180.0f);
			pod::Vector2f range = lens.clip;
			pod::Vector2ui size = lens.size;
			if ( size.x == 0 || size.y == 0 ) size = uf::vector::decode( uf::settings::get( "window.size" ), pod::Vector2ui{} );
			if ( size.x == 0 || size.y == 0 ) size = pod::Vector2ui{uf::renderer::settings::width, uf::renderer::settings::height};
			float raidou = (float) size.x / (float) size.y;
		#if UF_ENV_DREAMCAST
			range.y = 32;
		#endif
		#if UF_USE_OPENVR
			if ( ext::openvr::enabled ) {
				camera.setProjection( ext::openvr::hmdProjectionMatrix(0, range.x, range.y), 0 );
				camera.setProjection( ext::openvr::hmdProjectionMatrix(1, range.x, range.y), 1 );
			} else
		#endif
			{
				camera.setProjection( uf::matrix::perspective( fov, raidou, range.x, range.y ) );
			}
		}
		camera.update();
	}
}

UF_BEHAVIOR_REGISTER_CPP(ext::PlayerCameraBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PlayerCameraBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)

void ext::PlayerCameraBehavior::initialize( uf::Object& self ) {
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<ext::PlayerCameraBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();

	auto& camera = this->getComponent<uf::Camera>();
	auto& cameraTransform = camera.getTransform();

	camera.setStereoscopic(true);

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);

	cameraTransform.position = metadata.eye.position;
	cameraTransform.scale = metadata.eye.scale;
	cameraTransform.orientation = metadata.eye.orientation;

	cameraTransform.reference = metadata.fixed ? NULL : &transform;

	::projected( self );

	metadata.mouse.sensitivity = ::mouse.sensitivity;
	metadata.mouse.smoothing = ::mouse.smoothing;
	this->addHook( "settings:window.mouse.sensitivity", [&]( ext::json::Value& ){ self.getComponent<ext::PlayerCameraBehavior::Metadata>().mouse.sensitivity = ::mouse.sensitivity; });
	this->addHook( "settings:window.mouse.smoothing", [&]( ext::json::Value& ){ self.getComponent<ext::PlayerCameraBehavior::Metadata>().mouse.smoothing = ::mouse.smoothing; });
}

void ext::PlayerCameraBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::PlayerCameraBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<uf::Camera>();
	auto& cameraTransform = camera.getTransform();

	auto axes = uf::transform::axes(transform);
	auto cameraAxes = uf::transform::axes(cameraTransform);

	if ( uf::renderer::states::resized && uf::renderer::settings::width > 0 && uf::renderer::settings::height > 0 ) {
		float fov = metadata.lens.fov * (3.14159265358f / 180.0f);
		float raidou = (float) uf::renderer::settings::width / (float) uf::renderer::settings::height;
		pod::Vector2f range = metadata.lens.clip;

		camera.setProjection(uf::matrix::perspective(fov, raidou, range.x, range.y));
	}

	if ( this->hasComponent<ext::PlayerInputBehavior::Metadata>() ) {
		auto& input = this->getComponent<ext::PlayerInputBehavior::Metadata>();

		if ( input.look.x != 0 || input.look.y != 0 ) { // (either: a look straight across moves no way up or down)
			metadata.queued.x += input.look.x * metadata.mouse.sensitivity.x;
			metadata.queued.y += input.look.y * metadata.mouse.sensitivity.y;

			// Note: ensure you reset input.look = {0,0} at the start of PlayerInputBehavior::tick!
			input.look = {0, 0};
		}

		if ( metadata.queued.x != 0 || metadata.queued.y != 0 ) {
			auto lookDelta = metadata.queued;
			metadata.queued -= lookDelta * metadata.mouse.smoothing;

			if ( lookDelta.x != 0 ) {
				if ( metadata.invert.x ) lookDelta.x *= -1;
				metadata.limit.current.x += lookDelta.x;

				if ( metadata.limit.current.x != metadata.limit.current.x || (metadata.limit.current.x < metadata.limit.max.x && metadata.limit.current.x > metadata.limit.min.x) ) {
					if ( this->hasComponent<pod::PhysicsBody>() ) {
						auto& physicsBody = this->getComponent<pod::PhysicsBody>();
						if ( physicsBody.object ) uf::physics::applyRotation( physicsBody, axes.up, lookDelta.x );
						else uf::transform::rotate( transform, axes.up, lookDelta.x );
					} else {
						uf::transform::rotate(transform, axes.up, lookDelta.x);
					}
				} else metadata.limit.current.x -= lookDelta.x;
			}

			if ( lookDelta.y != 0 ) {
				if ( metadata.invert.y ) lookDelta.y *= -1;
				metadata.limit.current.y += lookDelta.y;

				if ( metadata.limit.current.y != metadata.limit.current.y || (metadata.limit.current.y < metadata.limit.max.y && metadata.limit.current.y > metadata.limit.min.y) ) {
					uf::transform::rotate( cameraTransform, cameraAxes.right, lookDelta.y );
				} else metadata.limit.current.y -= lookDelta.y;
			}
		}
	}

	if ( metadata.fixed ) {
		cameraTransform.reference = NULL;
		cameraTransform.position = transform.position + metadata.offset;
	} else {
		if ( metadata.offset != pod::Vector3f{0,0,0} ) {
			metadata.intermediary.position = uf::quaternion::rotate( transform.orientation, metadata.offset );
			metadata.intermediary.reference = &transform;
			cameraTransform.reference = &metadata.intermediary;
		}
		if ( this->hasComponent<ext::PlayerInputBehavior::Metadata>() && this->hasComponent<ext::PlayerMovementBehavior::Metadata>() ) {
			auto& input = this->getComponent<ext::PlayerInputBehavior::Metadata>();
			auto& movement = this->getComponent<ext::PlayerMovementBehavior::Metadata>();

			float targetRoll = -input.movement.x * 0.02f;
			metadata.viewRoll = std::lerp(metadata.viewRoll, targetRoll, 8.0f * ONE_OVER_SIXTY);

			float rollDelta = metadata.viewRoll - metadata.previousRoll;
			metadata.previousRoll = metadata.viewRoll;

			uf::transform::rotate(cameraTransform, cameraAxes.forward, rollDelta);

			if ( this->hasComponent<pod::PhysicsBody>() ) {
				auto& physicsBody = this->getComponent<pod::PhysicsBody>();
				float currentYVel = physicsBody.velocity.y;

				if ( movement.floored && !metadata.wasFloored ) {
					if ( metadata.lastYVelocity < -4.0f ) {
						metadata.punchVelocity += metadata.lastYVelocity * 0.025f;
					}
				}

				metadata.punchVelocity += (0.0f - metadata.viewPunch) * 0.2f;
				metadata.punchVelocity *= 0.7f;
				metadata.viewPunch += metadata.punchVelocity;

				metadata.viewPunch = std::clamp(metadata.viewPunch, -0.5f, 0.0f);

				float punchDelta = metadata.viewPunch - metadata.previousPunch;
				metadata.previousPunch = metadata.viewPunch;

				float lerpSpeed = (metadata.stairOffset > 0.0f) ? 5.0f : 15.0f;
				metadata.stairOffset = std::lerp(metadata.stairOffset, 0.0f, lerpSpeed * ONE_OVER_SIXTY);

				if ( std::abs(metadata.stairOffset) < 0.0001f ) metadata.stairOffset = 0.0f;

				float stairDelta = metadata.stairOffset - metadata.previousStairOffset;
				metadata.previousStairOffset = metadata.stairOffset;

				cameraTransform.position.y += punchDelta + stairDelta;

				metadata.wasFloored = movement.floored;
				metadata.lastYVelocity = currentYVel;
			}
		}
	}


	camera.update();
}

void ext::PlayerCameraBehavior::render( uf::Object& self ) {}
void ext::PlayerCameraBehavior::destroy( uf::Object& self ) {}
#undef this
const uf::property::Table& ext::PlayerCameraBehavior::Metadata::properties() {
	using Self = ext::PlayerCameraBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "camera", {
		UF_PROPERTY( eye.position, "camera.position", "where its camera is on it" ).effects( EYE ),
		UF_PROPERTY( eye.scale, "camera.scale", "its camera's scale" ).effects( EYE ),
		UF_PROPERTY( eye.orientation, "camera.orientation", "where its camera looks as it is made" ),
		UF_PROPERTY( offset, "camera.offset", "where its camera is from it, turned with it" ),
		UF_PROPERTY( fixed, "camera.settings.fixed", "its camera does not turn with it: it is where it is, and its offset" ).effects( EYE ),
		UF_PROPERTY( invert, "camera.invert", "its look is turned the other way, about each axis" ),
		UF_PROPERTY( limit.min, "camera.limit.minima", "how far it turns at least, radians about each axis (null: no limit)" ),
		UF_PROPERTY( limit.max, "camera.limit.maxima", "how far it turns at most (null: no limit)" ),
		UF_PROPERTY( limit.current, "camera.limit.current", "how far it has turned (null: not counted, so not limited)" ),
		UF_PROPERTY( lens.fov, "camera.settings.fov", "its camera's field of view, degrees" ).range( 1, 179 ).effects( LENS ),
		UF_PROPERTY( lens.clip, "camera.settings.clip", "its camera's near and far planes, metres" ).effects( LENS ),
		UF_PROPERTY( lens.size, "camera.settings.size", "what its camera's aspect is of (none: the window's)" ).effects( LENS ),
		UF_PROPERTY( lens.ortho, "camera.ortho", "its camera is orthographic: left, right, bottom, top, near and far say its box" ).effects( LENS ),
		UF_PROPERTY( lens.left, "camera.settings.left", "an orthographic camera's left" ).effects( LENS ),
		UF_PROPERTY( lens.right, "camera.settings.right", "its right" ).effects( LENS ),
		UF_PROPERTY( lens.bottom, "camera.settings.bottom", "its bottom" ).effects( LENS ),
		UF_PROPERTY( lens.top, "camera.settings.top", "its top" ).effects( LENS ),
		UF_PROPERTY( lens.nearPlane, "camera.settings.near", "its near plane" ).effects( LENS ),
		UF_PROPERTY( lens.farPlane, "camera.settings.far", "its far plane" ).effects( LENS ),
	} );
	return table;
}
namespace {
	// what a change of one of its properties makes again: its camera's projection, where its camera is on it
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::PlayerCameraBehavior::Metadata>();
		if ( !self.hasComponent<uf::Camera>() ) return;
		if ( property.changes & ext::PlayerCameraBehavior::EYE ) {
			auto& cameraTransform = self.getComponent<uf::Camera>().getTransform();
			cameraTransform.position = metadata.eye.position;
			cameraTransform.scale = metadata.eye.scale;
			cameraTransform.reference = metadata.fixed ? NULL : &self.getComponent<pod::Transform<>>();
		}
		if ( property.changes & ext::PlayerCameraBehavior::LENS ) ::projected( self.as<uf::Object>() );
	}
	static uf::StaticInitialization playerCameraProperties( []{ uf::property::bind<ext::PlayerCameraBehavior::Metadata>( ::changed ); } );
}
// written out as its table says (all of it), read in from what is said; after its first load, what changed makes again what it is made into
void ext::PlayerCameraBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	uf::property::save( properties(), this, serializer, true );
}
void ext::PlayerCameraBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	if ( !loaded ) uf::property::load( properties(), this, serializer );
	else uf::property::load( properties(), this, serializer, [&]( const uf::property::Property& property ){ ::changed( self, property ); } );
	loaded = true;
}

#include <uf/ext/lua/component.h>
// bound by the Lua C API (native.h), as Sol had it (its hooks only here: nothing else hands this type to Lua); Sol named all
// four behaviors' metadata "Metadata", one global over the other, so there is no global, only the component
UF_LUA_NATIVE( ext::PlayerCameraBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::PlayerCameraBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativePlayerCameraBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::PlayerCameraBehavior::Metadata>( ext::lua::state.lua_state(), "PlayerCameraBehavior::Metadata" )
				.field<&ext::PlayerCameraBehavior::Metadata::fixed>( "fixed" )
				.field<&ext::PlayerCameraBehavior::Metadata::offset>( "offset" )
				.field<&ext::PlayerCameraBehavior::Metadata::viewRoll>( "viewRoll" )
				.field<&ext::PlayerCameraBehavior::Metadata::viewPunch>( "viewPunch" )
				.field<&ext::PlayerCameraBehavior::Metadata::punchVelocity>( "punchVelocity" )
				.field<&ext::PlayerCameraBehavior::Metadata::lastYVelocity>( "lastYVelocity" )
				.field<&ext::PlayerCameraBehavior::Metadata::wasFloored>( "wasFloored" )
				.field<&ext::PlayerCameraBehavior::Metadata::stairOffset>( "stairOffset" )
				.done();
		} );
	} );
}
