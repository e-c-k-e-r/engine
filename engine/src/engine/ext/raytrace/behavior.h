#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/graphic/graphic.h>


namespace ext {
	namespace RayTraceSceneBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			bool bound = false; // (the scene's acceleration structures were made once)

			struct {
				pod::Vector2f defaultRayBounds = {0.001, 4096.0};
				float alphaTestOffset = 0.001;

				uint32_t samples = 1;
				uint32_t paths = 1;
				uint32_t frameAccumulationMinimum = 0;
				bool rebuild = false;
			} settings;
		);
	}
}