#include <uf/engine/graph/graph.h>
#include <uf/ext/gltf/gltf.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/math/physics/material.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/mesh/grid.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/string/base64.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/unordered_set.h>
#include <uf/utils/memory/memcpy.h>
#include <uf/ext/xatlas/xatlas.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/utils/math/physics/broadphase/bvh.h>

#include <uf/engine/ext.h>

#if UF_ENV_DREAMCAST
	#define UF_DEBUG_TIMER_MULTITRACE_START(...) UF_TIMER_MULTITRACE_START(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE(...) UF_TIMER_MULTITRACE(__VA_ARGS__)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...) UF_TIMER_MULTITRACE_END(__VA_ARGS__)
#else
	#define UF_DEBUG_TIMER_MULTITRACE_START(...)
	#define UF_DEBUG_TIMER_MULTITRACE(...)
	#define UF_DEBUG_TIMER_MULTITRACE_END(...)
#endif


// to-do: fix LOD1+ breaking

#include "graph_internal.h"

namespace graphdetail {
	// cull a graphic past this many draws, below it the dispatch costs more than it saves
	constexpr size_t MIN_CULLED_DRAWS = 16;
	void convertLightmap( uf::Image& image ) {
		auto* pixels = (pod::Vector4ub*) image.getPixels().data();
		auto& size = image.getDimensions();
		for ( auto p = 0; p < size.x * size.y; ++p ) {
			auto& pixel = pixels[p];
			if ( pixel.w == 0 ) {
				pixel = {0,0,0,255};
				continue;
			}

			// decode
			float exp = (float) pixel.w - 128.0f;
			float mult = std::exp2(exp);

			const float gamma = 1.0f / 2.2f;
			auto linear = pod::Vector3f{ pixel.x, pixel.y, pixel.z } * mult / 255.0f;
			// tone-map
			FOR_EACH( 3, {
				linear[i] = linear[i] / ( 1 + linear[i] );
			});
			// gamma correct
			linear = uf::vector::pow( uf::vector::clamp( linear, 0.0f, 1.0f ), gamma );
			// 0-1 => 0-255
			linear *= 255.0f;
			pixel = { (uint8_t)(linear.x), (uint8_t)(linear.y), (uint8_t)(linear.z), 255 };
		}
	}

	uf::stl::string keyedID( size_t id ) {
		return FMT_FORMAT("{}", id);
	}
	int32_t placeAmongKind( pod::Graph::Storage& storage, const uf::stl::string& image ) {
		auto found = storage.images.indices.find( image );
		if ( found == storage.images.indices.end() ) return -1;
		const auto type = storage.images.map[image].handle.viewType;
		if ( type != uf::renderer::enums::Image::VIEW_TYPE_2D && type != uf::renderer::enums::Image::VIEW_TYPE_CUBE ) return -1;
		int32_t place = 0;
		for ( size_t i = 0; i < found->second; ++i ) if ( storage.images.map[storage.images.keys[i]].handle.viewType == type ) ++place;
		return place;
	}
	size_t imageSlots( pod::Graph::Storage& storage, uint32_t viewType ) {
		size_t slots = 0;
		for ( auto& key : storage.images.keys ) if ( (uint32_t) storage.images.map[key].handle.viewType == viewType ) ++slots;
		return slots;
	}
	pod::ImageTexture& putImage( pod::Graph::Storage& storage, const uf::stl::string& name, const uf::renderer::Texture& kind ) {
		auto& images = storage.images;
		for ( size_t i = images.holes.size(); i-- > 0; ) {
			const size_t at = images.holes[i];
			if ( images.map[images.keys[at]].handle.viewType != kind.viewType ) continue;
			return images.place( at, name );
		}
		return images[name];
	}
	size_t allocateObjectID( pod::Graph::Storage& storage ) {
		return storage.entities.claim();
	}
	size_t allocateJointID( pod::Graph::Storage& storage, const uf::stl::string& name ) {
		size_t jointID = 0;
		for ( auto& key : storage.joints.keys ) {
			if ( key == name ) break;
			jointID += storage.joints.map[key].size();
		}
		return jointID;
	}

