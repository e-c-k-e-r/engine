// a graph's settings: its description's keys as properties (uf::property), read as it is loaded, written back into what an export reads it again with
#include <uf/engine/graph/graph.h>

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
	if ( entity.hasComponent<uf::Serializer>() ) {
		const ext::json::Value& metadata = entity.getComponent<uf::Serializer>();
		if ( metadata.contains( "graph" ) && ext::json::isObject( metadata["graph"] ) ) out = metadata["graph"];
	}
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
uf::graph::Exporter uf::graph::exporterOf( const ext::json::Value& description ) {
	uf::graph::Exporter exporter;
	if ( !ext::json::isObject( description ) || !description.contains( "exporter" ) || !ext::json::isObject( description["exporter"] ) ) return exporter;
	const auto& said = description["exporter"];
	if ( said.contains( "compression" ) && said["compression"].is<bool>() ) {
		ext::json::Value upgraded; upgraded["exporter"] = said; // (a compression of true or false: the engine's, or none)
		upgraded["exporter"]["compression"] = said["compression"].as<bool>() ? "auto" : "none";
		uf::property::load( uf::graph::Exporter::properties(), &exporter, upgraded );
	} else uf::property::load( uf::graph::Exporter::properties(), &exporter, description );
	if ( said.contains( "enabled" ) ) exporter.enabled = said["enabled"].as<bool>( false );
	if ( said.contains( "path" ) && said["path"].is<uf::stl::string>() ) exporter.path = said["path"].as<uf::stl::string>();
	if ( said.contains( "into" ) && said["into"].is<uf::stl::string>() ) exporter.into = said["into"].as<uf::stl::string>();
	if ( said.contains( "given" ) ) exporter.given = said["given"];
	return exporter;
}
pod::Graph::Importer uf::graph::importerOf( const ext::json::Value& description ) {
	pod::Graph::Importer importer;
	if ( !ext::json::isObject( description ) ) return importer;
	// (a const index of a key that is not there asserts: none when it is not)
	static const ext::json::Value none;
	const auto at = []( const ext::json::Value& json, const char* key ) -> const ext::json::Value& { return ext::json::isObject( json ) && json.contains( key ) ? json[key] : none; };
	const auto& exporter = at( description, "exporter" );
	// `unwrap`: true all of its meshes, false none, else those its `meshes.<id>.unwrap` says ("meshes", "tagged", or not said)
	if ( const auto& unwrap = at( exporter, "unwrap" ); unwrap.is<bool>() ) importer.unwrap = unwrap.as<bool>() ? pod::Graph::Importer::ALL : pod::Graph::Importer::NONE;
	// `optimize`: true, or how (an object); false or a string ("tagged"): only those its `meshes.<id>.optimize` says
	if ( const auto& optimize = at( exporter, "optimize" ); ext::json::isObject( optimize ) || ( optimize.is<bool>() && optimize.as<bool>() ) ) {
		auto& o = importer.optimize;
		o.enabled = true;
		if ( ext::json::isObject( optimize ) ) {
			o.level = at( optimize, "level" ).as( o.level );
			o.simplify = at( optimize, "simplify" ).as( o.simplify );
			o.print = at( optimize, "print" ).as( o.print );
			o.indicesOnly = at( optimize, "indicesOnly" ).as( o.indicesOnly );
			o.lods = at( optimize, "lods" ).as( o.lods );
		}
	}
	const auto& baking = at( description, "baking" );
	importer.unwrapper = at( baking, "unwrapper" ).as<uf::stl::string>( "" );
	// (a page's size: a number, or the baker's [ width, height ])
	if ( const auto& resolution = at( baking, "resolution" ); ext::json::isArray( resolution ) && !resolution.empty() ) importer.page = resolution[0].as<uint32_t>( 0 );
	else importer.page = resolution.as<uint32_t>( 0 );
	const auto& unwrap = at( baking, "unwrap" );
	importer.unwrapping.padding = at( unwrap, "padding" ).as( importer.unwrapping.padding );
	importer.unwrapping.texelsPerUnit = at( unwrap, "texelsPerUnit" ).as( importer.unwrapping.texelsPerUnit );
	importer.unwrapping.angle = at( unwrap, "angle" ).as( importer.unwrapping.angle );
	auto& x = importer.xatlas;
	const auto& xatlas = at( baking, "settings" );
	x.useInputMeshUvs = at( xatlas, "useInputMeshUvs" ).as( x.useInputMeshUvs );
	x.maxIterations = at( xatlas, "maxIterations" ).as( x.maxIterations );
	x.maxChartSize = at( xatlas, "maxChartSize" ).as( x.maxChartSize );
	x.padding = at( xatlas, "padding" ).as( x.padding );
	x.texelsPerUnit = at( xatlas, "texelsPerUnit" ).as( x.texelsPerUnit );
	x.bilinear = at( xatlas, "bilinear" ).as( x.bilinear );
	x.blockAlign = at( xatlas, "blockAlign" ).as( x.blockAlign );
	x.bruteForce = at( xatlas, "bruteForce" ).as( x.bruteForce );
	x.createImage = at( xatlas, "createImage" ).as( x.createImage );
	x.rotateChartsToAxis = at( xatlas, "rotateChartsToAxis" ).as( x.rotateChartsToAxis );
	x.rotateCharts = at( xatlas, "rotateCharts" ).as( x.rotateCharts );
	const auto& sanitizer = at( description, "sanitizer" );
	importer.sanitizer.windingOrder = at( sanitizer, "winding order" ).as( importer.sanitizer.windingOrder );
	importer.sanitizer.normals = at( sanitizer, "normals" ).as( importer.sanitizer.normals );
	importer.sanitizer.tangents = at( sanitizer, "tangents" ).as( importer.sanitizer.tangents );
	const auto& grid = at( description, "grid" );
	importer.grid.epsilon = at( grid, "epsilon" ).as( importer.grid.epsilon );
	importer.grid.print = at( grid, "print" ).as( importer.grid.print );
	importer.grid.clip = at( grid, "clip" ).as( importer.grid.clip );
	importer.grid.cleanup = at( grid, "cleanup" ).as( importer.grid.cleanup );
	const auto& debug = at( description, "debug" );
	const auto& print = at( debug, "print" );
	auto& p = importer.print;
	p.images = at( print, "images" ).as( p.images ); p.samplers = at( print, "samplers" ).as( p.samplers ); p.textures = at( print, "textures" ).as( p.textures );
	p.materials = at( print, "materials" ).as( p.materials ); p.meshes = at( print, "meshes" ).as( p.meshes ); p.skins = at( print, "skins" ).as( p.skins );
	p.animations = at( print, "animations" ).as( p.animations ); p.lights = at( print, "lights" ).as( p.lights );
	importer.parented = at( debug, "parent node transforms" ).as( importer.parented );
	const auto& valve = at( description, "valve" );
	auto& v = importer.valve;
	v.lod = at( valve, "lod" ).as( v.lod );
	v.scale = at( valve, "scale" ).as( v.scale );
	v.body = at( valve, "body" ).as( v.body );
	v.skin = at( valve, "skin" ).as( v.skin );
	// (its sequences: true all, a name, or a list of them)
	if ( const auto& animations = at( valve, "animations" ); animations.is<bool>() ) v.animations = animations.as<bool>();
	else if ( animations.is<uf::stl::string>() ) v.sequences.emplace_back( animations.as<uf::stl::string>() );
	else if ( ext::json::isArray( animations ) ) ext::json::forEach( animations, [&]( const ext::json::Value& name ) { if ( name.is<uf::stl::string>() ) v.sequences.emplace_back( name.as<uf::stl::string>() ); } );
	const auto& chunks = at( valve, "chunks" );
	v.chunkTriangles = at( chunks, "triangles" ).as( v.chunkTriangles );
	v.chunkMetres = at( chunks, "metres" ).as( v.chunkMetres );
	importer.dark.idle = at( at( at( description, "dark" ), "creatures" ), "idle" ).as( importer.dark.idle );
	return importer;
}
