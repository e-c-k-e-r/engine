#pragma once

#include <uf/config.h>
#include <uf/utils/image/image.h>
#include <uf/ext/json/json.h>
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
	}
}
