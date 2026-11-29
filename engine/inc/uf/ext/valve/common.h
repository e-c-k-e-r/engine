#pragma once

#include <uf/config.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/graph/graph.h>

namespace impl {
	// a Hammer unit is an inch: the game's 72 unit player is a person 1.83 m tall, and a model's own measures (male_02's pelvis stands 38.57 units up) are those of a person at this scale. A map, its props and its models all use it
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
	bool parseKeyValue( const uf::stl::string& line, uf::stl::string& key, uf::stl::string& value );
	size_t addMaterial( pod::Graph& graph, const uf::stl::string& name, int32_t& textureID );
	void loadMaterialImages( pod::Graph& graph, pod::Graph::Storage& storage ); // the images of the materials that were added (from their VMT and VTF)
	inline size_t addMaterial( pod::Graph& graph, const uf::stl::string& name ) {
		int32_t textureID = -1;
		return impl::addMaterial( graph, name, textureID );
	}
}