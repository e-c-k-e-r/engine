#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>

namespace ext {
	namespace GuiLabelBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// text in the world that follows an entity and faces the camera, for a world-space Gui
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				size_t owner = 0;
				float height = 2.2f, size = 6.0f, width = 4.0f, range = 30.0f, ttl = 0.0f;
			} settings;
			float age = 0.0f;
			bool based = false; pod::Vector3f base = {};
		);
	}
}
