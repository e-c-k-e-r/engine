#pragma once

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/image/image.h>

namespace uf {
	namespace graph {
		// a model's picture, drawn on the CPU from its own triangles and textures (loaded into a storage of its own: not the scene's, nothing on the
		// GPU), lit from above the eye and seen from the front, a side and a little above, framed to fill `size` square pixels; transparent around it
		bool UF_API picture( const uf::stl::string& model, uf::Image& out, uint32_t size = 128 );
		// its icon in the cache (data/cache/icons), made on the async thread when it is asked for (two at a time: ask again): the file once it is
		// there, "" until then; `failed` when it could not be made (no triangles, or no such model)
		uf::stl::string UF_API icon( const uf::stl::string& model, uint32_t size = 128, bool* failed = NULL );

		namespace pictures {
			// a triangle to draw: its corners (where, uv, normal), its image (NULL: its colour) and colour, cut where the image is clear (a cutout)
			struct Triangle {
				pod::Vector3f position[3] = {};
				pod::Vector2f uv[3] = {};
				pod::Vector3f normal[3] = {};
				const uf::Image* image = NULL;
				pod::Vector4f color = { 1, 1, 1, 1 };
				bool cutout = false;
			};
			// drawn seen from `toEye` (the way to the eye, from the model), orthographic, framed to fill `size`, depth tested, drawn twice as fine and halved
			uf::Image UF_API draw( const uf::stl::vector<Triangle>& triangles, uint32_t size, const pod::Vector3f& toEye );
		}
	}
}
