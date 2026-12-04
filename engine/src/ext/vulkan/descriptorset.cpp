#if UF_USE_VULKAN

#include "graphic_internal.h"

void ext::vulkan::DescriptorSets::initialize( const Graphic& graphic ) {
	initialize( graphic, graphic.descriptor );
}
void ext::vulkan::DescriptorSets::initialize( const Graphic& graphic, const GraphicDescriptor& descriptor ) {
	if ( !descriptorSets.empty() ) return;

	this->device = graphic.device;
	this->descriptor = descriptor;

	auto& pipeline = graphic.getPipeline( descriptor );
	descriptorSets.resize(pipeline.descriptorSetLayouts.size());

	for( auto i = 0; i < pipeline.descriptorSetLayouts.size(); ++i ) {
		if ( pipeline.descriptorSetLayouts[i] == VK_NULL_HANDLE ) continue;
		UF_ASSERT(device->descriptorAllocator.allocate( &descriptorSets[i], pipeline.descriptorSetLayouts[i] ));
	}
}
void ext::vulkan::DescriptorSets::record( const Graphic& graphic, VkCommandBuffer commandBuffer, size_t pass, size_t draw, size_t offset ) const {
	return record( graphic, descriptor, commandBuffer, pass, draw, offset );
}
void ext::vulkan::DescriptorSets::record( const Graphic& graphic, const GraphicDescriptor& descriptor, VkCommandBuffer commandBuffer, size_t pass, size_t draw, size_t offset ) const {
	STATIC_THREAD_LOCAL(uf::stl::vector<const Shader*>, shaders);
	graphic.material.getShaders( descriptor.pipeline, shaders );
	auto& pipeline = graphic.getPipeline( descriptor );

	// create dynamic offset ranges
	STATIC_THREAD_LOCAL(uf::stl::vector<uint32_t>, dynamicOffsets);
	static thread_local std::map<uint32_t, uint32_t> bindingStrides; bindingStrides.clear();

	RenderMode& renderMode = ext::vulkan::getRenderMode(descriptor.renderMode, true);

	bool bound = false;
	for ( auto* shader : shaders ) {
		// compute shaders
		if ( shader->descriptor.stage == VK_SHADER_STAGE_COMPUTE_BIT ) {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_COMPUTE ) bound = true;
			else continue;
		// raytrace shaders
		} else if (
			shader->descriptor.stage == VK_SHADER_STAGE_RAYGEN_BIT_KHR ||
			shader->descriptor.stage == VK_SHADER_STAGE_MISS_BIT_KHR ||
			shader->descriptor.stage == VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR ||
			shader->descriptor.stage == VK_SHADER_STAGE_ANY_HIT_BIT_KHR ||
			shader->descriptor.stage == VK_SHADER_STAGE_INTERSECTION_BIT_KHR
		) {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR ) bound = true;
			else continue;
		// anything else
		} else {
			if ( descriptor.bind.point == VK_PIPELINE_BIND_POINT_GRAPHICS ) bound = true;
			else continue;
		}

		if ( VK_UBO_USE_N_BUFFERS ) {
			for ( const auto& [name, uniform] : shader->metadata.definitions.uniforms ) {
				if ( IS_DYNAMIC(name) ) {
					bindingStrides[uniform.binding] = uniform.size;
				}
			}		
		}		
	}

	for ( const auto& [binding, stride] : bindingStrides ) {
		dynamicOffsets.emplace_back( stride * offset );
	}

	// no matching bind point for shaders, skip
	if ( !bound ) {
		UF_MSG_DEBUG_IN(Render, "No shaders found to bind...: {} | {}", shaders.size(), descriptor.pipeline);
	}

	// Bind descriptor sets describing shader binding points
	vkCmdBindDescriptorSets(commandBuffer, (VkPipelineBindPoint) descriptor.bind.point, pipeline.pipelineLayout, 0, descriptorSets.size(), descriptorSets.data(), dynamicOffsets.size(), dynamicOffsets.data());
}
void ext::vulkan::DescriptorSets::update( const Graphic& graphic ) {
	return this->update( graphic, descriptor );
}
void ext::vulkan::DescriptorSets::update( const Graphic& graphic, const GraphicDescriptor& descriptor, const uf::stl::vector<Shader::Metadata::Definition>& filter ) {
	//
	if ( descriptorSets.empty() ) this->initialize( graphic, descriptor );
	this->descriptor = descriptor;

	RenderMode& renderMode = ext::vulkan::getRenderMode(descriptor.renderMode, true);
	auto& renderTarget = renderMode.getRenderTarget(/*descriptor.renderTarget*/);

	auto shaders = graphic.material.getShaders( descriptor.pipeline );
	
	STATIC_THREAD_LOCAL(uf::stl::vector<VkWriteDescriptorSet>, writeDescriptorSets);

	struct Infos {
		uf::stl::vector<VkDescriptorBufferInfo> uniform;
		uf::stl::vector<VkDescriptorBufferInfo> storage;
		uf::stl::vector<VkDescriptorBufferInfo> accelerationStructure;
		uf::stl::vector<VkWriteDescriptorSetAccelerationStructureKHR> accelerationStructureInfos;

		uf::stl::vector<VkDescriptorImageInfo> image;
		uf::stl::vector<VkDescriptorImageInfo> image2D;
		uf::stl::vector<VkDescriptorImageInfo> image2DA;
		uf::stl::vector<VkDescriptorImageInfo> imageCube;
		uf::stl::vector<VkDescriptorImageInfo> image3D;
		uf::stl::vector<VkDescriptorImageInfo> imageUnknown;

		uf::stl::vector<VkDescriptorImageInfo> sampler;
		uf::stl::vector<VkDescriptorImageInfo> input;
		
		uf::stl::vector<uf::renderer::AccelerationStructure> tlases;
		uf::stl::vector<ext::vulkan::enums::Image::viewType_t> texture_types;
	};
	STATIC_THREAD_LOCAL(uf::stl::vector<Infos>, INFOS);
	INFOS.reserve( shaders.size() );

	for ( auto* shader : shaders ) {
		auto& infos = INFOS.emplace_back();

		this->collectBuffers( *shader, renderMode, graphic, [&]( const Buffer& buffer ){
			if ( buffer.usage & uf::renderer::enums::Buffer::UNIFORM ) infos.uniform.emplace_back(buffer.descriptor);
			if ( buffer.usage & uf::renderer::enums::Buffer::STORAGE ) infos.storage.emplace_back(buffer.descriptor);
		} );

		if ( descriptor.subpass < renderTarget.passes.size() ) {
			auto& subpass = renderTarget.passes[descriptor.subpass];
			for ( auto& input : subpass.inputs ) {
				infos.input.emplace_back(ext::vulkan::initializers::descriptorImageInfo( 
					renderTarget.attachments[input.attachment].views[subpass.layer],
					ext::vulkan::Texture::remapRenderpassLayout( input.layout )
				));
			}
		}

		#define INSERT_IMAGE(texture) {\
			infos.image.emplace_back(texture.descriptor);\
			switch ( texture.viewType ) {\
				case VK_IMAGE_VIEW_TYPE_2D: infos.image2D.emplace_back(texture.descriptor); break;\
				case VK_IMAGE_VIEW_TYPE_2D_ARRAY: infos.image2DA.emplace_back(texture.descriptor); break;\
				case VK_IMAGE_VIEW_TYPE_CUBE: infos.imageCube.emplace_back(texture.descriptor); break;\
				case VK_IMAGE_VIEW_TYPE_3D: infos.image3D.emplace_back(texture.descriptor); break;\
				default: infos.imageUnknown.emplace_back(texture.descriptor); break;\
			}\
		}

		for ( auto& descriptor : shader->metadata.aliases.attachments ) {
			auto texture = Texture2D::empty.alias();
			texture.sampler.descriptor.filter.min = descriptor.filter;
			texture.sampler.descriptor.filter.mag = descriptor.filter;

			uf::stl::string name = descriptor.name;
			int view = -1;
			size_t bOpen = name.find_last_of('[');
			size_t bClose = name.find_last_of(']');

			if ( bOpen != uf::stl::string::npos && bClose != uf::stl::string::npos && bClose > bOpen ) {
				view = std::stoi(name.substr(bOpen + 1, bClose - bOpen - 1));
				name = name.substr(0, bOpen);
			}
			const ext::vulkan::RenderTarget::Attachment* attachment = NULL;
			if ( descriptor.renderMode ) {
				if ( descriptor.renderMode->hasAttachment(name) ) 
					attachment = &descriptor.renderMode->getAttachment(name);
			} else if ( renderMode.hasAttachment(name) ) {
				attachment = &renderMode.getAttachment(name);
			}

			if ( attachment ) {
				// subscript on name will grab the view # from attachment->views 
				if ( 0 <= view ) {
					texture.aliasAttachment( *attachment, (size_t) view );
				} else {
					texture.aliasAttachment( *attachment );
				}
			}

			if ( descriptor.layout != VK_IMAGE_LAYOUT_UNDEFINED ) {
				texture.layout = descriptor.layout;
				texture.descriptor.imageLayout = descriptor.layout;
			} else {
				texture.layout = ext::vulkan::Texture::remapRenderpassLayout( texture.layout );
				texture.descriptor.imageLayout = ext::vulkan::Texture::remapRenderpassLayout( texture.layout );

			}
			
			INSERT_IMAGE(texture);
		}

		for ( auto& texture : shader->textures ) {
			INSERT_IMAGE(texture);
		}
		for ( auto& texture : graphic.material.textures ) {
			INSERT_IMAGE(texture);
		}

		for ( auto& sampler : graphic.material.samplers ) {
			infos.sampler.emplace_back(sampler.descriptor.info);
		}

		// check if we can even consume that many infos
		size_t consumes = 0;
		for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) {
			for ( auto& layout : bindings ) {
				switch ( layout.descriptorType ) {
					// consume an texture image info
					case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
					case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
					case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
						consumes += layout.descriptorCount;		
						for ( auto& [ _, def ] : shader->metadata.definitions.textures ) {
							if ( def.set != setIndex || def.binding != layout.binding ) continue;
							infos.texture_types.reserve(consumes);
							for ( size_t i = 0; i < layout.descriptorCount; ++i ) infos.texture_types.emplace_back(def.type);
							break;
						}
					} break;
				}
			}
		}
		
		size_t maxTextures2D = 0;
		size_t maxTextures2DA = 0;
		size_t maxTextures3D = 0;
		size_t maxTexturesCube = 0;
		size_t maxTexturesUnknown = 0;
		for ( auto& type : infos.texture_types ) {
			if ( type == ext::vulkan::enums::Image::VIEW_TYPE_3D ) ++maxTextures3D;
			else if ( type == ext::vulkan::enums::Image::VIEW_TYPE_CUBE ) ++maxTexturesCube;
			else if ( type == ext::vulkan::enums::Image::VIEW_TYPE_2D ) ++maxTextures2D;
			else if ( type == ext::vulkan::enums::Image::VIEW_TYPE_2D_ARRAY ) ++maxTextures2DA;
			else ++maxTexturesUnknown;
		}

		while ( infos.image2D.size() < maxTextures2D ) infos.image2D.emplace_back(Texture2D::empty.descriptor);
		while ( infos.image2DA.size() < maxTextures2DA ) infos.image2DA.emplace_back(Texture2D::empty.descriptor);
		while ( infos.imageCube.size() < maxTexturesCube ) infos.imageCube.emplace_back(TextureCube::empty.descriptor);
		while ( infos.image3D.size() < maxTextures3D ) infos.image3D.emplace_back(Texture3D::empty.descriptor);
		while ( infos.imageUnknown.size() < maxTexturesUnknown ) infos.imageUnknown.emplace_back(Texture2D::empty.descriptor);

		for ( size_t i = infos.image.size(); i < consumes; ++i ) {
			ext::vulkan::enums::Image::viewType_t type = i < infos.texture_types.size() ? infos.texture_types[i] : ext::vulkan::enums::Image::viewType_t{};
			if ( type == ext::vulkan::enums::Image::VIEW_TYPE_3D ) infos.image.emplace_back(Texture3D::empty.descriptor);
			else if ( type == ext::vulkan::enums::Image::VIEW_TYPE_CUBE ) infos.image.emplace_back(TextureCube::empty.descriptor);
			else if ( type == ext::vulkan::enums::Image::VIEW_TYPE_2D ) infos.image.emplace_back(Texture2D::empty.descriptor);
			else infos.image.emplace_back(Texture2D::empty.descriptor);
		}

		if ( !graphic.accelerationStructures.tops.empty() )  {
			auto tlas = graphic.accelerationStructures.tops.front();
			if ( tlas.handle != VK_NULL_HANDLE ) infos.tlases.emplace_back(tlas);
		}

		if ( infos.accelerationStructure.empty() ) {
			uf::stl::string renderModeName = uf::renderer::hasRenderMode("Compute:RT", true) ? "Compute:RT" : "";
			auto& blitter = uf::renderer::getRenderMode(renderModeName, true).getBlitter();
			if ( !blitter.accelerationStructures.tops.empty() ) {
				infos.tlases.emplace_back(blitter.accelerationStructures.tops.front());
			}
		}

		for ( auto& tlas : infos.tlases ) {
			infos.accelerationStructure.emplace_back(tlas.buffer.descriptor);

			auto& descriptorAccelerationStructureInfo = infos.accelerationStructureInfos.emplace_back();
			descriptorAccelerationStructureInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
			descriptorAccelerationStructureInfo.accelerationStructureCount = 1;
			descriptorAccelerationStructureInfo.pAccelerationStructures = &tlas.handle;
		}
		
		auto uniformBufferInfo = infos.uniform.begin();
		auto storageBufferInfo = infos.storage.begin();
		auto accelerationStructureInfo = infos.accelerationStructure.begin();
		auto accelerationStructureInfos = infos.accelerationStructureInfos.begin();
		
		auto imageInfo = infos.image.begin();
		auto image2DInfo = infos.image2D.begin();
		auto image2DAInfo = infos.image2DA.begin();
		auto imageCubeInfo = infos.imageCube.begin();
		auto image3DInfo = infos.image3D.begin();
		auto imageUnknownInfo = infos.imageUnknown.begin();

		auto samplerInfo = infos.sampler.begin();
		auto inputInfo = infos.input.begin();

		for ( const auto& [setIndex, bindings] : shader->descriptorSetLayoutBindings ) {
			VkDescriptorSet descriptorSet = descriptorSets[setIndex];
			UF_ASSERT( descriptorSet != VK_NULL_HANDLE );

			for ( auto& layout : bindings ) {
				// an array with no elements (a graph's textures, when it is bound before the scene has any) has nothing to write and nothing to take from the lists
				if ( layout.descriptorCount == 0 ) continue;
				bool shouldWrite = filter.empty() || filter.end() != std::find_if( filter.begin(), filter.end(), [&]( auto d ) {
					return d.set == setIndex && d.binding == layout.binding;
				});

				switch ( layout.descriptorType ) {
					// consume an texture image info
					case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
					case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
					case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
						ext::vulkan::enums::Image::viewType_t imageType = {};
						for ( auto& [ _, def ] : shader->metadata.definitions.textures ) {
							if ( def.set != setIndex || def.binding != layout.binding ) continue;
							imageType = def.type;
							break;
						}

						if ( imageType == ext::vulkan::enums::Image::VIEW_TYPE_2D ) {
							UF_ASSERT_BREAK_MSG( image2DInfo != infos.image2D.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
							if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*image2DInfo),
								layout.descriptorCount
							));
							image2DInfo += layout.descriptorCount;
						} else if ( imageType == ext::vulkan::enums::Image::VIEW_TYPE_2D_ARRAY ) {
							UF_ASSERT_BREAK_MSG( image2DAInfo != infos.image2DA.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
							if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*image2DAInfo),
								layout.descriptorCount
							));
							image2DAInfo += layout.descriptorCount;
						} else if ( imageType == ext::vulkan::enums::Image::VIEW_TYPE_CUBE ) {
							UF_ASSERT_BREAK_MSG( imageCubeInfo != infos.imageCube.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
							if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*imageCubeInfo),
								layout.descriptorCount
							));
							imageCubeInfo += layout.descriptorCount;
						} else if ( imageType == ext::vulkan::enums::Image::VIEW_TYPE_3D ) {
							UF_ASSERT_BREAK_MSG( image3DInfo != infos.image3D.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
							if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*image3DInfo),
								layout.descriptorCount
							));
							image3DInfo += layout.descriptorCount;
						} else {
							UF_ASSERT_BREAK_MSG( imageUnknownInfo != infos.imageUnknown.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
							if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*imageUnknownInfo),
								layout.descriptorCount
							));
							imageUnknownInfo += layout.descriptorCount;
						}
					} break;
					case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT: {
						UF_ASSERT_BREAK_MSG( inputInfo != infos.input.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&(*inputInfo),
							layout.descriptorCount
						));
						inputInfo += layout.descriptorCount;
					} break;
					case VK_DESCRIPTOR_TYPE_SAMPLER: {
						UF_ASSERT_BREAK_MSG( samplerInfo != infos.sampler.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&(*samplerInfo),
							layout.descriptorCount
						));
						samplerInfo += layout.descriptorCount;
					} break;
					case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
					case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: {
						UF_ASSERT_BREAK_MSG( uniformBufferInfo != infos.uniform.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&(*uniformBufferInfo),
							layout.descriptorCount
						));
						uniformBufferInfo += layout.descriptorCount;
					} break;
					case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
					case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: {
						UF_ASSERT_BREAK_MSG( storageBufferInfo != infos.storage.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
						if ( shouldWrite ) writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
							descriptorSet,
							layout.descriptorType,
							layout.binding,
							&(*storageBufferInfo),
							layout.descriptorCount
						));
						storageBufferInfo += layout.descriptorCount;
					} break;
					case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: {
						UF_ASSERT_BREAK_MSG( accelerationStructureInfo != infos.accelerationStructure.end(), "Filename: {}\tCount: {}", shader->filename, layout.descriptorCount )
						if ( shouldWrite ) {
							auto& writeDescriptorSet = writeDescriptorSets.emplace_back(ext::vulkan::initializers::writeDescriptorSet(
								descriptorSet,
								layout.descriptorType,
								layout.binding,
								&(*accelerationStructureInfo),
								layout.descriptorCount
							));
							writeDescriptorSet.pNext = &(*accelerationStructureInfos);
						}

						accelerationStructureInfo += layout.descriptorCount;
						accelerationStructureInfos += layout.descriptorCount;
					} break;
				}
			}
		}
	}

	// validate writeDescriptorSets
	for ( auto& descriptor : writeDescriptorSets ) {
		for ( size_t i = 0; i < descriptor.descriptorCount; ++i ) {
			if ( descriptor.pBufferInfo ) {
				if ( descriptor.pBufferInfo[i].offset % device->properties.limits.minUniformBufferOffsetAlignment != 0 ) {
					VK_DEBUG_VALIDATION_MESSAGE("Invalid descriptor for buffer: {} (Offset: {}, Range: {}), invalidating...", (void*) descriptor.pBufferInfo[i].buffer, descriptor.pBufferInfo[i].offset,  descriptor.pBufferInfo[i].range);
					goto PIPELINE_UPDATE_INVALID;
				}
			}
			if ( descriptor.pImageInfo ) {
				if (  	descriptor.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ||
						descriptor.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
						descriptor.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE ||
						descriptor.descriptorType == VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT
				 ) {
					if ( descriptor.pImageInfo[i].imageView == VK_NULL_HANDLE || descriptor.pImageInfo[i].imageLayout == VK_IMAGE_LAYOUT_UNDEFINED ) {
						VK_DEBUG_VALIDATION_MESSAGE("Null image view or layout is undefined, replacing with fallback texture...");
					}
				}
				if ( descriptor.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER || descriptor.descriptorType == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER ) {
					if ( !descriptor.pImageInfo[i].sampler ) {
						VK_DEBUG_VALIDATION_MESSAGE("Image descriptor type is VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, yet lacks a sampler, adding default sampler...");
						auto pointer = const_cast<VkDescriptorImageInfo*>(&descriptor.pImageInfo[i]);
						pointer->sampler = Texture2D::empty.sampler.sampler;
					}
				}
			}
		}
	}
	// A set that was written before is in the command buffers that were recorded with it, and one of them may be pending (the frame before's): the bindings that were not made to be written while a set is in use (the layouts that have a
	// dynamic buffer cannot be, see Pipeline) are not to be written until the frames that may use it are done, which is what the render mode's fences say. A set that is written the first time is in none
	if ( this->metadata.built ) renderMode.synchronize();
	vkUpdateDescriptorSets( *device, writeDescriptorSets.size(), writeDescriptorSets.data(), 0, NULL );
	// the updated sets may be bound into standing command buffers; re-record them so they pick up the new contents
	renderMode.rerecord = true;
	this->metadata.built = true;
	return;

