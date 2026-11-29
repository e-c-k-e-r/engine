#pragma once

// What the files that make up a Vulkan graphic (graphic.cpp: the Graphic, pipeline.cpp: Pipeline and its creation, descriptorset.cpp, material.cpp, accelerationstructure.cpp) share. Not a public header.

#include <shared_mutex>

#include <uf/ext/vulkan/graphic.h>
#include <uf/ext/vulkan/initializers.h>
#include <uf/ext/vulkan/vulkan.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/camera/camera.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/memory/memcpy.h>

namespace graphicdetail {
	// the per-graphic pipeline maps are looked up and inserted into from several threads (asset/worker threads build graphics while render modes record them):
	// one reader-writer lock for all of them serializes the map operations only; element references stay valid across a rehash
	// (this does not make the pipeline cache logic itself race-free: two threads can still both decide to initialize the same pipeline)
	extern std::shared_mutex pipelineMapMutex;
	// the same for Graphic::descriptorSets (TSAN: initializeDescriptorSet inserting while another thread looked up)
	extern std::shared_mutex descriptorSetMapMutex;
}

#define VK_DEBUG_VALIDATION_MESSAGE(...)\
	VK_VALIDATION_MESSAGE(__VA_ARGS__);

