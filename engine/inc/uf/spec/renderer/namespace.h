#pragma once

#include <uf/utils/renderer/enums.h>

// uf::renderer is the engine's. What it does not declare yet is the active backend's, until the engine names no backend type (.agents/RENDERER.md, step 3)
#if UF_USE_VULKAN
	namespace ext { namespace vulkan { namespace enums {} namespace settings { namespace experimental {} } namespace states {} } }
	namespace uf { namespace renderer {
		using namespace ext::vulkan;
		namespace enums { using namespace ext::vulkan::enums; }
		namespace settings { using namespace ext::vulkan::settings; namespace experimental { using namespace ext::vulkan::settings::experimental; } }
		namespace states { using namespace ext::vulkan::states; }
	} }
#elif UF_USE_OPENGL
	namespace ext { namespace opengl { namespace enums {} namespace settings { namespace experimental {} } namespace states {} } }
	namespace uf { namespace renderer {
		using namespace ext::opengl;
		namespace enums { using namespace ext::opengl::enums; }
		namespace settings { using namespace ext::opengl::settings; namespace experimental { using namespace ext::opengl::settings::experimental; } }
		namespace states { using namespace ext::opengl::states; }
	} }
#endif
