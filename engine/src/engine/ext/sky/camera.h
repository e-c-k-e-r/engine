#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

// the camera a map's 3D sky is seen from (Source's sky_camera): the sky's room is drawn as from where it is, moved by the eye's place over its scale
namespace ext {
	namespace SkyCameraBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			float scale = 16.0f; // how much smaller the sky's room is than the world

			static const uf::property::Table& properties();
		);
		// a scene's (its first), none when it has none
		uf::Entity* of( uf::Entity& scene );
	}
}
