#pragma once

#include <uf/config.h>
#include <uf/engine/nav/nav.h>
#include <uf/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// Source .nav as uf::nav::Mesh: areas, connections, named places, ladders; versions 5 to 16
		// in engine space, `scale` is metres per map unit; false and a reason if it isn't one
		bool UF_API loadNav( const uf::stl::vector<uint8_t>& data, uf::nav::Mesh& mesh, uf::stl::string& error, float scale = 0.0254f );
	}
}
