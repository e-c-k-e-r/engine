#include "behavior.h"
#include "../scene/behavior.h"
#include <cmath>
#include <limits>

#include <uf/utils/renderer/renderer.h>

#include <uf/utils/math/matrix.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/singletons/pre_main.h>

namespace {
	struct {
		size_t current = 0;
		uf::stl::vector<uf::Object*> lights;
	} roundRobin;
	// box projection like the engine's others: depth 0-1, y up
	pod::Matrix4f orthographicBox( float half, float depth ) {
		pod::Matrix4f m = uf::matrix::identity();
		m(0,0) = 1.0f / half;
		m(1,1) = 1.0f / half;
		if ( uf::matrix::reverseInfiniteProjection ) {
			m(2,2) = -1.0f / depth;
			m(2,3) = 1.0f;
		} else {
			m(2,2) = 1.0f / depth;
		}
		return m;
	}
	// sun cascades: a box about the eye as wide as the reach, snapped to shadow map texels so shadows don't crawl; or, given `world`, each the box that holds it
	void updateCascades( const uf::stl::vector<float>& cascades, uf::Camera& camera, const pod::Transform<>& lightTransform, size_t resolution, const pod::AABB* world ) {
		auto& scene = uf::scene::getCurrentScene();
		const pod::Vector3f eye = uf::transform::flatten( scene.getCamera( scene.getController() ).getTransform() ).position;
		const pod::Quaternion<> orientation = uf::transform::flatten( lightTransform ).orientation;
		const pod::Vector3f forward = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
		const pod::Vector3f right = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
		const pod::Vector3f up = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
		if ( world ) {
			// (its corners across, up and along the light: a square as wide as the wider, from in front of the nearest to past the furthest)
			pod::Vector3f lo = { INFINITY, INFINITY, INFINITY }, hi = { -INFINITY, -INFINITY, -INFINITY };
			for ( int i = 0; i < 8; ++i ) {
				const pod::Vector3f corner = { i & 1 ? world->max.x : world->min.x, i & 2 ? world->max.y : world->min.y, i & 4 ? world->max.z : world->min.z };
				const pod::Vector3f at = { uf::vector::dot( corner, right ), uf::vector::dot( corner, up ), uf::vector::dot( corner, forward ) };
				lo = uf::vector::min( lo, at ); hi = uf::vector::max( hi, at );
			}
			const float half = std::max( hi.x - lo.x, hi.y - lo.y ) * 0.5f * 1.02f + 0.01f;
			const float margin = 1.0f;
			pod::Transform<> view = {};
			view.position = right * ( ( lo.x + hi.x ) * 0.5f ) + up * ( ( lo.y + hi.y ) * 0.5f ) + forward * ( lo.z - margin );
			view.orientation = orientation;
			for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
				camera.setView( uf::matrix::inverse( uf::transform::model( view, false ) ), i );
				camera.setProjection( orthographicBox( half, hi.z - lo.z + 2.0f * margin ), i );
			}
			return;
		}

		for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
			const float half = cascades[i] * 1.02f;
			const float texel = 2.0f * half / std::max<size_t>( resolution, 1 );
			const float margin = std::max( cascades[i] * 2.0f, 80.0f );
			float x = std::floor( uf::vector::dot( eye, right ) / texel ) * texel;
			float y = std::floor( uf::vector::dot( eye, up ) / texel ) * texel;
			const float z = uf::vector::dot( eye, forward );

			pod::Transform<> view = {};
			view.position = right * x + up * y + forward * z - forward * ( margin + half );
			view.orientation = orientation;
			camera.setView( uf::matrix::inverse( uf::transform::model( view, false ) ), i );
			camera.setProjection( orthographicBox( half, margin + 2.0f * half ), i );
		}
	}

	const pod::Quaternion<> rotations[6] = {
		uf::quaternion::axisAngle( { 0, 1, 0 }, 1 * 1.57079633f ), // right
		uf::quaternion::axisAngle( { 0, 1, 0 }, 3 * 1.57079633f ), // left
		uf::quaternion::axisAngle( { 1, 0, 0 }, 3 * 1.57079633f ), // down
		uf::quaternion::axisAngle( { 1, 0, 0 }, 1 * 1.57079633f ), // up
		uf::quaternion::axisAngle( { 0, 1, 0 }, 0 * 1.57079633f ), // front
		uf::quaternion::axisAngle( { 0, 1, 0 }, 2 * 1.57079633f ), // back
	};
}

