#pragma once 	

#include <atomic>
#include <uf/ext/vulkan/device.h>
#include <uf/ext/vulkan/swapchain.h>
#include <uf/ext/vulkan/initializers.h>
#include <uf/ext/vulkan/texture.h>
#include <uf/ext/vulkan/shader.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/memory/unordered_map.h>

namespace ext {
	namespace vulkan {
		struct Graphic;

		struct UF_API Pipeline : public Buffers {
			// USE_SHARED_PIPELINES (graphic.cpp): the real pipelines, one per distinct state (see sharedPipelineKey); a Graphic's own `pipelines` entry is an aliased copy of one
			static uf::stl::unordered_map<size_t, Pipeline> pipelines;
			static void destroyShared();

			bool aliased = false;

			Device* device = NULL;

			VkPipeline pipeline = VK_NULL_HANDLE;
			VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
			uf::stl::vector<VkDescriptorSetLayout> descriptorSetLayouts;
			GraphicDescriptor descriptor = {};

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void record( const Graphic& graphic, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0, uint32_t constant = 0xFFFFFFFFu ) const; // (`constant`: what the shader is given as `aux`, when it is not the one the pipeline was made with)
			void destroy();
		};

		struct UF_API DescriptorSets : public Buffers {
			bool aliased = false;

			Device* device = NULL;

			uf::stl::vector<VkDescriptorSet> descriptorSets;
			GraphicDescriptor descriptor = {};

			struct {
				bool built = false;
				bool process = true;
			} metadata;

			void initialize( const Graphic& graphic );
			void initialize( const Graphic& graphic, const GraphicDescriptor& descriptor );
			void update( const Graphic& graphic );
			void update( const Graphic& graphic, const GraphicDescriptor& descriptor, const uf::stl::vector<Shader::Metadata::Definition>& = {} );
			void record( const Graphic& graphic, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0 ) const;
			void record( const Graphic& graphic, const GraphicDescriptor& descriptor, VkCommandBuffer, size_t = 0, size_t = 0, size_t = 0 ) const;
			void destroy();
			
			void collectBuffers( const Shader& shader, const RenderMode& renderMode, const Graphic& graphic, const std::function<void(const Buffer&)>& lambda ) const;
		};

		struct UF_API Material {
			bool aliased = false;
			Device* device = NULL;

			uf::stl::vector<Sampler> samplers;
			uf::stl::vector<Texture2D> textures;
			uf::stl::vector<Shader> shaders;

			struct Metadata {
				uf::Serializer json;
				bool autoInitializeUniformBuffers = true;
				bool autoInitializeUniformUserdatas = false;
				uf::stl::unordered_map<uf::stl::string, size_t> shaders;
				uf::stl::unordered_map<uf::stl::string, size_t> hashes;
			} metadata;

			void initialize( Device& device );
			void destroy();

			void attachShader( const uf::stl::string&, VkShaderStageFlagBits, const uf::stl::string& pipeline = "" );
			void initializeShaders( const uf::stl::vector<std::pair<uf::stl::string, VkShaderStageFlagBits>>&, const uf::stl::string& pipeline = "" );

			bool hasShader( const uf::stl::string& type, const uf::stl::string& pipeline = "" ) const;
			Shader& getShader( const uf::stl::string& type, const uf::stl::string& pipeline = "" );
			const Shader& getShader( const uf::stl::string& type, const uf::stl::string& pipeline = "" ) const;

			uf::stl::vector<const Shader*> getShaders( const uf::stl::string& = "" ) const;
			void getShaders( const uf::stl::string&, uf::stl::vector<const Shader*>& out ) const; // the same into a vector the caller keeps (the per-frame paths do: no allocation once it has grown)

			bool validate();
		};

		struct UF_API Graphic : public Buffers {
			GraphicDescriptor descriptor = {};

			// set by one render mode's task while another's is reading it (TSAN: bindPipelines() -> update() against createCommandBuffers()): a plain bool was a data race. It is
			// copyable and reads and writes like the bool it was.
			struct AtomicFlag {
				std::atomic<bool> value{ false };
				AtomicFlag() = default;
				AtomicFlag( bool v ) : value( v ) {}
				AtomicFlag( const AtomicFlag& other ) : value( other.value.load() ) {}
				AtomicFlag& operator=( const AtomicFlag& other ) { value.store( other.value.load() ); return *this; }
				AtomicFlag& operator=( bool v ) { value.store( v ); return *this; }
				operator bool() const { return value.load(); }
			} initialized;
			bool process = true;
			Material material = {};
			
