#include "behavior.h"

#include <uf/utils/renderer/renderer.h>

#include <uf/utils/math/matrix.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/singletons/pre_main.h>

namespace {
	struct {
		size_t current = 0;
		uf::stl::vector<uf::Object*> lights;
	} roundRobin;
	// the projection of a box (x and y from -half to half, z from 0 to depth, away from the eye) in the convention of the engine's other projections: Vulkan's depth, 0 to 1, y turned over, and (as the lights' own
	// perspective is, and the depth pass is set up for: it clears to 0 and keeps the greater) the depths turned over too, 1 at the near side, when the engine's projections are reversed
	pod::Matrix4f orthographicBox( float half, float depth ) {
		pod::Matrix4f m = uf::matrix::identity();
		m(0,0) = 1.0f / half;
		m(1,1) = 1.0f / half;
	#if UF_USE_VULKAN
		m(1,1) = -m(1,1);
	#endif
		if ( uf::matrix::reverseInfiniteProjection ) {
			m(2,2) = -1.0f / depth;
			m(2,3) = 1.0f;
		} else {
			m(2,2) = 1.0f / depth;
		}
		return m;
	}
	// the cascades of a directional light: for each, a box about the eye as wide as the cascade reaches (and so lighting everything within that distance of the eye), looking the way the light travels, with room before it for
	// whatever stands between the sun and the cascade. Its place is snapped to the texels of the map, so that the shadows do not crawl as the eye moves.
	void updateCascades( const uf::stl::vector<float>& cascades, uf::Camera& camera, const pod::Transform<>& lightTransform, size_t resolution ) {
		auto& scene = uf::scene::getCurrentScene();
		auto& controller = scene.getController();
		// (while a light's own shadow map is being drawn the scene's "controller" is that light, and its camera is not the eye: leave the cascades as they are)
		if ( controller.hasComponent<ext::LightBehavior::Metadata>() ) return;
		const pod::Vector3f eye = uf::transform::flatten( scene.getCamera( controller ).getTransform() ).position;
		const pod::Quaternion<> orientation = uf::transform::flatten( lightTransform ).orientation;
		const pod::Vector3f forward = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 0, 1 } ) );
		const pod::Vector3f right = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 1, 0, 0 } ) );
		const pod::Vector3f up = uf::vector::normalize( uf::quaternion::rotate( orientation, pod::Vector3f{ 0, 1, 0 } ) );

		for ( size_t i = 0; i < cascades.size() && i < uf::camera::maxViews; ++i ) {
			// (a little past what the cascade is for: a filter, or a point moved off its surface, at its edge still finds the map)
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
UF_BEHAVIOR_REGISTER_CPP(ext::LightBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::LightBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)
void ext::LightBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	++ext::LightBehavior::revision;
	auto& metadataJson = this->getComponent<uf::Serializer>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& camera = this->getComponent<uf::Camera>();
	auto& scene = uf::scene::getCurrentScene();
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
#if UF_USE_OPENGL
	metadataJson["light"]["shadows"] = false;
#endif
	if ( !sceneMetadataJson["light"]["shadows"]["enabled"].as<bool>(true) ) {
		metadataJson["light"]["shadows"] = false;
	}
	if ( metadataJson["light"]["shadows"].as<bool>() ) {
		auto& cameraTransform = camera.getTransform();
		cameraTransform.reference = &transform;
		camera.setStereoscopic(false);
		
		::roundRobin.lights.emplace_back(this);

		auto& renderMode = this->getComponent<uf::renderer::RenderTargetRenderMode>();
		renderMode.metadata.type = "depth";
		renderMode.metadata.pipeline = "depth";
		if ( uf::renderer::settings::pipelines::culling ) {
			renderMode.metadata.pipelines.emplace_back("culling");
		}
		renderMode.metadata.json["descriptor"]["depth bias"] = metadataJson["light"]["bias"];
		renderMode.metadata.json["descriptor"]["renderMode"] = metadataJson["renderMode"];

		const bool directional = metadataJson["light"]["type"].as<uf::stl::string>() == "directional";
		if ( metadataJson["light"]["type"].as<uf::stl::string>() == "point" ) {
			metadataJson["light"]["fov"] = 90.0f;
			renderMode.metadata.views = 6;
		} else if ( directional ) {
			// a shadow map for each cascade, their cameras are made as the eye moves (updateCascades)
			size_t cascades = 4;
			if ( ext::json::isArray( metadataJson["light"]["cascades"] ) ) cascades = metadataJson["light"]["cascades"].size();
			renderMode.metadata.views = std::clamp<size_t>( cascades, 1, uf::camera::maxViews );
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
			camera.data().views = renderMode.metadata.views;
			for ( size_t i = 0; i < renderMode.metadata.views; ++i ) camera.setProjection( ::orthographicBox( 10.0f, 100.0f ), i );
		} else {
			camera.setProjection( uf::matrix::perspective( fov, (float) size.x / (float) size.y, radius.x, radius.y ) );
			camera.update();
		}
		
		uf::stl::string name = FMT_FORMAT("RT:{}", this->getUid());
		renderMode.blitter.process = false;
		renderMode.execute = false;
		renderMode.width = size.x;
		renderMode.height = size.y;
		renderMode.metadata.name = name;
		if ( uf::renderer::settings::experimental::registerRenderMode ) uf::renderer::addRenderMode( &renderMode, name );
	}

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
void ext::LightBehavior::tick( uf::Object& self ) {
#if !UF_USE_OPENGL
	const uint32_t token = this->wakeToken(); // (read first: a wake during this tick must not be slept through)
	auto& metadata = this->getComponent<ext::LightBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	if ( this->hasComponent<uf::renderer::RenderTargetRenderMode>() ) {
		auto& renderMode = this->getComponent<uf::renderer::RenderTargetRenderMode>();
		renderMode.setTarget("");
	}
	// limit updating our shadow map
#if UF_USE_VULKAN
	if ( this->hasComponent<uf::renderer::RenderTargetRenderMode>() ) {
		auto& renderMode = this->getComponent<uf::renderer::RenderTargetRenderMode>();
		// enable renderer every X seconds
		if ( metadata.renderer.limiter > 0 ) {
			UF_MSG_DEBUG_IN(Scene, "limiter={}, timer={}, execute={}", metadata.renderer.limiter, metadata.renderer.timer, renderMode.execute );
			if ( metadata.renderer.timer > metadata.renderer.limiter ) {
				metadata.renderer.timer = 0;
				renderMode.execute = true;
				renderMode.metadata.limiter.execute = true;
			} else {
				metadata.renderer.timer = metadata.renderer.timer + uf::physics::time::delta;
				renderMode.execute = false;
				renderMode.metadata.limiter.execute = false;
			}
		} else {
			// round robin, enable if it's the light's current turn
			if ( metadata.renderer.mode == "round robin" ) {
				if ( ::roundRobin.current < ::roundRobin.lights.size() ) {
					renderMode.execute = ::roundRobin.lights[::roundRobin.current] == this;
					renderMode.metadata.limiter.execute = ::roundRobin.lights[::roundRobin.current] == this;
				}
			// render only if the light is used
			} else if ( metadata.renderer.mode == "occlusion" ) {
				renderMode.execute = metadata.renderer.rendered;
				renderMode.metadata.limiter.execute = metadata.renderer.rendered;
			// light baking, but sadly re-bakes every time the command buffer is recorded
			} else if ( metadata.renderer.mode == "once" ) {
				renderMode.execute = !metadata.renderer.rendered;
				renderMode.metadata.limiter.execute = !metadata.renderer.rendered;
				
				metadata.renderer.rendered = true;
			} else if ( metadata.renderer.mode == "in-range" ) {
				metadata.renderer.rendered = false;
			}
		}
		// skip if we're handling the camera view matrix position ourselves
		if ( /*renderMode.execute*/ renderMode.metadata.limiter.execute && !metadata.renderer.external ) {
			auto& camera = this->getComponent<uf::Camera>();
			auto& pod = camera.data();
			pod.views = 6;
			// a sun
			if ( metadata.shadows && std::abs(metadata.type) == 4 ) {
				pod.views = metadata.cascades.size();
				::updateCascades( metadata.cascades, camera, this->getComponent<pod::Transform<>>(), renderMode.width );
			// omni light
			} else if ( metadata.shadows && std::abs(metadata.type) == 1 ) {
				auto transform = camera.getTransform();
				for ( size_t i = 0; i < 6; ++i ) {
					transform.orientation = ::rotations[i];
					auto model = uf::transform::model( transform, false );
					camera.setView( uf::matrix::inverse( model ), i );
				}
			} else {
			//	camera.update();
			}
		}
	}
#endif
	// a light without a shadow map has nothing to do here: asleep until the entity is woken (a render target added is a component change), see uf::scene::registerSleeper
	if ( !this->hasComponent<uf::renderer::RenderTargetRenderMode>() ) this->sleepAt( uf::scene::SLEEP_LIGHT, token ); else this->stayAwake( uf::scene::SLEEP_LIGHT );
#endif
}
static uf::StaticInitialization LightBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::LightBehavior::tick, uf::scene::SLEEP_LIGHT ); } );
void ext::LightBehavior::render( uf::Object& self ){}
void ext::LightBehavior::destroy( uf::Object& self ){
/*
	if ( this->hasComponent<uf::renderer::RenderTargetRenderMode>() ) {
		auto& renderMode = this->getComponent<uf::renderer::RenderTargetRenderMode>();

		uf::renderer::removeRenderMode( &renderMode, false );
		this->deleteComponent<uf::renderer::RenderTargetRenderMode>();
	}
*/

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
//	serializer["system"]["renderer"]["timer"] = /*this->*/renderer.limiter;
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
	// the cone of a spot is its `fov` (the frustum of its shadow map) unless it says otherwise; the light is whole within three quarters of it unless it says so
	/*this->*/coneOuter = serializer["light"]["cone"]["outer"].as( serializer["light"]["fov"].as<float>(90.0f) * 0.5f );
	/*this->*/coneInner = serializer["light"]["cone"]["inner"].as( /*this->*/coneOuter * 0.75f );
	/*this->*/coneExponent = serializer["light"]["cone"]["exponent"].as(/*this->*/coneExponent);
	/*this->*/spread = serializer["light"]["spread"].as(/*this->*/spread);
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
//	/*this->*/renderer.limiter = serializer["system"]["renderer"]["timer"].as<float>(/*this->*/renderer.limiter);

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
UF_LUA_REGISTER_USERTYPE_AND_COMPONENT(ext::LightBehavior::Metadata,
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::color),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::power),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::bias),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::shadows),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::type),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::coneOuter),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::coneInner),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::coneExponent),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::LightBehavior::Metadata::global)
)