std::atomic<size_t> ext::LightBehavior::revision{ 0 };
uf::stl::vector<size_t> ext::LightBehavior::chooseRedraws( const uf::stl::vector<ShadowCandidate>& candidates, size_t budget, uint64_t now, uint64_t starve ) {
	uf::stl::vector<const ShadowCandidate*> wanted;
	for ( auto& candidate : candidates ) if ( candidate.never || candidate.dirty ) wanted.emplace_back( &candidate );
	// never drawn first, then starved longest first, the rest nearest first
	const auto starved = [&]( const ShadowCandidate* c ) { return !c->never && c->drawn + starve <= now; };
	std::stable_sort( wanted.begin(), wanted.end(), [&]( const ShadowCandidate* l, const ShadowCandidate* r ) {
		if ( l->never != r->never ) return l->never;
		const bool sl = starved( l ), sr = starved( r );
		if ( sl != sr ) return sl;
		return sl && l->drawn < r->drawn;
	} );
	uf::stl::vector<size_t> out;
	for ( auto* candidate : wanted ) {
		if ( out.size() >= budget ) break;
		out.emplace_back( candidate->index );
	}
	return out;
}
// a sun that stays, while a bake goes on: the world's box its map is of (the scene's shadow.world); else none (min over max)
pod::AABB ext::LightBehavior::bakesTheWorld( uf::Entity& self ) {
	constexpr float big = std::numeric_limits<float>::max();
	pod::AABB none{ .min = { big, big, big }, .max = { -big, -big, -big } };
	auto& metadata = self.getComponent<ext::LightBehavior::Metadata>();
	if ( metadata.type != 4 ) return none;
	auto& scene = uf::scene::getCurrentScene();
	if ( !scene.hasComponent<ext::ExtSceneBehavior::Metadata>() ) return none;
	const auto& world = scene.getComponent<ext::ExtSceneBehavior::Metadata>().shadow.world;
	if ( !world.covers || world.min.x >= world.max.x ) return none; // (not known yet: no box)
	return { world.min, world.max };
}
// same arithmetic as updateCascades: each cascade's place in whole texels, and along the light in eighths of its width
uint64_t ext::LightBehavior::cascadeKey( const uf::stl::vector<float>& cascades, const pod::Quaternion<>& orientation, const pod::Vector3f& eye, size_t resolution, const pod::AABB* world ) {
	const pod::Vector3f forward = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
	const pod::Vector3f right = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
	const pod::Vector3f up = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );
	uint64_t key = uf::algo::fnv_constants<uint64_t>::basis;
	const auto mix = [&]( int64_t value ) { key = uf::algo::fnv1a<uint64_t>( value, key ); };
	if ( world ) {
		// (the box, to a centimetre, and which way the light faces it)
		for ( const float value : { world->min.x, world->min.y, world->min.z, world->max.x, world->max.y, world->max.z } ) mix( int64_t( std::floor( value * 100.0f ) ) );
		for ( const float value : { forward.x, forward.y, forward.z, up.x, up.y, up.z } ) mix( int64_t( std::floor( value * 65536.0f ) ) );
		return key;
	}
	for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
		const float half = cascades[i] * 1.02f;
		const float texel = 2.0f * half / std::max<size_t>( resolution, 1 );
		mix( int64_t( std::floor( uf::vector::dot( eye, right ) / texel ) ) );
		mix( int64_t( std::floor( uf::vector::dot( eye, up ) / texel ) ) );
		mix( int64_t( std::floor( uf::vector::dot( eye, forward ) / ( half * 0.125f ) ) ) );
	}
	return key;
}
UF_BEHAVIOR_REGISTER_CPP(ext::LightBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::LightBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)
// views of the shadow map: a sun's cascades about the eye, a point's six faces
void ext::LightBehavior::updateViews( uf::Entity& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	if ( !metadata.map.enabled || metadata.renderer.external ) return;
	auto& camera = this->getComponent<uf::Camera>();
	auto& pod = camera.data();
	pod.views = 6;
	// a sun
	if ( metadata.shadows && std::abs(metadata.type) == 4 ) {
		pod.views = metadata.cascades.size();
		const pod::AABB world = ext::LightBehavior::bakesTheWorld( self );
		::updateCascades( metadata.cascades, camera, this->getComponent<pod::Transform<>>(), metadata.map.size.x, world.min.x <= world.max.x ? &world : NULL );
	// omni light
	} else if ( metadata.shadows && std::abs(metadata.type) == 1 ) {
		auto transform = camera.getTransform();
		for ( size_t i = 0; i < 6; ++i ) {
			transform.orientation = ::rotations[i];
			auto model = uf::transform::model( transform, false );
			camera.setView( uf::matrix::inverse( model ), i );
		}
	}
}
bool ext::LightBehavior::scheduled( uf::Entity& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	bool due = false;
	// round robin: when it is the light's turn
	if ( metadata.renderer.mode == "round robin" ) {
		due = ::roundRobin.current < ::roundRobin.lights.size() && ::roundRobin.lights[::roundRobin.current] == this;
	// only if the light is used
	} else if ( metadata.renderer.mode == "occlusion" ) {
		due = metadata.renderer.rendered;
	// light baking, but sadly re-bakes every time the command buffer is recorded
	} else if ( metadata.renderer.mode == "once" ) {
		due = !metadata.renderer.rendered;
		metadata.renderer.rendered = true;
	}
	if ( due ) ext::LightBehavior::updateViews( self ); // (skipped if we're handling the camera view matrix position ourselves)
	return due;
}
namespace {
	// its shadow map (the backend's, see uf::renderer::Shadow), when it casts shadows and the renderer draws them (not where its shading traces rays: those are its
	// shadows): decided at its start and again with another renderer (a swap, a restart with another setting)
	void shadowMap( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
		auto& metadataJson = this->getComponent<uf::Serializer>();
		auto& transform = this->getComponent<pod::Transform<>>();
		auto& camera = this->getComponent<uf::Camera>();
		if ( !metadataJson["light"]["shadows"].as<bool>() || !uf::renderer::caps().shadows || uf::renderer::traces() ) {
			metadata.map.enabled = false;
			::roundRobin.lights.erase( std::remove( ::roundRobin.lights.begin(), ::roundRobin.lights.end(), this ), ::roundRobin.lights.end() );
			::roundRobin.current = 0;
			return;
		}
		if ( metadata.map.enabled ) return;
		auto& cameraTransform = camera.getTransform();
		cameraTransform.reference = &transform;
		camera.setStereoscopic(false);
		
		if ( std::find( ::roundRobin.lights.begin(), ::roundRobin.lights.end(), this ) == ::roundRobin.lights.end() ) ::roundRobin.lights.emplace_back(this);

		// its shadow map is the backend's (uf::renderer::Shadow, which the scene gives it each frame), drawn from the light's camera
		const bool directional = metadataJson["light"]["type"].as<uf::stl::string>() == "directional";
		size_t views = 1;
		if ( metadataJson["light"]["type"].as<uf::stl::string>() == "point" ) {
			metadataJson["light"]["fov"] = 90.0f;
			views = 6;
		} else if ( directional ) {
			// a shadow map for each cascade, their cameras are made as the eye moves (updateCascades)
			size_t cascades = 4;
			if ( ext::json::isArray( metadataJson["light"]["cascades"] ) ) cascades = metadataJson["light"]["cascades"].size();
			views = std::clamp<size_t>( cascades, 1, uf::camera::maxViews );
		}

		float fov = metadataJson["light"]["fov"].as<float>(90) * (3.14159265358f / 180.0f);
		pod::Vector2f radius = uf::vector::decode(  metadataJson["light"]["radius"], pod::Vector2f{0.001, 32} );
		pod::Vector2ui size{};
		if ( ext::json::isArray( metadataJson["light"]["resolution"] ) ) {
			size = uf::vector::decode( metadataJson["light"]["resolution"], pod::Vector2ui{ uf::renderer::settings::width, uf::renderer::settings::height } );
		} else if ( metadataJson["light"]["resolution"].is<float>() ) {
			size_t r = metadataJson["light"]["resolution"].as<size_t>();
			size.x = r;
			size.y = r;
		} else {
			size = pod::Vector2ui{ uf::renderer::settings::width, uf::renderer::settings::height };
		}
		if ( directional ) {
			camera.data().views = views;
			for ( size_t i = 0; i < views; ++i ) camera.setProjection( ::orthographicBox( 10.0f, 100.0f ), i );
		} else {
			camera.setProjection( uf::matrix::perspective( fov, (float) size.x / (float) size.y, radius.x, radius.y ) );
			camera.update();
		}

		auto bias = metadataJson["light"]["bias"]; // (a copy: what it does not say is not written into it)
		metadata.map.enabled = true;
		metadata.map.views = views;
		metadata.map.size = size;
		metadata.map.constant = bias["constant"].as<float>();
		metadata.map.slope = bias["slope"].as<float>();
		metadata.map.clamp = bias["clamp"].as<float>();
	}
}
void ext::LightBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	++ext::LightBehavior::revision;
	auto& metadataJson = this->getComponent<uf::Serializer>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<uf::Camera>();
	auto& scene = uf::scene::getCurrentScene();

	// a restart: its map went with the renderer's casters, drawn again by the next
	this->addHook( "renderer:Lost", [&](){ metadata.drawn = {}; metadata.renderer.rendered = false; });
	this->addHook( "renderer:Gained", [&](){ ::shadowMap( self ); }); // (another one may draw shadows where the last did not, or not)
	auto& controller = scene.getController();
	auto& sceneMetadataJson = scene.getComponent<uf::Serializer>();

	if ( !sceneMetadataJson["system"]["lights"]["round robin hook bound"].as<bool>() ) {
		sceneMetadataJson["system"]["lights"]["round robin hook bound"] = true;
		scene.addHook("game:Frame.Start", [&]( ext::json::Value& payload ){
			if ( ++::roundRobin.current >= ::roundRobin.lights.size() ) ::roundRobin.current = 0;
		});
	}