	// removes non-uniform aliased buffers
	void resetBuffers( uf::renderer::Shader& shader ) {
		shader.metadata.aliases.buffers.clear();
	}

#if UF_USE_VULKAN
	// skinning pass bindings in shader order, joints can regrow so the refit vertices follow
	void bindSkinning( pod::Graph::Storage& storage, uf::renderer::Graphic& graphic, uf::Mesh& mesh ) {
		if ( !graphic.material.hasShader("compute", "skinning") || graphic.metadata.buffers.count("vertexSkinned") == 0 ) return;
		auto& shader = graphic.material.getShader("compute", "skinning");

		struct PushConstant {
			uint32_t instanceID;
			uint32_t vertexCount;
		};
		auto& pushConstant = shader.pushConstants.front().get<PushConstant>();
		pushConstant = {
			.instanceID = mesh.indirect.count && !mesh.indirect.attributes.empty() ? ( (const pod::DrawCommand*) mesh.indirect.attributes.front().pointer )[0].instanceID : 0u,
			.vertexCount = (uint32_t) mesh.vertex.count,
		};

		resetBuffers( shader );
		shader.aliasBuffer( "joint", storage.buffers.joint );
		shader.aliasBuffer( "vertexPositionBuffer", graphic.buffers.at( graphic.metadata.buffers.at("vertex[position]") ) );
		shader.aliasBuffer( "vertexJointsBuffer", graphic.buffers.at( graphic.metadata.buffers.at("vertex[joints]") ) );
		shader.aliasBuffer( "vertexWeightsBuffer", graphic.buffers.at( graphic.metadata.buffers.at("vertex[weights]") ) );
		shader.aliasBuffer( "vertexOutPosition", graphic.buffers.at( graphic.metadata.buffers.at("vertexSkinned") ) );
		shader.aliasBuffer( "instance", storage.buffers.instance );
	}
#endif

