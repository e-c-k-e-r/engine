#pragma once
#if UF_USE_VALVE
#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// Valve KeyValues text: VMT, BSP entity lump, .phy, .vdf
		struct UF_API KeyValues {
			uf::stl::string key;
			uf::stl::string value; // of a pair
			uf::stl::vector<KeyValues> children; // of a block, in the file's order
			bool block = false;

			// first entry with the key, case insensitive like the game's FindKey, NULL if none
			const KeyValues* find( const uf::stl::string& key ) const;
			// value of the last pair with the key, `fallback` when none
			uf::stl::string get( const uf::stl::string& key, const uf::stl::string& fallback = "" ) const;
		};

		struct UF_API KeyValuesOptions {
			bool escapes = false;
			uf::stl::vector<uf::stl::string> defines = { "WIN32", "WINDOWS" };
		};

		// what was read is in `root` even if the text was cut short, false when not whole
		bool UF_API parseKeyValues( KeyValues& root, const uf::stl::string& text, const KeyValuesOptions& options = KeyValuesOptions{} );
	}
}
#endif
