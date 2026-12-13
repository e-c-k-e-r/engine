#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include "backend.h"
#include <uf/ext/vulkan/rendermodes/rendertarget.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/io/fmt.h>
#include <mutex>

// lights' shadow maps: a depth render mode each, a view's while the scene gives its light (setShadows, each frame), drawn when it is due and read through the light's entries in the light buffer
namespace {
	struct Caster {
		uf::renderer::ViewId view = 0;
		uint64_t owner = 0;
		ext::vulkan::RenderTargetRenderMode* mode = NULL;
		pod::Camera::Viewports viewports = {}; // what it is drawn from (written to its camera when it is drawn)
		pod::Vector2ui size = {};
		size_t views = 0;
		bool owed = false; // asked for and not drawn yet
		bool drawn = false; // drawn at all: what it holds is the light's
		uint64_t given = 0; // the setShadows it was last given in
	};
	std::mutex castersMutex;
	uf::stl::vector<Caster> casters;
	uf::stl::unordered_set<const ext::vulkan::RenderMode*> modes; // (the render loop asks)
	// let go of: no longer registered at once, destroyed a tick on (the frames in flight done with it)
	struct Retired { ext::vulkan::RenderTargetRenderMode* mode = NULL; uint8_t ticks = 1; };
	uf::stl::vector<Retired> retired;

	void retire( Caster& caster ) {
		if ( !caster.mode ) return;
		::modes.erase( caster.mode );
		ext::vulkan::unregisterRenderMode( caster.mode );
		::retired.emplace_back( Retired{ caster.mode } );
		caster.mode = NULL;
	}
	ext::vulkan::RenderTargetRenderMode* make( const uf::renderer::Shadow& shadow ) {
		auto* mode = new ext::vulkan::RenderTargetRenderMode(); // (value-initialized, as the component it was)
		auto& renderMode = *mode;
		renderMode.metadata.type = "depth";
		renderMode.metadata.pipeline = "depth";
		if ( ext::vulkan::settings::pipelines::culling ) renderMode.metadata.pipelines.emplace_back( "culling" );
		auto& bias = renderMode.metadata.json["descriptor"]["depth bias"];
		bias["constant"] = shadow.bias.constant;
		bias["slope"] = shadow.bias.slope;
		bias["clamp"] = shadow.bias.clamp;
		renderMode.metadata.views = shadow.views.size();
		renderMode.blitter.process = false;
		renderMode.execute = false;
		renderMode.width = shadow.size.x;
		renderMode.height = shadow.size.y;
		const auto name = FMT_FORMAT( "RT:{}", shadow.owner );
		renderMode.metadata.name = name;
		if ( ext::vulkan::settings::experimental::registerRenderMode ) ext::vulkan::addRenderMode( mode, name );
		ext::vulkan::states::rebuild = true;
		::modes.emplace( mode );
		return mode;
	}
}

