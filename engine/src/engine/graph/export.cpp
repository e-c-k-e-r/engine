// a graph exported on request (the editor's Export): read again from its source with the exporter on, into a graph of its own
#include <uf/engine/graph/graph.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/string/ext.h>

#include <algorithm>

uf::stl::vector<uf::stl::string> uf::graph::sourcesOf( uf::Object& entity ) {
	uf::stl::vector<uf::stl::string> sources;
	if ( !entity.hasComponent<uf::Serializer>() ) return sources;
	auto& metadata = entity.getComponent<uf::Serializer>();
	ext::json::forEach( metadata["system"]["assets"], [&]( const ext::json::Value& asset ) {
		const auto filename = ext::json::isObject( asset ) ? asset["filename"].as<uf::stl::string>( "" ) : asset.as<uf::stl::string>( "" );
		if ( filename.empty() ) return;
		const auto uri = entity.resolveURI( filename );
		const auto extension = uf::string::lowercase( uf::io::extension( uri, -1 ) );
		if ( extension == "pack" || uf::io::filename( uri ).starts_with( "graph." ) ) return; // (an export already)
		const auto* loader = uf::asset::loaderOf( uri );
		if ( !loader || loader->type != uf::asset::Type::GRAPH ) return;
		if ( std::find( sources.begin(), sources.end(), uri ) == sources.end() ) sources.emplace_back( uri );
	});
	return sources;
}

uf::stl::string uf::graph::exportFrom( const uf::stl::string& source, const ext::json::Value& graphMetadata, const ext::json::Value& exporter, const uf::stl::string& archives ) {
#if UF_ENV_DREAMCAST
	return "";
#else
	uf::Serializer metadata;
	metadata = graphMetadata;
	auto& settings = metadata["exporter"];
	if ( !ext::json::isObject( settings ) ) settings = ext::json::object();
	ext::json::forEach( exporter, [&]( const uf::stl::string& key, const ext::json::Value& value ) { settings[key] = value; } );
	settings["enabled"] = true;
	if ( !uf::vfs::isPhysical( source ) && !settings["path"].is<uf::stl::string>() ) settings["path"] = uf::io::normalize( archives + "/" + uf::io::filename( source ) );
	// what this load is made to do (below) is not what the graph is: the one written says what its source says (null: nothing)
	for ( const char* key : { "storage", "baking", "stream" } ) settings["restore"][key] = graphMetadata.contains( key ) ? graphMetadata[key] : ext::json::Value();
	metadata["storage"]["own"] = true; // (not handed to the scene's storage)
	metadata["baking"]["enabled"] = false;
	metadata["stream"]["enabled"] = false;

	pod::Graph::Storage storage;
	pod::Graph graph;
	graph.storage = &storage;
	uf::graph::load( graph, source, metadata );
	graph.storage = NULL;
	return graph.name != source ? graph.name : uf::stl::string();
#endif
}