/*
	if ( !metadataJson["light"]["bias"]["shader"].is<float>() ) metadataJson["light"]["bias"]["shader"] = 0.000000005f;
*/
	if ( !metadataJson["light"]["bias"]["constant"].is<float>() ) metadataJson["light"]["bias"]["constant"] = 0.00005f;
	if ( !metadataJson["light"]["type"].is<uf::stl::string>() ) metadataJson["light"]["type"] = "point";
	if ( !ext::json::isArray( metadataJson["light"]["color"] ) ) {
		metadataJson["light"]["color"][0] = 1; //metadataJson["light"]["color"]["random"].as<bool>() ? (rand() % 100) / 100.0 : 1;
		metadataJson["light"]["color"][1] = 1; //metadataJson["light"]["color"]["random"].as<bool>() ? (rand() % 100) / 100.0 : 1;
		metadataJson["light"]["color"][2] = 1; //metadataJson["light"]["color"]["random"].as<bool>() ? (rand() % 100) / 100.0 : 1;
	}
	if ( metadataJson["light"]["type"].as<uf::stl::string>() == "point" ) {
		transform.orientation = uf::quaternion::identity();
	}
	if ( !sceneMetadataJson["light"]["shadows"]["enabled"].as<bool>(true) ) {
		metadataJson["light"]["shadows"] = false;
	}
	::shadowMap( self );
	// its shadow map made again when what it is made from is changed (the editor's property section)
	this->addHook( "object:MetadataChanged.%UID%", [&]( ext::json::Value& payload ){
		auto& path = payload["path"];
		const auto first = path.size() > 0 ? path[0].as<uf::stl::string>( "" ) : uf::stl::string( "" );
		const auto second = path.size() > 1 ? path[1].as<uf::stl::string>( "" ) : uf::stl::string( "" );
		if ( !first.empty() && first != "light" ) return;
		static const char* made[] = { "shadows", "type", "fov", "radius", "resolution", "cascades", "bias" };
		if ( !second.empty() && std::find_if( std::begin( made ), std::end( made ), [&]( const char* key ) { return second == key; } ) == std::end( made ) ) return;
		metadata.map.enabled = false;
		::shadowMap( self );
		metadata.drawn.dirty = true;
		++ext::LightBehavior::revision;
	});

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
void ext::LightBehavior::tick( uf::Object& self ) {
	// nothing a frame: its shadow map is drawn when the scene says (ext::LightBehavior::scheduled, and the scene's choice of the ones in range), asleep until woken
	this->sleepAt( uf::scene::SLEEP_LIGHT, this->wakeToken() );
}
static uf::StaticInitialization LightBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::LightBehavior::tick, uf::scene::SLEEP_LIGHT ); } );
void ext::LightBehavior::render( uf::Object& self ){}
void ext::LightBehavior::destroy( uf::Object& self ){

	::roundRobin.lights.erase(std::remove(::roundRobin.lights.begin(), ::roundRobin.lights.end(), this), ::roundRobin.lights.end());
	::roundRobin.current = 0;
	++ext::LightBehavior::revision;
}
void ext::LightBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	serializer["light"]["color"] = uf::vector::encode( /*this->*/color );
	serializer["light"]["power"] = /*this->*/power;
	serializer["light"]["bias"]["shader"] = /*this->*/bias;
	serializer["light"]["cone"]["outer"] = /*this->*/coneOuter;
	serializer["light"]["cone"]["inner"] = /*this->*/coneInner;
	serializer["light"]["cone"]["exponent"] = /*this->*/coneExponent;
	serializer["light"]["spread"] = /*this->*/spread;
	for ( size_t i = 0; i < 3; ++i ) serializer["light"]["attenuation"][i] = /*this->*/attenuation[i];
	serializer["light"]["shadows"] = /*this->*/shadows;
	serializer["light"]["global"] = /*this->*/global;
	serializer["system"]["renderer"]["mode"] = /*this->*/renderer.mode;
	serializer["light"]["external update"] = /*this->*/renderer.external;
	switch ( abs(/*this->*/type) ) {
		case 0: serializer["light"]["type"] = "point"; break;
		case 1: serializer["light"]["type"] = "point"; break;
		case 2: serializer["light"]["type"] = "spot"; break;
		case 4: serializer["light"]["type"] = "directional"; break;
	}
	if ( type < 0 ) {
		serializer["light"]["dynamic"] = true;
	}
}
void ext::LightBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){	
	/*this->*/color = uf::vector::decode( serializer["light"]["color"], /*this->*/color );
	/*this->*/power = serializer["light"]["power"].as(/*this->*/power);
	/*this->*/bias = serializer["light"]["bias"]["shader"].as(/*this->*/bias);
	// a spot's cone is its `fov` unless it says otherwise, whole within three quarters of it
	/*this->*/coneOuter = serializer["light"]["cone"]["outer"].as( serializer["light"]["fov"].as<float>(90.0f) * 0.5f );
	/*this->*/coneInner = serializer["light"]["cone"]["inner"].as( /*this->*/coneOuter * 0.75f );
	/*this->*/coneExponent = serializer["light"]["cone"]["exponent"].as(/*this->*/coneExponent);
	/*this->*/spread = serializer["light"]["spread"].as(/*this->*/spread);
	// how far it reaches (the scene's range of it): `range` when it says, else its shadow camera's planes (`radius`, as the projection takes them:
	// [ its range, near ] as an importer writes it) when they are bounded; [ near, 0 ] is a far plane at infinity, which says nothing of its reach
	if ( serializer["light"]["range"].is<float>() ) {
		/*this->*/radius = { 0.001f, serializer["light"]["range"].as<float>() };
	} else if ( ext::json::isArray( serializer["light"]["radius"] ) ) {
		const auto planes = uf::vector::decode( serializer["light"]["radius"], pod::Vector2f{ 0.0f, 0.0f } );
		if ( planes.x > 0.0f && planes.y > 0.0f ) /*this->*/radius = planes;
	}
	if ( ext::json::isArray( serializer["light"]["attenuation"] ) ) for ( size_t i = 0; i < 3; ++i ) /*this->*/attenuation[i] = serializer["light"]["attenuation"][i].as<float>( 0.0f );
	if ( ext::json::isArray( serializer["light"]["cascades"] ) ) {
		/*this->*/cascades.clear();
		ext::json::forEach( serializer["light"]["cascades"], [&]( ext::json::Value& value ){ /*this->*/cascades.emplace_back( value.as<float>() ); } );
		if ( /*this->*/cascades.size() > uf::camera::maxViews ) /*this->*/cascades.resize( uf::camera::maxViews );
	}
	/*this->*/shadows = serializer["light"]["shadows"].as(/*this->*/shadows);
	/*this->*/global = serializer["light"]["global"].as(/*this->*/global);
	/*this->*/renderer.mode = serializer["system"]["renderer"]["mode"].as(/*this->*/renderer.mode);
//	/*this->*/renderer.rendered = false;
	/*this->*/renderer.external = serializer["light"]["external update"].as(/*this->*/renderer.external);

	if ( serializer["light"]["type"].is<int32_t>() ) {
		/*this->*/type = serializer["light"]["type"].as(/*this->*/type);
	} else if ( serializer["light"]["type"].is<uf::stl::string>() ) {
		uf::stl::string lightType = serializer["light"]["type"].as<uf::stl::string>();
		if ( lightType == "point" ) /*this->*/type = 1;
		else if ( lightType == "spot" ) /*this->*/type = 2;
		else if ( lightType == "directional" || lightType == "sun" ) /*this->*/type = 4;
	}
	if ( serializer["light"]["dynamic"].as<bool>() ) /*this->*/type = -/*this->*/type;
}
#undef this

