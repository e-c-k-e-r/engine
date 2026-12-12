#include <uf/utils/text/world.h>

#if UF_USE_VULKAN
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/text/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/renderer/renderer.h>

#include <algorithm>
#include <cmath>

namespace {
	const pod::GlyphSettings SETTINGS = { .alignment = "center", .font = "Coolvetica.ttf", .size = 64, .spread = 6, .padding = { 6, 6 } };

	// texts of a frame drawn one way (world or screen size, depth tested or not), their mesh and draw
	struct Batch {
		uf::stl::vector<uf::text::World> texts;
		uf::Mesh mesh;
		bool drawn = false;
	};
	Batch batches[4];
	uf::Atlas glyphs; // all of them: one font

	uf::stl::string keyOf( size_t index ) { return FMT_FORMAT( "world:text:{}", index ); }
}

void uf::text::drawWorld( const World& text ) {
	if ( text.string.empty() || text.size <= 0.0f ) return;
	batches[( text.screen ? 2 : 0 ) + ( text.depth ? 0 : 1 )].texts.emplace_back( text );
}

void uf::text::drawWorlds( float dt ) {
	bool any = false;
	for ( auto& batch : batches ) any = any || !batch.texts.empty() || batch.drawn;
	if ( !any ) return;

	auto& scene = uf::scene::getCurrentScene();
	auto& camera = scene.getCamera( scene.getController() );
	const auto eye = uf::transform::flatten( camera.getTransform() ).position;
	const float pixels = (float) SETTINGS.size;
	const auto reference = uf::glyph::referenceSize();
	const pod::Vector2f screen = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height };

	if ( !glyphs.generated() ) {
		uf::stl::string ascii;
		for ( char c = 32; c < 127; ++c ) ascii += c;
		auto tokens = uf::glyph::parseTextTokens( ascii, { 0, 0, 0, 0 } );
		uf::glyph::generateAtlas( uf::glyph::calculateLayout( tokens, SETTINGS ), SETTINGS, glyphs );
	}

	for ( size_t index = 0; index < 4; ++index ) {
		auto& batch = batches[index];
		const bool screenSize = index >= 2, depth = ( index & 1 ) == 0;
		uf::stl::vector<pod::GlyphBox> layout;
		for ( const auto& text : batch.texts ) {
			const float distance = uf::vector::distance( text.position, eye );
			if ( text.range > 0.0f && distance > text.range ) continue;
			auto tokens = uf::glyph::parseTextTokens( text.string, text.color );
			auto boxes = uf::glyph::calculateLayout( tokens, SETTINGS );
			float size = text.size;
			if ( !screenSize && text.width > 0.0f ) {
				float right = 0.0f;
				for ( const auto& g : boxes ) right = std::max( right, std::abs( g.box.x + g.box.w ) * (float) reference.x / pixels * 2.0f );
				if ( right * size > text.width ) size = text.width / right;
			}
			const float x = (float) reference.x / pixels * size, y = (float) reference.y / pixels * size;
			for ( auto g : boxes ) {
				if ( screenSize ) { g.box.x *= x / ( screen.x * 0.5f ); g.box.w *= x / ( screen.x * 0.5f ); g.box.y *= y / ( screen.y * 0.5f ); g.box.h *= y / ( screen.y * 0.5f ); }
				else { g.box.x *= x; g.box.w *= x; g.box.y *= y; g.box.h *= y; }
				g.anchor = text.position;
				layout.emplace_back( g );
			}
		}
		batch.texts.clear();
		if ( layout.empty() && !batch.drawn ) continue;
		// every edge under every fill (an edge drawn with its own glyph covers the neighbour's fill): the edges are the copies with a negative alpha
		const size_t glyphCount = layout.size();
		for ( size_t i = 0; i < glyphCount; ++i ) { auto edge = layout[i]; edge.color.w = -std::max( edge.color.w, 1.0e-3f ); layout.emplace_back( edge ); }
		std::rotate( layout.begin(), layout.begin() + glyphCount, layout.end() );
		const bool dirty = uf::glyph::generateAtlas( layout, SETTINGS, glyphs );
		uf::glyph::generateMesh( layout, SETTINGS, glyphs, batch.mesh );
		batch.mesh.generateIndirect();

		auto& graphics = scene.getComponent<uf::renderer::Graphics>();
		auto& graphic = graphics[keyOf( index )];
		if ( !graphic.initialized ) {
			if ( layout.empty() ) continue;
			graphic.device = &uf::renderer::device;
			graphic.staged = false;
			graphic.material.device = &uf::renderer::device;
			graphic.descriptor.depth.test = depth;
			graphic.descriptor.depth.write = false;
			graphic.descriptor.renderTarget = 1; // "forward"
			graphic.descriptor.blend.enabled = true;
			graphic.descriptor.cullMode = uf::renderer::enums::CullMode::NONE;

			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/worldtext/vert.spv" ), uf::renderer::enums::Shader::VERTEX );
			graphic.material.attachShader( uf::io::resolveURI( uf::io::root + "/shaders/base/worldtext/frag.spv" ), uf::renderer::enums::Shader::FRAGMENT );
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			auto& storage = uf::graph::getStorage( scene );
			{
				auto& shader = graphic.material.getShader( "vertex" );
				shader.aliasBuffer( "camera", storage.buffers.camera );
				shader.setSpecializationConstants({ { "PASSES", (uint32_t) 6 }, { "SCREEN", (uint32_t) ( screenSize ? 1 : 0 ) } });
			}
			auto& texture = graphic.material.textures.emplace_back();
			texture.loadFromImage( glyphs.getAtlas() );
			graphic.initialize();
			graphic.initializeMesh( batch.mesh );
			batch.drawn = true;
		} else {
			if ( dirty ) {
				graphic.material.textures.clear();
				auto& texture = graphic.material.textures.emplace_back();
				texture.loadFromImage( glyphs.getAtlas() );
				graphic.updateAllDescriptorSets(); // the sets hold the old image's view, not the texture
			}
			if ( graphic.updateMesh( batch.mesh ) ) uf::renderer::states::rebuild = true;
		}
	}
}
#elif UF_USE_OPENGL && UF_USE_TRUETYPE
#include <uf/engine/scene/scene.h>
#include <uf/engine/gui/gui.h>
#include <uf/utils/text/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/renderer/renderer.h>

