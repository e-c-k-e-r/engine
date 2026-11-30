// The lightmaps that change when their lights do (see lightmap.inl)
#include <uf/engine/graph/graph.h>
#include <uf/utils/time/time.h>
#include <uf/utils/debug/profile.h>
#include <uf/engine/scene/scene.h>

namespace {
	// Source's own light styles 1 to 12: a pattern of letters, a tenth of a second each, 'a' dark, 'm' as it is baked and 'z' two and a half times that (the lighting is what the face says, times this). 0 is steady.
	const char* const PRESETS[13] = {
		"m",
		"mmnmmommommnonmmonqnmmo",
		"abcdefghijklmnopqrstuvwxyzyxwvutsrqponmlkjihgfedcba",
		"mmmmmaaaaammmmmaaaaaabcdefgabcdefg",
		"mamamamamama",
		"jklmnopqrstuvwxyzyxwvutsrqponmlkj",
		"nmonqnmomnmomomno",
		"mmmaaaabcdefgmmmmaaaammmmmmmmmaaaaabcdefgmmmmmmm",
		"mmmaaammmaaammmabcdefaaaammmmabcdefmmmaaaa",
		"aaaaaaaazzzzzzzz",
		"mmamammmmammamamaaamammma",
		"abcdefghijklmnopqrrqponmlkjihgfedcba",
		"mmnnmmnnnmmnn",
	};

	float levelOf( const pod::LightLayers& lights, int32_t id ) {
		auto it = lights.levels.find( id );
		return it == lights.levels.end() ? 1.0f : it->second;
	}
	// (the lock is the caller's)
	void setLevel( pod::LightLayers& lights, int32_t id, float level ) {
		level = std::max( level, 0.0f );
		if ( std::abs( levelOf( lights, id ) - level ) < 1.0e-4f ) return;
		lights.levels[id] = level;
		lights.changed.insert( id );
	}
}

pod::Vector3f uf::lightmap::decode( const uint8_t* rgbe ) {
	if ( rgbe[3] == 0 ) return { 0, 0, 0 };
	const float scale = std::ldexp( 1.0f / 255.0f, (int) rgbe[3] - 128 );
	return { rgbe[0] * scale, rgbe[1] * scale, rgbe[2] * scale };
}
void uf::lightmap::encode( const pod::Vector3f& color, uint8_t* rgbe ) {
	const float most = std::max( color.x, std::max( color.y, color.z ) );
	if ( !( most > 1.0e-6f ) ) { rgbe[0] = rgbe[1] = rgbe[2] = rgbe[3] = 0; return; }
	int exponent = 0;
	std::frexp( most, &exponent );
	const float scale = std::ldexp( 255.0f, -exponent );
	rgbe[0] = (uint8_t) std::clamp( std::lround( color.x * scale ), 0l, 255l );
	rgbe[1] = (uint8_t) std::clamp( std::lround( color.y * scale ), 0l, 255l );
	rgbe[2] = (uint8_t) std::clamp( std::lround( color.z * scale ), 0l, 255l );
	rgbe[3] = (uint8_t) std::clamp( exponent + 128, 1, 255 );
}
float uf::lightmap::level( const pod::LightLayers& lights, int32_t id ) {
	return levelOf( lights, id );
}
float uf::lightmap::preset( int32_t style, double seconds ) {
	if ( style < 0 || style > 12 ) return 1.0f;
	const char* pattern = PRESETS[style];
	const size_t length = std::strlen( pattern );
	const char letter = pattern[ (size_t) std::max( 0.0, std::floor( seconds * 10.0 ) ) % length ];
	return std::max( 0, letter - 'a' ) / 12.0f;
}

