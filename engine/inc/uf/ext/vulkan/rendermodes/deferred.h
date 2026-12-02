#pragma once

#include <uf/ext/vulkan/rendermode.h>
#include <chrono>

namespace ext {
	namespace vulkan {
		struct UF_API DeferredRenderMode : public ext::vulkan::RenderMode {
			RenderTarget forwardRenderTarget;
			
			virtual const uf::stl::string getType() const;

			virtual GraphicDescriptor bindGraphicDescriptor( const GraphicDescriptor&, size_t = 0 );
			
			virtual RenderTarget& getRenderTarget(size_t = 0);
			virtual void createCommandBuffers( const uf::stl::vector<ext::vulkan::Graphic*>& graphics );
			virtual void initialize( Device& device );
			virtual void build( bool = true );
			virtual void tick();
			virtual void render();
			virtual void destroy();

			// The GI of the static world is shaded and made by pipelines that are seconds of a driver to compile when it has no cache of them: they are compiled on workers (ext::vulkan::async) while what is drawn is drawn
			// by the shading that has none of it, and swapped in when they are done, with the warm-up of the field. All of these are the renderer's thread's alone: the work on the workers only makes the pipelines
			bool giPending = false, giReady = false, giFailed = false;
			size_t giTasks = 0;
			std::chrono::steady_clock::time_point giStarted;
			void giStart( const GraphicDescriptor& shading, const GraphicDescriptor& passes );
			void giDone( bool succeeded );
		};
	}
}