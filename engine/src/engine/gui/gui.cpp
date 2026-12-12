#include <uf/engine/gui/gui.h>
#include <uf/engine/gui/panel.h>
#include "common.h"
#include <uf/engine/scene/scene.h>
#include <uf/utils/time/time.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/file.h>
#include <uf/engine/ext.h>

#include <algorithm>
#include <uf/utils/memory/map.h>
#include <mutex>

namespace {
	uf::renderer::RenderTargetRenderMode* gui = NULL;
	uf::stl::vector<std::pair<uf::stl::string, std::function<void()>>> overlays;
	double cardUntil = 0.0;
	float fixedScale = 0.0f; // 0: auto
	void releaseImmediate(); // the immediate layer's graphic

	// rects, both fonts, an outline and a clipped block
	void card() {
		const auto size = uf::gui::screen();
		const pod::Vector4f panel = { 32, 32, 520, 300 };
		uf::gui::rect( panel, { 0.05f, 0.06f, 0.09f, 0.85f } );
		uf::gui::rect( { panel.x, panel.y, panel.z, 4 }, { 0.9f, 0.6f, 0.2f, 1 } );
		float y = panel.y + 12;
		y += uf::gui::text( { panel.x + 12, y }, "Gui test card", { .size = 32 } ).y;
		y += uf::gui::text( { panel.x + 12, y }, "Proportional: The quick brown fox jumps over the lazy dog.", { .size = 18 } ).y;
		y += uf::gui::text( { panel.x + 12, y }, "Monospace:    0123456789 {}[]()<>=+-*/ ;:'\",.?!@#$%^&|~`", { .size = 18, .color = { 0.6f, 0.9f, 0.6f, 1 }, .mono = true } ).y;
		y += uf::gui::text( { panel.x + 12, y }, "Outlined", { .size = 28, .color = { 1, 0.8f, 0.3f, 1 }, .outline = 1.0f } ).y;
		const pod::Vector4f box = { panel.x + 12, y + 6, 240, 48 };
		uf::gui::rect( box, { 1, 1, 1, 0.1f } );
		uf::gui::clip( box );
		uf::gui::text( { box.x - 20, box.y - 6 }, "clipped clipped clipped clipped\nclipped clipped clipped", { .size = 24, .mono = true } );
		uf::gui::unclip();
		const auto measured = uf::gui::measure( "measured", { .size = 24 } );
		uf::gui::rect( { panel.x + 280, y + 6, measured.x, measured.y }, { 0.2f, 0.4f, 1, 0.4f } );
		uf::gui::text( { panel.x + 280, y + 6 }, "measured", { .size = 24 } );
		uf::gui::text( { size.x - 220, size.y - 40 }, FMT_FORMAT( "{}x{}", size.x, size.y ), { .size = 20, .mono = true } );
	}
}

void uf::gui::initialize() {
	if ( ::gui ) return;
	::gui = new uf::renderer::RenderTargetRenderMode;
	auto& renderMode = *::gui;
	renderMode.blitter.descriptor.renderMode = "Swapchain";
	renderMode.blitter.descriptor.subpass = 0;
	renderMode.metadata.type = "single";
	renderMode.metadata.name = "Gui";
	renderMode.metadata.json["vr"] = true;
	uf::renderer::addRenderMode( &renderMode, "Gui" );
	if ( uf::config["engine"]["gui"]["scale"].is<float>() ) uf::gui::scale( uf::config["engine"]["gui"]["scale"].as<float>() );
	if ( uf::config["engine"]["gui"]["skin"].is<uf::stl::string>() ) uf::gui::useSkin( uf::config["engine"]["gui"]["skin"].as<uf::stl::string>() );

	uf::console::registerCommand( "perf", "The frame's and the threads' cost on screen (F3): `perf [off|on|timeline]`", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
		const auto& what = arguments.empty() ? uf::stl::string() : arguments[0];
		uf::gui::perf::show( what == "off" ? 0 : what == "timeline" ? 2 : what == "on" ? 1 : ( uf::gui::perf::shown() + 1 ) % 3 );
		const char* names[] = { "off", "on", "timeline" };
		return FMT_FORMAT( "perf {}", names[uf::gui::perf::shown()] );
	});
	uf::console::registerCommand( "gui", "The Gui: `gui scale [n|auto]`, `gui card [seconds]` (a test card), `gui console [open|close|toggle]`, `gui [panels]` (the panels' Guis: each panel's box), `gui open <file>` (a Gui entity into the scene), `gui skin [name]` (the panels' default look: skins/<name>.json, read again), `gui imgui` (imgui's demo in a panel, or closed)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
		if ( !arguments.empty() && arguments[0] == "console" ) {
			const auto& how = arguments.size() > 1 ? arguments[1] : uf::stl::string();
			if ( how == "open" || how == "close" ) uf::gui::console::show( how == "open" );
			else if ( how == "toggle" ) uf::gui::console::show( !uf::gui::console::opened() );
			return uf::gui::console::opened() ? "the console is open" : "the console is closed";
		}
		if ( !arguments.empty() && arguments[0] == "scale" ) {
			if ( arguments.size() > 1 ) uf::gui::scale( arguments[1] == "auto" ? 0.0f : (float) std::atof( arguments[1].c_str() ) );
			return FMT_FORMAT( "scale {:.2f}{}", uf::gui::scale(), ::fixedScale > 0.0f ? "" : " (auto)" );
		}
		if ( arguments.empty() || arguments[0].empty() || arguments[0] == "panels" ) return uf::gui::describe();
		if ( arguments[0] == "skin" ) {
			if ( arguments.size() > 1 && !uf::gui::useSkin( arguments[1] ) ) return "error: no skin at skins/" + arguments[1] + ".json";
			uf::stl::string read;
			for ( const auto& name : uf::gui::skins() ) read += ( read.empty() ? "" : ", " ) + name;
			return FMT_FORMAT( "skin {} (read: {})", uf::gui::skin().name, read );
		}
		if ( arguments.size() > 1 && arguments[0] == "open" ) {
			if ( uf::scene::scenes.empty() ) return "error: no scene";
			auto* opened = uf::scene::getCurrentScene().loadChildPointer( arguments[1], true );
			return opened ? FMT_FORMAT( "opened {} ({})", opened->getName(), opened->getUid() ) : "error: could not open " + arguments[1];
		}
		if ( arguments[0] == "imgui" ) return uf::gui::imguiDemo();
		if ( !arguments.empty() && arguments[0] == "card" ) {
			::cardUntil = uf::time::current + ( arguments.size() > 1 ? std::atof( arguments[1].c_str() ) : 10.0 );
			return "drawing the test card";
		}
		return "error: no `gui " + arguments[0] + "`";
	});
}
void uf::gui::overlay( const uf::stl::string& name, const std::function<void()>& draw ) {
	auto it = std::find_if( ::overlays.begin(), ::overlays.end(), [&]( const auto& o ) { return o.first == name; } );
	if ( !draw ) { if ( it != ::overlays.end() ) ::overlays.erase( it ); return; }
	if ( it != ::overlays.end() ) it->second = draw;
	else ::overlays.emplace_back( name, draw );
}
void uf::gui::tick() {
	if ( !::gui ) return;
	uf::gui::panels();
	for ( auto& [ _, draw ] : ::overlays ) draw();
	if ( uf::time::current < ::cardUntil ) ::card();
	uf::gui::perf::tick();
	uf::gui::console::tick();
	auto& blitter = ::gui->blitter;
	if ( !blitter.material.hasShader( "fragment" ) ) return;
	struct {
		float time = 0;
		float gamma = 1.0f;
		float exposure = 1.0f;
		uint32_t padding = 0;
	} uniforms = { .time = (float) uf::time::current };
	auto& shader = blitter.material.getShader( "fragment" );
	shader.updateBuffer( (const void*) &uniforms, sizeof( uniforms ), shader.getUniformBuffer( "UBO" ) );
}
void uf::gui::terminate() {
	if ( !::gui ) return;
	uf::renderer::removeRenderMode( ::gui, true );
	::gui = NULL;
	::releaseImmediate();
}
uf::renderer::RenderMode* uf::gui::renderMode() { return ::gui; }

