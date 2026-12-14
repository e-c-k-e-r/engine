#include <uf/engine/procgen/shapes.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/utils/io/file.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>
#include <cmath>

// a graph of shapes said in JSON (*.shapes): boxes, ramps, stairs, planes and spheres, each a node named for the tags that match it (its physics), with a material (a colour, a texture, how its alpha is)
// a file that is lightmapped (`lightmap`) has each face its own place in one lightmap, packed by the reader itself: the same st wherever it is read (no unwrap on the Dreamcast); faces are cut into pieces of `tessellate` metres or less
namespace {
	typedef uf::Meshlet_T<uf::graph::mesh::Skinned, uint32_t> Meshlet;
	typedef pod::Vector3f V;

	// a face: a to b along its texture's u, a to d along its v, counter-clockwise seen from outside (a triangle has c == d)
	struct Quad { V a, b, c, d; pod::Vector4ub color; bool smooth = false; }; // (smooth: its normals are its corners' from the middle, a sphere's)
	struct Part { size_t node = 0; int32_t material = -1; float tile = 1.0f; uf::stl::vector<Quad> quads; uf::stl::vector<pod::Vector4f> st; };

	float length( const V& v ) { return std::sqrt( uf::vector::dot( v, v ) ); }
	pod::Vector4ub colourOf( const ext::json::Value& json ) {
		if ( !json.is_array() ) return { 255, 255, 255, 255 };
		pod::Vector4ub c = { 255, 255, 255, 255 };
		for ( size_t i = 0; i < 4 && i < json.size(); ++i ) c[i] = (uint8_t) std::clamp( json[i].as<float>( 1.0f ) * 255.0f + 0.5f, 0.0f, 255.0f );
		return c;
	}
	void box( uf::stl::vector<Quad>& out, const V& lo, const V& hi, pod::Vector4ub colour, bool bottom = true ) {
		out.push_back( { { lo.x, hi.y, hi.z }, { hi.x, hi.y, hi.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z }, colour } ); // up
		out.push_back( { { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z }, colour } ); // +z
		out.push_back( { { hi.x, lo.y, lo.z }, { lo.x, lo.y, lo.z }, { lo.x, hi.y, lo.z }, { hi.x, hi.y, lo.z }, colour } ); // -z
		out.push_back( { { hi.x, lo.y, hi.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { hi.x, hi.y, hi.z }, colour } ); // +x
		out.push_back( { { lo.x, lo.y, lo.z }, { lo.x, lo.y, hi.z }, { lo.x, hi.y, hi.z }, { lo.x, hi.y, lo.z }, colour } ); // -x
		if ( bottom ) out.push_back( { { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, lo.y, hi.z }, { lo.x, lo.y, hi.z }, colour } );
	}
	// what a node's shape is made of, about its own origin (the middle of its box)
	void shape( ext::json::Value& json, uf::stl::vector<Quad>& out, pod::Vector4ub colour ) { // (not const: a missing key asserts on a const one)
		if ( json["box"].is_array() ) {
			const V h = uf::vector::decode( json["box"], V{ 1, 1, 1 } ) * 0.5f;
			box( out, -h, h, colour );
		} else if ( json["plane"].is_array() ) { // facing up
			const float w = json["plane"][0].as<float>( 1.0f ) * 0.5f, d = json["plane"][1].as<float>( 1.0f ) * 0.5f;
			out.push_back( { { -w, 0, d }, { w, 0, d }, { w, 0, -d }, { -w, 0, -d }, colour } );
		} else if ( json["ramp"].is_array() ) { // rising to -z: its high end there
			const V h = uf::vector::decode( json["ramp"], V{ 1, 1, 1 } ) * 0.5f;
			out.push_back( { { -h.x, -h.y, h.z }, { h.x, -h.y, h.z }, { h.x, h.y, -h.z }, { -h.x, h.y, -h.z }, colour } ); // the slope
			out.push_back( { { h.x, -h.y, -h.z }, { -h.x, -h.y, -h.z }, { -h.x, h.y, -h.z }, { h.x, h.y, -h.z }, colour } ); // its back
			out.push_back( { { -h.x, -h.y, -h.z }, { h.x, -h.y, -h.z }, { h.x, -h.y, h.z }, { -h.x, -h.y, h.z }, colour } ); // under
			out.push_back( { { h.x, -h.y, h.z }, { h.x, -h.y, -h.z }, { h.x, h.y, -h.z }, { h.x, h.y, -h.z }, colour } ); // +x side
			out.push_back( { { -h.x, -h.y, -h.z }, { -h.x, -h.y, h.z }, { -h.x, h.y, -h.z }, { -h.x, h.y, -h.z }, colour } ); // -x side
		} else if ( json["stairs"].is_array() ) { // [ w, h, d, steps ]: rising to -z
			const V h = V{ json["stairs"][0].as<float>( 1.0f ), json["stairs"][1].as<float>( 1.0f ), json["stairs"][2].as<float>( 1.0f ) } * 0.5f;
			const int32_t steps = std::max<int32_t>( 1, json["stairs"][3].as<int32_t>( 4 ) );
			for ( int32_t i = 0; i < steps; ++i ) {
				const float z1 = h.z - 2.0f * h.z * i / steps, z0 = h.z - 2.0f * h.z * ( i + 1 ) / steps, top = -h.y + 2.0f * h.y * ( i + 1 ) / steps;
				box( out, { -h.x, -h.y, z0 }, { h.x, top, z1 }, colour, false );
			}
		} else if ( json["sphere"].is_number() ) {
			const float r = json["sphere"].as<float>( 0.5f );
			const int32_t rings = std::max<int32_t>( 3, json["segments"].as<int32_t>( 8 ) ), sides = rings * 2;
			auto at = [&]( int32_t i, int32_t j ) {
				const float t = 3.14159265f * i / rings, p = 6.28318531f * j / sides;
				return V{ r * std::sin( t ) * std::cos( p ), r * std::cos( t ), r * std::sin( t ) * std::sin( p ) };
			};
			// (a row's quads, the top's a triangle: c and d are the pole)
			for ( int32_t i = 0; i < rings; ++i ) for ( int32_t j = 0; j < sides; ++j ) out.push_back( { at( i + 1, j + 1 ), at( i + 1, j ), at( i, j ), at( i, j + 1 ), colour, true } );
		}
	}

	// each face its own rectangle of the lightmap, as big as it is at `density` texels a metre (a texel round it), packed in rows; smaller all round until they fit
	void pack( uf::stl::vector<Part>& parts, uint32_t size, float density ) {
		struct Slot { size_t part, quad; uint32_t w, h; };
		uf::stl::vector<Slot> slots;
		for ( size_t p = 0; p < parts.size(); ++p ) parts[p].st.assign( parts[p].quads.size(), {} );
		for ( ; density > 0.25f; density *= 0.8f ) {
			slots.clear();
			for ( size_t p = 0; p < parts.size(); ++p ) for ( size_t q = 0; q < parts[p].quads.size(); ++q ) {
				const auto& f = parts[p].quads[q];
				const uint32_t w = (uint32_t) std::ceil( std::max( length( f.b - f.a ), length( f.c - f.d ) ) * density ) + 2;
				const uint32_t h = (uint32_t) std::ceil( std::max( length( f.d - f.a ), length( f.c - f.b ) ) * density ) + 2;
				slots.push_back( { p, q, std::max<uint32_t>( w, 3 ), std::max<uint32_t>( h, 3 ) } );
			}
			std::stable_sort( slots.begin(), slots.end(), []( const Slot& a, const Slot& b ) { return a.h > b.h; } );
			uint32_t x = 0, y = 0, row = 0;
			bool fits = true;
			for ( auto& slot : slots ) {
				if ( x + slot.w > size ) { x = 0; y += row; row = 0; }
				if ( slot.w > size || y + slot.h > size ) { fits = false; break; }
				// (inside its texel of padding)
				parts[slot.part].st[slot.quad] = { ( x + 1.0f ) / size, ( y + 1.0f ) / size, ( x + slot.w - 1.0f ) / size, ( y + slot.h - 1.0f ) / size };
				x += slot.w; row = std::max( row, slot.h );
			}
			if ( fits ) return;
		}
		UF_MSG_WARNING( "shapes: the faces do not fit a lightmap of {}", size );
	}

	// a texture: a file's (read through the asset system: the PC makes its dtex, the Dreamcast reads that), or made here: `{ "checker": cells, "size": pixels, "colors": [ a, b ] }`
	bool texture( ext::json::Value& json, const uf::stl::string& root, uf::Image& image ) {
		if ( json.is_string() ) {
			const auto filename = uf::io::resolveURI( json.as<uf::stl::string>(), root );
			uf::stl::string uri = filename;
			if ( !uf::asset::has( uri ) ) { auto payload = uf::asset::resolveToPayload( filename, "" ); uri = uf::asset::load( payload ); }
			if ( uri.empty() ) return false;
			image = uf::asset::get<uf::Image>( uri );
			uf::asset::remove( uri );
			return true;
		}
		if ( json.is_object() && json.contains( "checker" ) ) {
			const uint32_t size = std::max<uint32_t>( 4, json["size"].as<uint32_t>( 64 ) ), cells = std::max<uint32_t>( 1, json["checker"].as<uint32_t>( 8 ) );
			const auto a = colourOf( json["colors"][0] ), b = json["colors"].size() > 1 ? colourOf( json["colors"][1] ) : pod::Vector4ub{ 0, 0, 0, 255 };
			pod::Image::container_t pixels( size * size * 4 );
			for ( uint32_t y = 0; y < size; ++y ) for ( uint32_t x = 0; x < size; ++x ) {
				const auto& c = ( ( x * cells / size ) + ( y * cells / size ) ) % 2 ? b : a;
				for ( int k = 0; k < 4; ++k ) pixels[( y * size + x ) * 4 + k] = c[k];
			}
			image.loadFromBuffer( pixels, { size, size }, 8, 4 );
			return true;
		}
		return false;
	}
}

void uf::procgen::loadShapes( pod::Graph& graph, const uf::stl::string& filename, const uf::Serializer& metadata ) {
	uf::graph::preprocess( graph, metadata, filename );
	auto& storage = uf::graph::getStorage( graph );
	uf::Serializer file;
	if ( !file.readFromFile( filename ) ) return;
	const uf::stl::string root = uf::io::directory( filename ), key = graph.metadata["key"].as<uf::stl::string>( filename ) + "/";

	// materials, and the textures they have
	uf::stl::unordered_map<uf::stl::string, int32_t> materials;
	ext::json::forEach( file["materials"], [&]( const uf::stl::string& name, ext::json::Value& json ) {
		pod::Material material;
		const auto c = colourOf( json["color"] );
		material.colorBase = { c.x / 255.0f, c.y / 255.0f, c.z / 255.0f, c.w / 255.0f };
		if ( json["emissive"].is_array() ) material.colorEmissive = { json["emissive"][0].as<float>( 0.0f ), json["emissive"][1].as<float>( 0.0f ), json["emissive"][2].as<float>( 0.0f ), 0.0f };
		material.factorRoughness = json["roughness"].as<float>( 0.9f );
		material.factorMetallic = json["metallic"].as<float>( 0.0f );
		material.factorAlphaCutoff = json["cutoff"].as<float>( 0.5f );
		const auto alpha = json["alpha"].as<uf::stl::string>( "opaque" );
		material.modeAlpha = alpha == "blend" ? pod::Material::AlphaMode::BLEND : alpha == "mask" ? pod::Material::AlphaMode::MASK : 0;
		uf::Image image;
		if ( !json["texture"].is_null() && ::texture( json["texture"], root, image ) ) {
			const auto imageKey = key + name;
			graph.images.emplace_back( imageKey );
			graph.textures.emplace_back( imageKey );
			storage.textures[imageKey].index = (int32_t) graph.images.size() - 1;
			storage.images[imageKey].data = std::move( image );
			material.indexAlbedo = (int32_t) graph.textures.size() - 1;
		}
		materials[name] = (int32_t) graph.materials.size();
		graph.materials.emplace_back( key + name );
		storage.materials[key + name] = material;
	});

	// the nodes: a shape each (or none: `info_player_start`, a place), at its place and turn
	uf::stl::vector<Part> parts;
	ext::json::forEach( file["nodes"], [&]( ext::json::Value& json ) {
		const size_t nodeID = graph.nodes.size();
		auto& node = graph.nodes.emplace_back();
		node.index = (int32_t) nodeID;
		node.name = json["name"].as<uf::stl::string>( FMT_FORMAT( "shape{}", nodeID ) );
		node.mesh = -1;
		node.transform.position = uf::vector::decode( json["at"], V{} );
		if ( json["turn"].is_number() ) node.transform.orientation = uf::quaternion::axisAngle<float>( V{ 0, 1, 0 }, json["turn"].as<float>() * 3.14159265f / 180.0f ); // degrees about up
		graph.root.children.emplace_back( (int32_t) nodeID );

		Part part;
		part.node = nodeID;
		const auto name = json["material"].as<uf::stl::string>( "" );
		part.material = materials.count( name ) ? materials[name] : -1;
		part.tile = std::max( 0.01f, json["tile"].as<float>( file["materials"][name]["tile"].as<float>( 1.0f ) ) );
		::shape( json, part.quads, colourOf( json["color"] ) );
		if ( !part.quads.empty() ) parts.emplace_back( std::move( part ) );
	});

	const bool lightmapped = file["lightmap"].is_object();
	const float tessellate = std::max( 0.1f, file["tessellate"].as<float>( 2.0f ) ); // (metres)
	if ( lightmapped ) ::pack( parts, file["lightmap"]["size"].as<uint32_t>( 512 ), file["lightmap"]["density"].as<float>( 8.0f ) );

	// a mesh to each node with a shape (a primitive to it)
	for ( auto& part : parts ) {
		Meshlet meshlet;
		for ( size_t q = 0; q < part.quads.size(); ++q ) {
			const auto& f = part.quads[q];
			const V n = f.smooth ? V{} : uf::vector::normalize( uf::vector::cross( f.b - f.a, f.d - f.a ) );
			const float u = std::max( length( f.b - f.a ), length( f.c - f.d ) ) / part.tile, v = std::max( length( f.d - f.a ), length( f.c - f.b ) ) / part.tile;
			const pod::Vector4f st = lightmapped ? part.st[q] : pod::Vector4f{};
			// cut into pieces no wider than `tessellate` (GLdc clips a big triangle at the near plane badly; lights that move are lit at the corners), a quad's corners bilinear across it
			const bool quad = length( f.b - f.a ) > 1.0e-6f && length( f.c - f.d ) > 1.0e-6f;
			const int32_t nu = quad ? std::max<int32_t>( 1, (int32_t) std::ceil( std::max( length( f.b - f.a ), length( f.c - f.d ) ) / tessellate - 1.0e-4f ) ) : 1;
			const int32_t nv = quad ? std::max<int32_t>( 1, (int32_t) std::ceil( std::max( length( f.d - f.a ), length( f.c - f.b ) ) / tessellate - 1.0e-4f ) ) : 1;
			auto corner = [&]( float x, float y ) { // x along a->b, y along a->d
				uf::graph::mesh::Skinned vertex;
				const V bottom = f.a + ( f.b - f.a ) * x, top = f.d + ( f.c - f.d ) * x;
				vertex.position = bottom + ( top - bottom ) * y;
				vertex.normal = f.smooth ? uf::vector::normalize( vertex.position ) : n;
				vertex.uv = { u * x, v * ( 1.0f - y ) };
				vertex.st = { st.x + ( st.z - st.x ) * x, st.w + ( st.y - st.w ) * y };
				vertex.color = f.color;
				return vertex;
			};
			for ( int32_t i = 0; i < nu; ++i ) for ( int32_t j = 0; j < nv; ++j ) {
				const float x0 = (float) i / nu, x1 = (float) ( i + 1 ) / nu, y0 = (float) j / nv, y1 = (float) ( j + 1 ) / nv;
				const uint32_t first = (uint32_t) meshlet.vertices.size();
				// (a triangle's c is its d: x at the top is all one point)
				meshlet.vertices.emplace_back( corner( x0, y0 ) ); meshlet.vertices.emplace_back( corner( x1, y0 ) );
				meshlet.vertices.emplace_back( corner( x1, y1 ) ); meshlet.vertices.emplace_back( corner( x0, y1 ) );
				// (a corner that is another's makes one triangle of none)
				if ( length( f.b - f.a ) > 1.0e-6f ) for ( uint32_t k : { 0u, 1u, 2u } ) meshlet.indices.emplace_back( first + k );
				if ( length( f.c - f.d ) > 1.0e-6f ) for ( uint32_t k : { 0u, 2u, 3u } ) meshlet.indices.emplace_back( first + k );
			}
		}
		auto& node = graph.nodes[part.node];
		const auto name = key + node.name + FMT_FORMAT( "_{}", part.node );
		meshlet.primitive.instance.materialID = (uint32_t) std::max<int32_t>( 0, part.material );
		meshlet.primitive.instance.lightmapID = -1;
		meshlet.primitive.instance.auxID = 0; // (its lightmap: lightmap.0.png beside the file)
		meshlet.primitive.instance.primitiveID = 0;
		meshlet.primitive.drawCommand.indices = meshlet.indices.size();
		meshlet.primitive.drawCommand.vertices = meshlet.vertices.size();
		meshlet.primitive.instance.bounds = uf::mesh::bounds( meshlet.vertices );
		meshlet.primitive.instance.bounds.center = ( meshlet.primitive.instance.bounds.max + meshlet.primitive.instance.bounds.min ) * 0.5f;
		meshlet.primitive.instance.bounds.extent = uf::vector::abs( meshlet.primitive.instance.bounds.max - meshlet.primitive.instance.bounds.min ) * 0.5f;
		uf::mesh::tangents( meshlet.vertices, meshlet.indices );
		uf::stl::vector<Meshlet> meshlets;
		meshlets.emplace_back( std::move( meshlet ) );
		graph.meshes.emplace_back( name );
		graph.primitives.emplace_back( name );
		storage.meshes[name].compile( meshlets, storage.primitives[name] );
		node.mesh = (int32_t) graph.meshes.size() - 1;
	}

	graph.metadata["exporter"]["enabled"] = false;
	if ( !lightmapped ) {
		graph.metadata["lights"]["lightmap"] = false;
		graph.metadata["baking"]["enabled"] = false;
	}
	uf::graph::postprocess( graph );
}
// read as a graph by uf::graph::load and the asset system
static uf::StaticInitialization shapesGraphReader( []{ uf::graph::registerReader( { "shapes" }, uf::procgen::loadShapes ); } );
