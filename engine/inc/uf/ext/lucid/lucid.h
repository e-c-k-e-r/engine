#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>

// lucid's link (a project of its own, linked into a Dreamcast build when it is built beside the engine): a console started by lucid's stub
// is driven over its cable, the PC's `lucid console` one more channel for the engine console's lines, the PC's request to stop a quit
namespace ext {
	namespace lucid {
		// (false where lucid is not built in, and when the program was not started by its stub: booted from a disc, or under dcload)
		extern UF_API bool linked;

		bool UF_API initialize( const uf::stl::string& name );
		// once a frame: what the PC asked of the program
		void UF_API tick();
		// a whole line from the PC's console; and text for it
		bool UF_API read( uf::stl::string& line );
		void UF_API write( const uf::stl::string& text );
	}
}
