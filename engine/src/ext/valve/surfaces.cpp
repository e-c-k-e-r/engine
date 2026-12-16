// what a Source material is to walk on and hit: its surface (a VMT's $surfaceprop, a model's own), and the sounds of each surface by event, from the
// game's surfaceproperties (scripts/surfaceproperties*.txt: an event's sound script, a surface's base for what it does not say) and its sound scripts
// (scripts/game_sounds*.txt: the waves, how loud, how high)
#include <uf/config.h>
#if UF_USE_VALVE
#include <uf/ext/valve/common.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/utils/io/file.h>
#include <uf/utils/string/ext.h>

#include <mutex>

namespace {
	// what the game's files say, read once (the archives are mounted for as long as the program runs)
	struct Tables {
		bool read = false;
		uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues> surfaces; // by name, lowercase
		uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues> scripts; // by name, lowercase
	};
	std::mutex tablesMutex;
	Tables tables;

	// the files a manifest names under `key` (each the first of its name: a game's own over the ones it is made over), else `fallback`
	uf::stl::vector<uf::stl::string> listed( const uf::stl::string& manifest, const uf::stl::vector<uf::stl::string>& keys, const uf::stl::vector<uf::stl::string>& fallback ) {
		uf::stl::vector<uf::stl::string> files;
		const auto add = [&]( const uf::stl::string& file ) {
			const auto name = uf::string::lowercase( file );
			if ( std::find( files.begin(), files.end(), name ) == files.end() && uf::io::exists( "valve://" + name ) ) files.emplace_back( name );
		};
		ext::valve::KeyValues root;
		if ( uf::io::exists( manifest ) && ext::valve::parseKeyValues( root, uf::io::readAsString( manifest ) ) ) {
			for ( const auto& block : root.children ) for ( const auto& entry : block.children ) {
				if ( entry.block ) continue;
				for ( const auto& key : keys ) if ( uf::string::lowercase( entry.key ) == key ) add( entry.value );
			}
		}
		for ( const auto& file : fallback ) add( file );
		return files;
	}
	// each top block of each file by its name (the first file that has it)
	void readBlocks( const uf::stl::vector<uf::stl::string>& files, uf::stl::unordered_map<uf::stl::string, ext::valve::KeyValues>& into ) {
		for ( const auto& file : files ) {
			ext::valve::KeyValues root;
			ext::valve::parseKeyValues( root, uf::io::readAsString( "valve://" + file ) );
			for ( auto& block : root.children ) {
				if ( !block.block ) continue;
				const auto name = uf::string::lowercase( block.key );
				if ( !into.count( name ) ) into[name] = std::move( block );
			}
		}
	}
	Tables& read() {
		if ( tables.read ) return tables;
		tables.read = true;
		::readBlocks( ::listed( "valve://scripts/surfaceproperties_manifest.txt", { "file" }, { "scripts/surfaceproperties.txt", "scripts/surfaceproperties_hl2.txt" } ), tables.surfaces );
		::readBlocks( ::listed( "valve://scripts/game_sounds_manifest.txt", { "precache_file", "preload_file" }, {
			"scripts/game_sounds_physics.txt", "scripts/game_sounds_player.txt", "scripts/game_sounds_world.txt",
			"scripts/sounds/hl2_game_sounds_player.txt", "scripts/sounds/hl2_game_sounds_physics.txt", "scripts/sounds/hl2_game_sounds_world.txt",
		} ), tables.scripts );
		return tables;
	}

