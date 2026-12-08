#pragma once

// an entity that isn't running and picks up where it was when let go
// only what the scene would do with it each frame stops, it stays in memory (see uf::Component)

#include <uf/engine/object/object.h>

namespace uf {
	namespace object {
		void UF_API freeze( uf::Object& entity, bool frozen = true );
		// whether it's left out of freezing, `region.persist` entities keep going when far
		bool UF_API persists( uf::Object& entity );
	}
}
