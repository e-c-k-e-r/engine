#include <uf/ext/lua/payload.h>
#if UF_USE_LUA
#include <uf/utils/memory/unordered_map.h>

#include <mutex>

namespace {
	struct Registry { std::mutex mutex; uf::stl::unordered_map<uf::stl::string, ext::lua::Payload> hooks; };
	Registry& registry() { static auto* kept = new Registry; return *kept; }
}

void ext::lua::payload( const uf::stl::string& hook, const Payload& payload ) {
	auto& kept = ::registry();
	std::lock_guard<std::mutex> lock( kept.mutex );
	kept.hooks[hook] = payload;
}
const ext::lua::Payload* ext::lua::payloadOf( const uf::stl::string& name ) {
	auto& kept = ::registry();
	if ( kept.hooks.empty() ) return nullptr;
	const auto dot = name.rfind( '.' );
	std::lock_guard<std::mutex> lock( kept.mutex );
	auto it = kept.hooks.find( dot == uf::stl::string::npos ? name : name.substr( 0, dot ) );
	return it == kept.hooks.end() ? nullptr : &it->second;
}
void ext::lua::fromTable( const uf::property::Table& table, void* object, const sol::table& from ) {
	for ( const auto& property : table.properties ) {
		sol::object value = from;
		for ( const auto& key : property.path ) {
			if ( value.get_type() != sol::type::table ) { value = sol::object(); break; }
			value = value.as<sol::table>().raw_get<sol::object>( key );
		}
		const auto type = value.get_type();
		if ( type == sol::type::lua_nil || type == sol::type::none ) continue;
		// (a scalar is a value of its own, not a document: a table's is what a list or an object property is)
		property.codec->read( property.in( object ), ext::lua::toJson( value ) );
	}
}

#endif
