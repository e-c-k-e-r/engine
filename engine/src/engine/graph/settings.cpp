// a graph's settings: its description's keys as properties (uf::property), read as it is loaded, written back into what an export reads it again with
#include <uf/engine/graph/graph.h>
#include <uf/engine/description/description.h>

namespace {
	// what a toggle may be
	const ext::json::Value& toggles() {
		static const ext::json::Value values = []{ ext::json::Value v; v.emplace_back( false ); v.emplace_back( true ); v.emplace_back( "auto" ); return v; }();
		return values;
	}
}

const uf::property::Table& pod::Graph::Settings::properties() {
	using Self = pod::Graph::Settings;
	using Cull = uf::renderer::Cull;
	using Filter = uf::renderer::TextureFilter;
	static const auto table = uf::property::table<Self>( "graph", {
		UF_PROPERTY( renderer.invert, "renderer.invert", "its faces wind clockwise (as a front face of auto says)" ).effects( REDRAW ),
		UF_PROPERTY( renderer.frontFace, "renderer.front face", "which way its front faces wind (auto: as invert says)" ).named( { { "auto", AUTO }, { "cw", CW }, { "ccw", CCW } } ).effects( REDRAW ),
		UF_PROPERTY( renderer.cull, "renderer.cull mode", "which of its faces are not drawn (a material that culls none: none)" ).named( { { "back", (int64_t) Cull::BACK }, { "front", (int64_t) Cull::FRONT }, { "none", (int64_t) Cull::NONE }, { "both", (int64_t) Cull::BOTH } } ).effects( REDRAW ),
		UF_PROPERTY( renderer.skinned, "renderer.skinned", "its skins move its meshes (it is animated)" ).effects( REDRAW | SKIN | WAKE ),
		UF_PROPERTY( renderer.separate, "renderer.separate", "each of its meshes drawn alone, not instanced" ).effects( REDRAW ),
		UF_PROPERTY( renderer.render, "renderer.render", "its meshes are drawn" ).effects( REDRAW ),
		UF_PROPERTY( renderer.sharedSkins, "renderer.shared skins", "its skinned meshes draw from one skin's joints" ).effects( REDRAW ),
		UF_PROPERTY( renderer.filter, "renderer.filter", "how an image is sampled that its tag says nothing of (as it is loaded)" ).named( { { "linear", (int64_t) Filter::LINEAR }, { "nearest", (int64_t) Filter::NEAREST } } ),
		UF_PROPERTY( renderer.strips, "renderer.strips", "a saved graph's meshes read as strips where the renderer draws them (as it is loaded)" ),
		UF_PROPERTY( renderer.minified, "renderer.minified", "a saved graph's meshes read minified where the renderer draws them (as it is loaded)" ),
		UF_PROPERTY( renderer.minifyNormals, "minify.normals", "a minified mesh keeps its normals" ),
		UF_PROPERTY( renderer.flipTextures, "renderer.flip textures", "its images flipped as its importer reads them" ),
		UF_PROPERTY( renderer.atlas, "renderer.atlas", "its images put in an atlas as its importer reads them" ),
		UF_PROPERTY( renderer.alphaMode, "renderer.alpha mode", "its materials' blending, over what its importer reads (opaque, blend, mask)" ),
		UF_PROPERTY( shaders.vertex, "shaders.vertex", "its vertex shader (skinned. and instanced. put before its vert as it is drawn)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.geometry, "shaders.geometry", "its geometry shader (none: none)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.fragment, "shaders.fragment", "its fragment shader (none: deferred's, or forward's for what is blended)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.depth, "shaders.depth.fragment", "its shadow maps' fragment shader" ).was( "shaders.depth.fragmment" ).effects( REDRAW ),
		UF_PROPERTY( shaders.culling, "shaders.culling.compute", "what culls its draws (none: the renderer's)" ).effects( REDRAW ),
		UF_PROPERTY( shaders.skinning, "shaders.skinning.compute", "what skins its meshes for ray tracing" ).effects( REDRAW ),
		UF_PROPERTY( animations.said.animation, "animations.animation", "what it plays" ).effects( ANIMATE ),
		UF_PROPERTY( animations.said.speed, "animations.speed", "how fast it plays it" ).effects( ANIMATE ),
		UF_PROPERTY( ik, "ik", "its IK chains: name, joints (each the child of the one before), pole, sole, limits by joint" ).effects( RIG ),
		UF_PROPERTY( springs, "springs", "its spring bones: bone, axes, length, gravity, yaw, pitch, along, limits, base, colliders" ).effects( RIG ),
		UF_PROPERTY( springChains, "springChains", "its chains of spring bones: name, bones, stiffness, drag, gravity, radius, colliders" ).effects( RIG ),
		UF_PROPERTY( colliders, "colliders", "what its spring bones are kept out of: name, node, shape (sphere, capsule), offset, tail, radius, inside" ).effects( RIG ),
		UF_PROPERTY( rules, "rig.rules", "where each of its animations has a chain on the ground, by animation: chain, type, start, peak, tail, end" ).effects( RIG ),
		UF_PROPERTY( ground, "rig.ground", "its feet on uneven ground: feet (chains), probe, margin, rate, floor, align, lock, body" ).effects( RIG ),
		UF_PROPERTY( ragdoll, "ragdoll", "its ragdoll (as it is made): bodies, constraints, hulls, animation, time, selfCollide, collide" ),
		UF_PROPERTY( physics, "physics", "a skinned, meshed node's physics where its tag says none (ragdoll: a ragdoll)" ),
		UF_PROPERTY( debug.drawArmature, "debug.draw.armature", "its bones are drawn" ).effects( WAKE ),
		UF_PROPERTY( debug.simple, "debug.simple", "only its world keeps its mesh (as its nodes are made)" ),
		UF_PROPERTY( debug.still, "debug.static", "its lights are left alone by it (as its nodes are made)" ),
		UF_PROPERTY( debug.stats, "debug.print.stats", "what it holds is printed as it is loaded" ),
		UF_PROPERTY( debug.tree, "debug.print.tree", "its nodes are printed as it is loaded" ),
		UF_PROPERTY( lights.lightmap, "lights.lightmap", "its baked lightmaps are drawn (auto: unless older than it; as it is loaded)" ).among( ::toggles() ),
		UF_PROPERTY( lights.scale, "lights.scale", "how bright the lights it makes are, of its importer's" ).min( 0 ),
		UF_PROPERTY( lights.shadows, "lights.shadows", "the lights it makes cast shadows" ),
		UF_PROPERTY( lights.bias, "lights.bias", "the lights it makes' shadow bias (not said: their own)" ),
		UF_PROPERTY( lights.sun.scale, "lights.sun.scale", "how bright its sun is" ).min( 0 ),
		UF_PROPERTY( lights.sun.shadows, "lights.sun.shadows", "its sun casts shadows" ),
		UF_PROPERTY( lights.sun.resolution, "lights.sun.resolution", "its sun's shadow maps' size" ),
		UF_PROPERTY( lights.sun.cascades, "lights.sun.cascades", "its sun's shadow cascades, metres from the eye (none: the light's own)" ),
		UF_PROPERTY( baking.enabled, "baking.enabled", "it is baked (unless its lightmaps were read): what draws it draws into a bake" ).effects( BAKE ),
		UF_PROPERTY( ambientFollow, "ambient.follow", "each of its meshed nodes is given the light of its place as it moves (as they are made)" ),
		UF_PROPERTY( grid.size, "grid.size", "the grid it is cut by, cells along x, y and z: each a lightmap and a draw of its own as it is imported, and a region (0: none; as it is loaded)" ),
		UF_PROPERTY( key, "key", "what the names it puts in its storage begin with" ),
		UF_PROPERTY( player, "player", "the player's file it puts at its info_player_start when the scene has none (none: the scene's player.json, else the stock one)" ),
		UF_PROPERTY( stream.said.enabled, "stream.enabled", "its meshes and images streamed in as they are near (auto: where the renderer streams; as it is loaded)" ).among( ::toggles() ),
		UF_PROPERTY( stream.said.textures, "stream.textures", "its images streamed" ),
		UF_PROPERTY( stream.said.texturesPerReload, "stream.textures per reload", "how many images a reload starts reading (0: all)" ).min( 0 ),
		UF_PROPERTY( stream.said.detail, "stream.detail", "an image drawn only far off is read halved" ),
		UF_PROPERTY( stream.said.detailPerReload, "stream.detail per reload", "how many images a reload reads halved or whole again" ).min( 0 ),
		UF_PROPERTY( stream.said.animations, "stream.animations", "its animations read as they are played" ),
		UF_PROPERTY( stream.said.radius, "stream.radius", "how near what is streamed in is, metres (0: none is)" ).min( 0 ),
		UF_PROPERTY( stream.said.every, "stream.every", "how often what is near is looked at again, seconds" ).min( 0 ),
	} );
	return table;
}

void uf::graph::loadSettings( pod::Graph& graph ) {
	auto& settings = graph.settings;
	const auto& table = pod::Graph::Settings::properties();
	for ( const auto& property : table.properties ) uf::property::set( table, &settings, property.name, ext::json::null() ); // (what it does not say: its default)
	uf::property::load( table, &settings, graph.metadata );
	// (a grid of one number: as many cells along each)
	if ( graph.metadata.contains( "grid" ) && ext::json::isObject( graph.metadata["grid"] ) && graph.metadata["grid"].contains( "size" ) && graph.metadata["grid"]["size"].is<size_t>() ) {
		const uint32_t d = graph.metadata["grid"]["size"].as<uint32_t>( 0 );
		settings.grid.size = { d, d, d };
	}
	settings.root = graph.metadata.contains( "root" ) && graph.metadata["root"].is<uf::stl::string>() ? graph.metadata["root"].as<uf::stl::string>() : uf::stl::string();
	settings.placed = graph.metadata.contains( "placed" ) && graph.metadata["placed"].is<uf::stl::string>() ? graph.metadata["placed"].as<uf::stl::string>() : uf::stl::string();
	settings.baking.active = false; // (until it is processed: what it has may say otherwise, uf::graph::process)
	settings.lights.lightmapped = false;
	graph.rig.stale = true;
}
void uf::graph::saveSettings( const pod::Graph& graph, ext::json::Value& into, const ext::json::Value& from ) {
	const auto& table = pod::Graph::Settings::properties();
	pod::Graph::Settings said;
	uf::property::load( table, &said, from );
	uf::property::saveChanges( table, &graph.settings, &said, into );
}
ext::json::Value uf::graph::descriptionOf( uf::Object& entity ) {
	ext::json::Value out = ext::json::object();
	if ( const auto* made = uf::description::madeOf( entity ) ) out = uf::description::under( made->layers(), "graph" );
	if ( entity.hasComponent<pod::Graph>() ) {
		const auto& graph = entity.getComponent<pod::Graph>();
		uf::graph::saveSettings( graph, out, graph.metadata );
		if ( graph.made.nav.baked && !graph.made.nav.mesh.empty() ) out["nav"]["mesh"] = graph.made.nav.mesh; // (what its import does not make: kept by its export)
	}
	return out;
}

const uf::property::Table& uf::graph::Exporter::properties() {
	using Self = uf::graph::Exporter;
	static const auto table = uf::property::table<Self>( "exporter", {
		UF_PROPERTY( pack, "exporter.pack", "it is written as one file, <name>.pack beside its source" ),
		UF_PROPERTY( materials, "exporter.materials", "each material is in it, or apart: a pack of its own under its root, by its name, which it refers to" ).among( { "inside", "apart" } ),
		UF_PROPERTY( materialsRoot, "exporter.materials root", "where its materials are written apart" ),
		UF_PROPERTY( target, "exporter.target", "whose variants it has: both, the PC's (no Dreamcast images or sounds), the Dreamcast's (its images only as the Dreamcast's)" ).among( { "both", "pc", "dreamcast" } ),
		UF_PROPERTY( encoding, "exporter.encoding", "what its JSON is written as: json, bson, cbor, msgpack, ubjson... (auto: the engine's)" ),
		UF_PROPERTY( compression, "exporter.compression", "what it is compressed with (auto: the engine's, none: not)" ),
		UF_PROPERTY( pretty, "exporter.pretty", "its JSON is indented" ),
		UF_PROPERTY( quantize, "exporter.quantize", "its numbers are quantized" ),
		UF_PROPERTY( precision, "exporter.precision", "places its numbers keep (0: all)" ),
		UF_PROPERTY( combined, "exporter.combined", "its buffers are one file" ),
		UF_PROPERTY( strips, "exporter.strips", "a mesh's draws are written as strips too (what the PVR draws)" ),
	} );
	return table;
}
const uf::property::Table& uf::graph::Exporter::ofGraph() {
	using Self = uf::graph::Exporter;
	static const auto table = []{
		auto t = properties();
		t.name = "exporter";
		for ( auto&& property : {
			UF_PROPERTY( enabled, "exporter.enabled", "it is exported as its import ends" ),
			UF_PROPERTY( path, "exporter.path", "where it is exported (none: beside its source)" ),
			UF_PROPERTY( into, "exporter.into", "a folder in a pack being made it is exported into (a scene's one file)" ),
		} ) t.properties.emplace_back( property );
		return t;
	}();
	return table;
}
uf::graph::Exporter uf::graph::exporterOf( const ext::json::Value& description ) {
	uf::graph::Exporter exporter;
	if ( !ext::json::isObject( description ) || !description.contains( "exporter" ) || !ext::json::isObject( description["exporter"] ) ) return exporter;
	const auto& said = description["exporter"];
	if ( said.contains( "compression" ) && said["compression"].is<bool>() ) {
		ext::json::Value upgraded; upgraded["exporter"] = said; // (a compression of true or false: the engine's, or none)
		upgraded["exporter"]["compression"] = said["compression"].as<bool>() ? "auto" : "none";
		uf::property::load( uf::graph::Exporter::ofGraph(), &exporter, upgraded );
	} else uf::property::load( uf::graph::Exporter::ofGraph(), &exporter, description );
	if ( said.contains( "given" ) ) exporter.given = said["given"];
	return exporter;
}
const uf::property::Table& pod::Graph::Importer::properties() {
	using Self = pod::Graph::Importer;
	static const auto table = uf::property::table<Self>( "importer", {
		UF_PROPERTY( unwrap, "exporter.unwrap", "its meshes laid out for its lightmaps: all (true), none (false), or those its meshes.<id>.unwrap says" ).named( { { "none", NONE }, { "all", ALL }, { "meshes", MESHES }, { "tagged", MESHES } } ),
		UF_PROPERTY( optimize.enabled, "exporter.optimize.enabled", "its meshes are optimized (meshopt; each mesh's meshes.<id>.optimize over it)" ).was( "exporter.optimize" ),
		UF_PROPERTY( optimize.level, "exporter.optimize.level", "how far its meshes are optimized" ),
		UF_PROPERTY( optimize.simplify, "exporter.optimize.simplify", "what a simplified mesh keeps of its triangles (1: all)" ).range( 0, 1 ),
		UF_PROPERTY( optimize.print, "exporter.optimize.print", "what it made of them is printed" ),
		UF_PROPERTY( optimize.indicesOnly, "exporter.optimize.indicesOnly", "only their indices are optimized" ),
		UF_PROPERTY( optimize.lods, "exporter.optimize.lods", "their levels of detail are made" ),
		UF_PROPERTY( unwrapper, "baking.unwrapper", "what lays its lightmaps out: xatlas (where it is built), else the engine's" ),
		UF_PROPERTY( page, "baking.resolution", "a lightmap page's texels a side as it is laid out (0: 2048, xatlas's own)" ),
		UF_PROPERTY( unwrapping.padding, "baking.unwrap.padding", "texels between its charts (the engine's)" ),
		UF_PROPERTY( unwrapping.texelsPerUnit, "baking.unwrap.texelsPerUnit", "texels a unit (0: the most that fit the page)" ),
		UF_PROPERTY( unwrapping.angle, "baking.unwrap.angle", "the crease a chart ends at, degrees" ),
		UF_PROPERTY( xatlas.useInputMeshUvs, "baking.settings.useInputMeshUvs", "xatlas's" ),
		UF_PROPERTY( xatlas.maxIterations, "baking.settings.maxIterations", "xatlas's" ),
		UF_PROPERTY( xatlas.maxChartSize, "baking.settings.maxChartSize", "xatlas's" ),
		UF_PROPERTY( xatlas.padding, "baking.settings.padding", "xatlas's" ),
		UF_PROPERTY( xatlas.texelsPerUnit, "baking.settings.texelsPerUnit", "xatlas's" ),
		UF_PROPERTY( xatlas.bilinear, "baking.settings.bilinear", "xatlas's" ),
		UF_PROPERTY( xatlas.blockAlign, "baking.settings.blockAlign", "xatlas's" ),
		UF_PROPERTY( xatlas.bruteForce, "baking.settings.bruteForce", "xatlas's" ),
		UF_PROPERTY( xatlas.createImage, "baking.settings.createImage", "xatlas's" ),
		UF_PROPERTY( xatlas.rotateChartsToAxis, "baking.settings.rotateChartsToAxis", "xatlas's" ),
		UF_PROPERTY( xatlas.rotateCharts, "baking.settings.rotateCharts", "xatlas's" ),
		UF_PROPERTY( sanitizer.windingOrder, "sanitizer.winding order", "its faces' winding is made one (glTF)" ),
		UF_PROPERTY( sanitizer.normals, "sanitizer.normals", "its normals are made again (glTF)" ),
		UF_PROPERTY( sanitizer.tangents, "sanitizer.tangents", "its tangents are made again (glTF)" ),
		UF_PROPERTY( grid.epsilon, "grid.epsilon", "how near a vertex is to a cell's side to be on it, as its meshes are cut by its grid" ),
		UF_PROPERTY( grid.print, "grid.print", "what its grid cut is printed" ),
		UF_PROPERTY( grid.clip, "grid.clip", "its triangles are clipped to its cells" ),
		UF_PROPERTY( grid.cleanup, "grid.cleanup", "what its cut leaves empty is taken out" ),
		UF_PROPERTY( print.images, "debug.print.images", "its images are printed as they are read (glTF)" ),
		UF_PROPERTY( print.samplers, "debug.print.samplers", "its samplers are printed" ),
		UF_PROPERTY( print.textures, "debug.print.textures", "its textures are printed" ),
		UF_PROPERTY( print.materials, "debug.print.materials", "its materials are printed" ),
		UF_PROPERTY( print.meshes, "debug.print.meshes", "its meshes are printed" ),
		UF_PROPERTY( print.skins, "debug.print.skins", "its skins are printed" ),
		UF_PROPERTY( print.animations, "debug.print.animations", "its animations are printed" ),
		UF_PROPERTY( print.lights, "debug.print.lights", "its lights are printed" ),
		UF_PROPERTY( parented, "debug.parent node transforms", "a mesh is laid out where its node's parents put it" ),
		UF_PROPERTY( parts.materials, "materials", "what it says of its materials over what its importer made, by ID" ),
		UF_PROPERTY( parts.meshes, "meshes", "what it says of its meshes (unwrap, optimize, lightmap scale, grid), by ID" ),
		UF_PROPERTY( parts.images, "images", "what it says of its images (filter), by ID" ),
		UF_PROPERTY( parts.tags, "tags", "an older description's, by name: read as its parts' deltas by ID once it is loaded" ),
		UF_PROPERTY( valve.lod, "valve.lod", "a model's level of detail" ),
		UF_PROPERTY( valve.scale, "valve.scale", "a model's scale (not said: the game's)" ),
		UF_PROPERTY( valve.body, "valve.body", "a model's body group" ),
		UF_PROPERTY( valve.skin, "valve.skin", "a model's skin" ),
		UF_PROPERTY( valve.animations, "valve.animations", "a model's sequences are its animations: all (true), or a name or a list of them" ),
		UF_PROPERTY( valve.sequences, "valve.sequences", "the sequences of a model that are its animations (as valve.animations names them; a ragdoll's own too)" ),
		UF_PROPERTY( valve.chunkTriangles, "valve.chunks.triangles", "a map's world chunk's triangles at most" ),
		UF_PROPERTY( valve.chunkMetres, "valve.chunks.metres", "a map's world chunk's size at most, metres" ),
		UF_PROPERTY( dark.idle, "dark.creatures.idle", "a creature stands as its idle motion has it" ),
	} );
	return table;
}
pod::Graph::Importer uf::graph::importerOf( const ext::json::Value& description ) {
	pod::Graph::Importer importer;
	if ( !ext::json::isObject( description ) ) return importer;
	uf::property::load( pod::Graph::Importer::properties(), &importer, description );
	// what may be said more than one way, as the table holds it: an `exporter.optimize` of how (an object) is on; a page's size as the baker's [ width, height ];
	// `valve.animations` as a name or a list of them (its sequences)
	static const ext::json::Value none;
	const auto at = []( const ext::json::Value& json, const char* key ) -> const ext::json::Value& { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; };
	const auto& optimize = at( at( description, "exporter" ), "optimize" );
	if ( ext::json::isObject( optimize ) && !optimize.contains( "enabled" ) ) importer.optimize.enabled = true;
	if ( const auto& resolution = at( at( description, "baking" ), "resolution" ); ext::json::isArray( resolution ) && !resolution.empty() ) importer.page = resolution[0].as<uint32_t>( 0 );
	const auto& animations = at( at( description, "valve" ), "animations" );
	if ( animations.is<uf::stl::string>() ) importer.valve.sequences = { animations.as<uf::stl::string>() };
	else if ( ext::json::isArray( animations ) ) ext::json::forEach( animations, [&]( const ext::json::Value& name ) { if ( name.is<uf::stl::string>() ) importer.valve.sequences.emplace_back( name.as<uf::stl::string>() ); } );
	return importer;
}
