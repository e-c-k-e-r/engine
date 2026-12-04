#if UF_USE_VULKAN

#include <thread>
#include <uf/ext/vulkan/vulkan.h>
#include <uf/ext/vulkan/async.h>
#include <uf/ext/vulkan/rendermodes/deferred.h>
#include <uf/ext/vulkan/rendermodes/rendertarget.h>
#include <uf/ext/vulkan/initializers.h>
#include <uf/utils/window/window.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/ext/vulkan/graphic.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/io/fmt.h>

#include <uf/ext/vulkan/graphic.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/ext.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/ext/openvr/openvr.h>

// the modes are set in one file the shaders include too (what they have to be built for), see UF_DEFERRED_BARYCENTRIC and UF_DEFERRED_BARYCENTRIC_CALCULATE in it
#include <uf/ext/vulkan/rendermodes/deferred_defines.h>
#define BARYCENTRIC UF_DEFERRED_BARYCENTRIC
#if BARYCENTRIC
	// 0 keeps a buffer for barycentric coordinates, 1 will reconstruct in the deferred pass
	// currently has issues with:
	// * this weird texture offsetting from movement despite having fixed this with the original camera buffers
	// (skinned meshes are reconstructed against their skinned triangles: the deferred shaders have the joints' matrices, see SKIN_VERTICES)
	#define BARYCENTRIC_CALCULATE UF_DEFERRED_BARYCENTRIC_CALCULATE
#endif

namespace {
	namespace postprocesses {
		struct {
			ext::vulkan::Buffer atomicCounter;
			uf::stl::vector<VkImageView> views;
			uf::stl::vector<VkImageView> viewsUp; // (the levels of the chain that the upsample writes, a level a step)
			ext::vulkan::Buffer focus; // (the DOF's: the distance that is in focus)
		} depthPyramid, bloom, dof;
		// how many levels of the chain the upsamples of the bloom and the DOF go through (the steps they are dispatched in: the coarsest level of each is not stepped: the DOF's is the one that its shader says it blurs to)
		constexpr uint32_t BLOOM_LEVELS = 16, DOF_LEVELS = 8, UP_FINAL = 255, UP_DOWN = 128;
	}
	
	struct AtomicCounter {
		uint32_t counter;
	};
	struct PushConstants {
		uint32_t mips;
		uint32_t numWorkGroups;
		uint32_t workGroupOffset;
	};

	// what a dispatch wrote is what the next reads (the steps of an upsample, a level of the chain each)
	void computeBarrier( VkCommandBuffer commandBuffer ) {
		VkMemoryBarrier barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
		vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr );
	}

	void destroyImageView( ext::vulkan::Device& device, VkImageView view ) {
		ext::vulkan::mutex.lock();
		auto& texture = device.transient.textures.emplace_back();
		ext::vulkan::mutex.unlock();

		texture.device = &device;
		texture.view = view;
	/*
		vkDestroyImageView(device.logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	*/
	}

	void buildMippedViews( ext::vulkan::Shader& shader, ext::vulkan::Texture2D& source, uf::stl::vector<VkImageView>& views, size_t mips ) {
		auto& device = *shader.device;

		for ( auto& view : views ) ::destroyImageView( device, view );
		views.clear();
		views.resize( mips );

		shader.textures.clear();

		for ( auto i = 0; i < mips; ++i ) {
			auto& view = views[i];

			VkImageViewCreateInfo viewCreateInfo = {};
			viewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
			viewCreateInfo.pNext = NULL;
			viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
			viewCreateInfo.subresourceRange.baseMipLevel = i;
			viewCreateInfo.subresourceRange.layerCount = 1;
			viewCreateInfo.subresourceRange.levelCount = 1;
			viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			viewCreateInfo.viewType = source.viewType;
			viewCreateInfo.format = source.format;
			viewCreateInfo.image = source.image;

			VK_CHECK_RESULT(vkCreateImageView(device.logicalDevice, &viewCreateInfo, nullptr, &view));
			VK_REGISTER_HANDLE(view);

			auto& texture = shader.textures.emplace_back();
			texture.aliasTexture( source );
			texture.view = view;
			texture.layout = VK_IMAGE_LAYOUT_GENERAL;
			texture.updateDescriptors();
		}
	}
}

#include "./transition.inl"

const uf::stl::string ext::vulkan::DeferredRenderMode::getType() const {
	return "Deferred";
}

ext::vulkan::RenderTarget& ext::vulkan::DeferredRenderMode::getRenderTarget( size_t i ) {
	return i == 1 ? forwardRenderTarget : renderTarget;
}

void ext::vulkan::DeferredRenderMode::initialize( Device& device ) {
	ext::vulkan::RenderMode::initialize( device );
	
	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	uint32_t mips = uf::vector::mips( pod::Vector2ui{ width, height } );

	renderTarget.device = &device;
	renderTarget.views = metadata.eyes;
	size_t msaa = ext::vulkan::settings::msaa;

	struct {
		size_t id, bary, depth, depth_resolved, uv, normal;
		size_t color, scratch, motion, output, outputRightEye;
	} attachments = {};

	bool blend = true; // !ext::vulkan::settings::invariant::deferredSampling;

	// input g-buffers
	attachments.id = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */VK_FORMAT_R32G32_UINT,
		/*.layout = */VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
	});

#if BARYCENTRIC
	#if !BARYCENTRIC_CALCULATE
		attachments.bary = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			/*.format = */VK_FORMAT_R16G16_SFLOAT,
			/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
			/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
			/*.blend = */false,
			/*.samples = */msaa,
		});
	#endif
#else
	attachments.uv = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */VK_FORMAT_R16G16B16A16_SFLOAT,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
	});
	attachments.normal = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */VK_FORMAT_R16G16B16A16_SFLOAT,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
		/*.blend = */false,
		/*.samples = */msaa,
	});
#endif
	attachments.depth = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format = */ext::vulkan::settings::formats::depth,
		/*.layout = */VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, // (not a storage image: a depth format is not one, see the validation layer)
		/*.blend = */false,
		/*.samples = */msaa,
		/*.mips = */1,
	});
	// output buffers
	attachments.color = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format =*/ ext::vulkan::settings::pipelines::hdr ? enums::Format::HDR : enums::Format::SDR,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage =*/ VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		/*.blend =*/ true,
		/*.samples =*/ 1,
	});
	attachments.scratch = renderTarget.attach(RenderTarget::Attachment::Descriptor{
		/*.format =*/ ext::vulkan::settings::pipelines::hdr ? enums::Format::HDR : enums::Format::SDR,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage =*/ VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
		/*.blend =*/ false,
		/*.samples =*/ 1,
		/*.mips =*/ mips,
	});
	attachments.motion = renderTarget.attach(RenderTarget::Attachment::Descriptor{
	//	/*.format = */VK_FORMAT_R32G32B32A32_SFLOAT,
		/*.format = */VK_FORMAT_R16G16_SFLOAT,
		/*.layout = */ VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
		/*.usage = */VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
		/*.blend = */false,
		/*.samples = */1,
	});

	if ( msaa > 1 ) {
		attachments.depth_resolved = renderTarget.attach(RenderTarget::Attachment::Descriptor{
			.format = ext::vulkan::settings::formats::depth,
			.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
			.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
			.blend = false,
			.samples = 1,
			.mips = 1,
		});
	} else {
		attachments.depth_resolved = attachments.depth;
	}
	

	metadata.attachments["id"] = attachments.id;

#if BARYCENTRIC
	#if !BARYCENTRIC_CALCULATE
		metadata.attachments["bary"] = attachments.bary;
	#endif
#else
	metadata.attachments["uv"] = attachments.uv;
	metadata.attachments["normal"] = attachments.normal;