#include <algorithm>
#include <cmath>

// GL has no shader for it: the billboards are made on the CPU (the vertex shader's), and the signed distances are alpha tested (edges at the shader's EDGE, then fills at
// its outline); drawn by the Gui render mode's overlays (after the scene, its depth still there), before the Gui's own
namespace {
	const pod::GlyphSettings SETTINGS = { .alignment = "center", .font = "Coolvetica.ttf", .size = 64, .spread = 6, .padding = { 6, 6 } };
	const float EDGE = 0.30f, FILL = 0.5f;

	struct Vertex { pod::Vector3f position; pod::Vector2f uv; pod::Vector4f color; };
	struct Run { uint32_t first = 0, count = 0; bool depth = true, edge = false; };
	uf::stl::vector<uf::text::World> texts; // the frame's
	uf::Atlas glyphs; // all of them: one font
	uf::renderer::Texture2D texture; // its distances as alpha
	uf::stl::vector<Vertex> vertices;
	uf::stl::vector<uint32_t> indices;
	uf::renderer::CommandBuffer commands;
	pod::Matrix4f view = uf::matrix::identity(), projection = uf::matrix::identity(); // the frame's camera's, which the draws point at
	bool overlaid = false;
}

void uf::text::drawWorld( const World& text ) {
	if ( text.string.empty() || text.size <= 0.0f ) return;
	::texts.emplace_back( text );
}