float uf::gui::scale() { return ::fixedScale > 0.0f ? ::fixedScale : std::max( 1.0f, (float) uf::renderer::settings::height / 1080.0f ); }
void uf::gui::scale( float scale ) { ::fixedScale = std::max( 0.0f, scale ); }
pod::Vector2f uf::gui::screen() { const float s = uf::gui::scale(); return { (float) uf::renderer::settings::width / s, (float) uf::renderer::settings::height / s }; }

namespace {
	uf::stl::vector<uf::stl::string> faces = { "Coolvetica.ttf", "consola.ttf" }; // the proportional, the monospace, then what skins name
}
int uf::gui::font( const uf::stl::string& file ) {
	if ( file.empty() ) return -1;
	for ( size_t i = 0; i < ::faces.size(); ++i ) if ( ::faces[i] == file ) return (int) i;
	const bool whole = file[0] == '/' || ( file.size() > 1 && file[1] == ':' ); // (a path of its own: a game's font)
	if ( !uf::io::exists( whole ? file : uf::io::root + "/fonts/" + file ) ) return -1;
	::faces.emplace_back( file );
	return (int) ::faces.size() - 1;
}

#if ( UF_USE_VULKAN || UF_USE_OPENGL ) && UF_USE_TRUETYPE
#include <uf/engine/scene/scene.h>
#include <uf/utils/text/glyph.h>
#include <uf/utils/text/graphic.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/image/atlas.h>
#include <uf/utils/image/image.h>
#include <uf/utils/io/file.h>

#if UF_USE_VULKAN
namespace {
	struct ImmediateVertex {
		pod::Vector2f position;
		pod::Vector2f uv;
		pod::Vector4f color;
		pod::Vector2f style;
		pod::Vector4f shape; // a round box's half size, radius and edge
		static uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
	};
}
UF_VERTEX_DESCRIPTOR(ImmediateVertex,
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, color)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, style)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, shape)
)
#endif

namespace {
	pod::GlyphSettings faceOf( int font ) { return { .alignment = "", .font = ::faces[font], .size = 64, .spread = 6, .padding = { 6, 6 } }; }
#if UF_USE_VULKAN
	uf::renderer::Graphic* immediate = NULL; // the render mode's, not a scene's
#else
	// GL draws with no shader: every item is triangles of a colour on a texture, the glyphs' (solids on a white tile of theirs) or an image's
	struct FlatVertex { pod::Vector3f position; pod::Vector2f uv; pod::Vector4f color; };
	struct Run { uf::renderer::Texture2D::Descriptor texture; uint32_t first = 0, count = 0; }; // a draw: its indices
	uf::stl::vector<FlatVertex> flatVertices;
	uf::stl::vector<uint32_t> flatIndices;
	uf::renderer::CommandBuffer commands; // the frame's draws, which the Gui render mode's overlay runs
	bool overlaid = false;
	const uf::stl::string WHITE = "gui white";
#endif

	struct Corner { pod::Vector2f p, uv; pod::Vector4f c; };
	struct Item {
		pod::Vector4f box; // pixels
		pod::Vector4f color;
		pod::Vector4f clip; // pixels, w < 0: none
		float outline = 0.0f;
		int font = -1; // -1: a solid rect
		uint16_t pixels = 0; // a glyph drawn at this size as it is (small text), 0: from the signed distances
		uint64_t code = 0;
		bool quad = false; // four corners of its own (a line, a turned box), not the box: cut to the clip as a polygon
		pod::Vector2f corners[4] = {};
		int image = -1; // an image's slot (from 1): its uvs, `uv` for a box, `uvs` for a quad's corners
		pod::Vector4f uv = {};
		pod::Vector2f uvs[4] = {};
		float round = 0.0f, ring = 0.0f; // corners' radius, an edge's width (0: filled): a round box
		bool shaded = false; // a quad's colour a corner (`colors`), not `color`
		pod::Vector4f colors[4] = {};
		int batch = -1; // triangles of their own (imgui's): ::batches'
	};
	struct Batch { uf::stl::vector<Corner> corners; uf::stl::vector<uint32_t> indices; };
	std::mutex mutex;
	uf::stl::vector<Item> frame;
	uf::stl::vector<Batch> batches; // the frame's
	pod::Vector4f clipping = { 0, 0, -1, -1 };

	uf::Atlas atlas; // the fonts' glyphs
	uf::renderer::Texture2D glyphs; // its texture, the graphic's first

