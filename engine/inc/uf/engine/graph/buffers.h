#pragma once

#include <uf/engine/graph/graph.h>

namespace uf {
	namespace graph {
#if UF_USE_VULKAN
		// what a deferred shader is given of a storage, see storage.cpp for the bindings
		// `camera` too for the renderer that binds it itself
		void UF_API aliasBuffers( uf::renderer::Shader& shader, pod::Graph::Storage& storage, bool camera );
#endif
	}
}
