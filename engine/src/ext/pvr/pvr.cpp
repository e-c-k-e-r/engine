#if UF_USE_PVR

#include "backend.h"
#include <uf/ext/pvr/reference.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/string/ext.h>

// the PVR backend (.agents/PVR.md): each frame, each view's draws as TA parameters; the PC draws them with its reference (its screenshot), the Dreamcast sends them to the PVR (step 5)
namespace {
	using namespace ext::pvr;

	void initialize() {
		vram::initialize();
	}
	void tick() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		tickRetired( false );
	}
	void render() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		// the last view with a scene (one draws at a time: the engine's scene)
		const View* drawn = NULL;
		s.views.each( [&]( uint32_t, View& v ) { if ( s.scenes.get( v.scene ) ) drawn = &v; } );
		if ( !drawn ) { s.frame.clear(); return; }
		{
			UF_PROFILE_ZONE( "pvr encode" );
			encode( s, *drawn, s.frame );
		}
	#if !UF_ENV_DREAMCAST
		{
			UF_PROFILE_ZONE( "pvr reference" );
			reference::draw( s.frame, vram::memory(), s.image );
		}
	#endif
	}
	void destroy() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		releaseAll();
		vram::destroy();
	}
	uf::Image screenshot( uf::renderer::Capture ) {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		uf::Image image;
		if ( s.image.data.empty() ) return image;
		uf::stl::vector<uint8_t> pixels( s.image.data.size() * 4 );
		for ( size_t i = 0; i < s.image.data.size(); ++i ) {
			const uint32_t c = s.image.data[i];
			pixels[i * 4 + 0] = ( c >> 16 ) & 255; pixels[i * 4 + 1] = ( c >> 8 ) & 255; pixels[i * 4 + 2] = c & 255; pixels[i * 4 + 3] = 255;
		}
		image.loadFromBuffer( pixels, { s.image.width, s.image.height }, 8, 4 );
		return image;
	}
	uf::stl::string describe() {
		auto& s = state();
		std::lock_guard<std::mutex> lock( s.mutex );
		return FMT_FORMAT( "drawables={} textures={} video memory free={} KB, last frame: draws={} headers={} vertices={} (opaque {}, punch-through {}, translucent {} parameters)",
			s.drawables.size(), s.textures.size(), vram::available() / 1024, s.counts.items, s.counts.headers, s.counts.vertices,
			s.frame.lists[(uint8_t) List::OPAQUE].size(), s.frame.lists[(uint8_t) List::PUNCH_THROUGH].size(), s.frame.lists[(uint8_t) List::TRANSLUCENT].size() );
	}

	const uf::renderer::Backend backend = {
		.name = "pvr",
		.configure = []( ext::json::Value& ) {},
		.initialize = initialize,
		.tick = tick,
		.render = render,
		.synchronize = []( uint8_t ) {},
		.flush = []{},
		.destroy = destroy,
		.screenshot = screenshot,
		.describe = describe,
		.caps = { // (none of the features yet)
			.streams = true,
			.minified = true,
		},
		.createTexture = ext::pvr::createTexture,
		.updateTexture = ext::pvr::updateTexture,
		.destroyTexture = ext::pvr::destroyTexture,
		// the Gui's layer, world text and debug lines: not drawn yet (step 7)
		.overlay = []( const uf::renderer::Overlay& ) {},
		.worldText = []( const uf::renderer::WorldText& ) {},
		.debug = []( const uf::renderer::Debug& ) {},
		.createView = ext::pvr::createView,
		.destroyView = ext::pvr::destroyView,
		.setScale = []( uf::renderer::ViewId, float ) {},
		.setCamera = ext::pvr::setCamera,
		.setSettings = ext::pvr::setSettings,
		.setSky = []( uf::renderer::ViewId, uf::renderer::TextureId ) {}, // (a cube: not drawn yet)
		.setScene = ext::pvr::setScene,
		.createScene = ext::pvr::createScene,
		.destroyScene = ext::pvr::destroyScene,
		.uploadArray = ext::pvr::uploadArray,
		.setImages = ext::pvr::setImages,
		.registerMesh = ext::pvr::registerMesh,
		.updateMesh = ext::pvr::updateMesh,
		.updateDraws = []( uf::renderer::MeshId, const uf::Mesh& ) {}, // (each frame reads its draws)
		.destroyMesh = ext::pvr::destroyMesh,
		.addDrawable = ext::pvr::addDrawable,
		.removeDrawable = ext::pvr::removeDrawable,
		.setVisible = ext::pvr::setVisible,
	};
	[[maybe_unused]] const bool registered = uf::renderer::registerBackend( backend );
}

#endif