#endif
	
	metadata.attachments["depth"] = attachments.depth;
	metadata.attachments["depth_resolved"] = attachments.depth_resolved;
	metadata.attachments["color"] = attachments.color;
	metadata.attachments["scratch"] = attachments.scratch;
	metadata.attachments["motion"] = attachments.motion;

	metadata.attachments["output"] = attachments.color;

	if ( metadata.eyes == 2 ) {
		metadata.attachments["left"] = metadata.attachments["output"];
		metadata.attachments["right"] = metadata.attachments["scratch"];
	}

	// First pass: fill the G-Buffer
	renderTarget.addPass(
		/*.*/ VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
	#if BARYCENTRIC
		#if !BARYCENTRIC_CALCULATE
			/*.colors =*/ { attachments.id, attachments.bary },
		#else
			/*.colors =*/ { attachments.id },
		#endif
	#else
		/*.colors =*/ { attachments.id, attachments.uv, attachments.normal },
	#endif
		/*.inputs =*/ {},
		/*.resolve =*/{},
		/*.depth = */ attachments.depth,
		/*.layer = */0,
		/*.autoBuildPipeline =*/ true
	);

	// metadata.outputs.emplace_back(metadata.attachments["output"]);
	renderTarget.initialize( device );

	// initialize forward+ renderTarget
	{
		forwardRenderTarget.device = &device;
		forwardRenderTarget.views = metadata.eyes;
		forwardRenderTarget.width = renderTarget.width;
		forwardRenderTarget.height = renderTarget.height;
		forwardRenderTarget.scale = renderTarget.scale;

		size_t msaa = ext::vulkan::settings::msaa;

		struct {
			size_t color, depth;
		} attachmentsPlus = {};

		attachmentsPlus.color = forwardRenderTarget.aliasAttachment(this->getAttachment("color"));
		attachmentsPlus.depth = forwardRenderTarget.aliasAttachment(this->getAttachment("depth_resolved"));

		metadata.attachments["color+"] = attachmentsPlus.color;
		metadata.attachments["depth+"] = attachmentsPlus.depth;

		forwardRenderTarget.addPass(
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT  | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
			{ attachmentsPlus.color },
			{},
			{},
			attachmentsPlus.depth,
			0,
			true
		);

		forwardRenderTarget.initialize( device );
	}

	{
		uf::Mesh mesh;
		mesh.vertex.count = 3;

		blitter.descriptor.renderMode = "Swapchain";
		blitter.descriptor.subpass = 0;
		blitter.descriptor.depth.test = false;
		blitter.descriptor.depth.write = false;
		blitter.descriptor.blend.enabled = false;

		blitter.initialize( "Swapchain" );
		blitter.initializeMesh( mesh );
		// (the scene's TLAS is the blitter's: made empty, so the shading has one to be given before the scene has anything, and filled by what is recorded with the frame)
		if ( settings::pipelines::rt && ( blitter.accelerationStructures.tops.empty() || blitter.accelerationStructures.tops[0].handle == VK_NULL_HANDLE ) ) blitter.initializeTopAccelerationStructure( 16384 );

		{
			uf::stl::string vertexShaderFilename = uf::io::root+"/shaders/display/renderTarget/vert.spv";
			uf::stl::string fragmentShaderFilename = uf::io::root+"/shaders/display/renderTarget/frag.spv";

			uf::stl::string postProcess = FMT_FORMAT("{}.frag", metadata.json["postProcess"].as<uf::stl::string>("postProcess"));
			{
				std::pair<bool, uf::stl::string> settings[] = {
					{ settings::pipelines::postProcess /*&& !settings::pipelines::rt*/, postProcess },
				//	{ msaa > 1, "msaa.frag" },
				};
				FOR_ARRAY( settings ) if ( settings[i].first ) fragmentShaderFilename = uf::string::replace( fragmentShaderFilename, "frag", settings[i].second );
			}
			blitter.material.initializeShaders({
				{uf::io::resolveURI(vertexShaderFilename), uf::renderer::enums::Shader::VERTEX},
				{uf::io::resolveURI(fragmentShaderFilename), uf::renderer::enums::Shader::FRAGMENT}
			});

			auto& shader = blitter.material.getShader("fragment");
		#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
			if ( !settings::pipelines::fsr || !ext::fsr::frameUpscale )
		#endif
			{
				shader.aliasAttachment("output", this);
			}
		}

		if ( settings::pipelines::deferred ) {
			// (the shading is made without the grid of the GI, which is only in the builds named gi.*, with none of its code and none of its bindings: it is what is drawn with until the GI's are compiled, which is
			// when `engine.scenes.gi.static` is on, and all there is when it is off)
			const auto shadingFile = [&]( bool gi ) {
				uf::stl::string filename = "comp.spv";
				std::pair<bool, uf::stl::string> settings[] = {
					{ gi, "gi.comp" },
					{ uf::renderer::settings::pipelines::rt, "rt.comp" },
					{ msaa > 1, "msaa.comp" },
				};
				FOR_ARRAY( settings ) if ( settings[i].first ) filename = uf::string::replace( filename, "comp", settings[i].second );
				return uf::io::root+"/shaders/display/deferred/comp/" + filename;
			};
			uf::stl::string computeShaderFilename = shadingFile( false );
			blitter.material.attachShader(uf::io::resolveURI(computeShaderFilename), uf::renderer::enums::Shader::COMPUTE, "deferred");
			UF_MSG_DEBUG_IN(Render, "Using deferred shader: {}", computeShaderFilename);

			auto& shader = blitter.material.getShader("compute", "deferred");

			size_t maxLights = uf::config["engine"]["scenes"]["lights"]["max"].as<size_t>(512);
			size_t maxTextures2D = uf::config["engine"]["scenes"]["textures"]["max"]["2D"].as<size_t>(512);
			size_t maxTexturesCube = uf::config["engine"]["scenes"]["textures"]["max"]["cube"].as<size_t>(128);
			size_t maxTextures3D = uf::config["engine"]["scenes"]["textures"]["max"]["3D"].as<size_t>(128);

			shader.setSpecializationConstants({
				{ "TEXTURES", maxTextures2D },
				{ "CUBEMAPS", maxTexturesCube },
			});
			shader.setDescriptorCounts({
				{ "samplerTextures", maxTextures2D },
				{ "samplerCubemaps", maxTexturesCube },
			});

			// the shader is built for the modes in deferred_defines.h as they were then: one built for the other has other attachments at these bindings (1 is the barycentrics or the UVs, 2 the
			// normals), which is read as garbage with no error from the API
			{
				constexpr bool expectsBinding1 = !BARYCENTRIC || !BARYCENTRIC_CALCULATE;
				constexpr bool expectsBinding2 = !BARYCENTRIC;
				if ( shader.hasBindingAt( 0, 1 ) != expectsBinding1 || shader.hasBindingAt( 0, 2 ) != expectsBinding2 ) {
					UF_MSG_ERROR("{} was built for other deferred modes than the renderer (UF_DEFERRED_BARYCENTRIC {}, UF_DEFERRED_BARYCENTRIC_CALCULATE {}, in uf/ext/vulkan/rendermodes/deferred_defines.h): rebuild the shaders (make shaders)", shader.filename, UF_DEFERRED_BARYCENTRIC, UF_DEFERRED_BARYCENTRIC_CALCULATE);
				}
			}

			shader.aliasAttachment("id", this);
		#if BARYCENTRIC
			#if !BARYCENTRIC_CALCULATE
				shader.aliasAttachment("bary", this);
			#endif
		#else
			shader.aliasAttachment("uv", this);
			shader.aliasAttachment("normal", this);
		#endif
			shader.aliasAttachment("depth", this, VK_IMAGE_LAYOUT_GENERAL);
			
			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("motion", this, VK_IMAGE_LAYOUT_GENERAL);
			if ( msaa > 1 ) shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL); // (what the samples' depth is resolved to: the shader has it as an image when the frame is multisampled)

			// the passes that make the radiance of the world's grid are a shader of their own (giPass in common/giradiance.slangh, display/gi/comp.slang), as the bloom's is: not the shading shader told which pass by its push
			// constant, which has them all in its module for a driver to compile with the shading. It declares what the shading shader does (the same header), so it is given the same
			if ( uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) ) {
			const struct { const char* name; uf::stl::string filename; } giShaders[] = {
				{ "deferred-gi", shadingFile( true ) }, // (the shading with the GI in it, which takes the place of "deferred" when it is compiled)
				{ "gi", uf::io::root+"/shaders/display/gi/comp.spv" }, // (the passes that make the field)
			};
			for ( const auto& entry : giShaders ) {
				blitter.material.attachShader( uf::io::resolveURI( entry.filename ), uf::renderer::enums::Shader::COMPUTE, entry.name );
				auto& giShader = blitter.material.getShader("compute", entry.name);

				giShader.setSpecializationConstants({
					{ "TEXTURES", maxTextures2D },
					{ "CUBEMAPS", maxTexturesCube },
				});
				giShader.setDescriptorCounts({
					{ "samplerTextures", maxTextures2D },
					{ "samplerCubemaps", maxTexturesCube },
				});

				giShader.aliasAttachment("id", this);
			#if BARYCENTRIC
				#if !BARYCENTRIC_CALCULATE
					giShader.aliasAttachment("bary", this);
				#endif
			#else
				giShader.aliasAttachment("uv", this);
				giShader.aliasAttachment("normal", this);
			#endif
				giShader.aliasAttachment("depth", this, VK_IMAGE_LAYOUT_GENERAL);

				giShader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
				giShader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL);
				giShader.aliasAttachment("motion", this, VK_IMAGE_LAYOUT_GENERAL);
				if ( msaa > 1 ) giShader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL);
			}
			}
		}
		
		// the filter of the light of the paths (see display/pt/filter.comp.slang): after the shading, before the bloom
		if ( settings::pipelines::rt && msaa <= 1 && uf::config["engine"]["scenes"]["rt"]["temporal"].as<size_t>( 0 ) > 0 && uf::config["engine"]["scenes"]["rt"]["filter"].as<size_t>( 0 ) > 0 ) {
			blitter.material.attachShader(uf::io::resolveURI(uf::io::root+"/shaders/display/pt/filter.comp.spv"), uf::renderer::enums::Shader::COMPUTE, "pt-filter");
			auto& shader = blitter.material.getShader("compute", "pt-filter");
			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
		}

		if ( settings::pipelines::bloom ) {
			uf::stl::string computeShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/bloom/down.comp.spv");
			blitter.material.attachShader(computeShaderFilename, uf::renderer::enums::Shader::COMPUTE, "bloom-down");

			auto& shader = blitter.material.getShader("compute", "bloom-down");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL);

		}

		if ( settings::pipelines::bloom ) {
			uf::stl::string computeShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/bloom/up.comp.spv");
			blitter.material.metadata.autoInitializeUniformBuffers = false;
			blitter.material.attachShader(computeShaderFilename, uf::renderer::enums::Shader::COMPUTE, "bloom-up");
			blitter.material.metadata.autoInitializeUniformBuffers = true;

			auto& shader = blitter.material.getShader("compute", "bloom-up");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_LINEAR); // (the chain is read between its texels: the taps of the downsample and of the tent are bilinear)

			{
				auto& shaderDown = blitter.material.getShader("compute", "bloom-down");
				auto& ubo = shaderDown.getUniformBuffer("UBO");

				shader.aliasBuffer("ubo", ubo);
			}
		}

		if ( settings::pipelines::dof ) {
			uf::stl::string computeShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/dof/down.comp.spv");
			blitter.material.attachShader(computeShaderFilename, uf::renderer::enums::Shader::COMPUTE, "dof-down");

			auto& shader = blitter.material.getShader("compute", "dof-down");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL);

			// the distance that is in focus: a float that the pass before the downsample makes (it starts as 0, and the pass takes the first distance it sees), and the downsample and the upsample read
			{
				const float zeros[4] = {};
				::postprocesses::dof.focus.initialize( (const void*) zeros, sizeof(zeros), uf::renderer::enums::Buffer::STORAGE );
				shader.aliasBuffer("dofFocus", ::postprocesses::dof.focus);
			}
		}

		if ( settings::pipelines::dof ) {
			uf::stl::string computeShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/dof/up.comp.spv");
			blitter.material.metadata.autoInitializeUniformBuffers = false;
			blitter.material.attachShader(computeShaderFilename, uf::renderer::enums::Shader::COMPUTE, "dof-up");
			blitter.material.metadata.autoInitializeUniformBuffers = true;

			auto& shader = blitter.material.getShader("compute", "dof-up");

			shader.aliasAttachment("color", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL);
			shader.aliasAttachment("scratch", this, VK_IMAGE_LAYOUT_GENERAL, VK_FILTER_LINEAR); // (the chain is read between its texels: a level that is a sixteenth of the frame is blocks where the filter is nearest)

			{
				auto& shaderDown = blitter.material.getShader("compute", "dof-down");
				auto& ubo = shaderDown.getUniformBuffer("UBO");

				shader.aliasBuffer("ubo", ubo);
				shader.aliasBuffer("dofFocus", ::postprocesses::dof.focus);
			}
		}

		// where the eye focuses (see display/dof/focus.comp.slang): a pass of its own, before the downsample, that makes the distance they read
		if ( settings::pipelines::dof ) {
			uf::stl::string computeShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/dof/focus.comp.spv");
			blitter.material.metadata.autoInitializeUniformBuffers = false;
			blitter.material.attachShader(computeShaderFilename, uf::renderer::enums::Shader::COMPUTE, "dof-focus");
			blitter.material.metadata.autoInitializeUniformBuffers = true;

			auto& shader = blitter.material.getShader("compute", "dof-focus");

			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL);

			{
				auto& shaderDown = blitter.material.getShader("compute", "dof-down");
				auto& ubo = shaderDown.getUniformBuffer("UBO");

				shader.aliasBuffer("ubo", ubo);
				shader.aliasBuffer("dofFocus", ::postprocesses::dof.focus);
			}
		}

		if ( settings::pipelines::occlusion ) {
			uf::stl::string computeShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/depth-pyramid/comp.spv");
			blitter.material.attachShader(computeShaderFilename, uf::renderer::enums::Shader::COMPUTE, "depth-pyramid");

			auto& shader = blitter.material.getShader("compute", "depth-pyramid");

			shader.aliasAttachment("depth_resolved", this, VK_IMAGE_LAYOUT_GENERAL);

			// atomic counter buffer
			::postprocesses::depthPyramid.atomicCounter.initialize( (const void*) nullptr, sizeof(::AtomicCounter) * 1, uf::renderer::enums::Buffer::STORAGE | VK_BUFFER_USAGE_TRANSFER_DST_BIT  );
			shader.aliasBuffer("atomicCounterDepth", ::postprocesses::depthPyramid.atomicCounter);
		}
	#if UF_USE_OPENVR
		if ( ext::openvr::enabled ) {
			uf::stl::string vertexShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/vr/stereo.vert.spv");
			uf::stl::string fragmentShaderFilename = uf::io::resolveURI(uf::io::root+"/shaders/display/vr/stereo.frag.spv");
			blitter.material.attachShader(vertexShaderFilename, uf::renderer::enums::Shader::VERTEX, "vr");
			blitter.material.attachShader(fragmentShaderFilename, uf::renderer::enums::Shader::FRAGMENT, "vr");

			auto& shader = blitter.material.getShader("fragment", "vr");
			shader.aliasAttachment("output", this);
		}
	#endif
	}

	this->build(true);
}

