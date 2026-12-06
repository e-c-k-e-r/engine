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
			bool bound = false;

			uint32_t epoch = 0;

			struct {
				uint64_t frame = 0xFFFFFFFFFFFFFFFFull;
				uint64_t hash = 0;
				uint32_t count = 0;
			} accumulation;

			struct {
				float maxDistance = 256.0;
				float lightClearance = 0.75;
				float tail = 0.0;
				float extrapolate = 1.0;
				float field = 0.0;
				float lagFrom = 14.0;
				float lagOver = 28.0;
				float lagKeeps = 3.0;
				float lightShare = 0.1;
				float tailGrid = 1.0;
				uint32_t calibrate = 4;
				uint32_t split = 1;
				uint32_t sparse = 2;
				uint32_t checker = 1;
				float fireflies = 16.0;
				float skyLight = 0.0;

				uint32_t samples = 1; // paths a pixel a frame
				uint32_t paths = 1; // places a path meets
				uint32_t temporal = 0;
				bool bakedGI = true;
				bool accumulate = false;
				uint32_t accumulateLimit = 0;
				bool rebuild = false;
			} settings;
		);
	}
}