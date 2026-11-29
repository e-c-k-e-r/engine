#pragma once

// What the files that make a graph (process.cpp), bind it to the renderer (bind.cpp), tick it and reload it (graph.cpp, reload.cpp) share. Not a public header.

#include <uf/engine/graph/graph.h>
#include <uf/utils/image/image.h>

namespace graphdetail {
	struct TextureDescriptor {
		bool srgb = false;
		size_t layers = 1;
		size_t references = 0;
	};

	void convertLightmap( uf::Image& image );
	uf::stl::string keyedID( size_t id );
	size_t allocateObjectID( pod::Graph::Storage& storage );
	size_t allocateJointID( pod::Graph::Storage& storage, const uf::stl::string& name );
	void resetBuffers( uf::renderer::Shader& shader );
	bool bindTextures( pod::Graph& graph, uf::renderer::Graphic& graphic );
	void bindShaders( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives );
	void bindBuffers( pod::Graph& graph, uf::renderer::Graphic& graphic, uf::Mesh& mesh );
	void bindAddresses( pod::Graph& graph, uf::renderer::Graphic& graphic, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives );
}