PIPELINE_UPDATE_INVALID:
//	graphic.process = false;
	VK_DEBUG_VALIDATION_MESSAGE("Pipeline update invalid, updating next tick...");
	uf::thread::queue( uf::thread::get(uf::thread::mainThreadName), [&]{
		this->update( graphic, descriptor );
	});
	return;
}
void ext::vulkan::DescriptorSets::collectBuffers( const Shader& shader, const RenderMode& renderMode, const Graphic& graphic, const std::function<void(const Buffer&)>& lambda ) const {
	// add aliased-by-name buffers
	for ( auto& descriptor : shader.metadata.aliases.buffers ) {
		uf::stl::string name = descriptor.name;
		int view = -1;
		size_t bOpen = name.find_last_of('[');
		size_t bClose = name.find_last_of(']');

		if ( bOpen != uf::stl::string::npos && bClose != uf::stl::string::npos && bClose > bOpen ) {
			view = std::stoi(name.substr(bOpen + 1, bClose - bOpen - 1));
			name = name.substr(0, bOpen);
		}
		const ext::vulkan::Buffer* buffer = &descriptor.fallback;
		if ( descriptor.renderMode ) {
			if ( descriptor.renderMode->hasBuffer(name) ) 
				buffer = &descriptor.renderMode->getBuffer(name);
		} else if ( renderMode.hasBuffer(name) ) {
			buffer = &renderMode.getBuffer(name);
		}

		if ( !buffer ) continue;

		lambda( *buffer );
	}
	// add per-shader buffers
	for ( auto& buffer : shader.buffers ) lambda( buffer );
	// add per-pipeline buffers
	for ( auto& buffer : this->buffers ) lambda( buffer );
	// add per-graphics buffers
	for ( auto& buffer : graphic.buffers ) lambda( buffer );
}

void ext::vulkan::DescriptorSets::destroy() {
	// no-op
}

#endif
