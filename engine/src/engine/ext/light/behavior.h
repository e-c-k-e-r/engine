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
				bool rendered = false;
				bool external = false;
			} renderer;
			// what its shadow map holds: when it was last drawn (the frame), where the light was and the cascades were then (a key of its place and its direction, and a sun's cascades), and whether something has changed in its reach since (see
			// ExtSceneBehavior::chooseShadowedLights)
			struct {
				uint64_t frame = 0;
				uint64_t key = 0;
				bool dirty = true;
			} drawn;
		);
		// A shadow map that nothing changed in the reach of is the same map when it is drawn again: the maps that are drawn in a frame are the ones that were never, then the ones that changed and have gone `starve` frames
		// without (the longest first), then the rest of the ones that changed, in the order they come in (the nearest first), at most `budget` of them: the nearest are drawn as often as they can be, and the farthest are not kept from it
		struct ShadowCandidate {
			size_t index = 0; // (whatever the caller calls it: it is what is given back)
			bool never = false; // not drawn yet
			bool dirty = false; // something changed in its reach, or the light did, since it was
			uint64_t drawn = 0; // when it was (a frame)
		};
		// makes the views of the light's shadow map (see the tick)
		void updateViews( uf::Entity& light );
		uf::stl::vector<size_t> chooseRedraws( const uf::stl::vector<ShadowCandidate>& candidates, size_t budget, uint64_t now, uint64_t starve );
		// where a sun's cascades are for an eye (each snapped to the texels of its map, as the maps are made, see the tick): the same key for the eye moving within a texel, another for one that crossed it
		uint64_t cascadeKey( const uf::stl::vector<float>& cascades, const pod::Quaternion<>& orientation, const pod::Vector3f& eye, size_t resolution );
	}
}