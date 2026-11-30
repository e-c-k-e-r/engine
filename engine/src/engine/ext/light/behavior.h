#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>

#include <atomic>

namespace ext {
	namespace LightBehavior {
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
			// spot cone in degrees from its axis: none past outer, whole within inner, `exponent` between
			float coneOuter = 45.0f;
			float coneInner = 33.75f;
			float coneExponent = 1.0f;
			// how wide a sun looks in degrees (source's SunSpreadAngle), softens its shadows
			float spread = 0.0f;
			// a point or spot light's falloff (see pod::Light::attenuation): all 0 is the engine's own
			float attenuation[3] = { 0.0f, 0.0f, 0.0f };
			// cascade reach of a directional light in metres from the eye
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