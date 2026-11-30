#pragma once
#if UF_USE_VALVE
#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// Valve's KeyValues text, the one syntax of a material's VMT, the entity lump of a BSP, the text of a model's .phy and Steam's .vdf files. It is entries in order, each a key and then either a
		// value or a block of entries in braces; strings are quoted or not (an unquoted one ends at a space, a quote or a brace), `//` is a comment to the end of the line (not inside a string), a quoted
		// string can go over lines, and an entry can be followed by (or have between its key and its value) a condition, `[$WIN32]`, `[!$X360]`, `[$A && $B]`, `[$A || $B]`, that leaves it out when false.
		// A block can have no key (`{ ... }`, the entity lump is a run of them), keys can repeat (an entity's outputs), and what a file says in what order is what the tree has
		struct UF_API KeyValues {
			uf::stl::string key;
			uf::stl::string value; // of a pair
			uf::stl::vector<KeyValues> children; // of a block, in the file's order
			bool block = false; // a block, whatever it holds (an empty one is not a pair with no value)

			// the first entry of this block with the key (in any case, as the game's own `FindKey`), NULL when it has none
			const KeyValues* find( const uf::stl::string& key ) const;
			// the value of the last pair of this block with the key: a later one overrides an earlier one, as in a dictionary built in order. `fallback` when it has none
			uf::stl::string get( const uf::stl::string& key, const uf::stl::string& fallback = "" ) const;
		};

		struct UF_API KeyValuesOptions {
			bool escapes = false; // `\n` `\t` `\\` `\"` in a quoted string are what they say. Steam's .vdf has them; a VMT's backslashes are the separators of a path, so not by default
			uf::stl::vector<uf::stl::string> defines = { "WIN32", "WINDOWS" }; // what a `$NAME` of a condition is true for (the PC's, so what is read is the same on every platform the engine is built for)
		};

		// What was read is in `root` (a block with no key) whatever the text is, so the tail of a file that is cut short, or has a stray brace, is still what it was up to there; false when the text was not whole:
		// an unclosed block or quote, a key with no value, a brace that closes nothing
		bool UF_API parseKeyValues( KeyValues& root, const uf::stl::string& text, const KeyValuesOptions& options = KeyValuesOptions{} );
	}
}
#endif