	// images as they are: a texture each, made the first time one is drawn; those of a frame are the graphic's after the glyphs, a slot each (the shader's IMAGES)
	constexpr size_t IMAGE_SLOTS = 256; // (a spawn menu's icons: the array is partially bound, as every pipeline's)
	struct Picture { uf::renderer::Texture2D texture; pod::Vector2f size = {}; bool tried = false; };
	uf::stl::unordered_map<uf::stl::string, Picture> pictures;
	uf::stl::vector<uf::renderer::Texture2D> retired; // made again under their name: a frame may still draw them
	uf::stl::vector<uf::stl::string> framed; // this frame's, slot = index + 1
	uf::stl::vector<uf::stl::string> bound; // the graphic's
	Picture* picture( const uf::stl::string& filename ) {
		if ( filename.empty() ) return NULL;
		auto& p = ::pictures[filename];
		if ( !p.tried ) {
			p.tried = true;
			uf::Image image;
			if ( image.open( uf::io::resolveURI( filename ), false ) ) {
				p.texture.loadFromImage( image );
				const auto d = image.getDimensions();
				p.size = { (float) d.x, (float) d.y };
			} else UF_MSG_ERROR( "gui: no image at {}", filename );
		}
		return p.size.x > 0.0f ? &p : NULL;
	}
	// an image's slot this frame (from 1), 0: no room (under ::mutex)
	int slotOf( const uf::stl::string& name ) {
		auto it = std::find( ::framed.begin(), ::framed.end(), name );
		if ( it != ::framed.end() ) return (int) ( it - ::framed.begin() ) + 1;
		if ( ::framed.size() + 1 >= ::IMAGE_SLOTS ) { static bool told = false; if ( !told ) { told = true; UF_MSG_WARNING( "gui: more than {} images in a frame, the rest are not drawn", ::IMAGE_SLOTS - 1 ); } return 0; }
		::framed.emplace_back( name );
		return (int) ::framed.size();
	}
#if UF_USE_VULKAN
	// the graphic's textures: the glyphs (made again when the atlas was), then the frame's images
	void bindTextures( uf::renderer::Graphic& graphic, bool remade, const uf::stl::vector<uf::stl::string>& images ) {
		if ( remade ) { ::glyphs.destroy( true ); ::glyphs.loadFromImage( ::atlas.getAtlas() ); }
		graphic.material.textures.clear();
		graphic.material.textures.emplace_back().aliasTexture( ::glyphs );
		for ( const auto& name : images ) graphic.material.textures.emplace_back().aliasTexture( ::pictures[name].texture );
		::bound = images;
	}
	size_t seeded = 0; // the faces whose printable ones are in it
	uf::Mesh mesh;
	// what its buffers have: a frame the same as the one before is not uploaded again
	uf::stl::vector<ImmediateVertex> drawnVertices;
	uf::stl::vector<uint32_t> drawnIndices;
	bool sameVertex( const ImmediateVertex& a, const ImmediateVertex& b ) { // (by its fields: the padding between them is anything)
		return !memcmp( &a.position, &b.position, sizeof( a.position ) ) && !memcmp( &a.uv, &b.uv, sizeof( a.uv ) ) && !memcmp( &a.color, &b.color, sizeof( a.color ) ) && !memcmp( &a.style, &b.style, sizeof( a.style ) ) && !memcmp( &a.shape, &b.shape, sizeof( a.shape ) );
	}
#endif
	struct Metrics { float cap = 0.0f, space = 0.0f; bool made = false; };
	uf::stl::vector<Metrics> fonts;

	// small text without an outline is drawn from glyphs made at its size (signed distances blur and thin out there)
	const float BITMAP_BELOW = 20.5f;
	pod::GlyphSettings settingsOf( int font, uint16_t pixels ) {
		pod::GlyphSettings settings = ::faceOf( font );
		if ( pixels ) { settings.size = pixels; settings.spread = 0; settings.padding = { 1, 1 }; }
		return settings;
	}
	const Metrics& metricsOf( int font ) {
		if ( ::fonts.size() < ::faces.size() ) ::fonts.resize( ::faces.size() );
		auto& m = ::fonts[font];
		if ( m.made ) return m;
		m.made = true;
		const auto face = ::faceOf( font );
		if ( const auto* h = uf::glyph::metrics( 'H', face ) ) m.cap = (float) h->bearing.y;
		if ( const auto* s = uf::glyph::metrics( ' ', face ) ) m.space = (float) s->advance.x;
		if ( m.cap <= 0.0f ) m.cap = face.size * 0.7f;
		if ( m.space <= 0.0f ) m.space = face.size * 0.3f;
		return m;
	}
	// lays out a string from `at`; with `out` the glyphs are added to it. Returns its size
	pod::Vector2f layout( const pod::Vector2f& at, const uf::stl::string& string, const uf::gui::Style& style, uf::stl::vector<Item>* out ) {
		const int font = style.font >= 0 && style.font < (int) ::faces.size() ? style.font : style.mono ? 1 : 0;
		const auto& m = metricsOf( font );
		const float scale = style.size / (float) ::faceOf( font ).size;
		const float line = std::ceil( style.size * 1.25f );
		const float cap = m.cap * scale;
	#if UF_USE_VULKAN
		const uint16_t pixels = style.outline <= 0.0f && style.size < BITMAP_BELOW ? (uint16_t) std::max( 6l, std::lround( style.size ) ) : 0;
	#else
		const uint16_t pixels = (uint16_t) std::max( 6l, std::lround( style.size ) ); // (no shader for signed distances: every glyph is made at its size)
	#endif
		const auto settings = settingsOf( font, pixels );
		const float glyphScale = style.size / (float) settings.size;
		float x = at.x, baseline = at.y + ( line - cap ) * 0.5f + cap, width = 0.0f;
		size_t lines = 1;
		const size_t first = out ? out->size() : 0;
		for ( char raw : string ) {
			uint64_t c = (uint8_t) raw;
			if ( c == '\n' ) { width = std::max( width, x - at.x ); x = at.x; baseline += line; ++lines; continue; }
			if ( c == '\t' ) { x += m.space * scale * 4.0f; continue; }
			if ( c == ' ' ) { x += m.space * scale; continue; }
			if ( c < 32 || c > 126 ) c = '?';
			const auto* g = uf::glyph::metrics( c, settings );
			if ( !g ) continue;
			if ( out ) {
				Item item;
				// the glyph's image is padded on every side: its top-left is the padding before where the font puts the glyph
				pod::Vector2f corner = { x + ( g->bearing.x - (float) settings.padding[0] ) * glyphScale, baseline - ( g->bearing.y + (float) settings.padding[1] ) * glyphScale };
				if ( pixels ) corner = { std::round( corner.x ), std::round( corner.y ) };
				item.box = { corner.x, corner.y, g->size.x * glyphScale, g->size.y * glyphScale };
				item.color = style.color; item.clip = clipping; item.font = font; item.pixels = pixels; item.code = c;
				out->emplace_back( item );
			}
			x += g->advance.x * glyphScale;
		}
		width = std::max( width, x - at.x );
		// an outline is drawn under every glyph of the string, or each glyph's edge covers its neighbour's fill
		if ( out && style.outline > 0.0f ) {
			const size_t last = out->size();
			for ( size_t i = first; i < last; ++i ) { Item edge = (*out)[i]; edge.outline = style.outline; out->emplace_back( edge ); }
			std::rotate( out->begin() + first, out->begin() + last, out->end() );
		}
		return { width, line * lines };
	}
	// cuts a convex shape's corners (and their uvs) to the clip, a half-plane at a time: what is left, 0 to n + 4 corners
	uf::stl::vector<Corner> cutPolygon( const Corner* corners, size_t n, const pod::Vector4f& clip ) {
		uf::stl::vector<Corner> poly( corners, corners + n ), next;
		if ( clip.z < 0.0f ) return poly;
		// (inside: x >= clip.x, x <= clip.x + w, y >= clip.y, y <= clip.y + h)
		const auto side = [&]( const Corner& c, int edge ) {
			switch ( edge ) { case 0: return c.p.x - clip.x; case 1: return clip.x + clip.z - c.p.x; case 2: return c.p.y - clip.y; default: return clip.y + clip.w - c.p.y; }
		};
		for ( int edge = 0; edge < 4 && !poly.empty(); ++edge ) {
			next.clear();
			for ( size_t i = 0; i < poly.size(); ++i ) {
				const auto& a = poly[i];
				const auto& b = poly[( i + 1 ) % poly.size()];
				const float da = side( a, edge ), db = side( b, edge );
				if ( da >= 0.0f ) next.emplace_back( a );
				if ( ( da >= 0.0f ) != ( db >= 0.0f ) ) {
					const float t = da / ( da - db );
					next.emplace_back( Corner{ a.p + ( b.p - a.p ) * t, a.uv + ( b.uv - a.uv ) * t, a.c + ( b.c - a.c ) * t } );
				}
			}
			poly.swap( next );
		}
		return poly;
	}
	// cuts a box (and its uvs) to the clip; false when nothing is left
	bool cut( pod::Vector4f& box, pod::Vector4f& uv, const pod::Vector4f& clip ) {
		if ( clip.z < 0.0f ) return true;
		const float x0 = std::max( box.x, clip.x ), y0 = std::max( box.y, clip.y );
		const float x1 = std::min( box.x + box.z, clip.x + clip.z ), y1 = std::min( box.y + box.w, clip.y + clip.w );
		if ( x1 <= x0 || y1 <= y0 ) return false;
		const float u0 = uv.x + ( uv.z - uv.x ) * ( x0 - box.x ) / box.z, u1 = uv.x + ( uv.z - uv.x ) * ( x1 - box.x ) / box.z;
		const float v0 = uv.y + ( uv.w - uv.y ) * ( y0 - box.y ) / box.w, v1 = uv.y + ( uv.w - uv.y ) * ( y1 - box.y ) / box.w;
		box = { x0, y0, x1 - x0, y1 - y0 }; uv = { u0, v0, u1, v1 };
		return true;
	}
	void releaseImmediate() {
	#if UF_USE_VULKAN
		delete ::immediate; ::immediate = NULL;
		::drawnVertices.clear(); ::drawnIndices.clear();
	#else
		if ( ::overlaid ) ::commands.destroy();
		::overlaid = false; ::flatVertices.clear(); ::flatIndices.clear();
	#endif
		::glyphs.destroy( false );
		for ( auto& [ _, p ] : ::pictures ) p.texture.destroy( false );
		for ( auto& t : ::retired ) t.destroy( false );
		::pictures.clear(); ::retired.clear(); ::framed.clear(); ::bound.clear();
	}
}

