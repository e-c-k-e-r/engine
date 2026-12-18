// what an entity's description says that nothing claims (no JSON at runtime: every key read after load has an owner), and a scene's of it said once
#include <uf/engine/property/unclaimed.h>
#include <uf/engine/property/property.h>
#include <uf/engine/settings/settings.h>
#include <uf/engine/entity/entity.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>

namespace {
	// engine.debug.properties
	struct Settings {
		bool unclaimed = false;
		static const uf::property::Table& properties() {
			using Self = Settings;
			static const auto table = uf::property::table<Self>( "properties", {
				UF_PROPERTY( unclaimed, "unclaimed", "what a scene's entities' descriptions say that nothing claims, said as it starts (dev builds)" ),
			} );
			return table;
		}
	} settings;
	static uf::StaticInitialization settingsBlock( []{ uf::settings::add( "engine.debug.properties", ::settings ); } );

	// what the engine reads of a description itself, past the tables: how its entity was made (`system`: its file, its graph's node), its I/O's ID, its class
	// and what links to it
	const char* const ENGINE[] = { "system", "io.id", "io.kind", "io.from" };

	// whether it says anything (an object of nothing but nothings does not: what a lookup that made what it looked for left)
	bool says( const ext::json::Value& value ) {
		if ( ext::json::isNull( value ) ) return false;
		if ( !ext::json::isObject( value ) ) return true;
		bool any = false;
		ext::json::forEach( value, [&]( const uf::stl::string&, const ext::json::Value& member ) { any = any || ::says( member ); } );
		return any;
	}
	// whether `path` is `of` or under it
	bool under( const uf::stl::string& path, const uf::stl::string& of ) { return path.size() >= of.size() && path.compare( 0, of.size(), of ) == 0 && ( path.size() == of.size() || path[of.size()] == '.' ); }
}

uf::stl::vector<uf::stl::string> uf::property::unclaimed( uf::Entity& entity ) {
	uf::stl::vector<uf::stl::string> out;
	if ( !entity.hasComponent<uf::Serializer>() ) return out;
	const ext::json::Value& json = entity.getComponent<uf::Serializer>();
	if ( !ext::json::isObject( json ) ) return out;
	// what is claimed (its tables' paths, and those they were), and every path a claim is under (what is known of a key: "light" of light.power)
	uf::stl::vector<uf::stl::string> claimed( std::begin( ::ENGINE ), std::end( ::ENGINE ) );
	for ( const auto& bound : uf::property::of( entity ) ) for ( const auto& property : bound.binding->table->properties ) {
		claimed.emplace_back( property.name );
		for ( const auto& older : property.formerly ) claimed.emplace_back( older );
	}
	uf::stl::unordered_set<uf::stl::string> known;
	for ( const auto& path : claimed ) for ( size_t at = path.find( '.' ); ; at = path.find( '.', at + 1 ) ) {
		known.insert( path.substr( 0, at ) );
		if ( at == uf::stl::string::npos ) break;
	}
	// each thing said (not nothing) that no claim is or has it under it (an object a property is whole), as far as it is known and one step past
	std::function<void( const ext::json::Value&, const uf::stl::string& )> walk = [&]( const ext::json::Value& value, const uf::stl::string& path ) {
		if ( !path.empty() && std::any_of( claimed.begin(), claimed.end(), [&]( const uf::stl::string& claim ) { return ::under( path, claim ); } ) ) return;
		if ( !::says( value ) ) return;
		if ( !ext::json::isObject( value ) ) { out.emplace_back( path ); return; }
		if ( !path.empty() && !known.count( path ) ) { out.emplace_back( path + ".*" ); return; }
		ext::json::forEach( value, [&]( const uf::stl::string& key, const ext::json::Value& member ) { walk( member, path.empty() ? key : path + "." + key ); } );
	};
	walk( json, "" );
	std::sort( out.begin(), out.end() );
	return out;
}

bool uf::property::reportsUnclaimed() {
#if UF_DEV_ENV
	return ::settings.unclaimed;
#else
	return false;
#endif
}

void uf::property::reportUnclaimed( uf::Entity& scene ) {
#if UF_DEV_ENV
	if ( !::settings.unclaimed ) return;
	struct Seen { size_t count = 0; uf::stl::string example; };
	uf::stl::map<uf::stl::string, Seen> keys;
	size_t entities = 0, saying = 0;
	const auto look = [&]( uf::Entity* entity ) {
		if ( !entity ) return;
		++entities;
		const auto found = uf::property::unclaimed( *entity );
		if ( !found.empty() ) ++saying;
		for ( const auto& key : found ) {
			auto& seen = keys[key];
			if ( !seen.count++ ) seen.example = entity->getName();
		}
	};
	look( &scene );
	scene.process( look );
	uf::stl::string text = FMT_FORMAT( "Unclaimed keys in {}: {} of {} entities say {} keys nothing claims", scene.getName(), saying, entities, keys.size() );
	uf::stl::vector<std::pair<uf::stl::string, Seen>> sorted( keys.begin(), keys.end() );
	std::stable_sort( sorted.begin(), sorted.end(), []( const auto& a, const auto& b ) { return a.second.count > b.second.count; } );
	for ( const auto& [ key, seen ] : sorted ) text += FMT_FORMAT( "\n\t{} ({}: {})", key, seen.count, seen.example );
	UF_MSG_INFO( "{}", text );
#endif
}
