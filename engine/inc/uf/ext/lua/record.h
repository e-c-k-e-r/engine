#pragma once

// a script's value in an entity record, as bytes

#include <uf/config.h>

#if UF_USE_LUA
#include <uf/ext/lua/lua.h>
#include <uf/engine/record/record.h>

namespace ext {
	namespace lua {
		// nil, booleans, numbers, strings and tables up to `depth`; false for anything else (function, userdata)
		bool UF_API pack( const sol::object& value, uf::record::Writer& writer, int depth = 6 );
		// What was packed: nil when the reader is not ok
		sol::object UF_API unpack( uf::record::Reader& reader, sol::state_view state, int depth = 6 );
	}
}
#endif
