#pragma once
#if UF_USE_VALVE
#include <uf/config.h>
#include <uf/ext/valve/keyvalues.h>
#include <uf/utils/serialize/serializer.h>

namespace ext {
	namespace valve {
		// a Source game's VGUI scheme (resource/SourceScheme.res) as a Gui skin's keys (skins/<name>.json): bevelled, its BaseSettings' colours
		// (by its Colors' names, or other settings'), its Default font's size, and its name as a font file (tahoma.ttf) before `fonts` (a game's own files)
		ext::json::Value UF_API schemeToSkin( const KeyValues& scheme, const uf::stl::vector<uf::stl::string>& fonts = {} );
		// read from the VFS or a Steam library ("Half-Life 2/hl2/resource/sourcescheme.res"), over its #base files (beside it, or the game's platform/resource),
		// its CustomFontFiles found where the game has them; null when it can't be read
		ext::json::Value UF_API loadScheme( const uf::stl::string& path );
	}
}
#endif
