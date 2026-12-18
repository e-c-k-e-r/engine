#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>

namespace uf { class Entity; }

namespace uf {
	namespace property {
		// what an entity's description (its metadata) says that nothing claims: none of its tables (its behaviors', its scripts'), nor the engine where it
		// reads its own (how it was made, its I/O). Each the shortest path past what is known of it ("music.*": nothing has a `music`)
		uf::stl::vector<uf::stl::string> UF_API unclaimed( uf::Entity& );
		// whether a scene says what of its entities is unclaimed as it starts (engine.debug.properties.unclaimed; dev builds)
		bool UF_API reportsUnclaimed();
		// what of a scene's entities is unclaimed, said once: each key, how many have it, one of them
		void UF_API reportUnclaimed( uf::Entity& scene );
	}
}
