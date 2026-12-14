#if UF_USE_PVR

#include "backend.h"
#include <uf/ext/pvr/reference.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/string/ext.h>
#include <uf/spec/window/window.h>
#if UF_ENV_DREAMCAST
#include <dc/pvr.h>
#include <dc/pvr/pvr_dma.h>
#endif

// the PVR backend: each frame, each view's draws as TA parameters; the PC draws them with its reference (its screenshot), the Dreamcast sends them to the PVR
bool ext::pvr::settings::strips = true;
bool ext::pvr::settings::dma = true;
ext::pvr::settings::Lighting ext::pvr::settings::lighting = ext::pvr::settings::Lighting::DIRECTIONAL;

namespace {
	using namespace ext::pvr;

#if UF_ENV_DREAMCAST
	// a frame to the PVR: its registers, then each list in turn by DMA (or through the store queues), drawn while the next is made
	void submit( const Frame& frame ) {
		pvr_wait_ready();
		pvr_scene_begin();
		PVR_SET( PVR_PT_ALPHA_REF, frame.punchThrough );
		pvr_set_bg_color( ( ( frame.background >> 16 ) & 255 ) / 255.0f, ( ( frame.background >> 8 ) & 255 ) / 255.0f, ( frame.background & 255 ) / 255.0f );
		// the fog's, when they change (a frame still drawing may read the new ones: under water, a frame's worth)
		static FogTable written;
		const auto& fog = frame.fog;
		if ( fog.color != written.color || fog.vertexColor != written.vertexColor || fog.density != written.density || memcmp( fog.table, written.table, sizeof( fog.table ) ) != 0 ) {
			PVR_SET( PVR_FOG_TABLE_COLOR, fog.color );
			PVR_SET( PVR_FOG_VERTEX_COLOR, fog.vertexColor );
			PVR_SET( PVR_FOG_DENSITY, fog.density );
			for ( uint32_t i = 0; i < 128; ++i ) PVR_SET( PVR_FOG_TABLE_BASE + i * 4, fog.table[i] );
			written = fog;
		}
		for ( List list : { List::OP, List::PT, List::TR } ) {
			const auto& parameters = frame.lists[(uint8_t) list];
			pvr_list_begin( (pvr_list_t) list );
			if ( !parameters.empty() ) {
				if ( ext::pvr::settings::dma ) pvr_dma_load_ta( parameters.data(), parameters.size() * sizeof( Parameter ), true, NULL, NULL );
				else pvr_prim( parameters.data(), parameters.size() * sizeof( Parameter ) );
			}
			pvr_list_finish();
		}
		pvr_scene_finish();
	}
#endif

	void initialize() {
	#if UF_ENV_DREAMCAST
		// GLdc's sizes: opaque, translucent and punch-through bins of 32, a 640 KB vertex buffer, two overflow bins; the translucent list sorted
		pvr_init_params_t params = { { PVR_BINSIZE_32, PVR_BINSIZE_0, PVR_BINSIZE_32, PVR_BINSIZE_0, PVR_BINSIZE_32 }, 2560 * 256, 0, 0, 0, 2, 0 };
		pvr_init( &params );
		pvr_set_zclip( 0.0f ); // (the background's 1/w, KallistiOS's 0.0001: what is past 10 km, and the sky, would be behind it; the reference's is 0)
	#endif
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
		{
			UF_PROFILE_ZONE( "pvr encode" );
			begin( s, s.frame );
			if ( drawn ) encode( s, *drawn, s.frame );
			encodeWorld( s, drawn, s.frame );
			encodeOverlay( s, s.frame );
		}
	#if UF_ENV_DREAMCAST
		{
			UF_PROFILE_ZONE( "pvr submit" );
			submit( s.frame );
		}
	#else
		{
			UF_PROFILE_ZONE( "pvr reference" );
			reference::draw( s.frame, vram::memory(), s.image );
			if ( uf::renderer::window ) uf::renderer::window->blit( s.image.data.data(), { (int32_t) s.image.width, (int32_t) s.image.height } );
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
			s.frame.lists[(uint8_t) List::OP].size(), s.frame.lists[(uint8_t) List::PT].size(), s.frame.lists[(uint8_t) List::TR].size() );
	}

	const uf::renderer::Backend backend = {
		.name = "pvr",
		.configure = []( ext::json::Value& json ) {
			ext::pvr::settings::strips = json["strips"].as<bool>( ext::pvr::settings::strips );
			ext::pvr::settings::dma = json["dma"].as<bool>( ext::pvr::settings::dma );
			using L = ext::pvr::settings::Lighting;
			const uf::stl::string lighting = json["lighting"].as<uf::stl::string>( "" );
			if ( lighting == "flat" ) ext::pvr::settings::lighting = L::FLAT;
			else if ( lighting == "ambient" ) ext::pvr::settings::lighting = L::AMBIENT;
			else if ( lighting == "directional" ) ext::pvr::settings::lighting = L::DIRECTIONAL;
			else if ( lighting == "vertex" ) ext::pvr::settings::lighting = L::VERTEX;
			else if ( lighting != "" ) UF_MSG_WARNING( "pvr: lighting \"{}\" is none of flat, ambient, directional, vertex", lighting );
		},
		.initialize = initialize,
		.tick = tick,
		.render = render,
		.synchronize = []( uint8_t ) {},
		.flush = []{},
		.destroy = destroy,
		.screenshot = screenshot,
		.describe = describe,
		.caps = {
			.lights = 4, // (a draw's strongest, on its vertices)
			.streams = true,
			.minified = true,
		},
		.createTexture = ext::pvr::createTexture,
		.updateTexture = ext::pvr::updateTexture,
		.destroyTexture = ext::pvr::destroyTexture,
		.overlay = []( const uf::renderer::Overlay& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.overlay.vertices = frame.vertices; s.overlay.indices = frame.indices; s.overlay.textures = frame.textures;
		},
		.worldText = []( const uf::renderer::WorldText& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.worldText.glyphs = frame.glyphs; s.worldText.atlas = frame.atlas; s.worldText.view = frame.view; s.worldText.projection = frame.projection;
		},
		.debug = []( const uf::renderer::Debug& frame ) {
			auto& s = state();
			std::lock_guard<std::mutex> lock( s.mutex );
			s.debug.lines = frame.lines; s.debug.labels = frame.labels; s.debug.atlas = frame.atlas; s.debug.depth = frame.depth; s.debug.width = frame.width;
		},
		.createView = ext::pvr::createView,
		.destroyView = ext::pvr::destroyView,
		.setScale = []( uf::renderer::ViewId, float ) {},
		.setCamera = ext::pvr::setCamera,
		.setSettings = ext::pvr::setSettings,
		.setSky = ext::pvr::setSky,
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