// yikes
#include <uf/ext/lua/component.h>
// bound by the Lua C API (native.h), as Sol had it (its hooks only here: nothing else hands this type to Lua); Sol named all
// four behaviors' metadata "Metadata", one global over the other, so there is no global, only the component
UF_LUA_NATIVE( ext::LightBehavior, Metadata )
UF_LUA_REGISTER_COMPONENT(ext::LightBehavior::Metadata)
namespace {
	static uf::StaticInitialization nativeLightBehaviorMetadata( []{
		ext::lua::onInitialization( []{
			ext::lua::native::Class<ext::LightBehavior::Metadata>( ext::lua::state.lua_state(), "LightBehavior::Metadata" )
				.field<&ext::LightBehavior::Metadata::color>( "color" )
				.field<&ext::LightBehavior::Metadata::power>( "power" )
				.field<&ext::LightBehavior::Metadata::bias>( "bias" )
				.field<&ext::LightBehavior::Metadata::shadows>( "shadows" )
				.field<&ext::LightBehavior::Metadata::type>( "type" )
				.field<&ext::LightBehavior::Metadata::coneOuter>( "coneOuter" )
				.field<&ext::LightBehavior::Metadata::coneInner>( "coneInner" )
				.field<&ext::LightBehavior::Metadata::coneExponent>( "coneExponent" )
				.field<&ext::LightBehavior::Metadata::global>( "global" )
				.done();
		} );
	} );
}
