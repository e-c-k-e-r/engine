#pragma once

#include <uf/utils/renderer/backend.h>

namespace pod {
	// the renderer's view of a scene (uf::renderer::createView): a component of the scene, made by its Init3D, given back when it is unloaded
	struct UF_API SceneView {
		uf::renderer::ViewId id = 0;
		uf::renderer::TextureId sky = 0; // its sky box, a cube (the scene's to destroy)
		bool lost = false; // it had a view when the renderer went (a restart): made again with the next
	};
}
