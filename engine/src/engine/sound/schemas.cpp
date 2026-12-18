// the sounds a graph's importer made by name and by tags (pod::Graph::Made::schemas: Dark's schema database), as uf::sound resolves them: `schema:name`,
// and `tags:Event StateChange, ...`, the schema whose tags the query matches best (each of its tags said by the query, its value one of the schema's or a
// generic one; one with no tags is never matched so), as the game's tag database picks them; a tie is the first by name
#include <uf/engine/sound/sound.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/singletons/pre_main.h>

#include <algorithm>

namespace {
	using Schema = pod::Graph::Made::Schema;
	using Tags = uf::stl::vector<std::pair<uf::stl::string, uf::stl::string>>;

	const std::pair<uf::stl::string, uf::stl::string>* find( const Tags& tags, const uf::stl::string& key ) {
		for ( const auto& tag : tags ) if ( tag.first == key ) return &tag;
		return nullptr;
	}
	// a schema's value matches a query's: the same, one of its `a|b`, or the schema's key alone
	bool matches( const uf::stl::string& schema, const uf::stl::string& query ) {
		if ( schema.empty() || schema == query ) return true;
		for ( const auto& piece : uf::string::split( schema, "|" ) ) if ( uf::string::trim( piece ) == query ) return true;
		return false;
	}
	// the schemas of the nearest graph over the entity that has any
	const uf::stl::vector<Schema>* schemasOf( uf::Entity* at ) {
		for ( uf::Entity* owner = at; owner; owner = owner->hasParent() ? &owner->getParent() : nullptr ) {
			if ( !owner->hasComponent<pod::Graph>() ) continue;
			const auto& schemas = owner->getComponent<pod::Graph>().made.schemas;
			if ( !schemas.empty() ) return &schemas;
		}
		return nullptr;
	}
	bool resolved( const Schema& schema, uf::sound::Resolved& out ) {
		out.name = schema.name;
		out.waves = schema.waves;
		out.volume = { schema.volume, schema.volume };
		if ( schema.radius > 0.0f ) out.radius = schema.radius;
		out.loop = schema.once ? 0 : 1;
		return !out.waves.empty();
	}

	bool byName( const uf::stl::string& said, uf::Entity* at, uf::sound::Resolved& out ) {
		const auto* list = ::schemasOf( at );
		if ( !list ) return false;
		const auto name = uf::string::lowercase( uf::string::trim( said ) );
		for ( const auto& schema : *list ) if ( schema.name == name ) return ::resolved( schema, out );
		return false;
	}
	bool byTags( const uf::stl::string& said, uf::Entity* at, uf::sound::Resolved& out ) {
		const auto* list = ::schemasOf( at );
		if ( !list ) return false;
		const auto query = uf::graph::tagsOf( said );
		const bool event = ::find( query, "event" ) != nullptr;
		const Schema* best = nullptr;
		int bestScore = -1;
		for ( const auto& schema : *list ) {
			if ( schema.tags.empty() || ( event && !::find( schema.tags, "event" ) ) ) continue;
			int score = 0;
			bool valid = true;
			for ( const auto& [ key, value ] : schema.tags ) {
				const auto* asked = ::find( query, key );
				if ( !asked ) { valid = false; break; }
				if ( ::matches( value, asked->second ) ) score += 10;
				else if ( ::matches( value, "gen" ) || ::matches( value, "generic" ) ) score += 5;
				else { valid = false; break; }
			}
			if ( valid && ( score > bestScore || ( score == bestScore && best && schema.name < best->name ) ) ) { best = &schema; bestScore = score; }
		}
		return best && ::resolved( *best, out );
	}
	static uf::StaticInitialization schemaSounds( []{
		uf::sound::resolver( "schema", &::byName );
		uf::sound::resolver( "tags", &::byTags );
	} );
}