void uf::lightmap::composite( const pod::LightmapTile& tile, const pod::LightLayers& lights, uint8_t* out ) {
	const size_t texels = (size_t) tile.size.x * tile.size.y;
	if ( texels == 0 ) return;

	// the layers that are lit at all
	struct Lit { const uint8_t* pixels; float level; };
	uf::stl::vector<Lit> lit;
	for ( auto& layer : tile.layers ) {
		const float level = levelOf( lights, layer.id );
		if ( level > 0.0f && layer.pixels.size() >= texels * 4 ) lit.push_back({ layer.pixels.data(), level });
	}
	const bool hasBase = tile.base.size() >= texels * 4;
	// (nothing but what is always on: as it is)
	if ( lit.empty() ) {
		if ( hasBase ) std::memcpy( out, tile.base.data(), texels * 4 );
		else std::memset( out, 0, texels * 4 );
		return;
	}
	for ( size_t i = 0; i < texels; ++i ) {
		pod::Vector3f sum = hasBase ? uf::lightmap::decode( &tile.base[i * 4] ) : pod::Vector3f{ 0, 0, 0 };
		for ( auto& l : lit ) sum = sum + uf::lightmap::decode( l.pixels + i * 4 ) * l.level;
		uf::lightmap::encode( sum, out + i * 4 );
	}
}

void uf::graph::setLightLevel( pod::Graph::Storage& storage, int32_t id, float level ) {
	std::lock_guard<std::mutex> lock(*storage.mutex);
	::setLevel( storage.lightLayers, id, level );
}
void uf::graph::setLightLevel( int32_t id, float level ) {
	uf::graph::setLightLevel( uf::graph::getStorage( uf::scene::getCurrentScene() ), id, level );
}
float uf::graph::lightLevel( int32_t id ) {
	auto& storage = uf::graph::getStorage( uf::scene::getCurrentScene() );
	std::lock_guard<std::mutex> lock(*storage.mutex);
	return levelOf( storage.lightLayers, id );
}

size_t uf::graph::updateLightmaps( pod::Graph::Storage& storage, bool upload ) {
	auto& lights = storage.lightLayers;
	if ( lights.atlases.empty() ) return 0;
	// the styles the engine runs itself
	if ( lights.presetStyles ) for ( int32_t style = 1; style <= 12; ++style ) ::setLevel( lights, style, uf::lightmap::preset( style, uf::time::current ) );
	if ( lights.changed.empty() ) return 0;

	UF_PROFILE_ZONE("graph tick: lightmaps");
	auto changed = std::move( lights.changed );
	lights.changed.clear();

	size_t made = 0;
	uf::stl::vector<uint8_t> scratch;
	for ( auto& [key, tiles] : lights.atlases ) {
		auto found = storage.images.map.find( key );
		if ( found == storage.images.map.end() ) continue;
		auto& image = found->second.data;
		const size_t width = image.size.x, height = image.size.y;
		// (the atlas is kept on the CPU for this: a platform that lets go of it after uploading does not do so for these)
		if ( image.getPixels().size() < width * height * 4 ) continue;
		uint8_t* pixels = const_cast<uint8_t*>( image.getPixelsPtr() );

		bool dirty = false;
		pod::Vector2ui low = { (uint32_t) width, (uint32_t) height }, high = { 0, 0 };
		for ( auto& tile : tiles ) {
			bool affected = false;
			for ( auto& layer : tile.layers ) if ( changed.count( layer.id ) ) { affected = true; break; }
			if ( !affected || tile.coord.x + tile.size.x > width || tile.coord.y + tile.size.y > height ) continue;

			scratch.resize( (size_t) tile.size.x * tile.size.y * 4 );
			uf::lightmap::composite( tile, lights, scratch.data() );
			for ( uint32_t y = 0; y < tile.size.y; ++y ) std::memcpy( pixels + ( ( (size_t) tile.coord.y + y ) * width + tile.coord.x ) * 4, scratch.data() + (size_t) y * tile.size.x * 4, (size_t) tile.size.x * 4 );

			dirty = true; ++made;
			low = { std::min( low.x, tile.coord.x ), std::min( low.y, tile.coord.y ) };
			high = { std::max( high.x, tile.coord.x + tile.size.x ), std::max( high.y, tile.coord.y + tile.size.y ) };
		}
		if ( !dirty || !upload ) continue;

		auto& texture = found->second.handle;
		if ( !texture.generated() ) continue;
	#if UF_USE_VULKAN
		// what changed, as one rectangle
		const uint32_t w = high.x - low.x, h = high.y - low.y;
		scratch.resize( (size_t) w * h * 4 );
		for ( uint32_t y = 0; y < h; ++y ) std::memcpy( scratch.data() + (size_t) y * w * 4, pixels + ( ( (size_t) low.y + y ) * width + low.x ) * 4, (size_t) w * 4 );
		texture.updateRegion( scratch.data(), scratch.size(), low.x, low.y, w, h );
	#else
		texture.update( image );
	#endif
	}
	return made;
}

