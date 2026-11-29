#if UF_USE_OPENGL

#include <uf/ext/opengl/opengl.h>
#include <uf/ext/opengl/rendermodes/base.h>
#include <uf/ext/opengl/initializers.h>
#include <uf/utils/window/window.h>
#include <uf/ext/opengl/graphic.h>
#include <uf/ext/opengl/rendertarget.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>

const uf::stl::string ext::opengl::BaseRenderMode::getType() const {
	return "Swapchain";
}
void ext::opengl::BaseRenderMode::createCommandBuffers( const uf::stl::vector<ext::opengl::Graphic*>& graphics ) {

}

void ext::opengl::BaseRenderMode::initialize( Device& device ) {
	this->metadata.name = "Swapchain";
	auto windowSize = device.window->getSize();
	this->width = windowSize.x;
	this->height = windowSize.y;



	ext::opengl::RenderMode::initialize( device );
}

void ext::opengl::BaseRenderMode::tick() {
	if ( ext::opengl::states::resized ) {
		auto windowSize = device->window->getSize();
		this->width = windowSize.x;
		this->height = windowSize.y;
		this->rebuild = true;
	}
	ext::opengl::RenderMode::tick();
}
void ext::opengl::BaseRenderMode::render() {
}

void ext::opengl::BaseRenderMode::destroy() {
	ext::opengl::RenderMode::destroy();
}

#endif