	bool bindTextures( pod::Graph& graph, uf::renderer::Graphic& graphic ) {
		auto& storage = uf::graph::getStorage( graph );
		bool changed = false;

		// the 2D textures, then the cube maps (the sky of a map, its env_cubemaps), each in the order of the storage's images: a texture's `index` is its place among those of its own kind (see process), and what the shaders
		// sample, `samplerTextures[index]` and `samplerCubemaps[index]`, are two arrays that the graphic's list is dealt out to by the kind of each. The water of a map reflects the sky from here, in the forward pass
		uf::stl::vector<uf::renderer::Texture*> wanted;
		for ( auto type : { uf::renderer::enums::Image::VIEW_TYPE_2D, uf::renderer::enums::Image::VIEW_TYPE_CUBE } ) {
			for ( auto& key : storage.images.keys ) {
				auto& texture = storage.images.map[key].handle;
				if ( texture.viewType != type ) continue;
				wanted.emplace_back( &texture );
			}
		}

		if ( graphic.material.textures.size() != wanted.size() ) {
			changed = true;
		} else {
			for ( size_t i = 0; i < wanted.size(); ++i ) {
				// (the view too: an image that was destroyed and made again can have the handle that it had, and a graphic that kept the view of the one that is gone samples nothing that is there)
			#if UF_USE_VULKAN
				if ( graphic.material.textures[i].image != wanted[i]->image || graphic.material.textures[i].view != wanted[i]->view ) {
			#else
				if ( graphic.material.textures[i].image != wanted[i]->image ) {
			#endif
					changed = true;
					break;
				}
			}
		}

		if ( changed ) {
			graphic.material.textures.clear();
			for ( auto* texture : wanted ) graphic.material.textures.emplace_back().aliasTexture( *texture );
		}

		return changed;
	}

	void bindShaders( pod::Graph& graph, uf::Object& entity, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives ) {
		auto& scene = uf::scene::getCurrentScene();
		auto& sceneTextures = scene.getComponent<pod::SceneTextures>();
		auto& sceneMetadataJson = scene.getComponent<uf::Serializer>();
		auto& storage = uf::graph::getStorage( graph );

		auto& graphic = entity.getComponent<uf::renderer::Graphic>();
		auto& graphMetadataJson = graph.metadata;

		uf::stl::string root = uf::io::directory( graph.name );
		size_t texture2Ds = 0;
		size_t texture3Ds = 0;
		size_t textureCubes = 0;
		for ( auto& texture : graphic.material.textures ) {
			// same rule as the implicit view type in Texture::initialize: depth 1 and not a single row is 2D (or cube), 1x1 included
			const bool flat = texture.depth == 1 && !( texture.width > 1 && texture.height == 1 ) && texture.width >= 1 && texture.height >= 1;
			if ( flat && texture.layers == 1 ) ++texture2Ds;
			else if ( flat && texture.layers == 6 ) ++textureCubes;
			else if ( texture.width > 1 && texture.height > 1 && texture.depth > 1 && texture.layers == 1 ) ++texture3Ds;
		}

		// standard pipeline
		{
			uf::stl::string dir = "/graph/base/";
			uf::stl::string vertexShaderFilename = graphMetadataJson["shaders"]["vertex"].as<uf::stl::string>(FMT_FORMAT("{}/{}", dir, "vert.spv" )); {
				std::pair<bool, uf::stl::string> settings[] = {
					{ graphMetadataJson["renderer"]["skinned"].as<bool>(), "skinned.vert" },
					{ !graphMetadataJson["renderer"]["separate"].as<bool>(), "instanced.vert" },
				};
				FOR_ARRAY(settings) if ( settings[i].first ) vertexShaderFilename = uf::string::replace( vertexShaderFilename, "vert", settings[i].second );
				vertexShaderFilename = entity.resolveURI( vertexShaderFilename, root );
			}
			uf::stl::string geometryShaderFilename = graphMetadataJson["shaders"]["geometry"].as<uf::stl::string>(""); if ( geometryShaderFilename != "" ) {
				geometryShaderFilename = entity.resolveURI( geometryShaderFilename, root );
			}
			
			if ( graphic.descriptor.renderTarget == 1 ) {
				dir = "/base/graph/";
			}
			uf::stl::string fragmentShaderFilename = entity.getComponent<uf::Serializer>()["graph"]["shaders"]["fragment"].as<uf::stl::string>( graphMetadataJson["shaders"]["fragment"].as<uf::stl::string>(FMT_FORMAT("{}/{}", dir, "frag.spv")) ); {
				fragmentShaderFilename = entity.resolveURI( fragmentShaderFilename, root );
			}

			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader(vertexShaderFilename, uf::renderer::enums::Shader::VERTEX);
			graphic.material.attachShader(fragmentShaderFilename, uf::renderer::enums::Shader::FRAGMENT);
		#if UF_USE_VULKAN
			if ( geometryShaderFilename != "" && uf::renderer::device.enabledFeatures.geometryShader ) { // to-do: should cram in the attachShader itself
				graphic.material.attachShader(geometryShaderFilename, uf::renderer::enums::Shader::GEOMETRY);
			}
		#endif
			graphic.material.metadata.autoInitializeUniformBuffers = true;
			// vertex shader
			{
				auto& shader = graphic.material.getShader("vertex");
			#if UF_USE_VULKAN
				uint32_t maxPasses = 6;
				shader.setSpecializationConstants({
					{ "PASSES", maxPasses }
				});
			#endif
			}
			// fragment shader
			{
				auto& shader = graphic.material.getShader("fragment");
			#if UF_USE_VULKAN
				size_t maxTextures = std::max<size_t>( { size_t( 1 ), storage.textures.map.size(), graphdetail::imageSlots( storage, uf::renderer::enums::Image::VIEW_TYPE_2D ) } );
				size_t maxCubemaps = uf::config["engine"]["scenes"]["textures"]["max"]["cube"].as<size_t>(128);
				size_t maxTextures3D = uf::config["engine"]["scenes"]["textures"]["max"]["3D"].as<size_t>(128);

				shader.setSpecializationConstants({
					{ "TEXTURES", maxTextures },
					{ "CUBEMAPS", maxCubemaps },
				});
				shader.setDescriptorCounts({
					{ "samplerTextures", maxTextures },
					{ "samplerCubemaps", maxCubemaps },
				});
			#endif
			}
		}

		#if UF_USE_VULKAN
		// depth only pipeline
		{
			uf::stl::string fragmentShaderFilename = graphMetadataJson["shaders"]["depth"]["fragmment"].as<uf::stl::string>("/graph/depth/frag.spv");
			fragmentShaderFilename = entity.resolveURI( fragmentShaderFilename, root );
			
			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader(fragmentShaderFilename, uf::renderer::enums::Shader::FRAGMENT, "depth");
			graphic.material.metadata.autoInitializeUniformBuffers = true;

			// fragment shader
			auto& shader = graphic.material.getShader("fragment", "depth");

			uint32_t maxTextures = std::max<size_t>( { size_t( 1 ), storage.textures.map.size(), graphdetail::imageSlots( storage, uf::renderer::enums::Image::VIEW_TYPE_2D ) } ); // as above
			shader.setSpecializationConstants({
				{ "TEXTURES", maxTextures },
			});
			shader.setDescriptorCounts({
				{ "samplerTextures", maxTextures },
			});
		}
		// culling pipeline
		if ( uf::renderer::settings::pipelines::culling && graphic.descriptor.inputs.indirect.count >= graphdetail::MIN_CULLED_DRAWS ) {
			uf::stl::string compShaderFilename = graphMetadataJson["shaders"][uf::renderer::settings::pipelines::names::culling]["compute"].as<uf::stl::string>( uf::renderer::settings::pipelines::occlusion ? "/graph/cull/occlusion.comp.spv" : "/graph/cull/comp.spv" );
			compShaderFilename = entity.resolveURI( compShaderFilename, root );

			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader(compShaderFilename, uf::renderer::enums::Shader::COMPUTE, uf::renderer::settings::pipelines::names::culling);
			graphic.material.metadata.autoInitializeUniformBuffers = true;

		}
		// baking pipeline
		if ( graphMetadataJson["baking"]["enabled"].as<bool>() ) {
			uf::stl::string vertexShaderFilename = uf::io::resolveURI("/graph/baking/vert.spv");
			uf::stl::string fragmentShaderFilename = uf::io::resolveURI("/graph/baking/frag.spv");
			std::pair<bool, uf::stl::string> settings[] = {
				{ uf::renderer::settings::pipelines::rt, "rt.frag" },
			};
			FOR_ARRAY(settings) if ( settings[i].first ) fragmentShaderFilename = uf::string::replace( fragmentShaderFilename, "frag", settings[i].second );

			graphic.material.metadata.autoInitializeUniformBuffers = false;
			graphic.material.attachShader(vertexShaderFilename, uf::renderer::enums::Shader::VERTEX, "baking");
			graphic.material.attachShader(fragmentShaderFilename, uf::renderer::enums::Shader::FRAGMENT, "baking");
			graphic.material.metadata.autoInitializeUniformBuffers = true;

			// vertex shader
			{
				uint32_t maxPasses = 6;

				auto& shader = graphic.material.getShader("vertex", "baking");
				shader.setSpecializationConstants({
					{ "PASSES", maxPasses },
				});
			}

			// fragment shader
			{
				size_t maxTextures = uf::config["engine"]["scenes"]["textures"]["max"]["2D"].as<size_t>(512);
				size_t maxCubemaps = uf::config["engine"]["scenes"]["textures"]["max"]["cube"].as<size_t>(128);
				size_t maxTextures3D = uf::config["engine"]["scenes"]["textures"]["max"]["3D"].as<size_t>(128);

				auto& shader = graphic.material.getShader("fragment", "baking");
				shader.setSpecializationConstants({
					{ "TEXTURES", maxTextures },
					{ "CUBEMAPS", maxCubemaps },
				});
				shader.setDescriptorCounts({
					{ "samplerTextures", maxTextures },
					{ "samplerCubemaps", maxCubemaps },
				});
			}
		}

		// rt pipeline
		// to-do: segregate out buffer updating code
		if ( uf::renderer::settings::pipelines::rt && mesh.vertex.count ) {
			if ( graphMetadataJson["renderer"]["skinned"].as<bool>() ) {
				uf::stl::string compShaderFilename = graphMetadataJson["shaders"]["skinning"]["compute"].as<uf::stl::string>("/graph/skinning/skinning.comp.spv"); {
					compShaderFilename = entity.resolveURI( compShaderFilename, root );
				}
			
			//	graphic.material.metadata.autoInitializeUniformBuffers = false;
				graphic.material.attachShader(compShaderFilename, uf::renderer::enums::Shader::COMPUTE, "skinning");
			//	graphic.material.metadata.autoInitializeUniformBuffers = true;
			
				graphic.descriptor.bind.width = mesh.vertex.count;
				graphic.descriptor.bind.height = 1;
				graphic.descriptor.bind.depth = 1;

				uf::Mesh::Attribute vertexPos;
				uf::Mesh::Attribute vertexJoints;
				uf::Mesh::Attribute vertexWeights;

				size_t vertexPosIndex = 0;
				size_t vertexJointsIndex = 0;
				size_t vertexWeightsIndex = 0;

				for ( size_t i = 0; i < graphic.descriptor.inputs.vertex.attributes.size(); ++i ) {
					auto& attribute = graphic.descriptor.inputs.vertex.attributes[i];

					if ( attribute.buffer < 0 ) continue;
					if ( attribute.descriptor.name == "position" ) {
						vertexPos = attribute; 
						vertexPosIndex = graphic.metadata.buffers["vertex[position]"];
					}
					else if ( attribute.descriptor.name == "joints" ) {
						vertexJoints = attribute;
						vertexJointsIndex = graphic.metadata.buffers["vertex[joints]"];
					}
					else if ( attribute.descriptor.name == "weights" ) {
						vertexWeights = attribute;
						vertexWeightsIndex = graphic.metadata.buffers["vertex[weights]"];
					}
				}

				auto& vertexSourceData = mesh.buffers[vertexPos.buffer];
				size_t vertexSourceDataIndex = graphic.initializeBuffer( (const void*) vertexSourceData.data(), vertexSourceData.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR );

				auto& vertexPositionBuffer = graphic.buffers.at(vertexPosIndex);
				auto& vertexJointsBuffer = graphic.buffers.at(vertexJointsIndex);
				auto& vertexWeightsBuffer = graphic.buffers.at(vertexWeightsIndex);

				auto& vertexOutPosition = graphic.buffers.at(vertexSourceDataIndex);
				graphic.metadata.buffers["vertexSkinned"] = vertexSourceDataIndex;

				auto& shader = graphic.material.getShader("compute", "skinning");

				// bind buffers (and the instance that its joints are by)
				bindSkinning( storage, graphic, mesh );
			}

			graphic.generateBottomAccelerationStructures();
		}
		#endif
	}

	void bindBuffers( pod::Graph& graph, uf::renderer::Graphic& graphic, uf::Mesh& mesh ) {
		auto& scene = uf::scene::getCurrentScene();
		auto& sceneTextures = scene.getComponent<pod::SceneTextures>();
		auto& sceneMetadataJson = scene.getComponent<uf::Serializer>();
		auto& storage = uf::graph::getStorage( graph );

		// draw command buffer for binding
		uf::renderer::Buffer* indirect = NULL;
		for ( auto& buffer : graphic.buffers ) if ( !indirect && buffer.usage & uf::renderer::enums::Buffer::INDIRECT ) indirect = &buffer;

		// standard pipeline
		{
			// vertex shader
			{
				auto& shader = graphic.material.getShader("vertex");

				// bind buffers
				resetBuffers( shader );
				shader.aliasBuffer( "camera", storage.buffers.camera );

			#if UF_USE_VULKAN
				shader.aliasBuffer( "indirect", *indirect );
			#endif
				shader.aliasBuffer( "instance", storage.buffers.instance );
				shader.aliasBuffer( "object", storage.buffers.object );
				shader.aliasBuffer( "joint", storage.buffers.joint );
			}
			// fragment shader
			{
				auto& shader = graphic.material.getShader("fragment");

				// bind buffers
				resetBuffers( shader );
				shader.aliasBuffer( "drawCommands", storage.buffers.drawCommands );
				shader.aliasBuffer( "instance", storage.buffers.instance );
				shader.aliasBuffer( "addresses", storage.buffers.addresses );
				shader.aliasBuffer( "material", storage.buffers.material );
				shader.aliasBuffer( "texture", storage.buffers.texture );
				shader.aliasBuffer( "light", storage.buffers.light );
				shader.aliasBuffer( "object", storage.buffers.object );
				shader.aliasBuffer( "camera", storage.buffers.camera );
				if ( shader.hasUniform( "SceneTime" ) ) shader.aliasBuffer( "sceneTime", storage.buffers.time );
			}
		}


		#if UF_USE_VULKAN
		// depth only pipeline
		{
			// fragment shader
			auto& shader = graphic.material.getShader("fragment", "depth");

			// bind buffers
			resetBuffers( shader );
			shader.aliasBuffer( "drawCommands", storage.buffers.drawCommands );
			shader.aliasBuffer( "instance", storage.buffers.instance );
			shader.aliasBuffer( "addresses", storage.buffers.addresses );
			shader.aliasBuffer( "material", storage.buffers.material );
			shader.aliasBuffer( "texture", storage.buffers.texture );
			shader.aliasBuffer( "light", storage.buffers.light );
		}
		// culling pipeline
		if ( uf::renderer::settings::pipelines::culling && indirect && graphic.descriptor.inputs.indirect.count >= graphdetail::MIN_CULLED_DRAWS ) {
			// compute shader
			auto& shader = graphic.material.getShader("compute", uf::renderer::settings::pipelines::names::culling);

			// bind buffers
			resetBuffers( shader );
			shader.aliasBuffer( "camera", storage.buffers.camera );
			shader.aliasBuffer( "indirect", *indirect );
			shader.aliasBuffer( "instance", storage.buffers.instance );
			shader.aliasBuffer( "object", storage.buffers.object );

			shader.textures.clear();
			if ( uf::renderer::settings::pipelines::occlusion ) shader.textures.emplace_back().aliasTexture( storage.buffers.depthPyramid );
		}

		// baking pipeline
		if ( graphic.material.hasShader("vertex", "baking") ) {
			// vertex shader
			{
				auto& shader = graphic.material.getShader("vertex", "baking");

				// bind buffers
				resetBuffers( shader );
				shader.aliasBuffer( "camera", storage.buffers.camera );
				shader.aliasBuffer( "indirect", *indirect );
				shader.aliasBuffer( "instance", storage.buffers.instance );
				shader.aliasBuffer( "object", storage.buffers.object );
				shader.aliasBuffer( "joint", storage.buffers.joint );
			}

			// fragment shader
			{
				auto& shader = graphic.material.getShader("fragment", "baking");

				// bind buffers
				resetBuffers( shader );
				shader.aliasBuffer( "drawCommands", storage.buffers.drawCommands );
				shader.aliasBuffer( "instance", storage.buffers.instance );
				shader.aliasBuffer( "addresses", storage.buffers.addresses );
				shader.aliasBuffer( "material", storage.buffers.material );
				shader.aliasBuffer( "texture", storage.buffers.texture );
				shader.aliasBuffer( "light", storage.buffers.light );
			}
		}
		// skinning pipeline (made again when the joints and the instances were)
		bindSkinning( storage, graphic, mesh );
		#endif
	}

#if UF_USE_VULKAN
	static uf::renderer::Buffer* storageBufferNamed( pod::Graph::Storage& storage, const uf::stl::string& name ) {
		auto& b = storage.buffers;
		if ( name == "camera" ) return &b.camera;
		if ( name == "sceneTime" ) return &b.time;
		if ( name == "drawCommands" ) return &b.drawCommands;
		if ( name == "instance" ) return &b.instance;
		if ( name == "addresses" ) return &b.addresses;
		if ( name == "object" ) return &b.object;
		if ( name == "material" ) return &b.material;
		if ( name == "texture" ) return &b.texture;
		if ( name == "light" ) return &b.light;
		if ( name == "joint" ) return &b.joint;
		if ( name == "jointPrevious" ) return &b.jointPrevious;
		return NULL;
	}
#endif
	bool rebindBuffers( pod::Graph::Storage& storage ) {
	#if UF_USE_VULKAN
		auto& layout = layoutOf( storage );
		auto& b = storage.buffers;
		const uf::renderer::Buffer* tracked[] = { &b.camera, &b.time, &b.drawCommands, &b.instance, &b.addresses, &b.object, &b.material, &b.texture, &b.light, &b.joint, &b.jointPrevious };
		uf::stl::vector<uint64_t> now;
		for ( auto* buffer : tracked ) now.emplace_back( (uint64_t) buffer->buffer );
		if ( layout.bound == now ) return false;
		const bool first = layout.bound.empty();
		layout.bound = now;

		size_t graphics = 0, written = 0;
		for ( auto& [ key, entity ] : storage.entities.map ) {
			if ( !entity || !entity->hasComponent<uf::renderer::Graphic>() ) continue;
			auto& graphic = entity->getComponent<uf::renderer::Graphic>();
			bool changed = false;
			for ( auto& shader : graphic.material.shaders ) for ( auto& alias : shader.metadata.aliases.buffers ) {
				auto* current = storageBufferNamed( storage, alias.name );
				if ( !current || !current->buffer || alias.fallback.buffer == current->buffer ) continue;
				alias.fallback = current->alias();
				changed = true;
			}
			if ( !changed ) continue;
			++graphics;
			written += graphic.updateAllDescriptorSets();
		}
		uf::profile::count( "graph graphics bound to buffers made again", int64_t( graphics ) );
		uf::profile::count( "graph descriptor sets written", int64_t( written ) );
		return !first;
	#else
		return false;
	#endif
	}
	void bindAddresses( pod::Graph& graph, uf::renderer::Graphic& graphic, uf::Mesh& mesh, uf::stl::vector<pod::Primitive>& primitives ) {
	#if UF_USE_VULKAN
		if ( !uf::renderer::settings::invariant::deviceAddressing || !mesh.indirect.count ) return;

		pod::Instance::Addresses addresses;
		if ( mesh.vertex.count ) {
			for ( auto& attribute : graphic.descriptor.inputs.vertex.attributes ) {
				if ( attribute.buffer < 0 ) continue;
				if ( attribute.descriptor.name == "position" ) 		addresses.position = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "uv" ) 		addresses.uv = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "color" ) 	addresses.color = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "st" ) 		addresses.st = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "normal" ) 	addresses.normal = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "tangent" ) 	addresses.tangent = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "joints" ) 	addresses.joints = graphic.buffers.at(attribute.buffer).getAddress();
				else if ( attribute.descriptor.name == "weights" ) 	addresses.weights = graphic.buffers.at(attribute.buffer).getAddress();
			}
		}
		if ( mesh.index.count ) {
			addresses.index = graphic.buffers.at(graphic.descriptor.inputs.index.attributes.front().buffer).getAddress();
		}

		if ( mesh.indirect.count ) {
			addresses.indirect = graphic.buffers.at(graphic.descriptor.inputs.indirect.attributes.front().buffer).getAddress();
		}

		for ( size_t drawID = 0; drawID < mesh.indirect.count; ++drawID ) {
			// copy address
			primitives[drawID].addresses = addresses;
			// bind draw ID, deferred stores <instanceID + primitiveID> to fetch the drawID, then the triangleID
			primitives[drawID].addresses.drawID = drawID;
		}
	#endif
	}
}
