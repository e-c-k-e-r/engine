#pragma once

#include <uf/config.h>
#include <uf/engine/graph/graph.h>

namespace ext {
	namespace valve {
		bool UF_API loadMdl( pod::Graph& graph, const uf::stl::string& filename );
		// a model of its own: skeleton as nodes, a skin, and the mesh that follows
		void UF_API loadMdl( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata );
	}
}