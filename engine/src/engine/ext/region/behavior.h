#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/vector.h>
#include <uf/engine/region/region.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace RegionBehavior {
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { GRID = 1 }; // its chunks, on another grid
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// grid of chunks about the controller, made within `range`, let go at `keep` times as far
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				pod::Vector3ui chunkRange = { 3, 1, 3 };
				pod::Vector3ui chunkSize = { 32, 32, 32 };

				float cooldown = 5.0f;
				float keep = 1.25f;
				uint32_t budget = 0;
			} settings;

			struct {
				float checkTime = 0.0f;
				pod::Vector3i controllerCell = {};
				bool pending = false; // a look had more to do than its budget
			} last;

			bool ready = false;
			uf::region::Map map; // the cells that have been reached
			uf::region::Streamer streamer;
			uf::stl::unordered_map<uf::region::Id, size_t> chunks;
			bool loaded = false; // (its first load tells nothing of a change)

			static const uf::property::Table& properties();
		);
	}
}