void ext::vulkan::DeferredRenderMode::build( bool resized ) {
	ext::vulkan::RenderMode::build();

	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	auto mips = uf::vector::mips( pod::Vector2ui{ width, height } );

	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadataJson = scene.getComponent<uf::Serializer>();
	auto& storage = uf::graph::getStorage( scene );

	// if resized (or initialized)
	if ( resized ) {
	#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
		if ( settings::pipelines::fsr && ext::fsr::frameUpscale ) {
			auto& shader = blitter.material.getShader("fragment");
			shader.textures.clear();
			shader.textures.emplace_back().aliasTexture( ext::fsr::getRenderTarget() );
		}
	#endif

		if ( settings::pipelines::bloom ) {
			auto& shader = blitter.material.getShader("compute", "bloom-down");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});
						
			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, ::postprocesses::bloom.views, mips );
		}

		// (the upsamples write the levels of the same chain, a level a step)
		if ( settings::pipelines::bloom ) {
			auto& shader = blitter.material.getShader("compute", "bloom-up");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});

			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, ::postprocesses::bloom.viewsUp, mips );
		}

		if ( settings::pipelines::dof ) {
			auto& shader = blitter.material.getShader("compute", "dof-down");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});
						
			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, ::postprocesses::dof.views, mips );
		}

		if ( settings::pipelines::dof ) {
			auto& shader = blitter.material.getShader("compute", "dof-up");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});

			ext::vulkan::Texture2D source;
			source.aliasAttachment( this->getAttachment("scratch") );
			::buildMippedViews( shader, source, ::postprocesses::dof.viewsUp, mips );
		}

		if ( settings::pipelines::occlusion ) {
			auto& shader = blitter.material.getShader("compute", "depth-pyramid");
			shader.setSpecializationConstants({
				{ "MIPS", mips },
			});
			shader.setDescriptorCounts({
				{ "outImage", mips },
			});

			shader.textures.clear();

			storage.buffers.depthPyramid.destroy(true);
			storage.buffers.depthPyramid.fromBuffers( NULL, 0, VK_FORMAT_R32_SFLOAT, width, height, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_LAYOUT_GENERAL );

			ext::vulkan::Texture2D& source = storage.buffers.depthPyramid;
			source.sampler.descriptor.reduction.enabled = true;
			source.sampler.descriptor.reduction.mode = VK_SAMPLER_REDUCTION_MODE_MIN;
			::buildMippedViews( shader, source, ::postprocesses::depthPyramid.views, mips );
		}
	}

	// (the filter's)
	if ( blitter.material.hasShader("compute", "pt-filter") ) {
		auto& shader = blitter.material.getShader("compute", "pt-filter");
		shader.metadata.aliases.buffers.clear();
		shader.aliasBuffer( "ptTemporal", storage.buffers.ptTemporal );
		shader.aliasBuffer( "ptFilter", storage.buffers.ptFilter );
		shader.aliasBuffer( "ptAux", storage.buffers.ptAux );
	}

	// (re)bind aliases (the shading's and the GI's: the same resources in the same order, each shader its own)
	for ( const char* shaderName : { "deferred", "deferred-gi", "gi" } ) if ( blitter.material.hasShader("compute", shaderName) ) {
		auto& shader = blitter.material.getShader("compute", shaderName);

		shader.metadata.aliases.buffers.clear();
		shader.aliasBuffer( "camera", storage.buffers.camera );
	//	shader.aliasBuffer( "joint", storage.buffers.joint );
		shader.aliasBuffer( "drawCommands", storage.buffers.drawCommands );
		shader.aliasBuffer( "instance", storage.buffers.instance );
		shader.aliasBuffer( "addresses", storage.buffers.addresses );
		shader.aliasBuffer( "object", storage.buffers.object );
		shader.aliasBuffer( "material", storage.buffers.material );
		shader.aliasBuffer( "texture", storage.buffers.texture );
		shader.aliasBuffer( "light", storage.buffers.light );
		// (buffers are matched to bindings by order: a shader gets the ones it declares, in the order of their bindings: the regions are 24, the joints 26 and the previous joints 27)
		if ( shader.hasStorageAt( 26 ) ) shader.aliasBuffer( "joint", storage.buffers.joint );
		if ( shader.hasStorageAt( 27 ) ) shader.aliasBuffer( "jointPrevious", storage.buffers.jointPrevious );
		if ( shader.hasStorageAt( 28 ) ) shader.aliasBuffer( "giPages", storage.buffers.giPages );
		if ( shader.hasStorageAt( 29 ) ) shader.aliasBuffer( "giVoxels", storage.buffers.giVoxels );
		if ( shader.hasStorageAt( 30 ) ) shader.aliasBuffer( "giRadiance", storage.buffers.giRadiance );
		if ( shader.hasStorageAt( 31 ) ) shader.aliasBuffer( "giLattice", storage.buffers.giLattice );
		if ( shader.hasStorageAt( 32 ) ) shader.aliasBuffer( "giSurface", storage.buffers.giSurface );
		if ( shader.hasStorageAt( 33 ) ) shader.aliasBuffer( "giCascades", storage.buffers.giCascades );
		if ( shader.hasStorageAt( 34 ) ) shader.aliasBuffer( "giDynDraws", storage.buffers.giDynDraws );
		if ( shader.hasStorageAt( 35 ) ) shader.aliasBuffer( "giDynamic", storage.buffers.giDynamic );
		if ( shader.hasStorageAt( 36 ) ) shader.aliasBuffer( "giDynRadiance", storage.buffers.giDynRadiance );
		if ( shader.hasStorageAt( 37 ) ) shader.aliasBuffer( "giScreen", storage.buffers.giScreen );
		if ( shader.hasStorageAt( 38 ) ) shader.aliasBuffer( "giLightMask", storage.buffers.giLightMask );
		if ( shader.hasStorageAt( 39 ) ) shader.aliasBuffer( "ptHistory", storage.buffers.ptHistory );
		if ( shader.hasStorageAt( 40 ) ) shader.aliasBuffer( "ptTemporal", storage.buffers.ptTemporal );
		if ( shader.hasStorageAt( 41 ) ) shader.aliasBuffer( "ptAux", storage.buffers.ptAux );
		if ( shader.hasStorageAt( 42 ) ) shader.aliasBuffer( "ptEmitters", storage.buffers.ptEmitters );
	}

	// (re)initialize pipelines
	{
		ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;

		blitter.update( blitter.descriptor );

		descriptor.renderMode = "";
		descriptor.bind.width = width;
		descriptor.bind.height = height;
		descriptor.bind.depth = 1;

		if ( settings::pipelines::deferred && blitter.material.hasShader("compute", "deferred") ) {
			descriptor.pipeline = "deferred";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
			// The shading with the GI in it, and the passes that make its field (one pipeline of a shader of their own, told which by the push constant: see giPass in common/giradiance.slangh), are compiled on workers, together,
			// and swapped in when they are done: with no cache of them that is seconds of the driver, and what is drawn until then is drawn without the GI. With a cache of them it is a moment, which is waited for here, so that
			// a start that has them is never drawn without
			if ( blitter.material.hasShader("compute", "gi") && blitter.material.hasShader("compute", "deferred-gi") ) {
				ext::vulkan::GraphicDescriptor shading = descriptor, passes = descriptor;
				shading.pipeline = "deferred-gi";
				passes.pipeline = "gi";
				if ( !giReady && !giPending && !giFailed ) {
					this->giStart( shading, passes );
					if ( ext::vulkan::async::wait( this, 80 ) ) ext::vulkan::async::poll();
				}
				if ( giReady ) {
					blitter.update( shading );
					blitter.update( passes );
				}
			}
		}

		if ( blitter.material.hasShader("compute", "pt-filter") ) {
			descriptor.aux = {};
			descriptor.pipeline = "pt-filter";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::bloom ) {
			descriptor.aux = mips;
			descriptor.pipeline = "bloom-down";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::bloom ) {
			descriptor.aux = {};
			descriptor.pipeline = "bloom-up";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::dof ) {
			descriptor.aux = {};
			descriptor.pipeline = "dof-focus";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::dof ) {
			descriptor.aux = mips;
			descriptor.pipeline = "dof-down";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::dof ) {
			descriptor.aux = {};
			descriptor.pipeline = "dof-up";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}

		if ( settings::pipelines::occlusion ) {
			descriptor.aux = mips;
			descriptor.pipeline = "depth-pyramid";
			descriptor.subpass = 0;
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
			blitter.update( descriptor );
		}
	#if UF_USE_OPENVR
		if ( ext::openvr::enabled ) {
			auto descriptor = blitter.descriptor;
			descriptor.pipeline = "vr";
			descriptor.renderMode = "VR";
			descriptor.bind.point = VK_PIPELINE_BIND_POINT_GRAPHICS;
			descriptor.depth.test = false;
			descriptor.cullMode = uf::renderer::enums::CullMode::NONE;
			blitter.update( descriptor );
		}
	#endif
	}
	// (a pipeline is a compile, minutes of it on a driver that does not have it cached, and what a next start is spared it by is this cache: it is written now and not only when the engine is closed, which a start that was given up on never does)
	if ( this->device ) this->device->savePipelineCacheAsync();
}
void ext::vulkan::DeferredRenderMode::giStart( const GraphicDescriptor& shading, const GraphicDescriptor& passes ) {
	giPending = true;
	giFailed = false;
	giTasks = 2;
	giStarted = std::chrono::steady_clock::now();
	// (`engine.scenes.gi.debug.compile delay`, in milliseconds: a compile that is slow, to see what is drawn before the swap and to try what is done while it waits)
	const size_t delay = uf::config["engine"]["scenes"]["gi"]["debug"]["compile delay"].as<size_t>( 0 );
	for ( const auto& descriptor : { shading, passes } ) {
		ext::vulkan::async::schedule( this, FMT_FORMAT("pipeline {}", descriptor.pipeline ), [this, descriptor, delay]{
			if ( delay > 0 ) std::this_thread::sleep_for( std::chrono::milliseconds( delay ) );
			return blitter.initializePipeline( descriptor ).pipeline != VK_NULL_HANDLE;
		}, [this]( bool succeeded ){ this->giDone( succeeded ); } );
	}
}
void ext::vulkan::DeferredRenderMode::giDone( bool succeeded ) {
	if ( !succeeded ) giFailed = true;
	if ( giTasks > 0 && --giTasks > 0 ) return;
	giPending = false;
	if ( giFailed ) {
		UF_MSG_ERROR("The GI's pipelines could not be made: it is not drawn with");
		return;
	}
	giReady = true;
	if ( this->device ) this->device->savePipelineCacheAsync(); // (the GI's are what made the cache bigger: what a next start is spared them by)
	this->rebuild = true; // (the pipelines are made: the sets, and the commands, that dispatch them)
	uf::gi::warmFrames = std::max<uint32_t>( uf::gi::warmFrames, 300 ); // (the field has not been made, and is made whole, as it is after a grid is)
	UF_MSG_DEBUG_IN(Render, "The GI's pipelines are compiled ({} ms): it is drawn with", std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - giStarted ).count());
}

