#pragma once

#include <uf/config.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/graph/graph.h>

namespace impl {
	// a hammer unit is an inch (the 72 unit player is 1.83 m), maps, props and models all use it
	const float sourceToMeters = 0.0254f;
	
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;

	template<typename T>
	T str2vec( uf::stl::string string ) {
		string = uf::string::replace(string, " ", ","); // replace spaces with commas
		string = FMT_FORMAT("[{}]", string); // wrap as an array
		ext::json::Value j; ext::json::decode( j, string ); // parse JSON string
		return uf::vector::decode( j, T{} ); // parse JSON object
	}

	inline pod::Vector3f convertPos( const pod::Vector3f& vertex, float scale = impl::sourceToMeters ) {
		return pod::Vector3f{ -vertex.y, vertex.z, vertex.x } * scale;
	}

	ext::json::Value processValue( const uf::stl::string& v );
	uf::stl::string readString( std::ifstream& file );
	size_t addMaterial( pod::Graph& graph, const uf::stl::string& name, int32_t& textureID );
	void loadMaterialImages( pod::Graph& graph, pod::Graph::Storage& storage );
	// the sounds of the surfaces its materials are (graph.metadata.surfaces, material to surface: a VMT's $surfaceprop, a model's own) by event, as the game's
	// surfaceproperties and sound scripts say them (graph.metadata.sounds: surface, event, { waves, volume, pitch }): what uf::graph::soundOf plays
	void describeSurfaces( pod::Graph& graph );
	inline size_t addMaterial( pod::Graph& graph, const uf::stl::string& name ) {
		int32_t textureID = -1;
		return impl::addMaterial( graph, name, textureID );
	}
}