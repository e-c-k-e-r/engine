#include <uf/engine/gui/gui.h>
#include <uf/utils/time/time.h>
#include <uf/utils/io/console.h>
#include <uf/engine/ext.h>

#include <algorithm>
#include <uf/utils/memory/map.h>
#include <mutex>

namespace {
	uf::renderer::RenderTargetRenderMode* gui = NULL;
	std::function<uf::stl::string( const uf::stl::vector<uf::stl::string>& )> widgets;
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

	uf::console::registerCommand( "perf", "The frame's and the threads' cost on screen (F3): `perf [off|on|timeline]`", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
		const auto& what = arguments.empty() ? uf::stl::string() : arguments[0];
		uf::gui::perf::show( what == "off" ? 0 : what == "timeline" ? 2 : what == "on" ? 1 : ( uf::gui::perf::shown() + 1 ) % 3 );
		const char* names[] = { "off", "on", "timeline" };
		return FMT_FORMAT( "perf {}", names[uf::gui::perf::shown()] );
	});
	uf::console::registerCommand( "gui", "The Gui: `gui scale [n|auto]`, `gui card [seconds]` (a test card), `gui console [open|close|toggle]`, `gui` (the widgets that take the mouse), `gui move|click <x> <y>` (pixels, as the window would)", []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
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
		if ( !arguments.empty() && arguments[0] == "card" ) {
			::cardUntil = uf::time::current + ( arguments.size() > 1 ? std::atof( arguments[1].c_str() ) : 10.0 );
			return "drawing the test card";
		}
		return ::widgets ? ::widgets( arguments ) : uf::stl::string( "no widgets take the mouse" );
	});
}
void uf::gui::setConsole( const std::function<uf::stl::string( const uf::stl::vector<uf::stl::string>& )>& handler ) { ::widgets = handler; }
void uf::gui::overlay( const uf::stl::string& name, const std::function<void()>& draw ) {
	auto it = std::find_if( ::overlays.begin(), ::overlays.end(), [&]( const auto& o ) { return o.first == name; } );
	if ( !draw ) { if ( it != ::overlays.end() ) ::overlays.erase( it ); return; }
	if ( it != ::overlays.end() ) it->second = draw;
	else ::overlays.emplace_back( name, draw );
}
void uf::gui::tick() {
	if ( !::gui ) return;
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

#if UF_USE_VULKAN && UF_USE_TRUETYPE
#include <uf/engine/scene/scene.h>
#include <uf/utils/text/glyph.h>
#include <uf/utils/text/graphic.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/image/atlas.h>

namespace {
	struct ImmediateVertex {
		pod::Vector2f position;
		pod::Vector2f uv;
		pod::Vector4f color;
		pod::Vector2f style;
		static uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
	};
}
UF_VERTEX_DESCRIPTOR(ImmediateVertex,
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, uv)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32B32A32_SFLOAT, color)
	UF_VERTEX_DESCRIPTION(ImmediateVertex, R32G32_SFLOAT, style)
)

namespace {
	const pod::GlyphSettings FONTS[2] = {
		{ .alignment = "", .font = "Coolvetica.ttf", .size = 64, .spread = 6, .padding = { 6, 6 } },
		{ .alignment = "", .font = "consola.ttf", .size = 64, .spread = 6, .padding = { 6, 6 } },
	};
	uf::renderer::Graphic* immediate = NULL; // the render mode's, not a scene's: drawn over every Gui entity (a menu)

	struct Item {
		pod::Vector4f box; // pixels
		pod::Vector4f color;
		pod::Vector4f clip; // pixels, w < 0: none
		float outline = 0.0f;
		int font = -1; // -1: a solid rect
		uint16_t pixels = 0; // a glyph drawn at this size as it is (small text), 0: from the signed distances
		uint64_t code = 0;
		bool quad = false; // four corners of its own (a line, a turned box), not the box: solid and not clipped
		pod::Vector2f corners[4] = {};
	};
	std::mutex mutex;
	uf::stl::vector<Item> frame;
	pod::Vector4f clipping = { 0, 0, -1, -1 };

	uf::Atlas atlas; // both fonts' glyphs
	bool seeded = false; // the printable ones of both are in it
	uf::Mesh mesh;
	struct Metrics { float cap = 0.0f, space = 0.0f; bool made = false; } fonts[2];

