#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include "backend.h"
#include <uf/ext/vulkan/rendermodes/rendertarget.h>
#include <uf/utils/io/fmt.h>
#include <mutex>

// lightmap bakes: a render mode of the baking pipeline that draws a scene's drawables into the texels of their lightmaps (a layered image their baking shader writes, see drawables.cpp),
// lit by the scene's lights and the shadow maps of the texture table. It runs once to be made, then `frames` times, and stops; what it made is read back a layer at a time
namespace {
	struct Bake {
		uf::renderer::SceneId scene = 0;
		uf::renderer::BakeDesc desc;
		ext::vulkan::RenderTargetRenderMode* mode = NULL;
		ext::vulkan::Texture3D image;
		ext::vulkan::Buffer uniforms;
		uint32_t drawn = 0;
		bool started = false, done = false;
	};
	std::mutex bakesMutex;
	uf::stl::vector<Bake*> bakes( 1, NULL ); // [0]: none
	struct Retired { Bake* bake = NULL; uint8_t ticks = 1; };
	uf::stl::vector<Retired> retired;
	bool immediate = false; // (what the command buffers were before a bake made them immediate)

	Bake* bakeOf( uf::renderer::BakeId id ) { return id && id < ::bakes.size() ? ::bakes[id] : NULL; }
	void release( Bake* bake, bool deferred ) {
		if ( bake->mode ) ext::vulkan::removeRenderMode( bake->mode, true );
		bake->image.destroy( deferred );
		bake->uniforms.destroy( deferred );
		delete bake;
	}
}

uf::renderer::BakeId ext::vulkan::bake( uf::renderer::SceneId scene, const uf::renderer::BakeDesc& desc ) {
	if ( !ext::vulkan::sceneLive( scene ) || desc.size.x == 0 || desc.size.y == 0 ) return 0;
	auto* bake = new Bake();
	bake->scene = scene;
	bake->desc = desc;
	struct { uint32_t lights; uint32_t padding; float exposure; float gamma; } uniforms = { desc.lights, 0, desc.exposure, desc.gamma };
	bake->uniforms.initialize( (const void*) &uniforms, sizeof( uniforms ), uf::renderer::enums::Buffer::UNIFORM );
	bake->image.mips = 0;
	bake->image.fromBuffers( NULL, 0, uf::renderer::enums::Format::R8G8B8A8_UNORM, desc.size.x, desc.size.y, std::max<uint32_t>( desc.layers, 1 ), 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_LAYOUT_GENERAL );

	auto* mode = new ext::vulkan::RenderTargetRenderMode(); // (value-initialized, as the component it was)
	mode->execute = false;
	mode->metadata.type = "depth";
	mode->metadata.pipeline = "baking";
	mode->metadata.samples = 1;
	mode->metadata.json["descriptor"]["cull mode"] = "none";
	mode->width = desc.size.x;
	mode->height = desc.size.y;
	mode->blitter.process = false;
	bake->mode = mode;

	uf::renderer::BakeId id;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		id = (uf::renderer::BakeId) ::bakes.size();
		::bakes.emplace_back( bake );
	}
	const auto name = FMT_FORMAT( "B:{}", id );
	mode->metadata.name = name;
	ext::vulkan::rebindDrawables( scene ); // (its drawables' baking shaders write into its image, before its pass makes their pipelines)
	if ( ext::vulkan::settings::experimental::registerRenderMode ) ext::vulkan::addRenderMode( mode, name );
	ext::vulkan::states::rebuild = true;
	return id;
}
uint32_t ext::vulkan::baked( uf::renderer::BakeId id ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	auto* bake = ::bakeOf( id );
	return bake && bake->started ? bake->drawn : 0;
}
uf::Image ext::vulkan::bakedLayer( uf::renderer::BakeId id, uint32_t layer ) {
	Bake* bake = NULL;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		bake = ::bakeOf( id );
	}
	if ( !bake || layer >= std::max<uint32_t>( bake->desc.layers, 1 ) ) return {};
	vkDeviceWaitIdle( ext::vulkan::device );
	return bake->image.screenshot( layer );
}
void ext::vulkan::destroyBake( uf::renderer::BakeId id ) {
	uf::stl::string name;
	{
		std::lock_guard<std::mutex> lock( ::bakesMutex );
		auto* bake = ::bakeOf( id );
		if ( !bake ) return;
		ext::vulkan::unregisterRenderMode( bake->mode ); // (not drawn from now: destroyed a tick on)
		name = bake->mode->metadata.name;
		::retired.emplace_back( Retired{ bake } );
		::bakes[id] = NULL;
		bool live = false;
		for ( auto* b : ::bakes ) if ( b && b->started ) live = true;
		if ( !live ) ext::vulkan::settings::defaultCommandBufferImmediate = ::immediate;
	}
	ext::vulkan::releaseRenderModeDrawables( name ); // (its drawables' pipelines and sets for its pass go with it; outside the bakes' lock, which binding takes inside the drawables')
}
// what a scene's drawables bake with: its bake's uniforms and image (none: false)
bool ext::vulkan::bakeBindings( uf::renderer::SceneId scene, const ext::vulkan::Buffer*& uniforms, const ext::vulkan::Texture3D*& image ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	for ( auto* bake : ::bakes ) {
		if ( !bake || bake->scene != scene ) continue;
		uniforms = &bake->uniforms;
		image = &bake->image;
		return true;
	}
	return false;
}
// each tick, before anything is recorded: a bake that ran once (made) draws from now, one that drew its frames stops; the ones given back a tick ago are destroyed; at the end, every one
void ext::vulkan::tickBakes( bool all ) {
	std::lock_guard<std::mutex> lock( ::bakesMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		::release( r.bake, !all );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( all ) {
		for ( auto*& bake : ::bakes ) if ( bake ) { ::release( bake, false ); bake = NULL; }
		return;
	}
	bool live = false;
	for ( auto* bake : ::bakes ) {
		if ( !bake ) continue;
		live = true;
		if ( !bake->started ) {
			if ( !bake->mode->executed ) continue;
			bool any = false;
			for ( auto* b : ::bakes ) if ( b && b->started ) any = true;
			if ( !any ) ::immediate = ext::vulkan::settings::defaultCommandBufferImmediate;
			ext::vulkan::settings::defaultCommandBufferImmediate = true;
			bake->started = true;
			bake->mode->execute = true;
			bake->mode->setTarget( "" );
			ext::vulkan::states::rebuild = true;
			UF_MSG_DEBUG_IN(Render, "Bake {}: drawing {} lightmaps", bake->mode->metadata.name, bake->desc.layers);
		} else if ( !bake->done && ++bake->drawn >= bake->desc.frames ) {
			bake->done = true;
			bake->mode->execute = false;
		}
	}
	if ( live ) vkDeviceWaitIdle( ext::vulkan::device ); // (as the baker always has, a bake's frames one at a time)
}
#endif