			uf::stl::unordered_map<GraphicDescriptor, Pipeline> pipelines;
			uf::stl::unordered_map<GraphicDescriptor, DescriptorSets> descriptorSets;

			struct {
				uf::stl::unordered_map<uf::stl::string, size_t> buffers;
			} metadata;

			struct {
				uf::stl::vector<uf::renderer::AccelerationStructure> bottoms;
				uf::stl::vector<uf::renderer::AccelerationStructure> tops;

				// The BLASes that follow what moves (the skinned: they are built to be refit, which is not what a compacted one can be), what each is refit from, in the order of `bottoms`. The refit is recorded with the frame's commands,
				// after the skinning that makes the vertices it reads (see recordBottomAccelerationStructures)
				struct Refit {
					VkAccelerationStructureGeometryKHR geometry{};
					VkAccelerationStructureBuildRangeInfoKHR range{};
				};
				uf::stl::vector<Refit> refits;

				// The TLAS (tops[0]) has room for `capacity` instances, and is built from the first `instances` of the instance buffer each frame (recordTopAccelerationStructure)
				size_t capacity = 0;
				uint32_t instances = 0;
			} accelerationStructures;

			~Graphic();
			void initialize( const uf::stl::string& = "" );
			void initialize( const GraphicDescriptor& );
			void update();
			void update( const GraphicDescriptor& );
			void destroy();

			// raster
			void initializeMesh( uf::Mesh& mesh, bool buffer = true );
			bool updateMesh( uf::Mesh& mesh );
			// raytrace
			void generateBottomAccelerationStructures();
			// (the one TLAS of the scene, made empty with room for `capacity` instances so that what reads it always has one, and made bigger when the scene needs it)
			void initializeTopAccelerationStructure( size_t capacity );
			// (what the instances are: the BLASes of the graphics, each with its object's model. Where the count changes the frame's commands are recorded again)
			void updateTopAccelerationStructure( const uf::stl::vector<uf::renderer::Graphic*>&, const uf::stl::vector<pod::Instance>&, const uf::stl::vector<pod::Matrix4f>&, const uf::stl::vector<int32_t>& notOpaque );
			void recordBottomAccelerationStructures( VkCommandBuffer ) const;
			void recordTopAccelerationStructure( VkCommandBuffer ) const;

			void initializePipeline();
			Pipeline& initializePipeline( const GraphicDescriptor& descriptor );

			bool hasPipeline( const GraphicDescriptor& descriptor ) const;
			Pipeline& getPipeline();
			const Pipeline& getPipeline() const;
			Pipeline& getPipeline( const GraphicDescriptor& descriptor );
			const Pipeline& getPipeline( const GraphicDescriptor& descriptor ) const;

			void initializeDescriptorSet();
			DescriptorSets& initializeDescriptorSet( const GraphicDescriptor& descriptor );
			bool hasDescriptorSet( const GraphicDescriptor& descriptor ) const;
			DescriptorSets& getDescriptorSet();
			const DescriptorSets& getDescriptorSet() const;
			DescriptorSets& getDescriptorSet( const GraphicDescriptor& descriptor );
			const DescriptorSets& getDescriptorSet( const GraphicDescriptor& descriptor ) const;
			// writes `filter` (all of the bindings when empty) again in every set of a pipeline: each descriptor that runs it has a set of its own, and those are what its command buffers bind. Returns how many there were
			size_t updateDescriptorSets( const uf::stl::string& pipeline, const uf::stl::vector<Shader::Metadata::Definition>& filter = {} );
			
			void record( VkCommandBuffer commandBuffer, size_t pass = 0, size_t draw = 0, size_t offset = 0 ) const;
			void record( VkCommandBuffer commandBuffer, const GraphicDescriptor& descriptor, size_t pass = 0, size_t draw = 0, size_t offset = 0 ) const;

		};

		typedef uf::stl::unordered_map<uf::stl::string, Graphic> Graphics;
	}
}