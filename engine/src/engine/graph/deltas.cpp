// what a graph's description says of its parts over what its importer made of them: deltas by ID (a part's place in its graph's list), and what said it
// before by a name (tags) read as them
#include <uf/engine/graph/graph.h>
#include <uf/utils/string/ext.h>

#include <algorithm>

namespace {
	const ext::json::Value& none() { static const ext::json::Value value; return value; }
	// a member, none when it is not there (a const index of a key that is not there asserts)
	const ext::json::Value& at( const ext::json::Value& json, const char* key ) { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : ::none(); }
	const char* const BLOCKS[] = { "nodes", "materials", "meshes", "images" };
	uf::stl::string idOf( size_t index ) { return FMT_FORMAT( "{}", index ); }
	// a texture of a material as a delta says it: its index, or a texture's key (its texture's image)
	void textureOf( int32_t& index, const ext::json::Value& said, const pod::Graph::Storage& storage ) {
		if ( said.is<uf::stl::string>() ) {
			const auto found = storage.textures.map.find( said.as<uf::stl::string>() );
			if ( found != storage.textures.map.end() ) index = found->second.index;
		} else index = said.as( index );
	}
}

const ext::json::Value& uf::graph::deltaOf( const pod::Graph& graph, const char* block, int32_t id ) {
	const auto& said = ::at( graph.metadata, block );
	if ( id < 0 || !ext::json::isObject( said ) ) return ::none();
	const auto key = ::idOf( id );
	return said.contains( key ) ? said[key] : ::none();
}

ext::json::Value uf::graph::deltasOfTags( const pod::Graph& graph, const ext::json::Value& tags, uf::stl::vector<uf::stl::string>* notes ) {
	ext::json::Value out = ext::json::object();
	const auto note = [&]( const uf::stl::string& text ) { if ( notes ) notes->emplace_back( text ); };
	ext::json::forEach( tags, [&]( const uf::stl::string& name, const ext::json::Value& tag ) {
		if ( uf::string::isRegex( name ) ) return note( FMT_FORMAT( "tags.{}: a pattern, no longer read (say it of each by its ID)", name ) );
		if ( !ext::json::isObject( tag ) ) return;
		// what it says of a node (as its entity's description says it), a material, an image, a mesh
		ext::json::Value node = ext::json::object(), mesh = ext::json::object(), image = ext::json::object();
		const ext::json::Value& material = ::at( tag, "material" );
		for ( const char* key : { "ignore", "static", "transform" } ) if ( !ext::json::isNull( ::at( tag, key ) ) ) node[key] = ::at( tag, key );
		if ( ext::json::isObject( ::at( tag, "metadata" ) ) ) node["metadata"] = ::at( tag, "metadata" );
		for ( const char* key : { "physics", "light", "grid" } ) if ( !ext::json::isNull( ::at( tag, key ) ) ) node["metadata"][key] = ::at( tag, key );
		const std::pair<const char*, const char*> meshKeys[] = { { "grid", "grid" }, { "unwrap mesh", "unwrap" }, { "lightmap scale", "lightmap scale" }, { "optimize mesh", "optimize" } };
		for ( const auto& [ from, to ] : meshKeys ) if ( !ext::json::isNull( ::at( tag, from ) ) ) mesh[to] = ::at( tag, from );
		if ( ::at( ::at( tag, "renderer" ), "filter" ).is<uf::stl::string>() ) image["filter"] = ::at( ::at( tag, "renderer" ), "filter" );
		ext::json::forEach( tag, [&]( const uf::stl::string& key, const ext::json::Value& ) {
			static const char* const read[] = { "ignore", "static", "transform", "metadata", "physics", "light", "grid", "unwrap mesh", "lightmap scale", "optimize mesh", "renderer", "material" };
			if ( std::find_if( std::begin( read ), std::end( read ), [&]( const char* k ) { return key == k; } ) == std::end( read ) ) note( FMT_FORMAT( "tags.{}.{}: no longer read", name, key ) );
		});

		bool applied = false;
		if ( !node.empty() ) for ( size_t i = 0; i < graph.nodes.size(); ++i ) if ( graph.nodes[i].name == name ) { out["nodes"][::idOf( i )] = node; applied = true; }
		if ( ext::json::isObject( material ) ) for ( size_t i = 0; i < graph.materials.size(); ++i ) if ( graph.materials[i] == name ) { out["materials"][::idOf( i )] = material; applied = true; }
		if ( !image.empty() ) for ( size_t i = 0; i < graph.images.size(); ++i ) if ( graph.images[i] == name ) { out["images"][::idOf( i )] = image; applied = true; }
		if ( !mesh.empty() ) for ( size_t i = 0; i < graph.meshes.size(); ++i ) if ( graph.meshes[i] == name ) { out["meshes"][::idOf( i )] = mesh; applied = true; }
		if ( !applied ) note( FMT_FORMAT( "tags.{}: names nothing it says something of", name ) );
	});
	return out;
}

