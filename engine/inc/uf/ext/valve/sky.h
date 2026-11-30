#pragma once

#include <uf/config.h>
#include <uf/utils/math/vector.h>

namespace ext {
	namespace valve {
		// a Source skybox is six pictures (named `ft bk lf rt up dn`, in that order here, of a map's `skyname`: `materials/skybox/<skyname>ft.vtf`...) of a cube about the viewer
		struct UF_API SkyFace {
			const uint8_t* pixels = NULL; // (RGBA, 8 bits each)
			uint32_t width = 0, height = 0;
		};
		// where the way a ray goes (in the engine's axes: x right, y up, z forward, the Source map's x forward, y left and z up turned to them as the importers do) falls on the faces: which one (the index in `ft bk lf rt up dn`)
		// and where on it, `s` and `t` from -1 to 1 along the picture's width and down its height. The pictures are as seen from outside the cube (the way along one that is to the right of the one before is the
		// next of the faces going to the left): found from the seams of the stock skies, and the position of the sun of `hav` against the `light_environment` of the map it is made for
		size_t UF_API skyFaceOf( const pod::Vector3f& direction, float& s, float& t );
		// the six faces as a cube map (what graphics APIs call the layers: +x -x +y -y +z -z, stacked, a layer after another, each `size` by `size`): false if a face has no pixels
		bool UF_API skyToCube( const SkyFace faces[6], uint32_t size, uf::stl::vector<uint8_t>& pixels );
		// the sky of Garry's Mod's `painted` (a shader that an `env_skypaint` entity drives) as a cube map of the same layout: a gradient from `bottom` at the horizon (and below it) to `top` overhead (what `fadeBias` makes
		// of how soon: smaller is later), and a disc of `sun` about the direction `sunDirection` (Source's axes) of an angular `sunSize` (what the entity's `sunsize` is, a number of degrees) when there is one. Colours are 0 to 1
		// the pictures of an HDR sky are RGBA of 16 bit floats: as 8 bit ones, what is more than 1 held at 1 (there is no exposure to bring it back) and what is less than 0 at 0
		void UF_API skyNarrow( const uint16_t* rgba, size_t texels, uf::stl::vector<uint8_t>& pixels );
		void UF_API skyPaint( uint32_t size, const pod::Vector3f& top, const pod::Vector3f& bottom, float fadeBias, const pod::Vector3f& sunDirection, float sunSize, const pod::Vector3f& sun, uf::stl::vector<uint8_t>& pixels );
	}
}
