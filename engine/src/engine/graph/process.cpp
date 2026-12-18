#include <uf/engine/property/property.h>
#include <uf/engine/scene/settings.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"

using namespace graphdetail;

size_t uf::graph::redraw( pod::Graph& graph ) {
	uf::stl::vector<uf::Object*> drawers;
	auto& scene = uf::scene::getCurrentScene();
	const auto drawsIt = [&]( uf::Entity* e ) {
		if ( !e->hasComponent<pod::Drawable>() ) return;
		const auto& drawable = e->getComponent<pod::Drawable>();
		if ( drawable.graph == &graph && drawable.source && drawable.draws && drawable.id ) drawers.emplace_back( &e->as<uf::Object>() );
	};
	drawsIt( &scene );
	scene.process( drawsIt );
	for ( auto* entity : drawers ) {
		auto& drawable = entity->getComponent<pod::Drawable>();
		const uf::stl::string key = drawable.key; // (a copy: it is written over as it is made)
		uf::graph::initializeGraphics( graph, *entity, *drawable.source, *drawable.draws, key );
	}
	return drawers.size();
}

void uf::graph::initializeGraphics( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives, const uf::stl::string& key ) {
	auto& storage = uf::graph::getStorage( graph );
	const auto& settings = graph.settings;
	auto& entityName = entity.getName();
	auto& metadataJson = entity.getComponent<uf::Serializer>();
	auto& metadataValve = metadataJson["valve"];

	// how it is drawn: faces, culling, the sky's, blended (the forward pass), part of the static GI
	uf::renderer::DrawState state;
	state.clockwise = settings.renderer.invert;
	state.cull = settings.renderer.cull;
	state.sky = entityName == "skybox" || metadataValve["skyboxed"].as<bool>(false);
	state.giStatic = entityName == "worldspawn" || metadataJson["gi"]["static"].as<bool>(false);

	// its graph's, or what its own `graph` says over it (its importer's: a water node's shader; its delta's `metadata.graph`)
	uint8_t face = settings.renderer.frontFace;
	auto own = metadataJson["graph"];
	if ( ext::json::isObject( own ) && own["renderer"]["front face"].is<uf::stl::string>() ) {
		const auto mode = uf::string::lowercase( own["renderer"]["front face"].as<uf::stl::string>() );
		if ( mode == "cw" ) face = pod::Graph::Settings::CW;
		else if ( mode == "ccw" ) face = pod::Graph::Settings::CCW;
		else if ( mode == "auto" ) face = pod::Graph::Settings::AUTO;
		else UF_MSG_WARNING("Invalid Face enum string specified: {}", mode);
	}
	if ( face == pod::Graph::Settings::CW ) state.clockwise = true;
	else if ( face == pod::Graph::Settings::CCW ) state.clockwise = false;
	if ( ext::json::isObject( own ) && own["renderer"]["cull mode"].is<uf::stl::string>() ) {
		const auto mode = uf::string::lowercase( own["renderer"]["cull mode"].as<uf::stl::string>() );
		if ( mode == "back" ) state.cull = uf::renderer::Cull::BACK;
		else if ( mode == "front" ) state.cull = uf::renderer::Cull::FRONT;
		else if ( mode == "none" ) state.cull = uf::renderer::Cull::NONE;
		else if ( mode == "both" ) state.cull = uf::renderer::Cull::BOTH;
		else UF_MSG_WARNING("Invalid CullMode enum string specified: {}", mode);
	}
	// query materials if culling needs to be disabled
	if ( entityName != "worldspawn" ) {
		for ( auto& primitive : primitives ) {
			// a draw's material is its place in the storage's, made from the graph's own index by `process`, see uf::graph::imageOf
			auto materialID = primitive.instance.materialID;
			if ( 0 <= materialID && materialID < (int32_t) storage.materials.keys.size() ) {
				auto& materialName = storage.materials.keys[materialID];
				auto& material = storage.materials[materialName];
				if ( material.modeCull == pod::Material::CullMode::NONE ) state.cull = uf::renderer::Cull::NONE;
				// forward tests the world's depth, sky is seen through the sky camera
				if ( ( material.modeAlpha == pod::Material::AlphaMode::BLEND || material.modeAlpha == pod::Material::AlphaMode::ADDITIVE ) && !state.sky ) state.forward = true;
			}
		}
	}
	state.skinned = settings.renderer.skinned;
	state.instanced = !settings.renderer.separate;
	state.baking = settings.baking.active;

	// its shaders, as the graph and the entity name them (the backend's own passes, its shadow maps', culling, skinning, have theirs here too)
	{
		const uf::stl::string root = uf::io::directory( graph.name );
		uf::stl::string vertex = settings.shaders.vertex;
		if ( state.skinned ) vertex = uf::string::replace( vertex, "vert", "skinned.vert" );
		if ( state.instanced ) vertex = uf::string::replace( vertex, "vert", "instanced.vert" );
		state.vertex = entity.resolveURI( vertex, root );
		if ( settings.shaders.geometry != "" ) state.geometry = entity.resolveURI( settings.shaders.geometry, root );
		const uf::stl::string dir = state.forward ? "/base/graph/" : "/graph/base/";
		const uf::stl::string fragment = settings.shaders.fragment.empty() ? FMT_FORMAT( "{}/{}", dir, "frag.spv" ) : settings.shaders.fragment;
		state.fragment = entity.resolveURI( ext::json::isObject( own ) ? own["shaders"]["fragment"].as<uf::stl::string>( fragment ) : fragment, root );
		state.depth = entity.resolveURI( settings.shaders.depth, root );
		// (none named: the backend's own)
		if ( !settings.shaders.culling.empty() ) state.culling = entity.resolveURI( settings.shaders.culling, root );
		state.skinning = entity.resolveURI( settings.shaders.skinning, root );
	}

	auto& meshId = graphdetail::layoutOf( storage ).meshIds[key];
	if ( !meshId ) meshId = uf::renderer::registerMesh( mesh );
	auto& drawable = entity.getComponent<pod::Drawable>();
	const bool remade = drawable.id != 0;
	uf::renderer::removeDrawable( drawable.id ); // (one made before, for a mesh given up)
	drawable.mesh = meshId;
	drawable.id = uf::renderer::addDrawable( storage.scene, meshId, state, &primitives );
	drawable.graph = &graph; drawable.source = &mesh; drawable.draws = &primitives; drawable.key = key; drawable.lost = false;
	// one made again: its draws' rows are laid out again, with where its buffers are now (the ones of before are freed a few frames on)
	if ( remade ) uf::graph::touch( storage, key );
	else storage.stale = true;
}

