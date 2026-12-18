#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/map.h>

namespace uf { class Entity; }

namespace uf {
	namespace property {
		// what an entity's description holds on the heap as JSON (its uf::Serializer): its parts, and their bytes as this build lays them out (the allocations'
		// own, not what the allocator keeps beside each)
		struct JsonHeap {
			size_t objects = 0, members = 0, arrays = 0, elements = 0, strings = 0; // (members: of the objects; elements: of the arrays; strings: as values)
			size_t heapStrings = 0, characters = 0; // what is past a string's own room (keys and values longer than it holds itself)
			size_t bytes = 0, allocations = 0;
			JsonHeap& operator+=( const JsonHeap& );
		};
		JsonHeap UF_API jsonHeapOf( uf::Entity& );
		// what of a scene's entities is unclaimed (what their descriptions said as they were built since the last scene started, uf::description::unclaimed):
		// each key, one that says it; and what they hold as JSON (none: their descriptions are not kept as JSON)
		struct Unclaimed {
			struct Seen { size_t count = 0; uf::stl::string example; };
			uf::stl::string scene; // its name (what it was loaded as)
			size_t entities = 0, saying = 0, described = 0; // (saying: keys said, each by one description; described: those that hold JSON)
			uf::stl::map<uf::stl::string, Seen> keys;
			JsonHeap json;
		};
		Unclaimed UF_API unclaimedIn( uf::Entity& scene );
		// what of a scene's entities is unclaimed, kept as it starts (dev builds), and said when engine.debug.properties.unclaimed says; what they hold as JSON,
		// said when engine.debug.properties.heap says (any build)
		void UF_API reportUnclaimed( uf::Entity& scene );
		// what was kept of each scene that started, in order (none but in dev builds)
		const uf::stl::vector<Unclaimed>& UF_API unclaimedOfScenes();
	}
}
