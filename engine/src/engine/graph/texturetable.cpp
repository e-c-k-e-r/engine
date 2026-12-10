#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/residency.h>

#if UF_USE_VULKAN
#include <uf/ext/vulkan/texturetable.h>

namespace {
	// slot contents: view, sampler, layout, or the missing texture without a view
	VkDescriptorImageInfo infoOf( const uf::renderer::Texture& texture, const uf::renderer::Texture& missing ) {
		const auto& from = texture.view != VK_NULL_HANDLE ? texture : missing;
		VkDescriptorImageInfo info = {}; info.sampler = from.sampler.sampler; info.imageView = from.view; info.imageLayout = from.layout;
		return info;
	}
}

bool uf::graph::updateTextureTable( pod::Graph::Storage& storage, const pod::SceneTextures& sceneTextures, size_t* indexSkybox ) {
	STATIC_THREAD_LOCAL(uf::stl::vector<VkDescriptorImageInfo>, flat);
	STATIC_THREAD_LOCAL(uf::stl::vector<VkDescriptorImageInfo>, cube);
	flat.clear(); cube.clear();

	for ( auto& key : storage.images.keys ) {
		auto& texture = storage.images.map[key].handle;
		if ( texture.viewType == uf::renderer::enums::Image::VIEW_TYPE_2D ) flat.emplace_back( infoOf( texture, uf::renderer::Texture2D::empty ) );
	}
	for ( auto& texture : storage.shadow2Ds ) flat.emplace_back( infoOf( texture, uf::renderer::Texture2D::empty ) );

	// the cube maps, one of which can be the sky of the map (see `Storage::sky`)
	uf::stl::string skyKey; { std::lock_guard<std::mutex> lock( *storage.mutex ); skyKey = storage.sky; }
	bool skyInStorage = false; size_t sky = 0;
	for ( auto& key : storage.images.keys ) {
		auto& texture = storage.images.map[key].handle;
		if ( texture.viewType != uf::renderer::enums::Image::VIEW_TYPE_CUBE ) continue;
		if ( !skyKey.empty() && key == skyKey && texture.generated() ) { sky = cube.size(); skyInStorage = true; }
		cube.emplace_back( infoOf( texture, uf::renderer::TextureCube::empty ) );
	}
	for ( auto& texture : storage.shadowCubes ) cube.emplace_back( infoOf( texture, uf::renderer::TextureCube::empty ) );
	if ( !skyInStorage ) sky = cube.size();
	cube.emplace_back( infoOf( sceneTextures.skybox, uf::renderer::TextureCube::empty ) );
	if ( indexSkybox ) *indexSkybox = sky;

	return ext::vulkan::textureTable().update( flat, cube );
}
#endif