void ext::vulkan::DeferredRenderMode::tick() {
	ext::vulkan::async::poll(); // (the pipelines that were compiled since: before what is rebuilt is known)
	ext::vulkan::RenderMode::tick();
	
	bool resized = (this->width == 0 && this->height == 0 && ext::vulkan::states::resized) || this->resized;
	bool rebuild = resized || ext::vulkan::states::rebuild || this->rebuild;

	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);
	auto mips = uf::vector::mips( pod::Vector2ui{ width, height } );

	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( scene );

	// (the light the grid gives a pixel is made for one in four: 16 bytes for each, as many as the frame has. A larger frame is a new buffer, which the shaders are bound to again)
	if ( uf::gi::screenOn() && storage.buffers.giScreen.buffer ) {
		if ( storage.buffers.giScreen.update( nullptr, VkDeviceSize( ( width + uf::gi::screenFactor() - 1 ) / uf::gi::screenFactor() ) * VkDeviceSize( ( height + uf::gi::screenFactor() - 1 ) / uf::gi::screenFactor() ) * 16 ) ) rebuild = true;
	}

	// (the history of the paths of a view that stands still, `rt.accumulate`: a float for a channel of every pixel, kept from one frame to the next, so a buffer and not an image: the images of the render target are cleared and
	// transitioned from nothing with every frame. A larger frame is a new buffer, which the shaders are bound to again)
	if ( uf::renderer::settings::pipelines::rt && ext::vulkan::settings::msaa <= 1 && storage.buffers.ptHistory.buffer && uf::config["engine"]["scenes"]["rt"]["accumulate"].as<bool>( false ) ) {
		if ( storage.buffers.ptHistory.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 16 ) ) rebuild = true;
	}

	// (and what the paths made for the frame before, to be kept: two frames of them, 16 bytes a pixel, for the shading to read the one and write the other: see `rt.temporal`)
	if ( uf::renderer::settings::pipelines::rt && ext::vulkan::settings::msaa <= 1 && storage.buffers.ptTemporal.buffer && uf::config["engine"]["scenes"]["rt"]["temporal"].as<size_t>( 0 ) > 0 ) {
		if ( storage.buffers.ptTemporal.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 32 ) ) rebuild = true;
		if ( storage.buffers.ptFilter.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 16 ) ) rebuild = true;
		if ( storage.buffers.ptAux.update( nullptr, VkDeviceSize( width ) * VkDeviceSize( height ) * VkDeviceSize( metadata.eyes ) * 4 ) ) rebuild = true;
	}

	// rebuild rendertarget
	if ( resized ) {
		this->resized = false;
		rebuild = true;

		renderTarget.initialize( *renderTarget.device );
		

		forwardRenderTarget.width = renderTarget.width;
		forwardRenderTarget.height = renderTarget.height;
		forwardRenderTarget.scale = renderTarget.scale;
		forwardRenderTarget.attachments.clear();
		forwardRenderTarget.aliasAttachment(this->getAttachment("color"));
		forwardRenderTarget.aliasAttachment(this->getAttachment("depth_resolved"));
		forwardRenderTarget.initialize( *forwardRenderTarget.device );
	}

	// update blitter descriptor set
	if ( rebuild && blitter.initialized ) {
		this->build( resized );
	}
}
void ext::vulkan::DeferredRenderMode::render() {
	if ( this->commands.container().empty() ) return;

	VK_COMMAND_BUFFER_CALLBACK( EXECUTE_BEGIN, VkCommandBuffer{}, 0, {} );

	// wait on the slot's previous deferred submit so its fence can be re-signaled
	VK_CHECK_RESULT(vkWaitForFences( *device, 1, &fences[states::currentBuffer], VK_TRUE, VK_DEFAULT_FENCE_TIMEOUT ));
	VK_CHECK_RESULT(vkResetFences( *device, 1, &fences[states::currentBuffer] ));

	VkSubmitInfo submitInfo = this->queue();
	{
		VkQueue queue = device->getQueue( QueueEnum::GRAPHICS );
		auto lock = device->lockQueue( queue );
		VkResult res = vkQueueSubmit( queue, 1, &submitInfo, fences[states::currentBuffer]);
		VK_CHECK_QUEUE_CHECKPOINT( queue, res );
	}
	
	VK_COMMAND_BUFFER_CALLBACK( EXECUTE_END, VkCommandBuffer{}, 0, {} );

	this->executed = true;
}
void ext::vulkan::DeferredRenderMode::destroy() {
	ext::vulkan::async::cancel( this ); // (the pipelines that are being compiled are of this blitter's shaders)
	giPending = giReady = giFailed = false;
	forwardRenderTarget.destroy();

	// cleanup
	::postprocesses::depthPyramid.atomicCounter.destroy(false);
	::postprocesses::dof.focus.destroy(false);

	for ( auto* views : { &::postprocesses::bloom.viewsUp, &::postprocesses::dof.viewsUp } ) {
		for ( auto& view : *views ) {
			vkDestroyImageView(device->logicalDevice, view, nullptr);
			VK_UNREGISTER_HANDLE(view);
		}
		views->clear();
	}

	for ( auto& view : ::postprocesses::bloom.views ) {

		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	}
	::postprocesses::bloom.views.clear();

	for ( auto& view : ::postprocesses::dof.views ) {

		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	}
	::postprocesses::dof.views.clear();

	for ( auto& view : ::postprocesses::depthPyramid.views ) {

		vkDestroyImageView(device->logicalDevice, view, nullptr);
		VK_UNREGISTER_HANDLE(view);
	}
	::postprocesses::depthPyramid.views.clear();
	
	ext::vulkan::RenderMode::destroy();
}

