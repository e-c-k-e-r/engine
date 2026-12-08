#pragma once

// regions of a graph (see uf/engine/region/region.h), a node with `region` metadata is one with everything below it
// "region": { id, bounds: [[min], [max]] or anchor, portals: [{ to, at, radius }] }; BSP: graph.metadata.regions + node region_in

#include <uf/config.h>
#include <uf/engine/region/region.h>
#include <uf/engine/graph/graph.h>

namespace uf {
	namespace region {
		struct UF_API GraphRegions {
			Map map; // the key of a region is the `id` it said
			uf::stl::vector<int32_t> node;
			uf::stl::vector<uf::stl::vector<int32_t>> members;
			uf::stl::vector<Id> regionOf;
			size_t unresolved = 0;
			size_t oneSided = 0;
		};

		// Reads the regions of a graph, replacing what `out` had. How many
		size_t UF_API fromGraph( pod::Graph& graph, GraphRegions& out );
	}
}