bool ext::vulkan::isShadowCaster( const ext::vulkan::RenderMode* mode ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	return ::modes.count( mode ) > 0;
}
// every shadow the view keeps, each frame
void ext::vulkan::setShadows( uf::renderer::ViewId view, const uf::stl::vector<uf::renderer::Shadow>& shadows ) {
	constexpr uint32_t MODE_SPLIT = 0, MODE_CUBEMAP = 1, MODE_SEPARATE_2DS = 2;
	std::lock_guard<std::mutex> lock( ::castersMutex );
	static uint64_t calls = 0;
	const uint64_t call = ++calls;
	// the maps join the texture table, after the graph's images, and the light buffer is filled in where it is read, both in the scene's graph storage until they are the backend's (.agents/RENDERER.md 3.5, 3.6)
	auto& storage = uf::graph::getStorage( uf::scene::getCurrentScene() );
	storage.shadow2Ds.clear();
	storage.shadowCubes.clear();
	uint32_t flatOffset = 0, cubeOffset = 0;
	for ( auto& key : storage.images.keys ) {
		const auto kind = storage.images.map[key].kind;
		if ( kind == uf::renderer::TextureKind::CUBE ) ++cubeOffset;
		else if ( kind == uf::renderer::TextureKind::FLAT ) ++flatOffset;
	}

	for ( auto& shadow : shadows ) {
		Caster* caster = NULL;
		for ( auto& c : ::casters ) if ( c.view == view && c.owner == shadow.owner && c.mode ) { caster = &c; break; }
		if ( caster && ( caster->size != shadow.size || caster->views != shadow.views.size() ) ) ::retire( *caster ); // (made again for what it is now)
		if ( !caster || !caster->mode ) {
			if ( !caster ) {
				for ( auto& c : ::casters ) if ( !c.mode ) { caster = &c; break; }
				if ( !caster ) caster = &::casters.emplace_back();
			}
			*caster = Caster{ .view = view, .owner = shadow.owner, .mode = ::make( shadow ), .size = shadow.size, .views = shadow.views.size() };
		}
		auto& mode = *caster->mode;
		caster->given = call;
		// what was asked for the frame before was drawn when it ran
		if ( caster->owed && mode.executed ) { caster->owed = false; caster->drawn = true; }
		if ( shadow.due ) caster->owed = true;
		mode.execute = mode.metadata.limiter.execute = caster->owed;
		if ( caster->owed ) mode.executed = false;
		for ( size_t i = 0; i < shadow.views.size() && i < uf::camera::maxViews; ++i ) caster->viewports.matrices[i] = { shadow.views[i].view, shadow.views[i].projection };

		if ( shadow.count == 0 || shadow.light + shadow.count >= storage.lights.size() ) continue; // (not read: the last is the buffer's terminator)
		// a map that has not been drawn, and is not about to be (its pass comes before the lighting in the frame it is), is not read: what it holds is whatever the memory had
		const bool readable = caster->drawn || mode.execute;
		// its views as 2D maps (an entry each, or one entry for a point light's 6: typeMap 2, deprecated), or a point light's as a cube
		int32_t index = -1;
		for ( auto& attachment : mode.renderTarget.attachments ) {
			if ( !( attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ) ) continue;
			if ( attachment.descriptor.layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ) continue;
			if ( shadow.typeMap == MODE_CUBEMAP ) {
				index = cubeOffset + storage.shadowCubes.size();
				storage.shadowCubes.emplace_back().aliasAttachment( attachment );
			} else {
				if ( shadow.typeMap == MODE_SEPARATE_2DS ) UF_MSG_WARNING("deprecated feature used: separate Texture2Ds for shadow maps");
				index = flatOffset + storage.shadow2Ds.size();
				for ( size_t v = 0; v < mode.renderTarget.views; ++v ) storage.shadow2Ds.emplace_back().aliasAttachment( attachment, v );
			}
			break;
		}
		// (no attachment yet: it is made in the renderer's tick, after this, and drawn then, but the table the lighting reads is made now)
		for ( uint32_t i = 0; i < shadow.count; ++i ) storage.lights[shadow.light + i].indexMap = readable && index >= 0 ? index + ( shadow.typeMap == MODE_SPLIT ? (int32_t) i : 0 ) : -1;
	}
	for ( auto& texture : storage.shadowCubes ) texture.sampler.descriptor.filter.min = texture.sampler.descriptor.filter.mag = VK_FILTER_LINEAR;
	for ( auto& texture : storage.shadow2Ds ) texture.sampler.descriptor.filter.min = texture.sampler.descriptor.filter.mag = VK_FILTER_LINEAR;
	// the view's that were not given: their lights are gone, or cast none now
	for ( auto& caster : ::casters ) if ( caster.view == view && caster.mode && caster.given != call ) ::retire( caster );
}
// a view's, when it is given back
void ext::vulkan::releaseShadows( uf::renderer::ViewId view ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	for ( auto& caster : ::casters ) if ( caster.view == view ) ::retire( caster );
}
// after the renderer's tick (the maps made this frame are initialized by then): the cameras of the ones drawn this frame; the ones let go of a tick ago destroyed; at the end, every one
void ext::vulkan::tickShadows( bool all ) {
	std::lock_guard<std::mutex> lock( ::castersMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		ext::vulkan::removeRenderMode( r.mode, true );
		r = ::retired.back(); ::retired.pop_back();
	}
	if ( all ) {
		for ( auto& caster : ::casters ) if ( caster.mode ) { ext::vulkan::removeRenderMode( caster.mode, true ); caster.mode = NULL; }
		::casters.clear(); ::modes.clear();
		return;
	}
	for ( auto& caster : ::casters ) {
		if ( !caster.mode || !caster.mode->execute || !caster.mode->hasBuffer( "camera" ) ) continue;
		caster.mode->getBuffer( "camera" ).update( (const void*) &caster.viewports, sizeof( pod::Camera::Viewports ) );
	}
}
#endif