ext::vulkan::GraphicDescriptor ext::vulkan::DeferredRenderMode::bindGraphicDescriptor( const ext::vulkan::GraphicDescriptor& reference, size_t pass ) {
	ext::vulkan::GraphicDescriptor descriptor = ext::vulkan::RenderMode::bindGraphicDescriptor(reference, pass);
	if ( descriptor.renderMode != "" ) descriptor.invalidated = true;
	return descriptor;
}
void ext::vulkan::DeferredRenderMode::createCommandBuffers( const uf::stl::vector<ext::vulkan::Graphic*>& graphics ) {
	uint32_t width = this->width > 0 ? this->width : (ext::vulkan::settings::width * this->scale);
	uint32_t height = this->height > 0 ? this->height : (ext::vulkan::settings::height * this->scale);

	VkCommandBufferBeginInfo cmdBufInfo = ext::vulkan::initializers::commandBufferBeginInfo();
	cmdBufInfo.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;

	VkImageMemoryBarrier imageMemoryBarrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	imageMemoryBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
	imageMemoryBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; // ext::vulkan::device.queueFamilyIndices.graphics; //VK_QUEUE_FAMILY_IGNORED
	imageMemoryBarrier.subresourceRange.baseMipLevel = 0;
	imageMemoryBarrier.subresourceRange.levelCount = 1;
	imageMemoryBarrier.subresourceRange.baseArrayLayer = 0;
	imageMemoryBarrier.subresourceRange.layerCount = 1;
	imageMemoryBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;

	uf::stl::vector<RenderMode*> layers = ext::vulkan::getRenderModes(uf::stl::vector<uf::stl::string>{"RenderTarget", "Compute"}, false);
	
	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadataJson = scene.getComponent<uf::Serializer>();
	auto& storage = uf::graph::getStorage( scene );

	auto& commands = getCommands();

	float depthClear = uf::matrix::reverseInfiniteProjection ? 0.0f : 1.0f;
	for ( auto graphic : graphics ) {
		auto descriptor = bindGraphicDescriptor(graphic->descriptor);
		depthClear = descriptor.depth.max;
		break;
	}
	uf::stl::vector<VkClearValue> clearValues;
	for ( auto& attachment : renderTarget.attachments ) {
		pod::Vector4f clearColor = uf::vector::decode( sceneMetadataJson["system"]["renderer"]["clear values"][(int) clearValues.size()], pod::Vector4f{0, 0, 0, 0} );
		auto& clearValue = clearValues.emplace_back();
		if ( attachment.descriptor.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT ) {
			clearValue.color.float32[0] = clearColor[0];
			clearValue.color.float32[1] = clearColor[1];
			clearValue.color.float32[2] = clearColor[2];
			clearValue.color.float32[3] = clearColor[3];
		} else if ( attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ) {
			clearValue.depthStencil = { depthClear, 0 };
		}
	}
	bool shouldRecord = true; // ( settings::pipelines::rt && !uf::config["engine"]["scenes"]["rt"]["full"].as<bool>() ) || !settings::pipelines::rt;
	for (size_t frame = 0; frame < commands.size(); ++frame) {
		auto commandBuffer = commands[frame];
		VK_CHECK_RESULT( vkBeginCommandBuffer(commandBuffer, &cmdBufInfo) );
		this->gpuTimestamp( commandBuffer, frame, true );
		device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "begin" );

		// Fill GBuffer
		{
			VkRenderPassBeginInfo renderPassBeginInfo = {};
			renderPassBeginInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
			renderPassBeginInfo.pNext = nullptr;
			renderPassBeginInfo.renderArea.offset.x = 0;
			renderPassBeginInfo.renderArea.offset.y = 0;
			renderPassBeginInfo.renderArea.extent.width = width;
			renderPassBeginInfo.renderArea.extent.height = height;
			renderPassBeginInfo.clearValueCount = clearValues.size();
			renderPassBeginInfo.pClearValues = &clearValues[0];
			renderPassBeginInfo.renderPass = renderTarget.renderPass;
			renderPassBeginInfo.framebuffer = renderTarget.framebuffers[frame];

			// Update dynamic viewport state
			VkViewport viewport = {};
			viewport.width = (float) width;
			viewport.height = (float) height;
			viewport.minDepth = (float) 0.0f;
			viewport.maxDepth = (float) 1.0f;
			
			// Update dynamic scissor state
			VkRect2D scissor = {};
			scissor.extent.width = width;
			scissor.extent.height = height;
			scissor.offset.x = 0;
			scissor.offset.y = 0;
			
			size_t currentSubpass = 0;

		#if 1
			for ( auto& attachment : renderTarget.attachments ) {
				// transition attachments to general attachments for imageStore
				VkImageSubresourceRange subresourceRange;
				subresourceRange.baseMipLevel = 0;
				subresourceRange.baseArrayLayer = 0;
				subresourceRange.levelCount = attachment.descriptor.mips;
				subresourceRange.layerCount = renderTarget.views;
				subresourceRange.aspectMask = attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				uf::renderer::Texture::setImageLayout( commandBuffer, attachment.getImage(frame), VK_IMAGE_LAYOUT_UNDEFINED, attachment.descriptor.layout, subresourceRange );
			}
		#endif

			for ( auto& pipeline : metadata.pipelines ) {
				if ( pipeline == metadata.pipeline ) continue;
				if ( pipeline == "deferred" ) continue;
				for ( auto graphic : graphics ) {
					if ( graphic->descriptor.renderMode != this->getName() ) continue;
					ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
					descriptor.pipeline = pipeline;
					if ( pipeline == uf::renderer::settings::pipelines::names::culling ) {
						descriptor.bind.width = graphic->descriptor.inputs.indirect.count;
						descriptor.bind.height = 1;
						descriptor.bind.depth = 1;
						descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
						descriptor.constant = 2; // (the frame's own pass, which has the camera of the frame before: the culling tests against its depth, see graph/cull)
						// (the shadow maps' draws, which read what the culling set, are done with it before this sets it again)
						VkMemoryBarrier before = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
						before.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
						before.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
						vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &before, 0, nullptr, 0, nullptr );
					} else if ( pipeline == "skinning" ) {
						descriptor.bind.width = graphic->descriptor.inputs.vertex.count;
						descriptor.bind.height = 1;
						descriptor.bind.depth = 1;
						descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
					}
					device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", pipeline) );
					graphic->record( commandBuffer, descriptor, 0, metadata.eyes, frame );
				}
			}

			{
				VkMemoryBarrier barrier = {};
				barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
				barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				barrier.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;

				vkCmdPipelineBarrier(
					commandBuffer,
					VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
					VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
					0, 1, &barrier, 0, nullptr, 0, nullptr
				);
			}

			// the acceleration structures that follow what moves (the skinned, refit from the vertices that the skinning just made) and the scene's, from the instances the host wrote
			if ( settings::pipelines::rt ) {
				VkMemoryBarrier skinned = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
				skinned.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				skinned.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
				vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &skinned, 0, nullptr, 0, nullptr );
				for ( auto graphic : graphics ) {
					if ( graphic->descriptor.renderMode != this->getName() ) continue;
					graphic->recordBottomAccelerationStructures( commandBuffer );
				}
				blitter.recordTopAccelerationStructure( commandBuffer );
			}

			// pre-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_BEGIN, commandBuffer, frame, {
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[begin]" );
			} );

			device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::BEGIN, "renderPass[begin]" ) ;
			vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
				vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
				vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

				// render to geometry buffers
				{		
					size_t currentPass = 0;
					size_t currentDraw = 0;
					// render skybox geometry: the world is drawn over it, and where the depth is nothing (0, with the reverse projection) nothing was drawn. What the sky's camera draws is a thing that was, so it keeps a depth, in a band of its own
					// that is the last sliver before nothing (its viewport has the depth of it go from 0 to that, and what it makes of a depth is as the depth of anything is: a nearer building of it is nearer): everything the world has is
					// before it, so the world still covers it, and nothing needs to be cleared. With the projection that is not reversed the depth is cleared, as it was, for the world to be drawn over it
					static constexpr float SKY_DEPTH = 1.0e-6f;
					const bool skyBand = depthClear == 0.0f;
					VkViewport skyViewport = viewport;
					if ( skyBand ) skyViewport.maxDepth = SKY_DEPTH;
					vkCmdSetViewport(commandBuffer, 0, 1, &skyViewport);
					for ( auto graphic : graphics ) {
						if ( graphic->descriptor.renderMode != this->getName() ) continue;
						if ( graphic->descriptor.renderTarget != 0 /*this->getName()*/ ) continue;
						if ( graphic->descriptor.aux != 1 ) continue;
						ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
						device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[skybox][{}]", currentDraw) );
						graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
					}
					vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
					// clear depth buffer
					if ( currentDraw > 0 && !skyBand ) {
						VkClearAttachment clearDepth = {};
						clearDepth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
						clearDepth.clearValue.depthStencil = { depthClear, 0 };

						VkClearRect clearRect = {};
						clearRect.rect.offset = { 0, 0 };
						clearRect.rect.extent = { width, height };
						clearRect.baseArrayLayer = 0;
						clearRect.layerCount = 1;

						vkCmdClearAttachments(commandBuffer, 1, &clearDepth, 1, &clearRect);
					}
					// render normal geometry
					for ( auto graphic : graphics ) {
						// only draw graphics that are assigned to this type of render mode
						if ( graphic->descriptor.renderMode != this->getName() ) continue;
						if ( graphic->descriptor.renderTarget != 0 /*this->getName()*/ ) continue;
						if ( graphic->descriptor.aux != 0 ) continue;
						ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
						device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", currentDraw) );
						graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
					}
				}
			device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "renderPass[end]" );
			vkCmdEndRenderPass(commandBuffer);
			// (the skinning, the culling and the fill of the geometry buffers: what the culling is for)
			this->gpuMark( commandBuffer, frame, "geometry" );

		#if 1
			if ( settings::pipelines::deferred && blitter.material.hasShader("compute", "deferred") ) {
				VkMemoryBarrier computeBarrier = {};
				computeBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
				computeBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
				computeBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
				vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &computeBarrier, 0, nullptr, 0, nullptr );

				const char* shadingName = giReady ? "deferred-gi" : "deferred";
				auto& shader = blitter.material.getShader("compute", shadingName);
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.pipeline = shadingName;
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// the radiance of the world's grid (made for what the lights and the shadow maps of this frame say): the voxels at the surface, the levels above them in the bricks, and the levels of the lattice above the bricks, each
				// pass after the one it reads
				if ( giReady && uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) && storage.giPass.surface > 0 ) {
					const uint32_t P = uf::gi::GI_CASCADE_PROBES;
					const bool dynamicNow = uf::gi::dynamicOn() && uf::gi::dynamicActive;
					// (what moves has its bricks that have any in a list: the passes over its voxels have a thread for each of the voxels of GI_DYNAMIC_POOL of them, and step on for more)
					const uint32_t dynamicBricks = dynamicNow ? uf::gi::GI_DYNAMIC_POOL * 512 : 1, dynamicTriangles = dynamicNow ? std::max( 1u, std::min( uf::gi::dynamicTriangles, uf::gi::GI_DYNAMIC_TRIANGLES ) ) * uf::gi::GI_DYNAMIC_LANES : 1;
					const auto dynamicLevel = [&]( uint32_t level ) { return dynamicNow ? ( uf::gi::GI_DYNAMIC_VOXELS >> ( 3 * level ) ) : 1u; };
					const uint32_t threads[uf::gi::GI_LIGHT_DONE_PASS] = { dynamicNow ? uf::gi::GI_DYNAMIC_BRICKS : 1, dynamicTriangles, dynamicBricks, storage.giPass.surface, dynamicBricks, storage.giPass.bricks * 73, storage.giPass.lattice[0], storage.giPass.lattice[1], storage.giPass.lattice[2], storage.giPass.lattice[3], dynamicNow ? uf::gi::GI_DYNAMIC_POOL * 73 : 1, dynamicLevel( 4 ), dynamicLevel( 5 ), dynamicLevel( 6 ), uf::gi::PROXIES * 6 * uf::gi::GI_PROXY_FACE, uf::gi::GI_CASCADE_PROBE_COUNT, ( P >> 3 ) * ( P >> 3 ) * ( P >> 3 ) * 1024, ( P >> 2 ) * ( P >> 2 ) * ( P >> 2 ) * 256, ( P >> 1 ) * ( P >> 1 ) * ( P >> 1 ) * 64, P * P * P * 16, ( ( width + uf::gi::screenFactor() - 1 ) / uf::gi::screenFactor() ) * ( ( height + uf::gi::screenFactor() - 1 ) / uf::gi::screenFactor() ), storage.giPass.bricks * ( 512 / uf::gi::GI_LIGHT_SPREAD ) * 8 * uf::gi::lightWordsMax() /* (22, the light masks: a thread for 4 lights of each of the voxels of a brick that have their turn in a frame, for the most words the masks can have: the buffer says how many it has, and its threads past them find no voxel, so the dispatch is the same whatever buffer the frame was recorded with) */, storage.giPass.bricks * ( 512 / uf::gi::GI_LIGHT_SPREAD ) /* (23: the voxels that had their turn) */ };
					// The passes, in groups: what is in a group reads nothing that another of it writes, so there is one barrier for the group and none between them, and the passes of it may run together (they are small, and wait on
					// their own reads more than they fill the GPU, so each after the other, with the GPU drained between, is time that is not work). What moves is voxelized by 1 to 3, the static world's voxels are lit by 4, what moves
					// by 5 beside the probes of the cascades, 16 (which read the grids and not the radiance), the shapes of what moves are 15 (a debug view), and then the levels of the static world's radiance (6 to 10), of what moves (11 to 14)
					// and the cascades (17 to 20: coarsest first, they read the radiance of the voxels and not the levels) go step by step together
					static const uint32_t groups[][3] = { { 1, 0, 0 }, { 2, 0, 0 }, { 3, 0, 0 }, { 22, 0, 0 }, { 23, 0, 0 }, { 4, 0, 0 }, { 5, 16, 0 }, { 15, 0, 0 }, { 6, 11, 17 }, { 7, 12, 18 }, { 8, 13, 19 }, { 9, 14, 20 }, { 10, 0, 0 }, { 21, 0, 0 } };
					const uint32_t last = uf::gi::GI_PASSES + ( uf::gi::cascadesOn() ? uf::gi::GI_CASCADE_PASSES : 0 );
					for ( const auto& group : groups ) {
						uint32_t recorded[3] = { 0, 0, 0 }, count = 0;
						for ( uint32_t pass : group ) {
							if ( pass == 0 ) continue;
							if ( pass == uf::gi::GI_SCREEN_PASS ) { if ( !uf::gi::screenOn() ) continue; } // (after the cascades, which it reads)
							else if ( pass == uf::gi::GI_LIGHT_PASS || pass == uf::gi::GI_LIGHT_DONE_PASS ) { if ( !uf::gi::lightMasksOn() ) continue; } // (before the voxels are lit, which read what it makes)
							else if ( last < pass ) continue;
							// (what moves is voxelized, lit and leveled by passes 1 to 3, 5 and 11 to 14: when there is none they are not made at all. The faces of its shapes, 15, are a debug view)
							if ( !dynamicNow && ( pass <= 3 || pass == 5 || ( 11 <= pass && pass <= 14 ) ) ) continue;
							if ( pass == 15 && !uf::config["engine"]["scenes"]["gi"]["debug"]["proxies"].as<bool>( false ) ) continue;
							recorded[count++] = pass;
						}
						if ( count == 0 ) continue;
						VkMemoryBarrier giBarrier = {};
						giBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
						giBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
						giBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
						vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &giBarrier, 0, nullptr, 0, nullptr );
						for ( uint32_t k = 0; k < count; ++k ) {
							const uint32_t pass = recorded[k];
							ext::vulkan::GraphicDescriptor giDescriptor = descriptor;
							giDescriptor.pipeline = "gi";
							giDescriptor.constant = pass; // (one pipeline for every pass, which is not told by `aux`: that is of the pipeline's key, and a pipeline for each is a compile of the whole shader for each)
							giDescriptor.bind.width = uf::gi::GI_PASS_WIDTH;
							giDescriptor.bind.height = std::max<uint32_t>( 1, ( threads[pass - 1] + uf::gi::GI_PASS_WIDTH - 1 ) / uf::gi::GI_PASS_WIDTH );
							if ( pass == uf::gi::GI_SCREEN_PASS ) { giDescriptor.bind.width = ( width + uf::gi::screenFactor() - 1 ) / uf::gi::screenFactor(); giDescriptor.bind.height = ( height + uf::gi::screenFactor() - 1 ) / uf::gi::screenFactor(); } // (this one is dispatched as the frame is, in tiles)
							giDescriptor.bind.depth = 1;
							device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "gi" );
							blitter.record(commandBuffer, giDescriptor, 0, 0, frame);
						}
						// (where the time goes, in `profile summary`: what moves is voxelized (1 to 3), the static world's voxels are lit (4), what moves is, with the probes (5), and the levels with the cascades (6 to 14, 17 to 20))
						switch ( recorded[0] ) {
							case 1: this->gpuMark( commandBuffer, frame, "gi dynamic clear" ); break;
							case 2: this->gpuMark( commandBuffer, frame, "gi dynamic triangles" ); break;
							case 3: this->gpuMark( commandBuffer, frame, "gi dynamic resolve" ); break;
							case 22: this->gpuMark( commandBuffer, frame, "gi light masks" ); break;
							case 4: this->gpuMark( commandBuffer, frame, "gi static radiance" ); break;
							case 5: case 16: this->gpuMark( commandBuffer, frame, "gi dynamic radiance and probes" ); break;
							case 10: this->gpuMark( commandBuffer, frame, "gi levels and cascades" ); break;
							case 21: this->gpuMark( commandBuffer, frame, "gi screen" ); break;
						}
					}
					VkMemoryBarrier giDone = {};
					giDone.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
					giDone.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
					giDone.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
					vkCmdPipelineBarrier( commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &giDone, 0, nullptr, 0, nullptr );
				}

				// dispatch compute shader				
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "deferred" );
				blitter.record(commandBuffer, descriptor, 0, 0, frame);
				this->gpuMark( commandBuffer, frame, "deferred shading" );

				// transition attachments back to shader read layouts
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			// the filter of the light of the paths: a pass for each of its taps' spreads (1, 2, 4 pixels apart), the last of them puts the light in the frame
			if ( blitter.material.hasShader("compute", "pt-filter") ) {
				auto& shader = blitter.material.getShader("compute", "pt-filter");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.pipeline = "pt-filter";
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				::computeBarrier( commandBuffer );
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );
				const uint32_t passes = std::min<uint32_t>( uf::config["engine"]["scenes"]["rt"]["filter"].as<size_t>( 0 ), 3 );
				for ( uint32_t pass = 0; pass < passes; ++pass ) {
					descriptor.constant = pass | ( pass + 1 == passes ? 0x100u : 0u );
					device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "pt[filter]" );
					blitter.record( commandBuffer, descriptor );
					::computeBarrier( commandBuffer );
				}
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "pt filter" );
			}

			// construct depth-pyramid (from the depth that the geometry buffers have: the forward pass writes the depth of what is blended, which hides nothing, and the frame after culls by this)
			if ( settings::pipelines::occlusion && blitter.material.hasShader("compute", "depth-pyramid") ) {
				auto& shader = blitter.material.getShader("compute", "depth-pyramid");
				auto mips = uf::vector::mips( pod::Vector2ui{ width, height } );

				uint32_t dispatchX = (width + 63) / 64;
				uint32_t dispatchY = (height + 63) / 64;
				uint32_t numWorkGroups = dispatchX * dispatchY;
				auto& pushConstant = shader.pushConstants.front().get<::PushConstants>();
				pushConstant = {
					.mips = mips,
					.numWorkGroups = numWorkGroups,
					.workGroupOffset = 0,
				};

				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.aux = mips;
				descriptor.pipeline = "depth-pyramid";
				descriptor.bind.width = dispatchX * 256;
				descriptor.bind.height = dispatchY;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// reset counter buffer
				vkCmdFillBuffer(commandBuffer, ::postprocesses::depthPyramid.atomicCounter.buffer, 0, 4, 0);
				VkMemoryBarrier counterBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
				counterBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
				counterBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
				vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &counterBarrier, 0, nullptr, 0, nullptr);

				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				blitter.record(commandBuffer, descriptor);

				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			// forward+
			{
				{
					device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "forward:setImageLayout" );

					// Transition Color
					VkImageSubresourceRange colorRange = {};
					colorRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
					colorRange.baseMipLevel = 0;
					colorRange.levelCount = 1;
					colorRange.baseArrayLayer = 0;
					colorRange.layerCount = metadata.eyes;

					uf::renderer::Texture::setImageLayout(
						commandBuffer,
						forwardRenderTarget.attachments[0].getImage(frame),
						VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
						VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
						colorRange
					);

					// Transition Depth
					VkImageSubresourceRange depthRange = colorRange;
					depthRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;

					uf::renderer::Texture::setImageLayout(
						commandBuffer,
						forwardRenderTarget.attachments[1].getImage(frame),
						VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
						VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
						depthRange
					);
				}

				renderPassBeginInfo.clearValueCount = 0;
				renderPassBeginInfo.pClearValues = NULL;
				renderPassBeginInfo.renderPass = forwardRenderTarget.renderPass;
				renderPassBeginInfo.framebuffer = forwardRenderTarget.framebuffers[frame];

				vkCmdBeginRenderPass(commandBuffer, &renderPassBeginInfo, VK_SUBPASS_CONTENTS_INLINE);
					vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
					vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
					// render to geometry buffers
					{		
						size_t currentPass = 0;
						size_t currentDraw = 0;
						for ( auto graphic : graphics ) {
							// only draw graphics that are assigned to this type of render mode
							if ( graphic->descriptor.renderMode != this->getName() ) continue;
							if ( graphic->descriptor.renderTarget != 1 /*"forward"*/ ) continue;
							//if ( graphic->descriptor.pipeline != "forward" ) continue;
							ext::vulkan::GraphicDescriptor descriptor = bindGraphicDescriptor(graphic->descriptor, currentSubpass);
							//descriptor.renderTarget = 1;
							device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, FMT_FORMAT("graphic[{}]", currentDraw) );
							graphic->record( commandBuffer, descriptor, 0, currentDraw++, frame );
						}
					}
				vkCmdEndRenderPass(commandBuffer);
			}

			if ( settings::pipelines::bloom && blitter.material.hasShader("compute", "bloom-down") ) {
				auto& shader = blitter.material.getShader("compute", "bloom-down");
				auto mips = uf::vector::mips( pod::Vector2ui{ width, height } );

				auto& pushConstant = shader.pushConstants.front().get<::PushConstants>();
				pushConstant = {
					.mips = 2, // (the first level of the chain only: the ones after it are made by the steps of the upsample's shader, with a filter that is not a box)
					.numWorkGroups = 0,
					.workGroupOffset = 0,
				};

				// a thread for each texel of the first level (a group of 16 x 16 of them makes 32 x 32 of the frame's)
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.aux = mips;
				descriptor.pipeline = "bloom-down";
				descriptor.bind.width = std::max<uint32_t>( width >> 1, 1 );
				descriptor.bind.height = std::max<uint32_t>( height >> 1, 1 );
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "bloom[down]" );
				blitter.record( commandBuffer, descriptor );
				this->gpuMark( commandBuffer, frame, "bloom down" );
			
			/*
				ext::vulkan::Texture2D source;
				source.aliasAttachment( this->getAttachment("scratch") );
				source.generateMipmaps( commandBuffer );
			*/

				// transition attachments back to shader read layouts
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			if ( settings::pipelines::bloom && blitter.material.hasShader("compute", "bloom-up") ) {
				auto& shader = blitter.material.getShader("compute", "bloom-up");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.pipeline = "bloom-up";
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "bloom[up]" );
				{
					// the levels after the first, from the one above each (a dispatch each: the first is the SPD's), then the levels of the chain from the coarsest, a dispatch each (a level is added to what the one under it has made), and then the frame's
					const uint32_t levels = std::min<uint32_t>( uf::vector::mips( pod::Vector2ui{ width, height } ) - 1, ::postprocesses::BLOOM_LEVELS );
					for ( uint32_t level = 2; level <= levels; ++level ) {
						descriptor.constant = ::postprocesses::UP_DOWN + level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					for ( uint32_t level = levels; level >= 1; --level ) {
						descriptor.constant = level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					descriptor.constant = ::postprocesses::UP_FINAL;
					descriptor.bind.width = width;
					descriptor.bind.height = height;
					blitter.record( commandBuffer, descriptor );
				}

				// transition attachments back to shader read layouts
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "bloom up" );
			}

			// where the eye focuses: one group, before the downsample that reads it
			if ( settings::pipelines::dof && blitter.material.hasShader("compute", "dof-focus") ) {
				auto& shader = blitter.material.getShader("compute", "dof-focus");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.pipeline = "dof-focus";
				descriptor.bind.width = 64;
				descriptor.bind.height = 1;
				descriptor.bind.depth = 1;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "dof[focus]" );
				blitter.record( commandBuffer, descriptor );
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				::computeBarrier( commandBuffer );
			}

			if ( settings::pipelines::dof && blitter.material.hasShader("compute", "dof-down") ) {
				auto& shader = blitter.material.getShader("compute", "dof-down");
				auto mips = uf::vector::mips( pod::Vector2ui{ width, height } );

				auto& pushConstant = shader.pushConstants.front().get<::PushConstants>();
				pushConstant = {
					.mips = 2, // (the first level of the chain only: the ones after it are made by the steps of the upsample's shader, with a filter that is not a box)
					.numWorkGroups = 0,
					.workGroupOffset = 0,
				};

				// a thread for each texel of the first level (a group of 16 x 16 of them makes 32 x 32 of the frame's)
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.aux = mips;
				descriptor.pipeline = "dof-down";
				descriptor.bind.width = std::max<uint32_t>( width >> 1, 1 );
				descriptor.bind.height = std::max<uint32_t>( height >> 1, 1 );
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "dof[down]" );
				blitter.record( commandBuffer, descriptor );
				this->gpuMark( commandBuffer, frame, "dof down" );
			
			/*
				ext::vulkan::Texture2D source;
				source.aliasAttachment( this->getAttachment("scratch") );
				source.generateMipmaps( commandBuffer );
			*/

				// transition attachments back to shader read layouts
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
			}

			if ( settings::pipelines::dof && blitter.material.hasShader("compute", "dof-up") ) {
				auto& shader = blitter.material.getShader("compute", "dof-up");
				ext::vulkan::GraphicDescriptor descriptor = blitter.descriptor;
				descriptor.renderMode = "";
				descriptor.pipeline = "dof-up";
				descriptor.bind.width = width;
				descriptor.bind.height = height;
				descriptor.bind.depth = metadata.eyes;
				descriptor.bind.point = VK_PIPELINE_BIND_POINT_COMPUTE;
				descriptor.subpass = 0;

				// transition attachments to general attachments for imageStore
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsTo( this, shader, commandBuffer, frame );

				// dispatch compute shader				
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "dof[up]" );
				{
					// the levels after the first, from the one above each, up to the one that is blurred to (the SPD made the first), then the levels from the coarsest that is blurred to (the one under it is the top: it is what it is), a dispatch each, and then the frame's
					const uint32_t top = std::min<uint32_t>( uf::vector::mips( pod::Vector2ui{ width, height } ) - 1, ::postprocesses::DOF_LEVELS );
					for ( uint32_t level = 2; level <= top; ++level ) {
						descriptor.constant = ::postprocesses::UP_DOWN + level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					for ( uint32_t level = top - 1; level >= 1; --level ) {
						descriptor.constant = level;
						descriptor.bind.width = std::max<uint32_t>( width >> level, 1 );
						descriptor.bind.height = std::max<uint32_t>( height >> level, 1 );
						blitter.record( commandBuffer, descriptor );
						::computeBarrier( commandBuffer );
					}
					descriptor.constant = ::postprocesses::UP_FINAL;
					descriptor.bind.width = width;
					descriptor.bind.height = height;
					blitter.record( commandBuffer, descriptor );
				}

				// transition attachments back to shader read layouts
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "setImageLayout" );
				::transitionAttachmentsFrom( this, shader, commandBuffer, frame );
				this->gpuMark( commandBuffer, frame, "dof up" );
			}

			// post-renderpass commands
			VK_COMMAND_BUFFER_CALLBACK( CALLBACK_END, commandBuffer, frame, {
				device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::GENERIC, "callback[end]" );
			} );
		#endif
		}

	#if UF_USE_OPENVR
		if ( metadata.eyes == 2 ) {
			if ( ext::vulkan::hasRenderMode("VR") ) {
			/*
			// transition outputs
				auto& outputAttachment = this->getAttachment("output");

				VkImageSubresourceRange range = {};
				range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				range.baseMipLevel = 0;
				range.levelCount = 1;
				range.baseArrayLayer = 0;
				range.layerCount = metadata.eyes;

				uf::renderer::Texture::setImageLayout( commandBuffer, outputAttachment.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, range );
			*/
			} else {
			// OpenVR does not respect layered images
				auto& outputAttachment = this->getAttachment("left");
				auto& scratchAttachment = this->getAttachment("right");

				VkImageSubresourceRange outRange = {};
				outRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				outRange.baseMipLevel = 0;
				outRange.levelCount = 1;
				outRange.baseArrayLayer = 0;
				outRange.layerCount = metadata.eyes;

				VkImageSubresourceRange scratchRange = outRange;
				scratchRange.layerCount = 1;

				uf::renderer::Texture::setImageLayout( commandBuffer, outputAttachment.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, outRange );
				uf::renderer::Texture::setImageLayout( commandBuffer, scratchAttachment.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, scratchRange );

				VkImageCopy copy = {};
				copy.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				copy.srcSubresource.baseArrayLayer = 1;
				copy.srcSubresource.layerCount = 1;
				copy.srcSubresource.mipLevel = 0;

				copy.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
				copy.dstSubresource.baseArrayLayer = 0;
				copy.dstSubresource.layerCount = 1;
				copy.dstSubresource.mipLevel = 0;

				copy.extent = { width, height, 1 };

				vkCmdCopyImage( commandBuffer, outputAttachment.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, scratchAttachment.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy );

				uf::renderer::Texture::setImageLayout( commandBuffer, scratchAttachment.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, scratchRange );
			}
		}
	#endif

		device->UF_CHECKPOINT_MARK( commandBuffer, pod::Checkpoint::END, "end" );
		this->gpuTimestamp( commandBuffer, frame, false );
		VK_CHECK_RESULT(vkEndCommandBuffer(commandBuffer));
	}
}

#endif
