#pragma once

// a node and below taken out of the scene and put back, for regions that are not resident

#include <uf/engine/graph/graph.h>

namespace uf {
	namespace graph {
		size_t UF_API despawn( pod::Graph& graph, int32_t index );
		size_t UF_API spawn( pod::Graph& graph, int32_t index );
		// Whether the node was despawned and has not been spawned since
		bool UF_API despawned( pod::Graph& graph, int32_t index );
	}
}