	// a sound script's number, or a range of two ("0.3, 0.5"), or a name it has (VOL_NORM, PITCH_LOW)
	ext::json::Value rangeOf( const uf::stl::string& said, float fallback, const uf::stl::unordered_map<uf::stl::string, float>& names ) {
		float low = fallback, high = fallback;
		const auto parts = uf::string::split( said, "," );
		const auto valueOf = [&]( uf::stl::string part, float otherwise ) {
			part = uf::string::trim( part );
			if ( auto it = names.find( uf::string::uppercase( part ) ); it != names.end() ) return it->second;
			char* end = NULL;
			const float value = std::strtof( part.c_str(), &end );
			return end != part.c_str() ? value : otherwise;
		};
		if ( !said.empty() && !parts.empty() ) { low = valueOf( parts[0], fallback ); high = parts.size() > 1 ? valueOf( parts[1], low ) : low; }
		ext::json::Value range = ext::json::array();
		range.emplace_back( low ); range.emplace_back( high );
		return range;
	}
	// a sound script's waves (what is before a name to say how it is played left off), as archive paths, and how loud and how high (a factor)
	ext::json::Value soundOf( const ext::valve::KeyValues& script ) {
		ext::json::Value sound;
		sound["waves"] = ext::json::array();
		const auto addWave = [&]( const uf::stl::string& wave ) {
			size_t at = 0;
			while ( at < wave.size() && uf::stl::string( "*#@<>^)($?!~%&}" ).find( wave[at] ) != uf::stl::string::npos ) ++at;
			if ( at < wave.size() ) sound["waves"].emplace_back( "valve://sound/" + uf::string::lowercase( uf::string::replace( wave.substr( at ), "\\", "/" ) ) );
		};
		for ( const auto& entry : script.children ) {
			const auto key = uf::string::lowercase( entry.key );
			if ( key == "wave" && !entry.block ) addWave( entry.value );
			else if ( key == "rndwave" && entry.block ) for ( const auto& wave : entry.children ) if ( uf::string::lowercase( wave.key ) == "wave" ) addWave( wave.value );
		}
		sound["volume"] = ::rangeOf( script.get( "volume" ), 1.0f, { { "VOL_NORM", 1.0f } } );
		auto pitch = ::rangeOf( script.get( "pitch" ), 100.0f, { { "PITCH_NORM", 100.0f }, { "PITCH_LOW", 95.0f }, { "PITCH_HIGH", 120.0f } } );
		ext::json::forEach( pitch, [&]( ext::json::Value& p ) { p = p.as<float>( 100.0f ) / 100.0f; });
		sound["pitch"] = pitch;
		return sound;
	}
}

void impl::describeSurfaces( pod::Graph& graph ) {
	static const char* EVENTS[] = { "stepleft", "stepright", "impactsoft", "impacthard", "scrapesmooth", "scraperough", "bulletimpact", "rolling", "break", "strain" };
	auto& sounds = graph.metadata["sounds"];
	uf::stl::vector<uf::stl::string> surfaces; // (the ones its materials are: a surface's base is in its own, and "default" is what the engine says unless one of them is it)
	if ( ext::json::isObject( graph.metadata["surfaces"] ) ) ext::json::forEach( graph.metadata["surfaces"], [&]( const ext::json::Value& surface ) {
		const auto name = uf::string::lowercase( surface.as<uf::stl::string>( "" ) );
		if ( !name.empty() && std::find( surfaces.begin(), surfaces.end(), name ) == surfaces.end() ) surfaces.emplace_back( name );
	});
	std::lock_guard<std::mutex> lock( ::tablesMutex );
	auto& t = ::read();
	for ( const auto& surface : surfaces ) {
		for ( const char* event : EVENTS ) {
			// (the surface's, else its base's, else the game's "default": one with no base is made over it, as the game's own lookup goes)
			uf::stl::string script, at = surface;
			for ( int depth = 0; depth < 16 && script.empty() && !at.empty(); ++depth ) {
				auto found = t.surfaces.find( at );
				if ( found == t.surfaces.end() ) break;
				script = found->second.get( event );
				const auto base = uf::string::lowercase( found->second.get( "base" ) );
				at = !base.empty() ? base : at != "default" ? uf::stl::string( "default" ) : uf::stl::string();
			}
			if ( script.empty() ) continue;
			auto found = t.scripts.find( uf::string::lowercase( script ) );
			if ( found == t.scripts.end() ) continue;
			auto sound = ::soundOf( found->second );
			if ( !sound["waves"].empty() ) sounds[surface][event] = sound;
		}
	}
}
#endif
