#include <uf/ext/lua/lua.h>
#if UF_USE_LUA

// a name in a type's table: a method (returned), or a Field (read from the userdata's object)
int ext::lua::native::index( lua_State* L ) {
	lua_pushvalue( L, 2 );
	lua_rawget( L, lua_upvalueindex( 1 ) );
	if ( lua_type( L, -1 ) == LUA_TLIGHTUSERDATA ) {
		const auto* field = static_cast<const Field*>( lua_touserdata( L, -1 ) );
		void* self = *static_cast<void**>( lua_touserdata( L, 1 ) ); // (a userdata starts with the pointer to its object)
		lua_pop( L, 1 );
		field->get( L, static_cast<unsigned char*>( self ) + field->offset );
	}
	return 1;
}
int ext::lua::native::newindex( lua_State* L ) {
	lua_pushvalue( L, 2 );
	lua_rawget( L, lua_upvalueindex( 1 ) );
	if ( lua_type( L, -1 ) != LUA_TLIGHTUSERDATA ) return luaL_error( L, "no field '%s' to set", lua_type( L, 2 ) == LUA_TSTRING ? lua_tostring( L, 2 ) : "?" );
	const auto* field = static_cast<const Field*>( lua_touserdata( L, -1 ) );
	void* self = *static_cast<void**>( lua_touserdata( L, 1 ) );
	lua_pop( L, 1 );
	field->set( L, 3, static_cast<unsigned char*>( self ) + field->offset );
	return 0;
}
#endif
