#pragma once

#include <uf/config.h>
#include <uf/utils/image/image.h>
#include <uf/ext/json/json.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/memory/vector.h>
#include <cstdint>

// the renderer the engine talks to: a table its backend fills (as a VFS mount does), which the free functions call through (.agents/RENDERER.md)
namespace uf {
	namespace renderer {
		enum class Capture : uint8_t {
			SCENE, // the scene's output, or the Gui's layer when no scene draws
			GUI, // the Gui's own layer (menus, imgui)
			SWAPCHAIN, // what was last presented
		};

		// what the engine sets and reads itself, the same whichever backend draws; the backends see these as their own
		namespace settings {
			extern UF_API uint32_t width;
			extern UF_API uint32_t height;
			extern UF_API uint8_t msaa;
			namespace experimental {
				extern UF_API bool dedicatedThread;
			}
		}
		namespace states {
			extern UF_API bool rebuild;
			extern UF_API bool resized;
		}

		// what a backend draws itself, where the engine would otherwise lower it to plain triangles
		struct UF_API Caps {
			bool overlayShapes = false; // the overlay's signed-distance glyphs, their outlines and round boxes
		};

		// a texture the backend made from an image, 0: none; its own until destroyed (made again when updated)
		typedef uint32_t TextureId;
		enum class TextureUsage : uint8_t {
			COLOR,
			COVERAGE, // glyphs: their coverage in red and alpha (a backend that only modulates draws white with it in alpha)
		};

		// the 2D layer over everything (the Gui's), a frame's worth
		struct UF_API OverlayVertex {
			pod::Vector2f position; // the screen's pixels, y down
			pod::Vector2f uv;
			pod::Vector4f color;
			pod::Vector2f style; // x: 0 solid, 1 a signed-distance glyph, 2 its outline (y its width), 3 a glyph as it is, 4 an image (y its slot), 5 a round box
			pod::Vector4f shape; // a round box's half size, radius and edge (0: filled)
		};
		struct UF_API Overlay {
			const uf::stl::vector<OverlayVertex>& vertices;
			const uf::stl::vector<uint32_t>& indices; // triangles
			const uf::stl::vector<TextureId>& textures; // [0] the glyphs, then an image's by its slot
		};

		// text in the world, a frame's worth: a quad a glyph, turned to face the eye, its signed distances drawn with an outline under each
		struct UF_API WorldGlyph {
			pod::Vector3f anchor; // in the world
			pod::Vector4f box; // its corner and size from the anchor, y down: metres along the eye's right and up, or the screen's half size when `screen`
			pod::Vector4f uv; // in the atlas: top left, bottom right
			pod::Vector4f color;
			bool screen = false; // as big on the screen at any distance
			bool depth = true; // hidden behind what is in front of it
		};
		struct UF_API WorldText {
			const uf::stl::vector<WorldGlyph>& glyphs;
			TextureId atlas; // the glyphs' signed distances, in red
			const pod::Matrix4f& view; // the eye's
			const pod::Matrix4f& projection;
		};

		// debug lines and labels in the world, a frame's worth (uf::debug: the physics' shapes, drawLine, drawText)
		struct UF_API DebugVertex {
			pod::Vector3f position;
			pod::Vector4f color;
		};
		struct UF_API Debug {
			const uf::stl::vector<DebugVertex>& lines; // two a line
			const uf::stl::vector<WorldGlyph>& labels; // glyphs as they are (no outline), their boxes in the layout's units
			TextureId atlas; // the labels' glyphs
			bool depth = true; // hidden behind what is in front of them
			float width = 1.0f; // the lines', in pixels
		};

		struct UF_API Backend {
			const char* name = ""; // also the key of its settings under engine.ext
			void (*configure)( ext::json::Value& ) = NULL; // reads its own settings, before initialize
			void (*initialize)() = NULL;
			void (*tick)() = NULL;
			void (*render)() = NULL;
			void (*synchronize)( uint8_t flags ) = NULL;
			void (*flush)() = NULL; // waits out the transient command buffers in flight
			void (*destroy)() = NULL;
			uf::Image (*screenshot)( Capture ) = NULL; // empty when nothing capturable is drawn
			Caps caps = {};

			TextureId (*createTexture)( const uf::Image&, TextureUsage ) = NULL;
			void (*updateTexture)( TextureId, const uf::Image& ) = NULL;
			void (*destroyTexture)( TextureId ) = NULL; // when the frames in flight are done with it
			void (*overlay)( const Overlay& ) = NULL; // each frame, nothing to draw included
			void (*worldText)( const WorldText& ) = NULL; // each frame, nothing to draw included
			void (*debug)( const Debug& ) = NULL; // each frame, nothing to draw included
		};

		extern UF_API const Backend* backend; // the one in use: the first registered
		bool UF_API registerBackend( const Backend& );

		inline void configure( ext::json::Value& json ) { backend->configure( json ); }
		inline void initialize() { backend->initialize(); }
		inline void tick() { backend->tick(); }
		inline void render() { backend->render(); }
		inline void synchronize( uint8_t flags = 0b11 ) { backend->synchronize( flags ); }
		inline void flush() { backend->flush(); }
		inline void destroy() { backend->destroy(); }
		inline uf::Image screenshot( Capture capture = Capture::SCENE ) { return backend->screenshot( capture ); }
		inline const Caps& caps() { return backend->caps; }
		inline TextureId createTexture( const uf::Image& image, TextureUsage usage = TextureUsage::COLOR ) { return backend->createTexture( image, usage ); }
		inline void updateTexture( TextureId texture, const uf::Image& image ) { backend->updateTexture( texture, image ); }
		inline void destroyTexture( TextureId texture ) { if ( texture ) backend->destroyTexture( texture ); }
		inline void overlay( const Overlay& frame ) { backend->overlay( frame ); }
		inline void worldText( const WorldText& frame ) { backend->worldText( frame ); }
		inline void debug( const Debug& frame ) { backend->debug( frame ); }
	}
}
