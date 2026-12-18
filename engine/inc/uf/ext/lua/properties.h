#pragma once

#include <uf/ext/lua/lua.h>
#if UF_USE_LUA

namespace ext {
	namespace lua {
		// ent:properties( name, declaration, changed ): its script's own properties (uf::property::Declared), declared once a script, the entity's read from
		// its description; a view of them (props.speed, props.speed = 5, props.sounds.open). With only a name: the view of one it has, nil if none
		//
		//	local props = ent:properties( "door", {
		//		speed = { 100.0, "how fast it moves", min = 0 },                 -- { default, description, options }
		//		axis = { nil, "what it turns about (none: it slides)", kind = "vec3" }, -- no default: nil until said
		//		mode = { "slide", "how it moves", among = { "slide", "rotate" } },
		//		sounds = { open = { "doors/default_move.wav", "as it opens", was = "valve.noise1" } }, -- a group: door.sounds.open, read where an older file says valve.noise1
		//	}, function( name, value ) end ) -- told of each changed (the editor's, the console's, a set's)
		//
		// kinds (else as the default is): bool, int, float, string, vec2, vec3, vec4, colour, list, json; `named = { point = 1, spot = 2 }` an int said by name
		int UF_API properties( lua_State* );
	}
}

#endif