// asked in Gui pixels, kept in the screen's (a glyph is made at the size it is drawn at)
namespace {
	uf::gui::Style scaled( const uf::gui::Style& style, float s ) { auto out = style; out.size *= s; return out; }
}
void uf::gui::rect( const pod::Vector4f& box, const pod::Vector4f& color ) {
	if ( box.z <= 0.0f || box.w <= 0.0f || color.w <= 0.0f ) return;
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.box = box * s; item.color = color; item.clip = ::clipping;
	::frame.emplace_back( item );
}
void uf::gui::rounded( const pod::Vector4f& box, const pod::Vector4f& color, float radius, float width ) {
	if ( radius <= 0.0f && width <= 0.0f ) return uf::gui::rect( box, color );
	if ( box.z <= 0.0f || box.w <= 0.0f || color.w <= 0.0f ) return;
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.box = box * s; item.color = color; item.clip = ::clipping;
	item.round = std::min( std::max( 0.0f, radius ) * s, std::min( item.box.z, item.box.w ) * 0.5f ); item.ring = std::max( 0.0f, width ) * s;
	::frame.emplace_back( item );
}
void uf::gui::quad( const pod::Vector2f& a, const pod::Vector2f& b, const pod::Vector2f& c, const pod::Vector2f& d, const pod::Vector4f& color ) {
	if ( color.w <= 0.0f ) return;
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.quad = true; item.color = color; item.clip = ::clipping;
	item.corners[0] = a * s; item.corners[1] = b * s; item.corners[2] = c * s; item.corners[3] = d * s;
	::frame.emplace_back( item );
}
void uf::gui::gradient( const pod::Vector4f& box, const pod::Vector4f colors[4] ) {
	if ( box.z <= 0.0f || box.w <= 0.0f ) return;
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.quad = true; item.shaded = true; item.clip = ::clipping;
	item.corners[0] = pod::Vector2f{ box.x, box.y } * s; item.corners[1] = pod::Vector2f{ box.x + box.z, box.y } * s;
	item.corners[2] = pod::Vector2f{ box.x + box.z, box.y + box.w } * s; item.corners[3] = pod::Vector2f{ box.x, box.y + box.w } * s;
	for ( int i = 0; i < 4; ++i ) item.colors[i] = colors[i];
	::frame.emplace_back( item );
}
void uf::gui::line( const pod::Vector2f& a, const pod::Vector2f& b, float width, const pod::Vector4f& color ) {
	const pod::Vector2f along = b - a;
	const float length = std::sqrt( along.x * along.x + along.y * along.y );
	if ( length <= 1.0e-4f ) return;
	const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( width * 0.5f / length );
	uf::gui::quad( a + side, b + side, b - side, a - side, color );
}
void uf::gui::image( const pod::Vector4f& box, const uf::stl::string& filename, const pod::Vector4f& uv, const pod::Vector4f& color, float turn, const pod::Vector2f& pivot ) {
	if ( box.z <= 0.0f || box.w <= 0.0f || color.w <= 0.0f || !::picture( filename ) ) return;
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	const int slot = ::slotOf( filename );
	if ( !slot ) return;
	Item item; item.color = color; item.clip = ::clipping; item.image = slot; item.uv = uv;
	if ( turn == 0.0f ) { item.box = box * s; ::frame.emplace_back( item ); return; }
	// turned about its pivot: a quad
	const float r = turn * 3.14159265358979f / 180.0f, c = std::cos( r ), sn = std::sin( r );
	const pod::Vector2f centre = { box.x + box.z * pivot.x, box.y + box.w * pivot.y };
	const pod::Vector2f corners[4] = { { box.x, box.y }, { box.x + box.z, box.y }, { box.x + box.z, box.y + box.w }, { box.x, box.y + box.w } };
	const pod::Vector2f uvs[4] = { { uv.x, uv.y }, { uv.z, uv.y }, { uv.z, uv.w }, { uv.x, uv.w } };
	item.quad = true;
	for ( int i = 0; i < 4; ++i ) {
		const pod::Vector2f d = corners[i] - centre;
		item.corners[i] = pod::Vector2f{ centre.x + d.x * c - d.y * sn, centre.y + d.x * sn + d.y * c } * s;
		item.uvs[i] = uvs[i];
	}
	::frame.emplace_back( item );
}
pod::Vector2f uf::gui::imageSize( const uf::stl::string& filename ) {
	const auto* p = ::picture( filename );
	return p ? p->size : pod::Vector2f{};
}
void uf::gui::image( const uf::stl::string& name, const uint8_t* rgba, const pod::Vector2ui& size ) {
	if ( name.empty() || !rgba || size.x == 0 || size.y == 0 ) return;
	auto& p = ::pictures[name];
	if ( p.size.x > 0.0f ) { ::retired.emplace_back( p.texture ); p.texture = uf::renderer::Texture2D{}; }
	uf::Image image;
	image.loadFromBuffer( rgba, size, 8, 4 );
	p.texture.loadFromImage( image );
	p.size = { (float) size.x, (float) size.y };
	p.tried = true;
}
void uf::gui::triangles( const uf::stl::vector<Vertex>& vertices, const uf::stl::vector<uint32_t>& indices, const uf::stl::string& image, const pod::Vector4f& clip ) {
	if ( vertices.empty() || indices.size() < 3 ) return;
	if ( !image.empty() && !::picture( image ) ) return;
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item;
	// cut to both
	const auto& a = clip, & b = ::clipping;
	if ( a.z < 0.0f ) item.clip = b;
	else if ( b.z < 0.0f ) item.clip = a;
	else {
		const float x0 = std::max( a.x, b.x ), y0 = std::max( a.y, b.y ), x1 = std::min( a.x + a.z, b.x + b.z ), y1 = std::min( a.y + a.w, b.y + b.w );
		item.clip = { x0, y0, std::max( 0.0f, x1 - x0 ), std::max( 0.0f, y1 - y0 ) };
	}
	if ( !image.empty() && !( item.image = ::slotOf( image ) ) ) return;
	item.batch = (int) ::batches.size();
	auto& batch = ::batches.emplace_back();
	batch.corners.reserve( vertices.size() );
	for ( const auto& v : vertices ) batch.corners.emplace_back( Corner{ v.position, image.empty() ? pod::Vector2f{ -1, -1 } : v.uv, v.color } );
	batch.indices = indices;
	::frame.emplace_back( item );
}
pod::Vector2f uf::gui::text( const pod::Vector2f& at, const uf::stl::string& string, const Style& style ) {
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	return ::layout( at * s, string, ::scaled( style, s ), &::frame ) / s;
}
pod::Vector2f uf::gui::measure( const uf::stl::string& string, const Style& style ) {
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	return ::layout( {}, string, ::scaled( style, s ), NULL ) / s;
}
float uf::gui::lineHeight( const Style& style ) { const float s = uf::gui::scale(); return std::ceil( style.size * s * 1.25f ) / s; }
void uf::gui::clip( const pod::Vector4f& box ) { const float s = uf::gui::scale(); std::lock_guard<std::mutex> lock( ::mutex ); ::clipping = box * s; }
void uf::gui::unclip() { std::lock_guard<std::mutex> lock( ::mutex ); ::clipping = { 0, 0, -1, -1 }; }
pod::Vector4f uf::gui::clipping() { const float s = uf::gui::scale(); std::lock_guard<std::mutex> lock( ::mutex ); return ::clipping.z < 0.0f ? ::clipping : ::clipping / s; }