	// small text without an outline is drawn from glyphs made at its size (signed distances blur and thin out there)
	const float BITMAP_BELOW = 20.5f;
	pod::GlyphSettings settingsOf( int font, uint16_t pixels ) {
		if ( !pixels ) return FONTS[font];
		pod::GlyphSettings settings = FONTS[font];
		settings.size = pixels; settings.spread = 0; settings.padding = { 1, 1 };
		return settings;
	}
	const Metrics& metricsOf( int font ) {
		auto& m = fonts[font];
		if ( m.made ) return m;
		m.made = true;
		if ( const auto* h = uf::glyph::metrics( 'H', FONTS[font] ) ) m.cap = (float) h->bearing.y;
		if ( const auto* s = uf::glyph::metrics( ' ', FONTS[font] ) ) m.space = (float) s->advance.x;
		if ( m.cap <= 0.0f ) m.cap = FONTS[font].size * 0.7f;
		if ( m.space <= 0.0f ) m.space = FONTS[font].size * 0.3f;
		return m;
	}
	// lays out a string from `at`; with `out` the glyphs are added to it. Returns its size
	pod::Vector2f layout( const pod::Vector2f& at, const uf::stl::string& string, const uf::gui::Style& style, uf::stl::vector<Item>* out ) {
		const int font = style.mono ? 1 : 0;
		const auto& m = metricsOf( font );
		const float scale = style.size / (float) FONTS[font].size;
		const float line = std::ceil( style.size * 1.25f );
		const float cap = m.cap * scale;
		const uint16_t pixels = style.outline <= 0.0f && style.size < BITMAP_BELOW ? (uint16_t) std::max( 6l, std::lround( style.size ) ) : 0;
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
	void releaseImmediate() { delete ::immediate; ::immediate = NULL; }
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
void uf::gui::quad( const pod::Vector2f& a, const pod::Vector2f& b, const pod::Vector2f& c, const pod::Vector2f& d, const pod::Vector4f& color ) {
	if ( color.w <= 0.0f ) return;
	const float s = uf::gui::scale();
	std::lock_guard<std::mutex> lock( ::mutex );
	Item item; item.quad = true; item.color = color;
	item.corners[0] = a * s; item.corners[1] = b * s; item.corners[2] = c * s; item.corners[3] = d * s;
	::frame.emplace_back( item );
}
void uf::gui::line( const pod::Vector2f& a, const pod::Vector2f& b, float width, const pod::Vector4f& color ) {
	const pod::Vector2f along = b - a;
	const float length = std::sqrt( along.x * along.x + along.y * along.y );
	if ( length <= 1.0e-4f ) return;
	const pod::Vector2f side = pod::Vector2f{ -along.y, along.x } * ( width * 0.5f / length );
	uf::gui::quad( a + side, b + side, b - side, a - side, color );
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

void uf::gui::flush() {
	uf::stl::vector<Item> items;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		items.swap( ::frame );
		::clipping = { 0, 0, -1, -1 };
	}
	if ( !::gui ) return;
	const bool made = ::immediate && ::immediate->initialized;
	if ( items.empty() && !made ) return;

	// every glyph asked for in the atlas (the printable ones up front, so it is rarely made again)
	bool dirty = false;
	uf::stl::map<std::pair<int, uint16_t>, uf::stl::vector<pod::GlyphBox>> wanted; // by font and size
	if ( !::seeded ) for ( int font = 0; font < 2; ++font ) for ( uint64_t c = 33; c < 127; ++c ) { pod::GlyphBox g; g.code = c; wanted[{ font, 0 }].emplace_back( g ); uf::glyph::metrics( c, FONTS[font] ); }
	for ( const auto& item : items ) if ( item.font >= 0 ) { pod::GlyphBox g; g.code = item.code; wanted[{ item.font, item.pixels }].emplace_back( g ); }
	for ( const auto& [ key, boxes ] : wanted ) dirty = uf::glyph::generateAtlas( boxes, settingsOf( key.first, key.second ), ::atlas ) || dirty;
	::seeded = true;

	const pod::Vector2f size = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height }; // (the items are in the screen's pixels)
	uf::stl::vector<ImmediateVertex> vertices;
	uf::stl::vector<uint32_t> indices;
	vertices.reserve( items.size() * 4 ); indices.reserve( items.size() * 6 );
	for ( const auto& item : items ) {
		if ( item.quad ) {
			auto ndc = [&]( const pod::Vector2f& p ) { return pod::Vector2f{ p.x / size.x * 2.0f - 1.0f, p.y / size.y * 2.0f - 1.0f }; };
			const uint32_t i = (uint32_t) vertices.size();
			for ( const auto& corner : item.corners ) vertices.emplace_back( ImmediateVertex{ ndc( corner ), { -1, -1 }, item.color, { 0, 0 } } );
			indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
			continue;
		}
		pod::Vector4f box = item.box, uv = { -1, -1, -1, -1 };
		if ( item.font >= 0 ) {
			const auto hash = FMT_FORMAT( "{}", uf::glyph::hashSettings( item.code, settingsOf( item.font, item.pixels ) ) );
			const auto a = ::atlas.mapUv( pod::Vector2f{ 0, 0 }, hash ), b = ::atlas.mapUv( pod::Vector2f{ 1, 1 }, hash );
			uv = { a.x, a.y, b.x, b.y };
		}
		if ( !::cut( box, uv, item.clip ) ) continue;
		const pod::Vector2f style = { item.font < 0 ? 0.0f : item.pixels ? 3.0f : item.outline > 0.0f ? 2.0f : 1.0f, item.outline };
		auto ndc = [&]( float x, float y ) { return pod::Vector2f{ x / size.x * 2.0f - 1.0f, y / size.y * 2.0f - 1.0f }; };
		const uint32_t i = (uint32_t) vertices.size();
		vertices.emplace_back( ImmediateVertex{ ndc( box.x, box.y ), { uv.x, uv.y }, item.color, style } );
		vertices.emplace_back( ImmediateVertex{ ndc( box.x + box.z, box.y ), { uv.z, uv.y }, item.color, style } );
		vertices.emplace_back( ImmediateVertex{ ndc( box.x + box.z, box.y + box.w ), { uv.z, uv.w }, item.color, style } );
		vertices.emplace_back( ImmediateVertex{ ndc( box.x, box.y + box.w ), { uv.x, uv.w }, item.color, style } );
		indices.insert( indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
	}
	// (a frame with nothing is a quad of no size: a draw with no buffers bound is not one to record)
	const bool none = vertices.empty();
	if ( none ) { vertices.resize( 4 ); indices = { 0, 1, 2, 0, 2, 3 }; }
	::mesh.clear();
	::mesh.bind<ImmediateVertex, uint32_t>();
	::mesh.insertVertices( vertices );
	::mesh.insertIndices( indices );
	::mesh.generateIndirect();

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
		auto& texture = graphic.material.textures.emplace_back();
		texture.loadFromImage( ::atlas.getAtlas() );
		graphic.initialize( "Gui" );
		graphic.initializeMesh( ::mesh );
		graphic.update(); // its pipeline (the renderer's tick makes a scene's)
		::gui->overlays.emplace_back( &graphic );
		uf::renderer::states::rebuild = true;
	} else {
		if ( dirty ) {
			graphic.material.textures.clear();
			auto& texture = graphic.material.textures.emplace_back();
			texture.loadFromImage( ::atlas.getAtlas() );
			graphic.updateAllDescriptorSets(); // the sets hold the old image's view, not the texture
		}
		if ( graphic.updateMesh( ::mesh ) ) uf::renderer::states::rebuild = true;
	}
}
#else
void uf::gui::rect( const pod::Vector4f&, const pod::Vector4f& ) {}
void uf::gui::quad( const pod::Vector2f&, const pod::Vector2f&, const pod::Vector2f&, const pod::Vector2f&, const pod::Vector4f& ) {}
void uf::gui::line( const pod::Vector2f&, const pod::Vector2f&, float, const pod::Vector4f& ) {}
pod::Vector2f uf::gui::text( const pod::Vector2f&, const uf::stl::string&, const Style& ) { return {}; }
pod::Vector2f uf::gui::measure( const uf::stl::string&, const Style& ) { return {}; }
float uf::gui::lineHeight( const Style& style ) { return style.size * 1.25f; }
void uf::gui::clip( const pod::Vector4f& ) {}
void uf::gui::unclip() {}
void uf::gui::flush() {}
namespace { void releaseImmediate() {} }
#endif