void uf::graph::process( pod::Graph& graph ) {
	UF_DEBUG_TIMER_MULTITRACE_START("Processing {}", graph.name);

	// root entity should already be bound, but just in case
	if ( !graph.root.entity ) {
		graph.root.entity = new uf::Object;
	//	UF_MSG_DEBUG("binding root: {}", (void*) graph.root.entity);
	}
	
	// copy lighting settings from graph
	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadataJson = scene.getComponent<uf::Serializer>();
	auto& graphMetadataJson = graph.metadata;
	const auto& made = graph.made;
	auto& storage = uf::graph::getStorage( graph );
	graph.home = &storage;
	graph.homeAlive = storage.mutex;
	graph.released = false;

	std::lock_guard<std::mutex> lock(*storage.mutex);
	uf::graph::initialize( storage );
	uf::graph::upgrade( graph ); // (a description from before: its tags as deltas by ID)

	// a map's light settings (its graph's `light`) are the scene's, under what the scene's own file says of them
	if ( graphMetadataJson.contains( "light" ) && graphMetadataJson["light"].is_object() ) {
		ext::json::Value said; said["light"] = graphMetadataJson["light"];
		std::function<void(ext::json::Value&, const ext::json::Value&)> without = [&]( ext::json::Value& from, const ext::json::Value& own ) {
			if ( !from.is_object() || !own.is_object() ) return;
			for ( const auto& key : ext::json::keys( from ) ) {
				if ( !own.contains( key ) || own[key].is_null() ) continue;
				if ( from[key].is_object() && own[key].is_object() ) without( from[key], own[key] );
				else ( (ext::json::base_value&) from ).erase( key );
			}
		};
		if ( sceneMetadataJson.contains( "light" ) ) without( said["light"], sceneMetadataJson["light"] );
		if ( const auto bound = uf::property::find( scene, "light.exposure" ); bound.binding ) uf::property::load( *bound.binding->table, bound.object, said );
	}
	const bool sceneLightmaps = uf::property::get( scene, "light.lightmaps" ).as<bool>( true ); // (its graphs' lightmaps are drawn)

	// stores temporary metadata for textures (that can be deduced at runtime)
	uf::stl::unordered_map<uf::stl::string, TextureDescriptor> textureDescriptors;

	// process lightmap
	UF_DEBUG_TIMER_MULTITRACE("Parsing lightmaps");
	// whether it is baked, and its lightmaps drawn: as said, unless what it has says otherwise (what is so, not written back: its settings' baking.active, lights.lightmapped)
	auto& settings = graph.settings;
	settings.baking.active = settings.baking.enabled;
	settings.lights.lightmapped = false;
	settings.baking.layers = graphMetadataJson.contains( "baking" ) && graphMetadataJson["baking"].contains( "layers" ) ? graphMetadataJson["baking"]["layers"].as<uint32_t>( 0 ) : 0; // (its baker's, unless its draws say how many)
	// cringe hack for VBSP loader
	if ( storage.textures.map.count("lightmap_atlas") > 0 ) {
		settings.baking.active = false;
		settings.lights.lightmapped = sceneLightmaps;
		textureDescriptors["lightmap_atlas"].srgb = false;
	#if !UF_ENV_DREAMCAST
		textureDescriptors["lightmap_atlas"].rgbe = true; // (a backend that does not decode it as it draws converts its copy; the Dreamcast's were made its own when exported)
	#endif
		if ( !sceneLightmaps ) {
			for ( auto& name : graph.primitives ) {
				auto& primitives = storage.primitives[name];
				for ( auto& primitive : primitives ) {
					primitive.instance.auxID = -1;
					primitive.instance.lightmapID = -1;
				}
			}
		}
	// cringer hack for per-cell lightmaps
	} else if ( !made.lightmaps.empty() ) {
		settings.baking.active = false;
		settings.lights.lightmapped = sceneLightmaps;
		if ( sceneLightmaps ) {
			for ( const auto& [ key, texture ] : made.lightmaps ) {
				textureDescriptors[key].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[key].rgbe = true;
			#endif
			}
		} else {
			for ( auto& name : graph.primitives ) {
				auto& primitives = storage.primitives[name];
				for ( auto& primitive : primitives ) {
					primitive.instance.auxID = -1;
					primitive.instance.lightmapID = -1;
				}
			}
		}
	} else {
		constexpr const char* UF_GRAPH_DEFAULT_LIGHTMAP = "./lightmap.%i.png";
		uf::stl::unordered_map<size_t, uf::stl::string> filenames;
		uf::stl::unordered_map<size_t, size_t> lightmapIDs;
		uint32_t lightmapCount = 0;

		for ( auto& name : graph.primitives ) {
			auto& primitives = storage.primitives[name];
			for ( auto& primitive : primitives ) {
				filenames[primitive.instance.auxID] = uf::string::replace(UF_GRAPH_DEFAULT_LIGHTMAP, "%i", keyedID(primitive.instance.auxID));

				lightmapCount = std::max( lightmapCount, primitive.instance.auxID + 1 );
			}
		}

		bool& lightmapped = settings.lights.lightmapped;
		lightmapped = sceneLightmaps && settings.lights.lightmap != uf::property::Toggle::OFF;
		if ( settings.lights.lightmap == uf::property::Toggle::OFF || !sceneLightmaps ) settings.baking.active = false;

		if ( lightmapped && settings.lights.lightmap == uf::property::Toggle::AUTO ) {
			uint32_t mtime = uf::io::mtime( graph.name );
			// lightmaps are considered stale if they're older than the graph's source
			bool stale = false;
			for ( auto& pair : filenames ) {
				uf::stl::string filename = uf::io::resolveURI( pair.second, uf::io::directory( graph.name ) );
				auto time = uf::io::mtime(filename);
				if ( !uf::io::exists( filename ) ) continue;
				if ( time < mtime ) {
					UF_MSG_INFO("Stale lightmap detected, disabling use of lightmaps: {}", filename);
					stale = true;
					break;
				}
			}
			lightmapped = !stale;
		}


		settings.baking.layers = lightmapCount;
		
		if ( lightmapped ) {
			for ( auto& pair : filenames ) {
				auto f = uf::io::resolveURI( pair.second, uf::io::directory( graph.name ) );
				if ( !uf::io::exists( f ) ) {
					lightmapped = false; // (not baked: none is used)
					break;
				}
			}
		}
		if ( lightmapped ) {
			for ( auto& pair : filenames ) {
				auto i = pair.first;
				auto f = uf::io::locate( pair.second, uf::io::directory( graph.name ) ); // (its name: the image itself, whatever draws)
				const auto file = uf::io::preferred( f ); // (what the renderer reads of it)

				auto textureID = graph.textures.size();
				auto imageID = graph.images.size();

				auto& texture = storage.textures[graph.textures.emplace_back(f)];
				auto& entry = storage.images[graph.images.emplace_back(f)];
				auto& image = entry.data;
			#if !UF_ENV_DREAMCAST // (the Dreamcast's renderers all draw them)
				if ( file != f && uf::io::extension( file ) == "dtex" ) entry.full = { f, 0, 0 }; // (the image itself, for what does not draw the Dreamcast's)
			#endif
				if ( !graph.settings.stream.textures ) {
					image.open( file, false );
				} else {
					// (streamed in as its graph's images are, from that file: not in its images, it had none and stayed dark)
					graph.streams.images[f] = { file, 0, 0 };
					image.setFilename( file );
				}

				texture.index = imageID;

				lightmapIDs[i] = textureID;

				settings.baking.active = false;

				textureDescriptors[f].srgb = false;
			#if !UF_ENV_DREAMCAST
				textureDescriptors[f].rgbe = true; // (as the baker writes them)
			#endif
			}
		}
				
		for ( auto& name : graph.primitives ) {
			auto& primitives = storage.primitives[name];
			for ( auto& primitive : primitives ) {
				if ( lightmapIDs.count( primitive.instance.auxID ) == 0 ) continue;
				primitive.instance.lightmapID = lightmapIDs[primitive.instance.auxID];
			}
		}
	}

	// sky of the graph (a Source map's `skyname`) is what the scene shows behind the world
	if ( !made.sky.image.empty() ) storage.sky = made.sky.image;
	if ( made.fog.said ) {
		storage.fog.distance = { made.fog.from, made.fog.to, made.fog.most };
		storage.fog.color = made.fog.color;
	}

	// process cubemaps
	for ( const auto& name : made.cubemaps ) textureDescriptors[name].layers = 6;

	// figure out what texture is what exactly
	UF_DEBUG_TIMER_MULTITRACE("Determining format of textures");
	for ( auto& key : graph.materials ) {
		auto& material = storage.materials[key];

		if ( 0 <= material.indexCubemap && material.indexCubemap < graph.textures.size() ) {
			auto texName = graph.textures[material.indexCubemap];
			textureDescriptors[texName].layers = 6;
			textureDescriptors[texName].srgb = true;
		}

		if ( (0 <= material.indexAlbedo && material.indexAlbedo < graph.textures.size() ) ) {
			auto texName = graph.textures[material.indexAlbedo];
			textureDescriptors[texName].srgb = true;
		}

		if ( (0 <= material.indexNormal && material.indexNormal < graph.textures.size() ) ) {
			auto texName = graph.textures[material.indexNormal];
			textureDescriptors[texName].srgb = false;
		}
	}

	UF_DEBUG_TIMER_MULTITRACE("Processing images...");
	for ( size_t imageID = 0; imageID < graph.images.size(); ++imageID ) {
		const auto& key = graph.images[imageID];
		auto& entry = storage.images[key];
		auto& image = entry.data;
		if ( entry.texture ) continue;
		// what it is drawn as is known before it is drawn: a streamed or pixel-less one keeps its slot among its kind (the backend's empty one of it until it is there)
		entry.kind = textureDescriptors[key].layers == 6 ? uf::renderer::TextureKind::CUBE : uf::renderer::TextureKind::FLAT;

		// how it is uploaded, now or when it is streamed in
		auto& desc = entry.desc;
		desc = {};
		desc.kind = entry.kind;
		desc.layers = textureDescriptors[key].layers; // (stacked down the image)
		desc.srgb = textureDescriptors[key].srgb;
		desc.rgbe = textureDescriptors[key].rgbe;
		desc.filter = settings.renderer.filter; // (its graph's, unless its delta says its own)
		if ( const auto& delta = uf::graph::deltaOf( graph, "images", (int32_t) imageID ); ext::json::isObject( delta ) && delta.contains( "filter" ) ) {
			const auto mode = uf::string::lowercase( delta["filter"].as<uf::stl::string>( "linear" ) );
			if ( mode == "linear" ) desc.filter = uf::renderer::TextureFilter::LINEAR;
			else if ( mode == "nearest" ) desc.filter = uf::renderer::TextureFilter::NEAREST;
			else UF_MSG_WARNING("Invalid Filter enum string specified: {}", mode);
		}

		if ( graph.settings.stream.textures ) continue;
		if ( image.getPixels().empty() || image.size.x == 0 || image.size.y == 0 ) {
			UF_MSG_WARNING("Image has no pixels, using the empty texture: {}", key);
			continue;
		}
		uf::Image scratch;
		entry.texture = uf::renderer::createTexture( graphdetail::drawnImage( image, desc, 0, scratch ), desc );
	#if UF_ENV_DREAMCAST
		if ( storage.lightLayers.atlases.count( key ) == 0 ) image.clear();
	#endif
	}
	
	// process nodes
	UF_DEBUG_TIMER_MULTITRACE("Processing nodes");
	for ( auto index : graph.root.children ) {
		process( graph, index, *graph.root.entity );

		auto& node = graph.nodes[index];
	//	if ( node.entity ) UF_DEBUG_TIMER_MULTITRACE("Processed node: {}", node.name);
	}

	// spawn player if not already spawned
	if ( auto* player = scene.findByName("Player"); !player ) {
		int32_t spawnID = -1;
		uf::stl::vector<int32_t> spawns;
		for ( auto nodeID = 0; nodeID < graph.nodes.size(); ++nodeID ) {
			auto& node = graph.nodes[nodeID];
			if ( node.name == "info_player_start" ) {
				spawnID = nodeID;
			} else if ( node.name.starts_with("info_player_") ) {
				spawns.emplace_back(nodeID);
			}
		}
		if ( spawnID == -1 && !spawns.empty() ) spawnID = uf::stl::random( spawns );
		
		auto& node = spawnID == -1 ? graph.root : graph.nodes[spawnID];
		// graph's `player`, else the one next to the scene, else stock (a bare path hits every mount's cache)
		uf::stl::string playerFilename = "ent://player.json";
		if ( graph.metadata["player"].is<uf::stl::string>() ) {
			playerFilename = graph.metadata["player"].as<uf::stl::string>();
		} else {
			const uf::stl::string sceneRoot = scene.getComponent<uf::ObjectBehavior::Metadata>().system.root;
			const uf::stl::string own = sceneRoot.empty() ? uf::stl::string() : uf::io::resolveURI( "./player.json", sceneRoot );
			if ( !own.empty() && uf::io::exists( own ) ) playerFilename = own;
		}
		auto& child = /*graph.root.entity->*/node.entity->loadChild( playerFilename, false );
		auto& childTransform = child.getComponent<pod::Transform<>>();

		auto flatten = uf::transform::flatten( node.transform );
		flatten.position.y += 1;
		childTransform = flatten;

		graph.settings.stream.player = spawnID;
	}

	// patch materials/textures
	// what its materials are to walk on and hit and those surfaces' sounds, into the storage (a wave an export holds is by its place in it: beside its graph)
	{
		const auto& said = made.surfaces;
		const uf::stl::string keyed = !settings.key.empty() ? settings.key + ":" : uf::stl::string();
		if ( !said.empty() ) for ( auto& name : graph.materials ) {
			const uf::stl::string own = !keyed.empty() && name.starts_with( keyed ) ? name.substr( keyed.size() ) : name; // (an export's are its names with the key of what loads it)
			auto found = said.find( name );
			if ( found == said.end() ) found = said.find( own );
			if ( found != said.end() ) storage.surfaces[name] = found->second;
		}
		const uf::stl::string directory = uf::io::directory( graph.name );
		for ( const auto& [ surface, events ] : made.sounds ) for ( const auto& [ event, sound ] : events ) {
			auto& at = storage.sounds[surface];
			if ( at.count( event ) ) continue; // (the first graph's: a game's surfaces are the same in all of them)
			auto& put = at[event] = sound;
			for ( auto& wave : put.waves ) if ( wave.find( "://" ) == uf::stl::string::npos ) wave = directory + wave;
		}
	}

	UF_DEBUG_TIMER_MULTITRACE("Patching textures/materials");
	for ( size_t materialID = 0; materialID < graph.materials.size(); ++materialID ) {
		const auto& name = graph.materials[materialID];
		auto& material = storage.materials[name];

		// 
		if ( !made.models.empty() || ( graphMetadataJson.contains( "valve" ) && ext::json::isObject( graphMetadataJson["valve"] ) ) ) { // (a Source graph's)
			// nodraw
			if ( name.starts_with("tools/") ) {
				material.colorBase.w = 0.0f;
				material.modeAlpha = pod::Material::AlphaMode::MASK;
				material.factorAlphaCutoff = 1.0f;
				material.indexAlbedo = -1;
			}
		}

		// what its description says of it over what its importer made (`materials.<id>`)
		uf::graph::applyMaterial( material, uf::graph::deltaOf( graph, "materials", (int32_t) materialID ), storage );
	}

	// remap textures->images IDs
	UF_DEBUG_TIMER_MULTITRACE("Remapping texture -> image IDs");

	// separate texture2Ds and textureCubes from images
	uf::stl::vector<int32_t> gpuIndex2D(storage.images.keys.size(), -1);
	uf::stl::vector<int32_t> gpuIndexCube(storage.images.keys.size(), -1);

	int32_t count2D = 0;
	int32_t countCube = 0;
	for ( size_t i = 0; i < storage.images.keys.size(); ++i ) {
		auto& key = storage.images.keys[i];
		const auto kind = storage.images.map[key].kind;

		if ( kind == uf::renderer::TextureKind::CUBE ) {
			gpuIndexCube[i] = countCube++;
		} else if ( kind == uf::renderer::TextureKind::FLAT ) {
			gpuIndex2D[i] = count2D++;
		} else {
			UF_MSG_DEBUG_IN(Graph, "Invalid kind {} for: {}", (int) kind, key );
		}
	}

	for ( auto& name : graph.textures ) {
		auto& texture = storage.textures[name];
		auto& keys = storage.images.keys;
		auto& indices = storage.images.indices;

		if ( !(0 <= texture.index && texture.index < graph.images.size()) ) continue;

		auto& needle = graph.images[texture.index];
		int32_t storageImageIndex = indices[needle];

		if ( storage.images.map[keys[storageImageIndex]].kind == uf::renderer::TextureKind::CUBE ) {
			texture.index = gpuIndexCube[storageImageIndex];
		} else {
			texture.index = gpuIndex2D[storageImageIndex];
		}
	}

	// a texture that was neither 2D nor cube has index -1, anything pointing at it must read as no texture
	// shaders guard on id >= 0, else the bindless sampler array is indexed with -1 and the GPU faults
	auto remapTextureID = [&]( int32_t& ID ) {
		auto& needle = graph.textures[ID];
		ID = storage.textures[needle].index < 0 ? -1 : storage.textures.indices[needle];
	};

	// remap materials->texture IDs
	UF_DEBUG_TIMER_MULTITRACE("Remapping material -> texture IDs");
	for ( auto& name : graph.materials ) {
		auto& material = storage.materials[name];
		// test bench: `engine.scenes.gi.debug.glossy` gives materials matching a name a roughness and metallic
		ext::json::forEach( uf::scene::settings.gi.debug.glossy, [&]( const ext::json::Value& rule ) {
			if ( !rule.is_object() || !rule.contains( "match" ) || !rule["match"].is<uf::stl::string>() || name.find( rule["match"].as<uf::stl::string>() ) == uf::stl::string::npos ) return;
			if ( rule.contains( "roughness" ) ) material.factorRoughness = rule["roughness"].as<float>( material.factorRoughness );
			if ( rule.contains( "metallic" ) ) material.factorMetallic = rule["metallic"].as<float>( material.factorMetallic );
		});
		auto& keys = storage.textures.keys;
		auto& indices = storage.textures.indices;
		int32_t* IDs[] = { &material.indexAlbedo, &material.indexNormal, &material.indexEmissive, &material.indexOcclusion, &material.indexMetallicRoughness, &material.indexTransmission, &material.indexCubemap };
		for ( auto* pointer : IDs ) {
			auto& ID = *pointer;
			if ( !(0 <= ID && ID < graph.textures.size()) ) continue;
			remapTextureID( ID );
		}
	}

	// remap instance variables
	UF_DEBUG_TIMER_MULTITRACE("Remapping instance -> material IDs");
	for ( auto& name : graph.primitives ) {
		for ( auto& primitive : storage.primitives[name] ) {
			auto& instance = primitive.instance;
			
			if ( 0 <= instance.materialID && instance.materialID < graph.materials.size() ) {
				auto& keys = storage.materials.keys;
				auto& indices = storage.materials.indices;
				
				if ( !(0 <= instance.materialID && instance.materialID < graph.materials.size()) ) continue;

				auto& needle = graph.materials[instance.materialID];
				instance.materialID = indices[needle];
			}
			if ( 0 <= instance.lightmapID && instance.lightmapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;

				if ( !(0 <= instance.lightmapID && instance.lightmapID < graph.textures.size()) ) continue;

				remapTextureID( instance.lightmapID );
			}
			if ( 0 <= instance.cubemapID && instance.cubemapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;

				if ( !(0 <= instance.cubemapID && instance.cubemapID < graph.textures.size()) ) continue;

				remapTextureID( instance.cubemapID );
			}
		}

		for ( auto& instance : storage.instances.map[name] ) {
			if ( 0 <= instance.materialID && instance.materialID < graph.materials.size() ) {
				auto& keys = storage.materials.keys;
				auto& indices = storage.materials.indices;
				auto& needle = graph.materials[instance.materialID];
				instance.materialID = indices[needle];
			}
			if ( 0 <= instance.lightmapID && instance.lightmapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;
				remapTextureID( instance.lightmapID );
			}
			if ( 0 <= instance.cubemapID && instance.cubemapID < graph.textures.size() ) {
				auto& keys = storage.textures.keys;
				auto& indices = storage.textures.indices;
				remapTextureID( instance.cubemapID );
			}
		}
	}

#if !UF_ENV_DREAMCAST
	// static world as a signed distance, meshes loaded so far, later ones come in as they load
	UF_DEBUG_TIMER_MULTITRACE("Making the static distance bricks");
	uf::gi::meshChanged( graph );
#endif

	UF_DEBUG_TIMER_MULTITRACE("Updating master graph");
	uf::graph::reload( graph );
	uf::graph::reload();
	
	UF_DEBUG_TIMER_MULTITRACE_END("Processed graph.");
}
void uf::graph::process( pod::Graph& graph, int32_t index, uf::Object& parent ) {

	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( graph );

	auto& node = graph.nodes[index];
	node.index = index;

	// 
	bool ignore = false;
	// ignore pesky light_Orientation nodes
	if ( uf::string::split( node.name, "_" ).back() == "Orientation" ) ignore = true;

	// what its description says of it over what its importer made (`nodes.<index>`): as its entity's description says it
	const ext::json::Value delta = uf::graph::deltaOf( graph, "nodes", index ); // (a copy: what makes it may add to its graph's description)
	const auto said = [&]( const char* key ) -> const ext::json::Value& { static const ext::json::Value none; return ext::json::isObject( delta ) && delta.contains( key ) ? delta[key] : none; };
	if ( said( "ignore" ).as<bool>( false ) ) ignore = true;

	if ( ignore ) return;
		
	// create child
	uf::Object* pointer = new uf::Object;
	parent.addChild(*pointer);

	uf::Object& entity = *pointer;
	node.entity = &entity;
	
	auto nameID = FMT_FORMAT( "{}_{}", node.name, index );
	bool setName = entity.getName() == "Entity";
	auto& metadata = entity.getComponent<uf::ObjectBehavior::Metadata>();
	auto& metadataJson = entity.getComponent<uf::Serializer>();
	metadataJson["system"]["graph"]["name"] = node.name;
	metadataJson["system"]["graph"]["index"] = index;

	uf::Serializer loadJson;
	
	// worldspawn
	if ( node.name == "worldspawn" ) {
		graph.settings.stream.world = node.index;
	} else if ( graph.settings.debug.simple ) {
		node.metadata["valve"] = ext::json::null();
		node.metadata["dark"] = ext::json::null();
	}
	
	// convert metadata["valve"] into internal values:
	auto& metadataValve = node.metadata["valve"];
	if ( ext::json::isObject( metadataValve ) ) {

		// bind io connectivity
		if ( ext::json::isArray( metadataValve["connections"] ) || metadataValve["targetname"].is<uf::stl::string>() ) {
			node.metadata["connections"] = metadataValve["connections"];
			loadJson["assets"].emplace_back("lua://valve/io.lua");
		}

		// bind ambient
		if ( node.name.starts_with("ambient_") ) {
			loadJson["assets"].emplace_back("lua://valve/ambient_generic.lua");
			loadJson["behaviors"].emplace_back("AudioEmitterBehavior");
		// bind door script
		} else if ( ext::json::isObject( metadataValve["door"] ) ) {
			node.metadata["door"] = metadataValve["door"];
			loadJson["imports"].emplace_back("ent://door.json");
		}
		// a dynamic prop that plays a sequence (Source's DefaultAnim): its model as a graph of its own, skinned, the sequence playing (of its body and skin)
		else if ( node.name.starts_with("prop_dynamic") && !metadataValve["DefaultAnim"].as<uf::stl::string>("").empty() && metadataValve["model"].as<uf::stl::string>("").ends_with(".mdl") ) {
			const auto sequence = metadataValve["DefaultAnim"].as<uf::stl::string>("");
			loadJson["imports"].emplace_back("ent://animated.json");
			loadJson["assets"].emplace_back( FMT_FORMAT( "valve://{}", metadataValve["model"].as<uf::stl::string>("") ) );
			auto& graphJson = loadJson["metadata"]["graph"];
			graphJson["key"] = nameID;
			graphJson["animations"]["animation"] = sequence;
			graphJson["valve"]["animations"][0] = sequence;
			graphJson["valve"]["body"] = metadataValve["body"].as<int32_t>( metadataValve["SetBodyGroup"].as<int32_t>( 0 ) );
			graphJson["valve"]["skin"] = metadataValve["skin"].as<int32_t>( 0 );
		}
		// bind prop
		else if ( ( node.name.starts_with("prop_") || node.name == "func_physbox" ) && ( 0 <= node.mesh && node.mesh < graph.meshes.size() ) ) {
			auto& meshName = graph.meshes[node.mesh];

			// get flags
			int spawnflags = metadataValve["spawnflags"].as<int>(0);
			bool motionDisabled = (spawnflags & 8) != 0;
			bool preventPickup = (spawnflags & 512) != 0;

			// get mass
			const auto model = graph.made.models.find( meshName );
			float baseMass = model != graph.made.models.end() ? model->second.mass : 1.0f;
			float massScale = metadataValve["massScale"].as<float>(1.0f);
			// flag as static, only prop_physics and func_physbox are simulated in Source
			if ( !( node.name.starts_with("prop_physics") || node.name == "func_physbox" ) || motionDisabled || metadataValve["skyboxed"].as<bool>(false) ) massScale = 0;
			float mass = baseMass * massScale;

			node.metadata["physics"]["type"] = massScale ? "obb" : "mesh";
			node.metadata["physics"]["mass"] = mass;
			node.metadata["physics"]["category"] = massScale ? "dynamic" : "static";
			// its collision model (the .phy's): solid as its convex pieces (a hull body's mesh is a hull a draw), moving or not, about its mass's centre
			if ( !uf::graph::colliderOf( graph, meshName ).empty() ) {
				node.metadata["physics"]["type"] = "hull";
				if ( model != graph.made.models.end() && model->second.centered ) node.metadata["physics"]["center"] = node.metadata["physics"]["offset"] = uf::vector::encode( model->second.center );
			}

			node.metadata["holdable"] = (mass <= 35.0f) && !motionDisabled && !preventPickup;
		}
		// bind button
		else if ( node.name == "func_button" ) {
			loadJson["assets"].emplace_back("lua://valve/button.lua");
			// signal to assign a physics body
			if ( ext::json::isNull( node.metadata["physics"] ) ) {
				node.metadata["physics"]["type"] = "bounding box";
			}
		}
		// a brush that is turned off and on (func_brush): solid as the world is unless its Solidity is never (1); its inputs Enable, Disable, Toggle
		else if ( node.name == "func_brush" ) {
			loadJson["assets"].emplace_back("lua://valve/brush.lua");
			if ( ext::json::isNull( node.metadata["physics"] ) ) {
				node.metadata["physics"]["type"] = "mesh";
				node.metadata["physics"]["category"] = metadataValve["Solidity"].as<int>( 0 ) == 1 ? "trigger" : "static";
			}
		}
		// bind a spinning brush
		else if ( ext::json::isObject( metadataValve["rotating"] ) ) {
			node.metadata["rotating"] = metadataValve["rotating"];
			loadJson["assets"].emplace_back("lua://valve/rotating.lua");
			if ( ext::json::isNull( node.metadata["physics"] ) ) { // solid unless its flag 64 says not
				node.metadata["physics"]["type"] = "mesh";
				node.metadata["physics"]["category"] = ( metadataValve["spawnflags"].as<int>( 0 ) & 64 ) ? "trigger" : "static";
			}
		}
		// bind train / moving platform
		else if ( node.name == "func_train" || node.name == "func_track" || node.name == "func_tracktrain" ) {
			loadJson["assets"].emplace_back("lua://valve/train.lua");
			// signal to assign a physics body
			if ( ext::json::isNull( node.metadata["physics"] ) ) {
				node.metadata["physics"]["type"] = "bounding box";
			}
		}
		else if ( node.name == "hostage_entity" ) {
			loadJson["imports"].emplace_back("ent://hostage.json");
			loadJson["assets"].emplace_back( FMT_FORMAT( "valve://models/characters/hostage_0{}.mdl", 1 + node.index % 4 ) );
		}
		// bind breakable
		else if ( node.name == "func_breakable" || node.name.starts_with("breakable_") ) {
			loadJson["assets"].emplace_back("lua://valve/breakable.lua");
			// signal to assign a physics body
			if ( ext::json::isNull( node.metadata["physics"] ) ) {
				node.metadata["physics"]["type"] = "mesh";
				node.metadata["physics"]["category"] = "static";
			}
		}
		// bind lights that are switched or run a pattern (the sun has neither)
		else if ( node.name == "light" || node.name == "light_spot" || node.name == "light_dynamic" || ( node.name == "light_environment" && metadataValve["style"].as<int>(0) >= 32 ) ) {
			const bool switched = metadataValve["targetname"].is<uf::stl::string>() && !metadataValve["targetname"].as<uf::stl::string>().empty();
			if ( switched || metadataValve["style"].as<int>(0) != 0 || metadataValve["pattern"].is<uf::stl::string>() || ( metadataValve["spawnflags"].as<int>(0) & 1 ) != 0 ) {
				loadJson["assets"].emplace_back("lua://valve/light.lua");
			}
		}
		// a ladder is a volume that is climbed, a physics medium given by the importer (ext::valve::loadBsp), it has no body
		else if ( node.name == "func_ladder" ) {
		}
		// bind logic entities (pure I/O, no physics body)
		else if ( node.name.starts_with("logic_") ) {
			if ( node.name == "logic_timer" ) {
				loadJson["assets"].emplace_back("lua://valve/timer.lua");
			} else if ( node.name == "logic_relay" ) {
				loadJson["assets"].emplace_back("lua://valve/relay.lua");
			} else if ( node.name == "logic_counter" ) {
				loadJson["assets"].emplace_back("lua://valve/counter.lua");
			} else if ( node.name == "logic_case" ) {
				loadJson["assets"].emplace_back("lua://valve/case.lua");
			} else if ( node.name == "logic_auto" ) {
				loadJson["assets"].emplace_back("lua://valve/auto.lua");
			}
		}
		else if ( node.name == "math_counter" ) {
			loadJson["assets"].emplace_back("lua://valve/counter.lua");
		}
		// every other func_ brush is solid as the world is (func_wall, func_breakable_surf, func_lod unless its Solid says not, ...), but for the
		// volumes that are passed through: zones, clips of what is not the player, and effects drawn in a volume
		else if ( node.name.starts_with("func_") ) {
			if ( ext::json::isNull( node.metadata["physics"] ) ) {
				static const char* volumes[] = {
					"func_illusionary", "func_areaportal", "func_areaportalwindow", "func_occluder", "func_precipitation", "func_dustmotes",
					"func_dustcloud", "func_smokevolume", "func_clip_vphysics", "func_vehicleclip", "func_buyzone", "func_bomb_target",
					"func_hostage_rescue", "func_no_defuse", "func_water_analog", "func_respawnroom", "func_regenerate", "func_capturezone",
				};
				const bool volume = node.name.starts_with("func_nav_") || std::any_of( std::begin( volumes ), std::end( volumes ), [&]( const char* name ){ return node.name == name; } )
					|| ( node.name == "func_lod" && metadataValve["Solid"].as<int>( 0 ) != 0 );
				node.metadata["physics"]["type"] = "mesh";
				node.metadata["physics"]["category"] = volume ? "trigger" : "static";
			}
		}

		// check if trigger
		if ( node.name.starts_with("trigger_") ) {
			if ( node.name == "trigger_hurt" ) {
				loadJson["assets"].emplace_back("lua://valve/hurt.lua");
			} else {
				loadJson["assets"].emplace_back("lua://valve/trigger.lua");
			}
			// signal to assign a physics body
			if ( ext::json::isNull( node.metadata["physics"] ) ) {
				node.metadata["physics"]["type"] = "bounding box";
				node.metadata["physics"]["category"] = "trigger";
			}
		} else if ( 0 <= node.mesh && node.mesh < graph.meshes.size() ) {
			auto& primitives = storage.primitives.map[graph.primitives[node.mesh]];
			for ( auto& primitive : primitives ) {
				auto materialID = primitive.instance.materialID;
				if ( 0 <= materialID && materialID < (int32_t) storage.materials.keys.size() ) {
					auto& materialName = storage.materials.keys[materialID];
					// attach trigger script + physics body
					if ( materialName == "tools/toolstrigger" ) {
						loadJson["assets"].emplace_back("lua://valve/trigger.lua");
						// signal to assign a physics body
						if ( ext::json::isNull( node.metadata["physics"] ) ) {
							node.metadata["physics"]["type"] = "bounding box";
							node.metadata["physics"]["category"] = "trigger";
						}
						break;
					}
				}
			}
		}
	}

	// convert metadata["dark"] into internal values:
	auto& metadataDark = node.metadata["dark"];
	if ( ext::json::isObject( metadataDark ) ) {
		bool emitsAudio = false;
	
		// bind elevator
		bool isElevator = false; // node.name.find("Elevator") != std::string::npos
		bool isTrap = false; // node.name.find("Trap") != std::string::npos
		if ( ext::json::isArray( metadataDark["scripts"] ) ) {
			ext::json::forEach( metadataDark["scripts"], [&]( ext::json::Value& value ){
				auto script = value.as<uf::stl::string>();
				if ( script.ends_with("Elevator") ) isElevator = true;
				if ( script.starts_with("Trap") ) isTrap = true;
			});
		}

		if ( metadataDark["class_tags"].is<uf::stl::string>() ) {
			emitsAudio = true;
		} else if ( ext::json::isObject( metadataDark["sound"] ) ) {
			emitsAudio = true;
		}

		// bind schema DB
		if ( ext::json::isArray( metadataDark["schema_db"] ) ) {
			UF_MSG_DEBUG_IN(Graph, "Binding schema DB: {}", node.name);
			loadJson["assets"].emplace_back("lua://dark/schema_db.lua");
		}

		// bind io connectivity (not a room's box: its id is its room object's, which has a node of its own)
		if ( !metadataDark["is_room"].as<bool>( false ) && ( ext::json::isArray( metadataDark["connections"] ) || metadataDark["id"].is<int>() ) ) {
			node.metadata["connections"] = metadataDark["connections"];
			loadJson["assets"].emplace_back("lua://dark/io.lua");
			loadJson["assets"].emplace_back("lua://dark/osm.lua");
		}

		// bind door
		if ( ext::json::isObject( metadataDark["door"] ) ) {
			loadJson["assets"].emplace_back("lua://dark/door.lua");
			emitsAudio = true;
		}

		if ( isElevator ) {
			loadJson["assets"].emplace_back("lua://dark/elevator.lua");
			emitsAudio = true;
		}

		// bind songs
		if ( ext::json::isObject( metadataDark["songs"] ) ) {
			loadJson["assets"].emplace_back("lua://dark/music.lua");
			emitsAudio = true;
		}

		// bind trap
		if ( isTrap ) {
			loadJson["assets"].emplace_back("lua://dark/trap.lua");
			emitsAudio = true;
		// bind ambient
		} else if ( ext::json::isObject( metadataDark["sound"] ) ) {
			loadJson["assets"].emplace_back("lua://dark/ambient.lua");
			emitsAudio = true;
		}

		// bind trigger
		auto& physMeta = node.metadata["physics"];
		if ( ext::json::isObject( physMeta ) && physMeta["category"].as<uf::stl::string>("") == "trigger" ) {
			loadJson["assets"].emplace_back("lua://dark/trigger.lua");
		}

		if ( emitsAudio ) loadJson["behaviors"].emplace_back("AudioEmitterBehavior");
	}

	ext::json::Value root; // (where its entity's file is, what its entity's files are from: none, null)
	if ( !graph.settings.root.empty() ) root = graph.settings.root;
	if ( ext::json::isObject( loadJson ) ) {
		loadJson["root"] = root;
		entity.load( loadJson );
	}
	if ( said( "static" ).is<bool>() ) metadata.system.ignoreGraph = said( "static" ).as<bool>();

	// import metadata
	metadataJson.import( node.metadata );
	// what its delta says of its metadata (the editor's changes to a node, by its index), over what it was made with, member by member
	ext::json::overlay( metadataJson, said( "metadata" ) );

	// create as light
	{
		// attempt to resolve a light name
		auto lightName = node.name;
		if ( graph.lights.count( nameID ) > 0 ) lightName = nameID;
		if ( graph.lights.count( lightName ) > 0 ) {
			auto& l = graph.lights[lightName];
			
			const auto& lights = graph.settings.lights;
			metadata.system.ignoreGraph = !uf::renderer::caps().lights || graph.settings.debug.still; // (a renderer that lights with none leaves its lights alone)
			const float LIGHT_POWER_CUTOFF = 0.005f;
			float power = l.intensity * lights.scale;
			float range = l.range;
			if ( range <= 0.0f ) {
				if ( power > LIGHT_POWER_CUTOFF ) {
					range = std::sqrt( (power / LIGHT_POWER_CUTOFF) - 1.0f );
				} else {
					range = 0.001f;
				}
			}
			
			uf::Serializer metadataLight;
			metadataLight["radius"][0] = range;
			metadataLight["radius"][1] = 0.001;
			metadataLight["power"] = power;

			// a source light's own falloff: the importer made its power the one at distance 0 and its range where it ends
			if ( l.attenuation[0] + l.attenuation[1] + l.attenuation[2] > 0.0f ) for ( size_t i = 0; i < 3; ++i ) metadataLight["attenuation"][i] = l.attenuation[i];

			metadataLight["color"][0] = l.color.x;
			metadataLight["color"][1] = l.color.y;
			metadataLight["color"][2] = l.color.z;

			metadataLight["shadows"] = lights.shadows;
			metadataLight["dynamic"] = false;

			// where a source light points, a `pitch` key is the angle turned over
			auto pointLikeSource = [&]( ext::json::Value& valve ) {
				if ( valve["parentname"].is<uf::stl::string>() && !valve["parentname"].as<uf::stl::string>().empty() ) return;
				pod::Vector3f angles = { 0, 0, 0 };
				if ( valve["angles"].is<uf::stl::string>() ) {
					uf::stl::string text = uf::string::replace( valve["angles"].as<uf::stl::string>(), " ", "," );
					ext::json::Value parsed; ext::json::decode( parsed, FMT_FORMAT( "[{}]", text ) );
					angles = uf::vector::decode( parsed, angles );
				}
				if ( !ext::json::isNull( valve["pitch"] ) ) angles.x = -valve["pitch"].as<float>( 0.0f );
				const float pitch = angles.x * (3.14159265358979f / 180.0f), yaw = angles.y * (3.14159265358979f / 180.0f);
				const pod::Vector3f source = { std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch) };
				const pod::Vector3f direction = { -source.y, source.z, source.x };
				const pod::Vector3f forward = { 0, 0, 1 };
				const float cosine = uf::vector::dot( forward, direction );
				if ( cosine > 0.99999f ) node.transform.orientation = uf::quaternion::identity();
				else if ( cosine < -0.99999f ) node.transform.orientation = uf::quaternion::axisAngle( pod::Vector3f{ 1, 0, 0 }, 3.14159265358979f );
				else node.transform.orientation = uf::quaternion::axisAngle( uf::vector::normalize( uf::vector::cross( forward, direction ) ), std::acos( cosine ) );
			};

			// Source spot: `_cone` degrees, full within `_inner_cone`, `_exponent` falloff (Hammer 45, 30, 1)
			if ( node.name == "light_spot" ) {
				auto& valve = node.metadata["valve"];
				const float outer = valve["_cone"].as<float>( 45.0f );
				const float inner = std::min( valve["_inner_cone"].as<float>( 30.0f ), outer );
				metadataLight["type"] = "spot";
				metadataLight["cone"]["outer"] = outer;
				metadataLight["cone"]["inner"] = inner;
				metadataLight["cone"]["exponent"] = valve["_exponent"].as<float>( 1.0f );
				// a shadow map is a frustum, not a hemisphere
				metadataLight["fov"] = std::clamp( outer * 2.0f, 10.0f, 170.0f );
				pointLikeSource( valve );
			}
			else if ( node.name == "light_environment" ) {
				auto& valve = node.metadata["valve"];
				int32_t first = -1;
				for ( size_t i = 0; first < 0 && i < graph.nodes.size(); ++i ) if ( graph.nodes[i].name == "light_environment" ) first = (int32_t) i;

				float red = 255.0f, green = 255.0f, blue = 255.0f, brightness = 200.0f;
				if ( valve["_light"].is<uf::stl::string>() ) {
					std::istringstream stream( valve["_light"].as<uf::stl::string>() );
					stream >> red >> green >> blue;
					if ( !( stream >> brightness ) ) brightness = 200.0f;
				}
				const auto& sun = lights.sun;
				metadataLight["type"] = "directional";
				metadataLight["color"][0] = std::pow( red / 255.0f, 2.2f );
				metadataLight["color"][1] = std::pow( green / 255.0f, 2.2f );
				metadataLight["color"][2] = std::pow( blue / 255.0f, 2.2f );
				metadataLight["power"] = index == first ? brightness / 255.0f * sun.scale : 0.0f;
				// cascade reach and biases are in the shader and behavior, a scene's graph's `lights.sun` may say otherwise
				metadataLight["shadows"] = sun.shadows;
				metadataLight["resolution"] = sun.resolution;
				if ( !sun.cascades.empty() ) for ( const auto cascade : sun.cascades ) metadataLight["cascades"].emplace_back( cascade );
				metadataLight["bias"]["constant"] = 0.0f;
				metadataLight["bias"]["slope"] = 0.0f;
				metadataLight["bias"]["shader"] = 0.0f;
				metadataLight["global"] = true;
				metadataLight["spread"] = valve["SunSpreadAngle"].as<float>( 0.0f );
				pointLikeSource( valve );
			}
			if ( !uf::property::unsaid( lights.bias ) ) {
				metadataLight["bias"] = lights.bias;
			}
			// what its delta says of its light, over the one made
			if ( const auto& over = said( "metadata" ); ext::json::isObject( over ) && over.contains( "light" ) ) ext::json::forEach( over["light"], [&]( const uf::stl::string& key, const ext::json::Value& value ){
				if ( key == "transform" ) return;
				metadataLight[key] = value;
			});

			auto& metadataJson = entity.getComponent<uf::Serializer>();
			entity.load("/light.json");
			// copy

			ext::json::forEach( metadataLight, [&]( const uf::stl::string& key, ext::json::Value& value ) {
				metadataJson["light"][key] = value;
			});
		}
	}

	// set name
	if ( setName ) {
		entity.setName( node.name );
	}

	// reference transform to parent
	auto& transform = entity.getComponent<pod::Transform<>>();
	{
		transform = node.transform;
		if ( node.metadata["debug"]["parent node transforms"].as<bool>(true) ) {
			transform.reference = &parent.getComponent<pod::Transform<>>();
		}
		// what its delta says of its transform, over its own
		const auto& placed = said( "transform" );
		auto says = [&]( const char* key ) { return ext::json::isObject( placed ) && placed.contains( key ) && !ext::json::isNull( placed[key] ); };
		if ( says( "offset" ) && placed["offset"].as<bool>( false ) ) {
			auto parsed = uf::transform::decode( placed, pod::Transform<>{} );
			transform.position += parsed.position;
			transform.orientation = uf::quaternion::multiply( parsed.orientation, transform.orientation );
		} else if ( ext::json::isObject( placed ) ) {
			transform = uf::transform::decode( placed, transform );
			// a bone put somewhere (the editor saves a moved one so) is held there over its animation, as one moved while running is (see the joints' entities in animation.cpp)
			if ( ( says( "position" ) || says( "orientation" ) || says( "rotation" ) || says( "scale" ) ) && !says( "parent" ) ) { node.held = transform; node.holding = true; }
			if ( says( "parent" ) && placed["parent"].is<uf::stl::string>() ) {
				const bool reorient = says( "reorient" ) && placed["reorient"].as<bool>( false );
				auto* parentPointer = uf::graph::find( graph, placed["parent"].as<uf::stl::string>() );
				if ( parentPointer ) {
					auto& parentNode = *parentPointer;
					// entity already exists, bind to its transform
					if ( parentNode.entity && parentNode.entity->hasComponent<pod::Transform<>>() ) {
						auto& parentTransform = parentNode.entity->getComponent<pod::Transform<>>();
						transform = uf::transform::reference( transform, parentTransform, reorient );
						transform.position = -transform.position;
					// doesnt exist, bind to the node transform
					} else {
						transform = uf::transform::reference( transform, parentNode.transform, reorient );
					}
				}
			}
		}
	}

	// temporarily disable models for non-worldspawn
	if ( graph.settings.debug.simple && node.name != "worldspawn" ) node.mesh = -1;

	// 
	if ( 0 <= node.mesh && node.mesh < graph.meshes.size() ) {
		auto model = uf::transform::model( transform );
		node.object = allocateObjectID( storage );
		auto objectKeyName = keyedID( node.object );

		storage.entities.place( node.object, objectKeyName ) = &entity;	
		storage.objects.place( node.object, objectKeyName ) = pod::Instance::Object{
			.model = model,
			.previous = model,
			.color = {1, 1, 1, 1},
		};
		uf::graph::ambientFromMetadata( node.metadata, storage.objects[objectKeyName] );
	#if !UF_ENV_DREAMCAST
		if ( node.name == "skybox" || node.metadata["valve"]["skyboxed"].as<bool>( false ) ) {
			auto& object = storage.objects[objectKeyName];
			object.sky = 1;
			const auto& sky = graph.made.sky;
			if ( sky.fogged ) {
				auto channel = [&]( size_t i ) { return (uint32_t) std::clamp( sky.color[i], 0.0f, 255.0f ); };
				object.fogColor = channel( 0 ) | ( channel( 1 ) << 8 ) | ( channel( 2 ) << 16 ) | 0x1000000u;
				object.fogStart = sky.start;
				object.fogEnd = sky.end;
			}
		}
	#endif
		// moving things get the light of where they are (a body with mass, as it is made: its own with its delta's over it; a skinned one), and `ambient: "probe"` or `ambient.follow`
		const ext::json::Value& moving = metadataJson["physics"];
		const uf::stl::string category = ext::json::isObject( moving ) && moving.contains( "category" ) ? moving["category"].as<uf::stl::string>( "" ) : "";
		const bool massive = ext::json::isObject( moving ) && moving.contains( "mass" ) && moving["mass"].as<float>( 0.0f ) > 0.0f && !( moving.contains( "static" ) && moving["static"].as<bool>( false ) );
		if ( category == "dynamic" || ( category.empty() && massive ) || node.skin >= 0 ||
			 ( node.metadata["ambient"].is<uf::stl::string>() && node.metadata["ambient"].as<uf::stl::string>() == "probe" ) || graph.settings.ambientFollow ) {
			storage.ambientFollowers.insert( objectKeyName );
		}

		if ( node.skin >= 0 && node.skin < graph.skins.size() ) {
			// it has its room in the joints now: the next skinned object's offset starts where the ones before end, so an empty list would put them all at 0
			storage.joints[objectKeyName] = uf::stl::vector<pod::Matrix4f>( storage.skins[graph.skins[node.skin]].joints.size(), uf::matrix::identity() );
		}

		auto& mesh = storage.meshes.map[graph.meshes[node.mesh]];
		auto primitiveName = graph.primitives[node.mesh];
		auto& primitives = storage.primitives.map[primitiveName];

		pod::Instance::Bounds bounds = {};

		auto& grouped = storage.instances[primitiveName];
		for ( auto drawID = 0; drawID < primitives.size(); ++drawID ) {
			pod::Instance newInstance = primitives[drawID].instance;
			newInstance.objectID = node.object;
			if ( node.skin >= 0 && node.skin < graph.skins.size() ) {
				newInstance.jointID = allocateJointID( storage, keyedID(node.object) );
			} else {
				newInstance.jointID = -1;
			}

			bounds.min = uf::vector::min( bounds.min, newInstance.bounds.min );
			bounds.max = uf::vector::max( bounds.max, newInstance.bounds.max );

			grouped.emplace_back(newInstance);
		}

		bounds.center = (bounds.max + bounds.min) * 0.5f;
		bounds.extent = uf::vector::abs(bounds.max - bounds.min) * 0.5f;

		
		// its body (its own, its delta's over it): a shape's size, unless said, its mesh's
		{
			auto& phyziks = metadataJson["physics"];
			node.meshBody = false;
			if ( ext::json::isObject( phyziks ) ) {
				uf::stl::string type = phyziks["type"].as<uf::stl::string>();
				bool isMesh = type == "mesh" || type == "hull";
				node.meshBody = isMesh; // (its mesh is kept for it: uf::graph::evictable)
				if ( !isMesh ) {
					if ( ext::json::isNull( metadataJson["physics"]["center"] ) ) metadataJson["physics"]["center"] = uf::vector::encode( bounds.center );
					if ( ext::json::isNull( metadataJson["physics"]["extent"] ) ) metadataJson["physics"]["extent"] = uf::vector::encode( bounds.extent );
					if ( ext::json::isNull( metadataJson["physics"]["min"] ) ) metadataJson["physics"]["min"] = uf::vector::encode( bounds.min );
					if ( ext::json::isNull( metadataJson["physics"]["max"] ) ) metadataJson["physics"]["max"] = uf::vector::encode( bounds.max );
				}
			}
		}
	}

	for ( auto childIndex : node.children ) {
		uf::graph::process( graph, childIndex, entity );
		graph.nodes[childIndex].parent = index;
	}
}
