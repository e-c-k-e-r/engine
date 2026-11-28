#include <uf/engine/object/behaviors/lua.h>

#include <uf/engine/object/object.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/engine/asset/asset.h>
#include <uf/ext/lua/lua.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/singletons/pre_main.h>

namespace {
	// The key of a Lua closure for `profile behaviors`: the interned name of where it is defined (file:line), the same for every entity that runs that script (the report's table is a
	// few dozen slots: a key per closure, one per entity, dropped everything after the first sixty)
	const void* profileKey( const LUA_FUN& script ) {
		static thread_local std::unordered_map<const void*, const void*> keys; // closure -> key
		lua_State* L = script.lua_state();
		script.push( L );
		const void* closure = lua_topointer( L, -1 );
		auto found = keys.find( closure );
		if ( found != keys.end() ) { lua_pop( L, 1 ); return found->second; }
		lua_Debug info;
		const void* key = closure;
		if ( lua_getinfo( L, ">S", &info ) ) { // (pops the function)
			key = uf::profile::intern( uf::stl::string( ( std::string( "lua: " ) + info.short_src + ":" + std::to_string( info.linedefined ) ).c_str() ) );
			uf::profile::behaviorName( key, (const char*) key );
		} else lua_pop( L, 1 );
		keys[closure] = key;
		return key;
	}
	// one closure; what it asks for when it returns: -1 to be called again next tick (anything but the two below), 0 to sleep until the entity is woken (exactly `false`), or the
	// seconds to sleep for (a number above 0: `return 0.5` is "look at me again in half a second", unless the entity is woken before)
	double call( uf::Object& self, const LUA_FUN& script ) {
		uint64_t start = 0; const void* key = NULL;
		if ( uf::profile::enabled ) { key = profileKey( script ); start = uf::profile::now(); }
		auto result = script(self);
		if ( start ) uf::profile::behavior( key, uf::profile::now() - start );
		if ( !result.valid() ) {
			sol::error err = result;
			UF_MSG_ERROR("{}", err.what());
			return -1.0;
		}
		if ( result.return_count() == 0 ) return -1.0;
		if ( result.get_type() == sol::type::boolean ) return result.get<bool>() ? -1.0 : 0.0;
		if ( result.get_type() == sol::type::number ) { double seconds = result.get<double>(); return seconds > 0.0 ? seconds : -1.0; }
		return -1.0;
	}
	void invoke( uf::Object& self, const uf::stl::vector<LUA_FUN>& functions ) {
		for ( auto& script : functions ) call( self, script );
	}
	// the tick closures, the ones that have put themselves to sleep left out until the entity is woken. The token is read first: a wake during the tick must not be slept through
	void invokeTicks( uf::Object& self, uf::LuaBehavior::Metadata& metadata ) {
		const uint32_t token = self.wakeToken();
		auto& functions = metadata.tick;
		bool allAsleep = !functions.empty();
		for ( size_t i = 0; i < functions.size(); ++i ) {
			uf::LuaBehavior::Metadata::TickOptions* options = i < metadata.tickOptions.size() ? &metadata.tickOptions[i] : NULL;
			if ( options && options->sleeps && options->sleptAt == token ) continue; // (asleep)
			const double asked = call( self, functions[i] );
			if ( options && options->sleeps && asked >= 0.0 ) {
				options->sleptAt = token;
				if ( asked > 0.0 ) self.wakeAt( uf::time::current + asked ); // (the wake makes every closure of the entity look again, this one included)
			} else allAsleep = false;
		}
		// every one of them asleep: the scene does not call LuaBehavior::tick at all until the entity is woken (uf::scene::registerSleeper)
		if ( allAsleep ) self.sleepAt( uf::scene::SLEEP_LUA, token ); else self.stayAwake( uf::scene::SLEEP_LUA );
	}
}

UF_BEHAVIOR_REGISTER_CPP(uf::LuaBehavior)
static uf::StaticInitialization LuaBehaviorSleeper( []{ uf::scene::registerSleeper( &uf::LuaBehavior::tick, uf::scene::SLEEP_LUA ); } ); // (asleep when every tick closure is)
UF_BEHAVIOR_TRAITS_CPP(uf::LuaBehavior, ticks = false, renders = false, thread = "")
#define this (&self)
void uf::LuaBehavior::initialize( uf::Object& self ) {	
#if UF_USE_LUA
	if ( !ext::lua::enabled ) return;
	
	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::LUA ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );

		auto script = uf::asset::get<pod::LuaScript>( payload.filename );
		script.env["ent"] = &this->as<uf::Object>();
		ext::lua::run( script );
	/*
		// crashes when trying to destroy the moved component (despite it having no reason to get destroyed)
		auto& script = payload.asComponent ? this->getComponent<pod::LuaScript>() : uf::asset::get<pod::LuaScript>( payload );
		if ( !payload.asComponent ) {
			auto userdata = uf::asset::release( payload.filename );
			this->moveComponent<pod::LuaScript>( userdata );
		}

		script.env["ent"] = &this->as<uf::Object>();
		ext::lua::run( script );
	*/
	});

	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invoke( self, metadata.initialize );
#endif
}
void uf::LuaBehavior::destroy( uf::Object& self ) {
	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invoke( self, metadata.destroy );
}
void uf::LuaBehavior::tick( uf::Object& self ) {
	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invokeTicks( self, metadata );
}
void uf::LuaBehavior::render( uf::Object& self ) {
	auto& metadata = self.getComponent<uf::LuaBehavior::Metadata>();
	::invoke( self, metadata.tick );
}
void uf::LuaBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {}
void uf::LuaBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {}
#undef this