void uf::text::drawWorlds( float dt ) {
	if ( ::texts.empty() && !::overlaid ) return;
	auto* gui = uf::gui::renderMode();
	if ( !gui || !gui->device || uf::scene::scenes.empty() ) { ::texts.clear(); return; }
	if ( !::overlaid ) {
		::commands.initialize( uf::renderer::device );
		gui->overlays.insert( gui->overlays.begin(), []{ ::commands.submit(); } );
		::overlaid = true;
		uf::renderer::states::rebuild = true;
	}

	auto& scene = uf::scene::getCurrentScene();
	auto& camera = scene.getCamera( scene.getController() );
	::view = camera.getView();
	::projection = camera.getProjection();
	const auto eye = uf::transform::flatten( camera.getTransform() ).position;
	// (the view's rows are the camera's axes in the world: as the vertex shader takes them)
	const pod::Vector3f right = { ::view(0,0), ::view(0,1), ::view(0,2) }, up = { ::view(1,0), ::view(1,1), ::view(1,2) };
	const float pixels = (float) SETTINGS.size;
	const auto reference = uf::glyph::referenceSize();
	const pod::Vector2f screen = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height };

	bool dirty = false;
	if ( !::glyphs.generated() ) {
		uf::stl::string ascii;
		for ( char c = 32; c < 127; ++c ) ascii += c;
		auto tokens = uf::glyph::parseTextTokens( ascii, { 0, 0, 0, 0 } );
		uf::glyph::generateAtlas( uf::glyph::calculateLayout( tokens, SETTINGS ), SETTINGS, ::glyphs );
		dirty = true;
	}

	// each text's glyphs, laid out as the Vulkan path does; depth tested ones first, each kind's edges under its fills
	struct Placed { pod::GlyphBox glyph; bool screen = false, depth = true; };
	uf::stl::vector<Placed> placed;
	for ( const auto& text : ::texts ) {
		const float distance = uf::vector::distance( text.position, eye );
		if ( text.range > 0.0f && distance > text.range ) continue;
		auto tokens = uf::glyph::parseTextTokens( text.string, text.color );
		auto boxes = uf::glyph::calculateLayout( tokens, SETTINGS );
		float size = text.size;
		if ( !text.screen && text.width > 0.0f ) {
			float wide = 0.0f;
			for ( const auto& g : boxes ) wide = std::max( wide, std::abs( g.box.x + g.box.w ) * (float) reference.x / pixels * 2.0f );
			if ( wide * size > text.width ) size = text.width / wide;
		}
		const float x = (float) reference.x / pixels * size, y = (float) reference.y / pixels * size;
		for ( auto g : boxes ) {
			if ( text.screen ) { g.box.x *= x / ( screen.x * 0.5f ); g.box.w *= x / ( screen.x * 0.5f ); g.box.y *= y / ( screen.y * 0.5f ); g.box.h *= y / ( screen.y * 0.5f ); }
			else { g.box.x *= x; g.box.w *= x; g.box.y *= y; g.box.h *= y; }
			g.anchor = text.position;
			placed.emplace_back( Placed{ g, text.screen, text.depth } );
		}
	}
	::texts.clear();
	{
		uf::stl::vector<pod::GlyphBox> wanted;
		for ( const auto& p : placed ) wanted.emplace_back( p.glyph );
		dirty = uf::glyph::generateAtlas( wanted, SETTINGS, ::glyphs ) || dirty;
	}
	if ( dirty || !::texture.generated() ) {
		uf::Image image( ::glyphs.getAtlas() );
		auto& in = image.getPixels();
		const size_t channels = image.getChannels(), count = (size_t) image.getDimensions().x * image.getDimensions().y;
		pod::Image::container_t out( count * 4 );
		for ( size_t i = 0; i < count; ++i ) { out[i * 4 + 0] = out[i * 4 + 1] = out[i * 4 + 2] = 255; out[i * 4 + 3] = in[i * channels]; }
		image.loadFromBuffer( out, image.getDimensions(), 8, 4 );
		::texture.destroy( false );
		::texture.loadFromImage( image );
	}

	::vertices.clear(); ::indices.clear();
	uf::stl::vector<Run> runs;
	for ( bool depth : { true, false } ) for ( bool edge : { true, false } ) {
		Run run; run.first = (uint32_t) ::indices.size(); run.depth = depth; run.edge = edge;
		for ( const auto& p : placed ) {
			if ( p.depth != depth ) continue;
			const auto& g = p.glyph;
			const auto hash = FMT_FORMAT( "{}", uf::glyph::hashSettings( g.code, SETTINGS ) );
			// where an offset (the glyph's corner, its y down) puts it: along the camera's axes in metres, or as far on the screen whatever the distance
			const float w = ::view(2,0) * g.anchor.x + ::view(2,1) * g.anchor.y + ::view(2,2) * g.anchor.z + ::view(2,3); // (its depth in front of the eye)
			auto at = [&]( const pod::Vector2f& o ) {
				if ( !p.screen ) return g.anchor + right * o.x - up * o.y;
				return g.anchor + right * ( o.x * w / ::projection(0,0) ) - up * ( o.y * w / std::abs( ::projection(1,1) ) );
			};
			const pod::Vector4f color = edge ? pod::Vector4f{ 0, 0, 0, 1 } : pod::Vector4f{ g.color.x, g.color.y, g.color.z, 1 };
			const uint32_t i = (uint32_t) ::vertices.size();
			::vertices.emplace_back( Vertex{ at( { g.box.x, g.box.y + g.box.h } ), ::glyphs.mapUv( pod::Vector2f{ 0, 1 }, hash ), color } );
			::vertices.emplace_back( Vertex{ at( { g.box.x, g.box.y } ), ::glyphs.mapUv( pod::Vector2f{ 0, 0 }, hash ), color } );
			::vertices.emplace_back( Vertex{ at( { g.box.x + g.box.w, g.box.y } ), ::glyphs.mapUv( pod::Vector2f{ 1, 0 }, hash ), color } );
			::vertices.emplace_back( Vertex{ at( { g.box.x + g.box.w, g.box.y + g.box.h } ), ::glyphs.mapUv( pod::Vector2f{ 1, 1 }, hash ), color } );
			::indices.insert( ::indices.end(), { i, i + 1, i + 2, i, i + 2, i + 3 } );
		}
		run.count = (uint32_t) ::indices.size() - run.first;
		if ( run.count ) runs.emplace_back( run );
	}

	// recorded again each frame: their pointers are into the vertices above, kept until the next
	::commands.start();
	if ( !runs.empty() ) {
		uf::renderer::CommandBuffer::InfoDraw base = {};
		base.type = uf::renderer::enums::Command::DRAW;
		base.descriptor.depth.write = false;
		base.descriptor.depth.min = 0.0f;
		base.descriptor.depth.max = 1.0f;
		base.descriptor.depth.operation = uf::renderer::enums::Compare::LESS_OR_EQUAL; // (made the reverse depth's by the command buffer, as the scene's are)
		base.descriptor.cullMode = uf::renderer::enums::CullMode::NONE;
		base.descriptor.inputs.vertex.count = ::vertices.size();
		const auto attribute = []( const char* name, size_t components, size_t offset ) {
			uf::Mesh::Attribute a;
			a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = uf::renderer::enums::Type::FLOAT;
			a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
			a.stride = sizeof( Vertex ); a.length = ::vertices.size() * sizeof( Vertex );
			a.pointer = (uint8_t*) ::vertices.data() + offset;
			return a;
		};
		base.attributes.position = attribute( "position", 3, offsetof( Vertex, position ) );
		base.attributes.uv = attribute( "uv", 2, offsetof( Vertex, uv ) );
		base.attributes.color = attribute( "color", 4, offsetof( Vertex, color ) );
		base.attributes.index.pointer = (uint8_t*) ::indices.data();
		base.attributes.index.stride = sizeof( uint32_t );
		base.attributes.index.length = ::indices.size() * sizeof( uint32_t );
		base.matrices.view = &::view;
		base.matrices.projection = &::projection;
		base.textures.primary = ::texture.descriptor;
		base.blend.modeAlpha = 2; // (a mask: cut at the alpha, drawn opaque)
		for ( const auto& run : runs ) {
			auto draw = base;
			draw.descriptor.depth.test = run.depth;
			draw.descriptor.inputs.index.first = run.first;
			draw.descriptor.inputs.index.count = run.count;
			draw.blend.alphaCutoff = run.edge ? EDGE : FILL;
			::commands.record( draw );
		}
	}
	::commands.end();
}
#else
void uf::text::drawWorld( const World& ) {}
void uf::text::drawWorlds( float ) {}
#endif