#if UF_USE_VULKAN
void uf::gui::flush() {
	uf::stl::vector<Item> items;
	uf::stl::vector<Batch> batches;
	uf::stl::vector<uf::stl::string> images;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		items.swap( ::frame );
		batches.swap( ::batches );
		::clipping = { 0, 0, -1, -1 };
		images.swap( ::framed );
	}
	if ( !::gui ) return;
	const bool made = ::immediate && ::immediate->initialized;
	if ( items.empty() && !made ) return;

	// every glyph asked for in the atlas (the printable ones up front, so it is rarely made again)
	bool dirty = false;
	uf::stl::map<std::pair<int, uint16_t>, uf::stl::vector<pod::GlyphBox>> wanted; // by font and size
	for ( int font = (int) ::seeded; font < (int) ::faces.size(); ++font ) for ( uint64_t c = 33; c < 127; ++c ) { pod::GlyphBox g; g.code = c; wanted[{ font, 0 }].emplace_back( g ); uf::glyph::metrics( c, ::faceOf( font ) ); }
	for ( const auto& item : items ) if ( item.font >= 0 ) { pod::GlyphBox g; g.code = item.code; wanted[{ item.font, item.pixels }].emplace_back( g ); }
	for ( const auto& [ key, boxes ] : wanted ) dirty = uf::glyph::generateAtlas( boxes, settingsOf( key.first, key.second ), ::atlas ) || dirty;
	::seeded = ::faces.size();

	const pod::Vector2f size = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height }; // (the items are in the screen's pixels)
	uf::stl::vector<ImmediateVertex> vertices;
	uf::stl::vector<uint32_t> indices;
	vertices.reserve( items.size() * 4 ); indices.reserve( items.size() * 6 );
	for ( const auto& item : items ) {
		const pod::Vector2f imaged = item.image > 0 ? pod::Vector2f{ 4.0f, (float) item.image } : pod::Vector2f{ 0, 0 };
		if ( item.batch >= 0 ) {
			const auto& batch = batches[item.batch];
			auto ndc = [&]( const pod::Vector2f& p ) { return pod::Vector2f{ p.x / size.x * 2.0f - 1.0f, p.y / size.y * 2.0f - 1.0f }; };
			const auto& c = item.clip;
			const auto in = [&]( const Corner& k ) { return c.z < 0.0f || ( k.p.x >= c.x && k.p.y >= c.y && k.p.x <= c.x + c.z && k.p.y <= c.y + c.w ); };
			for ( size_t t = 0; t + 2 < batch.indices.size(); t += 3 ) {
				const Corner tri[3] = { batch.corners[batch.indices[t]], batch.corners[batch.indices[t + 1]], batch.corners[batch.indices[t + 2]] };
				const uint32_t i = (uint32_t) vertices.size();
				// (most are inside their clip: as they are)
				if ( in( tri[0] ) && in( tri[1] ) && in( tri[2] ) ) {
					for ( const auto& k : tri ) vertices.emplace_back( ImmediateVertex{ ndc( k.p ), k.uv, k.c, imaged, {} } );
					indices.insert( indices.end(), { i, i + 1, i + 2 } );
					continue;
				}
				const auto poly = ::cutPolygon( tri, 3, c );
				if ( poly.size() < 3 ) continue;
				for ( const auto& k : poly ) vertices.emplace_back( ImmediateVertex{ ndc( k.p ), k.uv, k.c, imaged, {} } );
				for ( uint32_t k = 1; k + 1 < (uint32_t) poly.size(); ++k ) indices.insert( indices.end(), { i, i + k, i + k + 1 } );
			}
			continue;
		}
		if ( item.quad ) {
			auto ndc = [&]( const pod::Vector2f& p ) { return pod::Vector2f{ p.x / size.x * 2.0f - 1.0f, p.y / size.y * 2.0f - 1.0f }; };
			Corner corners[4];
			for ( int k = 0; k < 4; ++k ) corners[k] = { item.corners[k], item.image > 0 ? item.uvs[k] : pod::Vector2f{ -1, -1 }, item.shaded ? item.colors[k] : item.color };
			const auto poly = ::cutPolygon( corners, 4, item.clip );
			if ( poly.size() < 3 ) continue;
			const uint32_t i = (uint32_t) vertices.size();
			for ( const auto& c : poly ) vertices.emplace_back( ImmediateVertex{ ndc( c.p ), c.uv, c.c, item.image > 0 ? pod::Vector2f{ 4.0f, (float) item.image } : pod::Vector2f{ 0, 0 }, {} } );
			for ( uint32_t k = 1; k + 1 < (uint32_t) poly.size(); ++k ) indices.insert( indices.end(), { i, i + k, i + k + 1 } ); // (a fan: what is left of a convex quad is convex)
			continue;
		}
		const bool round = item.round > 0.0f || item.ring > 0.0f;
		pod::Vector4f box = item.box, uv = item.image > 0 ? item.uv : pod::Vector4f{ -1, -1, -1, -1 };
		if ( round ) uv = { -box.z * 0.5f, -box.w * 0.5f, box.z * 0.5f, box.w * 0.5f }; // (from its middle, in pixels: cut with it)
		const pod::Vector4f shape = round ? pod::Vector4f{ box.z * 0.5f, box.w * 0.5f, item.round, item.ring } : pod::Vector4f{};
		if ( item.font >= 0 ) {
			const auto hash = FMT_FORMAT( "{}", uf::glyph::hashSettings( item.code, settingsOf( item.font, item.pixels ) ) );
			const auto a = ::atlas.mapUv( pod::Vector2f{ 0, 0 }, hash ), b = ::atlas.mapUv( pod::Vector2f{ 1, 1 }, hash );
			uv = { a.x, a.y, b.x, b.y };
		}
		if ( !::cut( box, uv, item.clip ) ) continue;
		const pod::Vector2f style = round ? pod::Vector2f{ 5.0f, 0.0f } : item.image > 0 ? pod::Vector2f{ 4.0f, (float) item.image } : pod::Vector2f{ item.font < 0 ? 0.0f : item.pixels ? 3.0f : item.outline > 0.0f ? 2.0f : 1.0f, item.outline };
		auto ndc = [&]( float x, float y ) { return pod::Vector2f{ x / size.x * 2.0f - 1.0f, y / size.y * 2.0f - 1.0f }; };
		const uint32_t i = (uint32_t) vertices.size();
		vertices.emplace_back( ImmediateVertex{ ndc( box.x, box.y ), { uv.x, uv.y }, item.color, style, shape } );
		vertices.emplace_back( ImmediateVertex{ ndc( box.x + box.z, box.y ), { uv.z, uv.y }, item.color, style, shape } );
		vertices.emplace_back( ImmediateVertex{ ndc( box.x + box.z, box.y + box.w ), { uv.z, uv.w }, item.color, style, shape } );
		vertices.emplace_back( ImmediateVertex{ ndc( box.x, box.y + box.w ), { uv.x, uv.w }, item.color, style, shape } );
		indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
	}
	// (a frame with nothing is a quad of no size: a draw with no buffers bound is not one to record)
	const bool none = vertices.empty();
	if ( none ) { vertices.resize( 4 ); indices = { 0, 1, 2, 0, 2, 3 }; }
	const bool unchanged = ::immediate && ::immediate->initialized && indices == ::drawnIndices && std::equal( vertices.begin(), vertices.end(), ::drawnVertices.begin(), ::drawnVertices.end(), ::sameVertex );
	if ( !unchanged ) {
		::mesh.clear();
		::mesh.bind<ImmediateVertex, uint32_t>();
		::mesh.insertVertices( vertices );
		::mesh.insertIndices( indices );
		::mesh.generateIndirect();
	}

	if ( !::immediate ) ::immediate = new uf::renderer::Graphic;
	auto& graphic = *::immediate;
	if ( !graphic.initialized ) {
		if ( none ) return;
		if ( !::gui->device || ::gui->renderTarget.passes.empty() ) return; // (its render mode is made on the renderer's first tick: something drawn from the first frame, the start menu, waits for it)
		graphic.device = &uf::renderer::device;
		graphic.staged = false;
		graphic.material.device = &uf::renderer::device;
		graphic.descriptor.depth.test = false;
		graphic.descriptor.depth.write = false;
		graphic.descriptor.blend.enabled = true;
		graphic.descriptor.cullMode = uf::renderer::enums::CullMode::NONE;
		graphic.material.metadata.autoInitializeUniformBuffers = false;
		graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/gui/immediate/vert.spv" ), uf::renderer::enums::Shader::VERTEX );
		graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/gui/immediate/frag.spv" ), uf::renderer::enums::Shader::FRAGMENT );
		graphic.material.metadata.autoInitializeUniformBuffers = true;
		::bindTextures( graphic, true, images );
		graphic.initialize( "Gui" );
		graphic.initializeMesh( ::mesh );
		::drawnVertices.swap( vertices ); ::drawnIndices.swap( indices );
		graphic.update(); // its pipeline (the renderer's tick makes a scene's)
		::gui->overlays.emplace_back( &graphic );
		uf::renderer::states::rebuild = true;
	} else {
		if ( dirty || images != ::bound ) {
			::bindTextures( graphic, dirty, images );
			graphic.updateAllDescriptorSets(); // the sets hold the old images' views, not the textures
		}
		if ( !unchanged ) {
			if ( graphic.updateMesh( ::mesh ) ) uf::renderer::states::rebuild = true;
			::drawnVertices.swap( vertices ); ::drawnIndices.swap( indices );
		}
	}
}
#else
namespace {
	// a round box's outline from its top left corner's arc on, `segments` a corner (screen y is down: the top left's goes from left to up)
	void roundOutline( const pod::Vector4f& box, float radius, size_t segments, uf::stl::vector<pod::Vector2f>& out ) {
		out.clear();
		radius = std::min( std::max( 0.0f, radius ), std::min( box.z, box.w ) * 0.5f );
		const pod::Vector2f centres[4] = { { box.x + radius, box.y + radius }, { box.x + box.z - radius, box.y + radius }, { box.x + box.z - radius, box.y + box.w - radius }, { box.x + radius, box.y + box.w - radius } };
		for ( int c = 0; c < 4; ++c ) for ( size_t k = 0; k <= segments; ++k ) {
			const float a = ( 180.0f + 90.0f * c + 90.0f * k / segments ) * 3.14159265358979f / 180.0f;
			out.emplace_back( centres[c] + pod::Vector2f{ std::cos( a ), std::sin( a ) } * radius );
		}
	}
}
void uf::gui::flush() {
	uf::stl::vector<Item> items;
	uf::stl::vector<Batch> batches;
	uf::stl::vector<uf::stl::string> images;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		items.swap( ::frame );
		batches.swap( ::batches );
		::clipping = { 0, 0, -1, -1 };
		images.swap( ::framed );
	}
	if ( !::gui ) return;
	if ( items.empty() && !::overlaid ) return;
	if ( !::overlaid ) {
		if ( !::gui->device ) return; // (its render mode is made on the renderer's first tick)
		::commands.initialize( uf::renderer::device );
		::gui->overlays.emplace_back( []{ ::commands.submit(); } );
		::overlaid = true;
		uf::renderer::states::rebuild = true;
	}

	// every glyph asked for in the atlas, and the white tile the solids are drawn on
	bool dirty = false;
	if ( !::atlas.has( ::WHITE ) ) {
		uf::Image white;
		const uf::stl::vector<uint8_t> texels( 4 * 4 * 4, 255 );
		white.loadFromBuffer( texels.data(), { 4, 4 }, 8, 4 );
		::atlas.addImage( white, ::WHITE );
		dirty = true;
	}
	uf::stl::map<std::pair<int, uint16_t>, uf::stl::vector<pod::GlyphBox>> wanted; // by font and size
	for ( const auto& item : items ) if ( item.font >= 0 ) { pod::GlyphBox g; g.code = item.code; wanted[{ item.font, item.pixels }].emplace_back( g ); }
	bool packed = false;
	for ( const auto& [ key, boxes ] : wanted ) { const bool made = uf::glyph::generateAtlas( boxes, settingsOf( key.first, key.second ), ::atlas ); packed = packed || made; }
	if ( dirty && !packed ) ::atlas.generate();
	if ( dirty || packed ) {
		// white with its coverage in alpha: drawn modulated by the vertices' colour
		uf::Image image( ::atlas.getAtlas() );
		auto& texels = image.getPixels();
		if ( image.getChannels() == 4 ) for ( size_t i = 0; i + 3 < texels.size(); i += 4 ) texels[i] = texels[i + 1] = texels[i + 2] = 255;
		::glyphs.destroy( false );
		::glyphs.loadFromImage( image );
	}

	const pod::Vector2f size = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height }; // (the items are in the screen's pixels)
	const pod::Vector2f white = ::atlas.mapUv( pod::Vector2f{ 0.5f, 0.5f }, ::WHITE );
	auto ndc = [&]( const pod::Vector2f& p ) { return pod::Vector3f{ p.x / size.x * 2.0f - 1.0f, 1.0f - p.y / size.y * 2.0f, 0.0f }; }; // (GL's y is up)
	auto textureOf = [&]( int image ) -> const uf::renderer::Texture2D::Descriptor& {
		if ( image > 0 && image <= (int) images.size() ) { auto it = ::pictures.find( images[image - 1] ); if ( it != ::pictures.end() ) return it->second.texture.descriptor; }
		return ::glyphs.descriptor;
	};
	uf::stl::vector<Run> runs;
	::flatVertices.clear(); ::flatIndices.clear();
	auto use = [&]( const uf::renderer::Texture2D::Descriptor& texture ) {
		if ( runs.empty() || runs.back().texture.image != texture.image ) runs.emplace_back( Run{ texture, (uint32_t) ::flatIndices.size() } );
	};
	auto fan = [&]( const uf::stl::vector<Corner>& poly ) {
		if ( poly.size() < 3 ) return;
		const uint32_t i = (uint32_t) ::flatVertices.size();
		for ( const auto& k : poly ) ::flatVertices.emplace_back( FlatVertex{ ndc( k.p ), k.uv, k.c } );
		for ( uint32_t k = 1; k + 1 < (uint32_t) poly.size(); ++k ) ::flatIndices.insert( ::flatIndices.end(), { i, i + k, i + k + 1 } );
	};
	auto box = [&]( pod::Vector4f b, pod::Vector4f uv, const pod::Vector4f& color, const pod::Vector4f& clip, bool solid ) {
		if ( !::cut( b, uv, clip ) ) return;
		if ( solid ) uv = { white.x, white.y, white.x, white.y };
		const uint32_t i = (uint32_t) ::flatVertices.size();
		::flatVertices.emplace_back( FlatVertex{ ndc( { b.x, b.y } ), { uv.x, uv.y }, color } );
		::flatVertices.emplace_back( FlatVertex{ ndc( { b.x + b.z, b.y } ), { uv.z, uv.y }, color } );
		::flatVertices.emplace_back( FlatVertex{ ndc( { b.x + b.z, b.y + b.w } ), { uv.z, uv.w }, color } );
		::flatVertices.emplace_back( FlatVertex{ ndc( { b.x, b.y + b.w } ), { uv.x, uv.w }, color } );
		::flatIndices.insert( ::flatIndices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
	};
	uf::stl::vector<pod::Vector2f> outer, inner;
	for ( const auto& item : items ) {
		if ( item.batch >= 0 ) {
			const auto& batch = batches[item.batch];
			use( textureOf( item.image ) );
			const auto& c = item.clip;
			for ( size_t t = 0; t + 2 < batch.indices.size(); t += 3 ) {
				Corner tri[3] = { batch.corners[batch.indices[t]], batch.corners[batch.indices[t + 1]], batch.corners[batch.indices[t + 2]] };
				if ( item.image <= 0 ) for ( auto& k : tri ) k.uv = white;
				fan( ::cutPolygon( tri, 3, c ) );
			}
			continue;
		}
		if ( item.quad ) {
			use( textureOf( item.image ) );
			Corner corners[4];
			for ( int k = 0; k < 4; ++k ) corners[k] = { item.corners[k], item.image > 0 ? item.uvs[k] : white, item.shaded ? item.colors[k] : item.color };
			fan( ::cutPolygon( corners, 4, item.clip ) );
			continue;
		}
		if ( item.round > 0.0f || item.ring > 0.0f ) {
			// cut into triangles: a fan when filled, a quad a step of its edge when a ring (each convex, so each can be cut to the clip)
			use( ::glyphs.descriptor );
			const size_t segments = item.round < 0.5f ? 1 : (size_t) std::min( 8.0f, std::max( 2.0f, std::ceil( item.round / 3.0f ) ) );
			::roundOutline( item.box, item.round, segments, outer );
			const pod::Vector4f hole = { item.box.x + item.ring, item.box.y + item.ring, item.box.z - item.ring * 2.0f, item.box.w - item.ring * 2.0f };
			uf::stl::vector<Corner> poly;
			if ( item.ring <= 0.0f || hole.z <= 0.0f || hole.w <= 0.0f ) {
				for ( const auto& p : outer ) poly.emplace_back( Corner{ p, white, item.color } );
				fan( ::cutPolygon( poly.data(), poly.size(), item.clip ) );
				continue;
			}
			::roundOutline( hole, item.round - item.ring, segments, inner );
			for ( size_t k = 0; k < outer.size(); ++k ) {
				const size_t n = ( k + 1 ) % outer.size();
				const Corner quad[4] = { { outer[k], white, item.color }, { outer[n], white, item.color }, { inner[n], white, item.color }, { inner[k], white, item.color } };
				fan( ::cutPolygon( quad, 4, item.clip ) );
			}
			continue;
		}
		if ( item.font >= 0 ) {
			use( ::glyphs.descriptor );
			const auto hash = FMT_FORMAT( "{}", uf::glyph::hashSettings( item.code, settingsOf( item.font, item.pixels ) ) );
			const auto a = ::atlas.mapUv( pod::Vector2f{ 0, 0 }, hash ), b = ::atlas.mapUv( pod::Vector2f{ 1, 1 }, hash );
			const pod::Vector4f uv = { a.x, a.y, b.x, b.y };
			if ( item.outline <= 0.0f ) { box( item.box, uv, item.color, item.clip, false ); continue; }
			// the dark edge: the glyph again around it, as far as the shader's signed distance edge reaches (2.4 texels of 64 an outline)
			const float o = std::max( 1.0f, std::round( item.outline * 2.4f * item.pixels / 64.0f ) );
			const pod::Vector4f dark = { 0, 0, 0, item.color.w };
			for ( int dy = -1; dy <= 1; ++dy ) for ( int dx = -1; dx <= 1; ++dx ) if ( dx || dy ) box( { item.box.x + dx * o, item.box.y + dy * o, item.box.z, item.box.w }, uv, dark, item.clip, false );
			continue;
		}
		if ( item.image > 0 ) { use( textureOf( item.image ) ); box( item.box, item.uv, item.color, item.clip, false ); continue; }
		use( ::glyphs.descriptor );
		box( item.box, {}, item.color, item.clip, true );
	}
	for ( size_t r = 0; r < runs.size(); ++r ) runs[r].count = ( r + 1 < runs.size() ? runs[r + 1].first : (uint32_t) ::flatIndices.size() ) - runs[r].first;

	// recorded again each frame (what the overlay runs): their pointers are into the vertices above, kept until the next flush
	::commands.start();
	if ( !::flatIndices.empty() ) {
		uf::renderer::CommandBuffer::InfoDraw base = {};
		base.type = uf::renderer::enums::Command::DRAW;
		base.descriptor.depth.test = false;
		base.descriptor.depth.write = false;
		base.descriptor.cullMode = uf::renderer::enums::CullMode::NONE;
		base.descriptor.inputs.vertex.count = ::flatVertices.size();
		const auto attribute = []( const char* name, size_t components, size_t offset ) {
			uf::Mesh::Attribute a;
			a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = uf::renderer::enums::Type::FLOAT;
			a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
			a.stride = sizeof( FlatVertex ); a.length = ::flatVertices.size() * sizeof( FlatVertex );
			a.pointer = (uint8_t*) ::flatVertices.data() + offset;
			return a;
		};
		base.attributes.position = attribute( "position", 3, offsetof( FlatVertex, position ) );
		base.attributes.uv = attribute( "uv", 2, offsetof( FlatVertex, uv ) );
		base.attributes.color = attribute( "color", 4, offsetof( FlatVertex, color ) );
		base.attributes.index.pointer = (uint8_t*) ::flatIndices.data();
		base.attributes.index.stride = sizeof( uint32_t );
		base.attributes.index.length = ::flatIndices.size() * sizeof( uint32_t );
		base.blend.modeAlpha = 1;
		for ( const auto& run : runs ) {
			if ( !run.count ) continue;
			auto draw = base;
			draw.descriptor.inputs.index.first = run.first;
			draw.descriptor.inputs.index.count = run.count;
			draw.textures.primary = run.texture;
			::commands.record( draw );
		}
	}
	::commands.end();
}
#endif
#else
void uf::gui::rect( const pod::Vector4f&, const pod::Vector4f& ) {}
void uf::gui::rounded( const pod::Vector4f&, const pod::Vector4f&, float, float ) {}
void uf::gui::gradient( const pod::Vector4f&, const pod::Vector4f[4] ) {}
void uf::gui::quad( const pod::Vector2f&, const pod::Vector2f&, const pod::Vector2f&, const pod::Vector2f&, const pod::Vector4f& ) {}
void uf::gui::line( const pod::Vector2f&, const pod::Vector2f&, float, const pod::Vector4f& ) {}
pod::Vector2f uf::gui::text( const pod::Vector2f&, const uf::stl::string&, const Style& ) { return {}; }
pod::Vector2f uf::gui::measure( const uf::stl::string&, const Style& ) { return {}; }
float uf::gui::lineHeight( const Style& style ) { return style.size * 1.25f; }
void uf::gui::clip( const pod::Vector4f& ) {}
void uf::gui::unclip() {}
pod::Vector4f uf::gui::clipping() { return { 0, 0, -1, -1 }; }
void uf::gui::flush() {}
void uf::gui::image( const pod::Vector4f&, const uf::stl::string&, const pod::Vector4f&, const pod::Vector4f&, float, const pod::Vector2f& ) {}
pod::Vector2f uf::gui::imageSize( const uf::stl::string& ) { return {}; }
void uf::gui::image( const uf::stl::string&, const uint8_t*, const pod::Vector2ui& ) {}
void uf::gui::triangles( const uf::stl::vector<Vertex>&, const uf::stl::vector<uint32_t>&, const uf::stl::string&, const pod::Vector4f& ) {}
namespace { void releaseImmediate() {} }
#endif