void uf::graph::upgrade( pod::Graph& graph ) {
	auto& metadata = graph.metadata;
	if ( metadata.contains( "tags" ) && !ext::json::isNull( metadata["tags"] ) ) {
		uf::stl::vector<uf::stl::string> notes;
		const auto converted = uf::graph::deltasOfTags( graph, metadata["tags"], &notes );
		for ( const char* block : ::BLOCKS ) ext::json::forEach( ::at( converted, block ), [&]( const uf::stl::string& id, const ext::json::Value& delta ) {
			ext::json::Value merged = delta;
			ext::json::overlay( merged, ::at( ::at( metadata, block ), id.c_str() ) ); // (what it says by ID wins)
			metadata[block][id] = merged;
		});
		UF_MSG_WARNING( "{}: its description's tags are read as its parts' deltas by ID (`nodes`, `materials`, `meshes`, `images`): save it again in the editor (`editor save`) to write them so", graph.name );
		for ( const auto& text : notes ) UF_MSG_WARNING( "{}: {}", graph.name, text );
		metadata.erase( "tags" );
	}
	// a map's export from before its importer said its world: what its importer says of it now (a Source or a Dark graph's: what its importer made says so)
	const bool map = ext::json::isObject( ::at( metadata, "valve" ) ) || ext::json::isObject( ::at( metadata, "dark" ) ) || !graph.made.models.empty() || !graph.made.lightmaps.empty();
	if ( map ) {
		for ( size_t i = 0; i < graph.nodes.size(); ++i ) {
			auto& node = graph.nodes[i];
			if ( node.name != "worldspawn" || ext::json::isObject( ::at( node.metadata, "physics" ) ) ) continue;
			if ( ext::json::isObject( ::at( ::at( uf::graph::deltaOf( graph, "nodes", (int32_t) i ), "metadata" ), "physics" ) ) ) continue;
			uf::graph::describeWorld( node );
			UF_MSG_WARNING( "{}: exported before its importer said its world's body: export it again", graph.name );
		}
	}
}

void uf::graph::applyMaterial( pod::Material& material, const ext::json::Value& delta, const pod::Graph::Storage& storage ) {
	if ( !ext::json::isObject( delta ) ) return;
	const auto& said = [&]( const char* key ) -> const ext::json::Value& { return ::at( delta, key ); };
	material.colorBase = uf::vector::decode( said( "base" ), material.colorBase );
	material.colorEmissive = uf::vector::decode( said( "emissive" ), material.colorEmissive );
	material.factorAbsorption = uf::vector::decode( said( "absorption" ), material.factorAbsorption );
	material.factorMetallic = said( "fMetallic" ).as( material.factorMetallic );
	material.factorRoughness = said( "fRoughness" ).as( material.factorRoughness );
	material.factorOcclusion = said( "fOcclusion" ).as( material.factorOcclusion );
	material.factorAlphaCutoff = said( "fAlphaCutoff" ).as( material.factorAlphaCutoff );
	material.factorTransmission = said( "fTransmission" ).as( material.factorTransmission );
	material.factorIor = said( "fIor" ).as( material.factorIor );
	material.factorThickness = said( "fThickness" ).as( material.factorThickness );
	material.indexTransmission = said( "iTransmission" ).as( material.indexTransmission );
	::textureOf( material.indexAlbedo, said( "iAlbedo" ), storage );
	::textureOf( material.indexNormal, said( "iNormal" ), storage );
	::textureOf( material.indexEmissive, said( "iEmissive" ), storage );
	::textureOf( material.indexOcclusion, said( "iOcclusion" ), storage );
	::textureOf( material.indexMetallicRoughness, said( "iMetallicRoughness" ), storage );
	if ( said( "modeAlpha" ).is<uf::stl::string>() ) {
		const auto mode = uf::string::lowercase( said( "modeAlpha" ).as<uf::stl::string>() );
		if ( mode == "opaque" ) material.modeAlpha = pod::Material::AlphaMode::OPAQUE;
		else if ( mode == "blend" ) material.modeAlpha = pod::Material::AlphaMode::BLEND;
		else if ( mode == "mask" ) material.modeAlpha = pod::Material::AlphaMode::MASK;
		else if ( mode == "emissive" ) material.modeAlpha = pod::Material::AlphaMode::EMISSIVE;
		else if ( mode == "additive" ) material.modeAlpha = pod::Material::AlphaMode::ADDITIVE;
		else UF_MSG_WARNING( "Invalid AlphaMode enum string specified: {}", mode );
	} else material.modeAlpha = said( "modeAlpha" ).as( material.modeAlpha );
}

void uf::graph::describeWorld( pod::Node& node ) {
	auto& physics = node.metadata["physics"];
	physics = ext::json::object();
	physics["type"] = "mesh";
	physics["mass"] = 0;
}
