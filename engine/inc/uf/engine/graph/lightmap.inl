// What makes a baked lightmap change when its lights do: Source's light styles and Dark's animated lights. A face that has them keeps, with the light that is always on, the light of each of the others on its own (what the face
// would be with only that light on); the atlas has the sum of them at the lights' brightness, and is made again, for the faces that have the light, when that changes (see uf::graph::updateLightmaps).
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>

namespace pod {
	struct UF_API LightmapTile {
		struct Layer {
			int32_t id = 0;                    // the light: Source's light style, Dark's animated light (an object's number)
			uf::stl::vector<uint8_t> pixels;   // RGBE, as the atlases have it (4 bytes a texel, the size of the tile)
		};
		pod::Vector2ui coord = {};             // where it is in its atlas, and how big (without the padding)
		pod::Vector2ui size = {};
		uf::stl::vector<uint8_t> base;         // the light that is always on, RGBE (empty: none)
		uf::stl::vector<Layer> layers;
	};

	struct UF_API LightLayers {
		uf::stl::unordered_map<uf::stl::string, uf::stl::vector<pod::LightmapTile>> atlases; // by the key of the atlas's image
		uf::stl::unordered_map<int32_t, float> levels;     // how bright each light is, 0 to 2.5 or so (a light not in here is 1)
		uf::stl::unordered_set<int32_t> changed;           // the lights whose level is not what the atlases were last made with
		bool presetStyles = false;                         // Source's: styles 1 to 12 are patterns that the engine runs itself (see lightmap.cpp)

		// what the layers take (the bytes of the pixels)
		size_t bytes() const {
			size_t total = 0;
			for ( auto& pair : atlases ) for ( auto& tile : pair.second ) {
				total += tile.base.size();
				for ( auto& layer : tile.layers ) total += layer.pixels.size();
			}
			return total;
		}
		bool empty() const { return atlases.empty(); }
	};
}
