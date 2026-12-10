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
#else
void uf::text::drawWorld( const World& ) {}
void uf::text::drawWorlds( float ) {}
#endif
