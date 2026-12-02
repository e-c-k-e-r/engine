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

			// GI pipelines compile on workers and are swapped in when done
			bool giPending = false, giReady = false, giFailed = false;
			size_t giTasks = 0;
			std::chrono::steady_clock::time_point giStarted;
			void giStart( const GraphicDescriptor& shading, const GraphicDescriptor& passes );
			void giDone( bool succeeded );
		};
	}
}