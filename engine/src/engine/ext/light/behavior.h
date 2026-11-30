#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>

#include <atomic>

namespace ext {
	namespace LightBehavior {
		// bumped whenever a light is made or goes: what the scene has gathered about its lights (ExtSceneBehavior::tick) is good until it changes or the scene graph does
		extern std::atomic<size_t> revision;
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			pod::Vector3f color = {1,1,1};
			pod::Vector2f radius = { 0.001f, 32.0f };
			float power = 0.0f;
			float bias = 0.0f;
			bool shadows = false;
			int32_t type = 1;
			bool global = false;
			// a spot's cone, in degrees from its axis: past `outer` there is no light, within `inner` the light is whole, and between them it falls off by `exponent` (a Source light's `_cone`, `_inner_cone` and `_exponent`)
			float coneOuter = 45.0f;
			float coneInner = 33.75f;
			float coneExponent = 1.0f;
			// how wide a sun looks in the sky, in degrees (Source's `SunSpreadAngle`): its shadows are softer by it
			float spread = 0.0f;
			// a point or spot light's falloff (see pod::Light::attenuation): all 0 is the engine's own
			float attenuation[3] = { 0.0f, 0.0f, 0.0f };
			// a directional light's cascades (a shadow map each): the distance from the eye, in metres, each one reaches
			uf::stl::vector<float> cascades = { 6.0f, 20.0f, 60.0f, 180.0f };
			struct {
				uf::stl::string mode = "in-range";
				float limiter = 0.0f;
				float timer = 0.0f;
				bool rendered = false;
				bool external = false;
			} renderer;
		);
	}
}