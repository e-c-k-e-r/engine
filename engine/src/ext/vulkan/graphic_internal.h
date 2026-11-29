#pragma once

// shared by the files of a Vulkan graphic (graphic, pipeline, descriptorset, material, accelerationstructure), not public

#include <shared_mutex>

#include <uf/ext/vulkan/graphic.h>
#include <uf/ext/vulkan/initializers.h>
#include <uf/ext/vulkan/vulkan.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/camera/camera.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/memory/memcpy.h>

namespace graphicdetail {
	extern std::shared_mutex pipelineMapMutex;
	// same for Graphic::descriptorSets (TSAN: initializeDescriptorSet inserting while another thread looked up)
	extern std::shared_mutex descriptorSetMapMutex;
}

#define VK_DEBUG_VALIDATION_MESSAGE(...)\
	VK_VALIDATION_MESSAGE(__VA_ARGS__);