// What a graph keeps of its light layers when it is saved: the structure in its json, the pixels in one blob after it (the base of each tile and then its layers, in the order the json lists them)
bool uf::lightmap::pack( const pod::LightLayers& lights, const uf::stl::vector<uf::stl::string>& imageKeys, ext::json::Value& json, uf::stl::vector<uint8_t>& blob ) {
	size_t atlasIndex = 0;
	for ( auto& key : imageKeys ) {
		auto it = lights.atlases.find( key );
		if ( it == lights.atlases.end() || it->second.empty() ) continue;
		auto& atlas = json["atlases"][atlasIndex++];
		atlas["image"] = key;
		size_t tileIndex = 0;
		for ( auto& tile : it->second ) {
			auto& entry = atlas["tiles"][tileIndex++];
			entry["x"] = tile.coord.x; entry["y"] = tile.coord.y;
			entry["w"] = tile.size.x; entry["h"] = tile.size.y;
			entry["base"] = tile.base.size();
			blob.insert( blob.end(), tile.base.begin(), tile.base.end() );
			size_t layerIndex = 0;
			for ( auto& layer : tile.layers ) {
				auto& l = entry["layers"][layerIndex++];
				l["id"] = layer.id;
				l["length"] = layer.pixels.size();
				blob.insert( blob.end(), layer.pixels.begin(), layer.pixels.end() );
			}
		}
	}
	if ( atlasIndex == 0 ) return false;
	size_t levelIndex = 0;
	for ( auto& pair : lights.levels ) {
		json["levels"][levelIndex][0] = pair.first;
		json["levels"][levelIndex][1] = pair.second;
		++levelIndex;
	}
	json["presetStyles"] = lights.presetStyles;
	return true;
}
bool uf::lightmap::unpack( ext::json::Value& json, const uf::stl::vector<uint8_t>& blob, const uf::stl::string& keyPrefix, pod::LightLayers& lights ) {
	if ( !ext::json::isArray( json["atlases"] ) ) return false;
	pod::LightLayers loaded;
	size_t at = 0;
	bool ok = true;
	ext::json::forEach( json["atlases"], [&]( ext::json::Value& atlas ){
		if ( !ok ) return;
		auto& tiles = loaded.atlases[keyPrefix + atlas["image"].as<uf::stl::string>()];
		ext::json::forEach( atlas["tiles"], [&]( ext::json::Value& entry ){
			if ( !ok ) return;
			pod::LightmapTile tile;
			tile.coord = { entry["x"].as<uint32_t>(), entry["y"].as<uint32_t>() };
			tile.size = { entry["w"].as<uint32_t>(), entry["h"].as<uint32_t>() };
			auto take = [&]( size_t length, uf::stl::vector<uint8_t>& out ) {
				// (the pixels of a tile are four bytes a texel, or none for a base that is not there)
				if ( length > blob.size() - at ) { ok = false; return; }
				out.assign( blob.begin() + at, blob.begin() + at + length );
				at += length;
			};
			take( entry["base"].as<size_t>(), tile.base );
			ext::json::forEach( entry["layers"], [&]( ext::json::Value& l ){
				if ( !ok ) return;
				pod::LightmapTile::Layer layer;
				layer.id = l["id"].as<int32_t>();
				take( l["length"].as<size_t>(), layer.pixels );
				tile.layers.emplace_back( std::move( layer ) );
			});
			if ( ok ) tiles.emplace_back( std::move( tile ) );
		});
	});
	if ( !ok ) return false;
	ext::json::forEach( json["levels"], [&]( ext::json::Value& pair ){
		loaded.levels[pair[0].as<int32_t>()] = pair[1].as<float>();
	});
	loaded.presetStyles = json["presetStyles"].as<bool>( false );

	for ( auto& pair : loaded.atlases ) lights.atlases[pair.first] = std::move( pair.second );
	for ( auto& pair : loaded.levels ) lights.levels.emplace( pair.first, pair.second );
	lights.presetStyles = lights.presetStyles || loaded.presetStyles;
	return true;
}
