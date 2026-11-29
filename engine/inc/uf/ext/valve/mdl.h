#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace valve {
		// the mesh of a model, added to a graph that has other things in it (a map's props): it has no skeleton there
		bool UF_API loadMdl( pod::Graph& graph, const uf::stl::string& filename );
		// a model of its own: its skeleton as nodes, a skin of the bones, and the mesh that follows them (what a ragdoll or an animation needs)
		void UF_API loadMdl( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata );
	}
}