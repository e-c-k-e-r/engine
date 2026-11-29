#if UF_USE_VULKAN

#include "graphic_internal.h"

void ext::vulkan::Graphic::generateTopAccelerationStructure( const uf::stl::vector<uf::renderer::Graphic*>& graphics, const uf::stl::vector<pod::Instance>& instances, const uf::stl::vector<pod::Matrix4f>& modelMatrices ) {
	auto& device = *this->device;

	bool rebuild = false;
	bool update = this->accelerationStructures.tops[0].handle != VK_NULL_HANDLE;
	bool shouldCompact = false;

	VkPhysicalDeviceAccelerationStructurePropertiesKHR acclerationStructureProperties{};
	VkPhysicalDeviceRayTracingPipelinePropertiesKHR rayTracingPipelineProperties{};
	VkPhysicalDeviceProperties2 deviceProperties2{}; {
		acclerationStructureProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;

		rayTracingPipelineProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR;
		rayTracingPipelineProperties.pNext = &acclerationStructureProperties;

		deviceProperties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		deviceProperties2.pNext = &rayTracingPipelineProperties;

		vkGetPhysicalDeviceProperties2(device.physicalDevice, &deviceProperties2);
	}

	VkQueryPool queryPool{VK_NULL_HANDLE};
	if ( shouldCompact ) {
		VkQueryPoolCreateInfo queryPoolCreateInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
		queryPoolCreateInfo.queryType  = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR;
		queryPoolCreateInfo.queryCount = 1;

		VK_CHECK_RESULT(vkCreateQueryPool(device, &queryPoolCreateInfo, nullptr, &queryPool));
		VK_REGISTER_HANDLE( queryPool );
		vkResetQueryPool(device, queryPool, 0, 1);
	}


	uf::stl::vector<VkAccelerationStructureInstanceKHR> instancesVK; instancesVK.reserve( instances.size() );
	for ( auto& graphic : graphics ) {
		for ( auto& blas : graphic->accelerationStructures.bottoms ) {
			auto& instance = instances[blas.instanceID];
			auto mat = modelMatrices[instance.objectID];
			mat = uf::matrix::transpose(mat); // might need to not do this

			auto& instanceVK = instancesVK.emplace_back();
			uf::stl::memcpy(&instanceVK.transform, &mat, sizeof(instanceVK.transform));
			instanceVK.instanceCustomIndex 						= blas.instanceID;
			instanceVK.accelerationStructureReference			= blas.deviceAddress;
			instanceVK.flags 									= 0; // VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
			instanceVK.mask 									= 0xFF;
			instanceVK.instanceShaderBindingTableRecordOffset	= 0;
		}
	}

	size_t instanceIndex{};
	size_t tlasBufferIndex{};
	size_t tlasBackBufferIndex{};

	// do not stage to avoid needing to wait for the transfer
	if ( !update ) {
		this->requestedAlignment = 16;
		this->staged = false;
		instanceIndex = this->initializeBuffer(
			(const void*) instancesVK.data(), instancesVK.size() * sizeof(VkAccelerationStructureInstanceKHR),
			VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR
		);
		this->staged = true;
		this->requestedAlignment = 0;
		this->metadata.buffers["tlasInstance"] = instanceIndex;
	} else {
		if ( this->metadata.buffers.count("tlasInstance") > 0 ) {
			instanceIndex = this->metadata.buffers["tlasInstance"];
		} else UF_EXCEPTION("Buffers not found: {}", "tlasInstance");

		auto& buffer = this->buffers.at(instanceIndex);
		if ( instancesVK.size() * sizeof( VkAccelerationStructureInstanceKHR ) > buffer.allocationInfo.size ) {
			buffer.destroy();
			buffer.initialize( NULL, instancesVK.size() * sizeof( VkAccelerationStructureInstanceKHR ), VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR );
		}
		void* map = buffer.map();
		uf::stl::memcpy(map, instancesVK.data(), instancesVK.size() * sizeof(VkAccelerationStructureInstanceKHR));
		buffer.unmap();
	}

	size_t instanceBufferAddress = this->buffers[instanceIndex].getAddress();
	auto& tlas = this->accelerationStructures.tops[0];

	{
		VkBuildAccelerationStructureFlagsKHR flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
		if ( shouldCompact ) flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
		uint32_t countInstance = instancesVK.size();

		VkAccelerationStructureGeometryInstancesDataKHR instancesVk{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
  		instancesVk.data.deviceAddress 			= instanceBufferAddress;

  		VkAccelerationStructureGeometryKHR tlasGeometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
		tlasGeometry.geometryType				= VK_GEOMETRY_TYPE_INSTANCES_KHR;
		tlasGeometry.geometry.instances			= instancesVk;

		VkAccelerationStructureBuildGeometryInfoKHR buildInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
		buildInfo.flags							= flags;
		buildInfo.geometryCount					= 1;
		buildInfo.pGeometries					= &tlasGeometry;
		buildInfo.mode							= update ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
		buildInfo.type							= VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
		buildInfo.srcAccelerationStructure		= VK_NULL_HANDLE;

		VkAccelerationStructureBuildSizesInfoKHR sizeInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
		uf::renderer::vkGetAccelerationStructureBuildSizesKHR(
			device,
			VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
			&buildInfo,
			&countInstance,
			&sizeInfo
		);

		// create BLAS buffer and handle
		auto tlasBufferUsageFlags = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
		if ( !update ) {
		//	const size_t EXTRANEOUS_SIZE = 1024 * 1024; // oversize, to avoid having to constantly resize
		//	size_t bufferSize = MAX( sizeInfo.accelerationStructureSize, EXTRANEOUS_SIZE );
			size_t bufferSize = sizeInfo.accelerationStructureSize; // MAX( sizeInfo.accelerationStructureSize, EXTRANEOUS_SIZE );

			tlasBufferIndex = this->initializeBuffer( NULL, bufferSize, tlasBufferUsageFlags);
			this->metadata.buffers["tlasBuffer"] = tlasBufferIndex;
		} else {
			if ( this->metadata.buffers.count("tlasBuffer") > 0 ) {
				tlasBufferIndex = this->metadata.buffers["tlasBuffer"];
			} else UF_EXCEPTION("Buffers not found: {}", "tlasBuffer");
		//	rebuild = rebuild || this->updateBuffer( NULL, sizeInfo.accelerationStructureSize, tlasBufferIndex );
			auto& buffer = this->buffers.at( tlasBufferIndex );
			if ( sizeInfo.accelerationStructureSize > buffer.allocationInfo.size ) {
				rebuild = true;
				buffer.destroy();
				buffer.initialize( NULL, sizeInfo.accelerationStructureSize, tlasBufferUsageFlags );
			}
		}
		
		if ( !update || rebuild ) {
			if ( update ) {
				buildInfo.srcAccelerationStructure  = tlas.handle;
				device.transient.ass.emplace_back( tlas );
			} else {
				buildInfo.srcAccelerationStructure  = VK_NULL_HANDLE;
			}

			tlas.buffer = this->buffers[tlasBufferIndex].alias();

			VkAccelerationStructureCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
			createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
			createInfo.size = sizeInfo.accelerationStructureSize;
			createInfo.buffer = tlas.buffer.buffer;

			VK_CHECK_RESULT(uf::renderer::vkCreateAccelerationStructureKHR(device, &createInfo, nullptr, &tlas.handle));
			VK_REGISTER_HANDLE( tlas.handle );

			VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo{};
			accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
			accelerationDeviceAddressInfo.accelerationStructure = tlas.handle;
			tlas.deviceAddress = uf::renderer::vkGetAccelerationStructureDeviceAddressKHR(device, &accelerationDeviceAddressInfo);
		} else {
			buildInfo.srcAccelerationStructure  = tlas.handle;
		}

		// write to TLAS
		scratchBuffer.alignment = acclerationStructureProperties.minAccelerationStructureScratchOffsetAlignment;
		scratchBuffer.update( NULL, sizeInfo.buildScratchSize );

		buildInfo.dstAccelerationStructure  = tlas.handle;
		buildInfo.scratchData.deviceAddress = scratchBuffer.getAddress();

		VkAccelerationStructureBuildRangeInfoKHR		buildOffsetInfo{countInstance, 0, 0, 0};
		const VkAccelerationStructureBuildRangeInfoKHR* rangeInfo = &buildOffsetInfo;

		auto commandBuffer = device.fetchCommandBuffer(uf::renderer::QueueEnum::COMPUTE);
		device.UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "buildTLAS" );
		uf::renderer::vkCmdBuildAccelerationStructuresKHR(
			commandBuffer,
			1,
			&buildInfo,
			&rangeInfo
		);

		if ( queryPool ) uf::renderer::vkCmdWriteAccelerationStructuresPropertiesKHR(
			commandBuffer,
			1,
			&buildInfo.dstAccelerationStructure,
			VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR,
			queryPool,
			0
		);

		device.flushCommandBuffer(commandBuffer);
	}

	// compact
	if ( queryPool ) {
		VkDeviceSize compactSize{};
		vkGetQueryPoolResults(device, queryPool, 0, 1, sizeof(VkDeviceSize), &compactSize, sizeof(VkDeviceSize), VK_QUERY_RESULT_WAIT_BIT);

		auto previous = tlas;
		device.transient.ass.emplace_back(previous);

		size_t tlasBufferSize = ALIGNED_SIZE(compactSize, 256);
	//	UF_MSG_DEBUG("Reduced size to {}% ({} -> {} = {})", (float) (oldSize - compactedSize) / (float) (oldSize), oldSize, compactedSize, oldSize - compactedSize);

		ext::vulkan::Buffer oldBuffer;
		oldBuffer.initialize( NULL, tlasBufferSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | uf::renderer::enums::Buffer::STORAGE );
		this->buffers[tlasBufferIndex].swap(oldBuffer);
		
		tlas.buffer = this->buffers[tlasBufferIndex].alias();
		tlas.buffer.descriptor.offset = 0;

		VkAccelerationStructureCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
		createInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
		createInfo.size = tlasBufferSize;
		createInfo.buffer = tlas.buffer.buffer;
		createInfo.offset = tlas.buffer.descriptor.offset;

		VK_CHECK_RESULT(uf::renderer::vkCreateAccelerationStructureKHR(device, &createInfo, nullptr, &tlas.handle));
		VK_REGISTER_HANDLE( tlas.handle );

		VkAccelerationStructureDeviceAddressInfoKHR accelerationDeviceAddressInfo{};
		accelerationDeviceAddressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
		accelerationDeviceAddressInfo.accelerationStructure = tlas.handle;
		tlas.deviceAddress = uf::renderer::vkGetAccelerationStructureDeviceAddressKHR(device, &accelerationDeviceAddressInfo);

		VkCopyAccelerationStructureInfoKHR copyInfo{VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR};
		copyInfo.src  = previous.handle;
		copyInfo.dst  = tlas.handle;
		copyInfo.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR;
		
		auto commandBuffer = device.fetchCommandBuffer(uf::renderer::QueueEnum::COMPUTE);
		device.UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "copyTLAS" );
		uf::renderer::vkCmdCopyAccelerationStructureKHR(commandBuffer, &copyInfo);
		device.flushCommandBuffer(commandBuffer);

		oldBuffer.destroy();
	}

	if ( queryPool ) {
		vkDestroyQueryPool(device, queryPool, nullptr);
		VK_UNREGISTER_HANDLE( queryPool );
	}

	if ( !update || rebuild ) {
		auto& renderMode = ext::vulkan::getRenderMode( descriptor.renderMode, true );
		renderMode.rebuild = true;
		uf::renderer::states::rebuild = true;
	}

	// build SBT
	if ( !this->material.hasShader("ray:gen", uf::renderer::settings::pipelines::names::rt) ) {
		{
			uf::stl::string rayGenShaderFilename = uf::io::root+"/shaders/raytrace/shader.ray-gen.spv";
			uf::stl::string rayMissShaderFilename = uf::io::root+"/shaders/raytrace/shader.ray-miss.spv";
			uf::stl::string rayHitClosestShaderFilename = uf::io::root+"/shaders/raytrace/shader.ray-hit-closest.spv";
			uf::stl::string rayHitAnyShaderFilename = uf::io::root+"/shaders/raytrace/shader.ray-hit-any.spv";

			this->material.attachShader(rayGenShaderFilename, VK_SHADER_STAGE_RAYGEN_BIT_KHR, uf::renderer::settings::pipelines::names::rt);
			this->material.attachShader(rayMissShaderFilename, VK_SHADER_STAGE_MISS_BIT_KHR, uf::renderer::settings::pipelines::names::rt);
			this->material.attachShader(rayHitClosestShaderFilename, VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR, uf::renderer::settings::pipelines::names::rt);
		//	this->material.attachShader(rayHitAnyShaderFilename, VK_SHADER_STAGE_ANY_HIT_BIT_KHR, uf::renderer::settings::pipelines::names::rt);
		}
		{
			auto& shader = this->material.getShader("ray:gen", uf::renderer::settings::pipelines::names::rt);
			shader.buffers.emplace_back( this->buffers[tlasBufferIndex].alias() );
		}
	}
}

#endif
