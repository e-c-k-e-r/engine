#pragma once

#include <uf/config.h>
#include <uf/engine/nav/nav.h>
#include <uf/utils/memory/vector.h>

namespace ext {
	namespace valve {
		// A Source navigation mesh (`maps/<map>.nav`, which the games ship with their maps, in the VPKs) as `uf::nav::Mesh`: its areas (a rectangle with the height of each corner, in the map's units), what each is connected to, the
		// places that it names (the rooms of the map: `TSpawn`, `Garage`) and its ladders. Versions 5 to 16 (CS:S's own are 9). The mesh is in the engine's space, as the map is made into it (see convertPos): `scale` is what the
		// map's units are of a metre. False, and the reason, for a file that is not one or that ends where it should not.
		bool UF_API loadNav( const uf::stl::vector<uint8_t>& data, uf::nav::Mesh& mesh, uf::stl::string& error, float scale = 0.0254f );
	}
}
