#if UF_USE_VULKAN
#include <uf/ext/vulkan/vulkan.h>
#include "backend.h"
#include <uf/ext/vulkan/rendermodes/deferred.h>
#include <uf/ext/vulkan/texturetable.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/string/ext.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/residency.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/ext.h>
#include <uf/utils/time/time.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/noise/noise.h>
#include "../../engine/ext/raytrace/behavior.h" // (the ray tracing's state is the scene's until it is the backend's: .agents/RENDERER.md 3.7)
#include <chrono>
#include <cstring>
#include <mutex>

// a scene's view: its deferred render mode (registered as "", which is what the rest of the renderer looks it up by), made and given back here,
// and what its passes read of the frame: its camera and settings (setCamera, setSettings) written into the deferred pass's uniforms
namespace {
	struct UniformDescriptor {
		struct Matrices {
			alignas(16) pod::Matrix4f view;
			alignas(16) pod::Matrix4f projection;

			alignas(16) pod::Matrix4f model;
			alignas(16) pod::Matrix4f previous;

			alignas(16) pod::Matrix4f iView;
			alignas(16) pod::Matrix4f iProjection;

			alignas(16) pod::Vector4f eyePos;
			alignas(16) pod::Vector4f skyEye; // (the camera the sky is drawn by: the views after the eyes)
		} matrices[2];

		struct Settings {
			struct Lengths {
				alignas(4) uint32_t lights = 0;
				alignas(4) uint32_t materials = 0;
				alignas(4) uint32_t textures = 0;
				alignas(4) uint32_t drawCommands = 0;
			} lengths;

			struct Mode {
				alignas(16) pod::Vector4f parameters;

				alignas(4) uint32_t mode;
				alignas(4) uint32_t scalar;

				alignas(4) uint32_t msaa;
				alignas(4) uint32_t frameAccumulate;
			} mode;

			struct Lighting {
				pod::Vector3f ambient;
				alignas(4) uint32_t indexSkybox;

				alignas(4) uint32_t maxShadows;
				alignas(4) uint32_t shadowSamples;
				alignas(4) uint32_t useLightmaps;
			} lighting;

			struct Fog {
				pod::Vector3f color;
				alignas(4) float stepScale;

				pod::Vector3f offset;
				alignas(4) float densityScale;

				alignas(8) pod::Vector2f range;
				alignas(4) float densityThreshold;
				alignas(4) float densityMultiplier;

				alignas(4) float absorbtion;
				// (the water that the camera is under: the height of its surface, its colour at the depth its light has gone (8 bits each, bit 24 set when the camera is under water at all), and how many metres that depth is)
				alignas(4) float waterSurface;
				alignas(4) uint32_t waterColor;
				alignas(4) float waterEnd;
			} fog;

			struct Bloom {
				alignas(4) float exposure;
				alignas(4) float gamma;
				alignas(4) float threshold;
				alignas(4) uint32_t padding2;
			} bloom;

			struct RT {
				alignas(4) float maxDistance;
				alignas(4) float skyLight;
				alignas(4) uint accumulated;
				alignas(4) uint accumulateLimit;

				alignas(4) uint samples;
				alignas(4) uint paths;
				alignas(4) uint temporalLength;
				alignas(4) uint lightmapsHaveGI;

				alignas(4) float lightClearance;
				alignas(4) float fireflies;
				alignas(4) uint checker;
				alignas(4) uint sparse;

				alignas(4) float tail;
				alignas(4) float field;
				alignas(4) uint split;
				alignas(4) float extrapolate;

				alignas(4) float lagFrom;
				alignas(4) float lagOver;
				alignas(4) float lagKeeps;
				alignas(4) float lightShare;
				alignas(4) uint padding7;
				alignas(4) uint calibrate;
				alignas(4) uint padding8;
				alignas(4) float tailGrid;
			} rt;

			struct Proxies {
				alignas(16) pod::Vector4f center[uf::gi::PROXIES];
				alignas(16) pod::Vector4f extent[uf::gi::PROXIES];
				alignas(16) pod::Vector4f rotation[uf::gi::PROXIES];
				alignas(16) pod::Vector4f albedo[uf::gi::PROXIES];
				alignas(4) uint32_t count;
				alignas(4) uint32_t dynamicFrozen;
				alignas(4) uint32_t fieldIdle;
				alignas(4) uint32_t lightEpoch;
				alignas(4) uint32_t lightTick;
				alignas(4) uint32_t padding4, padding5, padding6;
			} proxies;
		} settings;
	};

	struct View {
		ext::vulkan::DeferredRenderMode* mode = NULL;
		ext::json::Value* metadata = NULL; // the scene's: its bloom and DOF
		uf::renderer::ViewSettings settings;
		uf::renderer::Camera camera;
		UniformDescriptor previous = {}; // what was uploaded when the view last changed (its model matrices are the frame before's)
		struct { float threshold = -1, smoothness = -1; uint32_t size = 0; } bloom; // as uploaded
		struct { uint64_t last = 0; size_t skyFrame = 0; float skyScale = 0.0f; } dof;
		uint32_t frameBase = 0; // the frame count the backend last saw the view change at (its textures): the accumulation counts from it
		uf::renderer::TextureId sky = 0; // (the scene's: setSky)
		ext::vulkan::Texture3D noise; // what its fog's density is read from
		uf::renderer::SceneId scene = 0; // what it draws (setScene)
		struct Eyes { pod::Matrix4f view[2], projection[2]; bool valid = false; } now, before; // (the frame's and the one before's, for culling against the depth of the one before)
		size_t eyesFrame = size_t( -1 ), eyesFrames = 0;
	};
	std::mutex viewsMutex;
	uf::stl::vector<View> views( 1 ); // [0]: none
	uf::stl::vector<uf::renderer::ViewId> unusedViews;
	// given back: not drawn from at once, destroyed a tick on (the frames in flight done with it)
	struct Retired { ext::vulkan::DeferredRenderMode* mode = NULL; ext::vulkan::Texture3D noise; uint8_t ticks = 1; };
	uf::stl::vector<Retired> retired;

	View* viewOf( uf::renderer::ViewId id ) { return id && id < ::views.size() && ::views[id].mode ? &::views[id] : NULL; }

	// what a view is drawn at: an upscaler's preset over what it is asked for
	float scaled( float scale ) {
	#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
		if ( ext::vulkan::settings::pipelines::fsr ) {
			auto mode = uf::string::lowercase( ext::fsr::preset );
			if ( mode == "native" ) return 1;
			if ( mode == "quality" ) return 1.0f / (1.5f);
			if ( mode == "balanced" ) return 1.0f / (1.7f);
			if ( mode == "performance" ) return 1.0f / (2.0f);
			if ( mode == "ultra" ) return 1.0f / (3.0f);
			UF_MSG_WARNING("Invalid FFX FSR preset enum string specified: {}", mode);
			return 1;
		}
	#endif
		return scale;
	}

	// the fog's noise: perlin noise over a volume, as the scene's `noise` has it (amplitude, size, coefficients)
	void makeNoise( ext::vulkan::Texture3D& texture, const ext::json::Value* metadata ) {
		ext::json::Value json; // (a copy: what is not there is not written into the scene's)
		if ( metadata && metadata->contains( "noise" ) ) json = (*metadata)["noise"];
		texture.sampler.descriptor.addressMode = {
			uf::renderer::enums::AddressMode::MIRRORED_REPEAT,
			uf::renderer::enums::AddressMode::MIRRORED_REPEAT,
			uf::renderer::enums::AddressMode::MIRRORED_REPEAT
		};

		uf::PerlinNoise noiseGenerator;
		noiseGenerator.seed(rand());

		float high = std::numeric_limits<float>::min();
		float low = std::numeric_limits<float>::max();
		float amplitude = json["amplitude"].is<float>() ? json["amplitude"].as<float>() : 1.5;
		pod::Vector3ui size = uf::vector::decode(json["size"], pod::Vector3ui{64, 64, 64});
		pod::Vector3d coefficients = uf::vector::decode(json["coefficients"], pod::Vector3d{3.0, 3.0, 3.0});

		uf::stl::vector<uint8_t> pixels(size.x * size.y * size.z);
		uf::stl::vector<float> perlins(size.x * size.y * size.z);
		for ( uint32_t z = 0; z < size.z; ++z ) {
		for ( uint32_t y = 0; y < size.y; ++y ) {
		for ( uint32_t x = 0; x < size.x; ++x ) {
			float nx = (float) x / (float) size.x;
			float ny = (float) y / (float) size.y;
			float nz = (float) z / (float) size.z;

			float n = amplitude * noiseGenerator.noise(coefficients.x * nx, coefficients.y * ny, coefficients.z * nz);
			high = std::max( high, n );
			low = std::min( low, n );
			perlins[x + y * size.x + z * size.x * size.y] = n;
		}
		}
		}
		for ( uint32_t i = 0; i < perlins.size(); ++i ) {
			float n = perlins[i];
			n = n - floor(n);
			float normalized = (n - low) / (high - low);
			if ( normalized >= 1.0f ) normalized = 1.0f;
			pixels[i] = static_cast<uint8_t>(floor(normalized * 255));
		}
		texture.fromBuffers( (void*) pixels.data(), pixels.size(), uf::renderer::enums::Format::R8_UNORM, size.x, size.y, size.z, 1 );
	}

	// the texture table every pass reads (ext::vulkan::TextureTable): the view's images (setImages), the lights' maps after them (setShadows, in the scene's storage until 3.6), its sky last; where the sky the lighting reads is
	bool updateTable( View& view, pod::Graph::Storage& storage, size_t& indexSkybox ) {
		static thread_local uf::stl::vector<VkDescriptorImageInfo> flat, cube;
		flat.clear(); cube.clear();
		const auto infoOf = []( const ext::vulkan::Texture& texture, const ext::vulkan::Texture& missing ) {
			const auto& from = texture.view != VK_NULL_HANDLE ? texture : missing;
			VkDescriptorImageInfo info = {}; info.sampler = from.sampler.sampler; info.imageView = from.view; info.imageLayout = from.layout;
			return info;
		};
		static thread_local uf::stl::vector<uf::renderer::TextureId> flatIds, cubeIds;
		int32_t skyPlace = -1;
		if ( !ext::vulkan::sceneImages( view.scene, flatIds, cubeIds, skyPlace ) ) { flatIds.clear(); cubeIds.clear(); }
		for ( auto id : flatIds ) flat.emplace_back( ext::vulkan::textureInfo( id, uf::renderer::TextureKind::FLAT ) );
		for ( auto& texture : storage.shadow2Ds ) flat.emplace_back( infoOf( texture, ext::vulkan::Texture2D::empty ) );
		for ( auto id : cubeIds ) cube.emplace_back( ext::vulkan::textureInfo( id, uf::renderer::TextureKind::CUBE ) );
		for ( auto& texture : storage.shadowCubes ) cube.emplace_back( infoOf( texture, ext::vulkan::TextureCube::empty ) );
		indexSkybox = skyPlace >= 0 && skyPlace < (int32_t) cubeIds.size() ? (size_t) skyPlace : cube.size();
		cube.emplace_back( ext::vulkan::textureInfo( view.sky, uf::renderer::TextureKind::CUBE ) );
		return ext::vulkan::textureTable().update( flat, cube );
	}

	// the deferred pass's uniforms, its bloom's and DOF's, and its textures (the noise; the 2D images and cube maps are the texture table's)
	void bindBuffers( View& view, ext::vulkan::Graphic& graphic, const uf::stl::string& shaderType, const uf::stl::string& shaderPipeline ) {
		UF_PROFILE_ZONE("scene: bind buffers"); // (a descriptor rewrite in here is what makes the render mode re-record, see `profile counters`)
		if ( !graphic.initialized || !view.metadata || uf::scene::scenes.empty() ) return;
		// (until 3.5-3.7 the graph's storage, the scene's textures and the ray tracing's state are the scene's)
		auto& scene = uf::scene::getCurrentScene();
		auto& metadataRt = scene.getComponent<ext::RayTraceSceneBehavior::Metadata>();
		auto& json = *view.metadata;
		const auto& settings = view.settings;
		const auto& camera = view.camera;
		const uint32_t maxTextures2D = uf::config["engine"]["scenes"]["textures"]["max"]["2D"].as<uint32_t>( 4096 );
		const uint32_t maxTextures3D = uf::config["engine"]["scenes"]["textures"]["max"]["3D"].as<uint32_t>( 128 );

		const float bloomThreshold = json["light"]["bloom"]["threshold"].as( 1.0f );
		// (when it changed: its weights)
		if ( ext::vulkan::settings::pipelines::bloom && graphic.material.hasShader("compute", "bloom-down") ) {
			const float smoothness = json["light"]["bloom"]["smoothness"].as( 1.0f );
			const uint32_t size = json["light"]["bloom"]["size"].as<uint32_t>( 1 );
			if ( view.bloom.threshold != bloomThreshold || view.bloom.smoothness != smoothness || view.bloom.size != size ) {
				auto& shader = graphic.material.getShader("compute", "bloom-down");
				struct UniformDescriptor {
					float threshold;
					float smoothness;
					uint32_t size;
					uint32_t padding;

					float weights[32];
				};
				UniformDescriptor uniforms = {
					.threshold = bloomThreshold,
					.smoothness = smoothness,
					.size = size,
				};

				uint kernelSize = uniforms.size * 2 + 1;
				float sigma = kernelSize / (6 * std::max(0.001f, uniforms.smoothness));

				float sum = 0;
				uf::stl::vector<float> tempWeights(uniforms.size);
				tempWeights[0] = (1.0f / (sqrtf(2.0f * M_PI) * sigma));
				sum = tempWeights[0];

				for ( auto i = 1; i < uniforms.size; ++i ) {
					float x = (float) i;
					tempWeights[i] = (expf(-(x * x) / (2.0f * sigma * sigma)) / (sqrtf(2.0f * M_PI) * sigma));
					sum += 2.0f * tempWeights[i];
				}

				// normalize
				for ( auto i = 0; i < uniforms.size; ++i ) uniforms.weights[i] = tempWeights[i] / sum;

				view.bloom = { bloomThreshold, smoothness, size };
				if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
			}
		}

		if ( ext::vulkan::settings::pipelines::dof && graphic.material.hasShader("compute", "dof-down") ) {
			auto& shader = graphic.material.getShader("compute", "dof-down");

			struct UniformDescriptor {
				float distance;
				float range;
				float maxCoc;
				float nearPlane;

				float speed;
				float dt;
				uint32_t autofocus;
				float skyScale;
			};

		#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
			auto projection = ext::fsr::getJitterMatrix() * camera.eyes[0].projection;
		#else
			auto projection = camera.eyes[0].projection;
		#endif

			// The depth is made a distance by the near plane of the projection (reversed and infinite: the depth is near / distance), which the camera does not have when the scene is made: it is the identity then. It is looked at every frame
			const float nearPlane = projection(2,3);
			if ( nearPlane > 0.0f ) {
				// (every frame: the time the eye has to move to what it looks at is of the frame)
				const uint64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
				const float dt = view.dof.last ? std::clamp( float( double( now - view.dof.last ) * 1.0e-9 ), 0.0f, 0.25f ) : 0.0f;
				view.dof.last = now;
				// (the scale of the sky's camera, as the camera of the scene is made with it: it does not change, so it is looked for now and then, and the one that was found is kept where it is not found)
				if ( view.dof.skyFrame == 0 || uf::time::frame - view.dof.skyFrame >= 120 ) {
					view.dof.skyFrame = std::max<size_t>( uf::time::frame, 1 );
					if ( auto entity = scene.findByName("sky_camera") ) view.dof.skyScale = entity->getComponent<uf::Serializer>()["valve"]["scale"].as<float>(16.0f);
					else view.dof.skyScale = 0.0f;
				}
				UniformDescriptor uniforms = {
					.distance = json["light"]["dof"]["distance"].as( 7.5f ),
					.range = json["light"]["dof"]["range"].as( 40.0f ),
					.maxCoc = json["light"]["dof"]["maxCoc"].as( 0.6f ),
					.nearPlane = nearPlane,
					.speed = json["light"]["dof"]["speed"].as( 4.0f ),
					.dt = dt,
					.autofocus = json["light"]["dof"]["autofocus"].as( true ) ? 1u : 0u,
					.skyScale = view.dof.skyScale,
				};
				if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
			}
		}


		auto& storage = uf::graph::getStorage( scene );
		// What is bound is the noise, a 3D texture, padded to its maximum with the empty one, in the graphic's own list: a slot is only written when what it should alias is not what it aliases already (view, sampler and layout),
		// which is also how it is known whether the descriptor sets have to be rewritten (below)
		auto& bound = graphic.material.textures;
		size_t slot = 0;
		bool changed = false;
		auto put = [&]( const ext::vulkan::Texture& source ) {
			if ( slot < bound.size() ) {
				// (aliasTexture() builds the alias's descriptor from the source's view, sampler and layout, not from the source's own descriptor, which can be stale: that is what is compared)
				auto& current = bound[slot].descriptor;
				// (the image too: a view that was destroyed and made again for another image can have the handle that it had, and a set that has a copy of what the old one was is not what the new one is)
				if ( current.imageView != source.view || bound[slot].image != source.image || current.sampler != source.sampler.sampler || current.imageLayout != source.layout ) {
					bound[slot].aliasTexture( source );
					changed = true;
				}
			} else {
				bound.emplace_back().aliasTexture( source );
				changed = true;
			}
			++slot;
		};

		// the 2D images and the cube maps are the table that every pass reads (ext::vulkan::TextureTable), made of the same wherever it is asked: what is left for the graphic's own list is the noise
		size_t indexSkybox = 0;
		const bool tableChanged = ::updateTable( view, storage, indexSkybox );
		if ( shaderPipeline == "deferred" ) put( view.noise );
		while ( slot < maxTextures3D ) put( ext::vulkan::Texture3D::empty );
		if ( bound.size() > slot ) { bound.erase( bound.begin() + slot, bound.end() ); changed = true; } // (fewer than before)

		auto& previousUniforms = view.previous;
		// the frames accumulated, counted from what the backend last saw change (the engine counts from the camera's moves; all ones: a GI warm-up)
		if ( settings.frame != 0xFFFFFFFFu && settings.frame < view.frameBase ) view.frameBase = 0; // (the engine's count started again)
		const uint32_t frameTick = settings.frame == 0xFFFFFFFFu ? settings.frame : settings.frame - view.frameBase;

		// update uniform information
		UniformDescriptor uniforms; {
			for ( auto i = 0; i < 2; ++i ) {
			#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
				auto projection = ext::fsr::getJitterMatrix() * camera.eyes[i].projection;
			#else
				auto projection = camera.eyes[i].projection;
			#endif
				// (where the sky's camera is: its view is the eye's view of the sky, and the camera's own position is the player's, so it is read from the view)
				const auto skyView = uf::matrix::inverse( camera.sky[i] );
				// (an eye is where the camera is, a headset's moved by its eye)
				pod::Vector3f eye = camera.position;
			#if UF_USE_OPENVR
				if ( ext::openvr::enabled && i > 0 ) { const auto iView = uf::matrix::inverse( camera.eyes[i].view ); eye = { iView(0,3), iView(1,3), iView(2,3) }; }
			#endif
				uniforms.matrices[i] = UniformDescriptor::Matrices{
					.view = camera.eyes[i].view,
					.projection = projection,

					.model = projection * camera.eyes[i].view,
					.previous = previousUniforms.matrices[i].model,

					.iView = uf::matrix::inverse( camera.eyes[i].view ),
					.iProjection = uf::matrix::inverse( projection ),

					.eyePos = eye,
					.skyEye = pod::Vector4f{ skyView(0,3), skyView(1,3), skyView(2,3), 1.0f },
				};
			}
			uniforms.settings.lengths = UniformDescriptor::Settings::Lengths{
				.lights = storage.lights.size(), // (every entry of the buffer, which is more than `max` when lights are off: those keep their place, and the ones that are on come after them. It is never more than the 256 a tile lists)
				.materials = MIN( storage.materials.keys.size(), maxTextures2D ),
				.textures = MIN( storage.textures.keys.size(), maxTextures2D ),
				.drawCommands = MIN( 0, maxTextures2D ),
			};
			uniforms.settings.mode = UniformDescriptor::Settings::Mode{
				.parameters = settings.parameters,

				.mode = settings.mode,
				.scalar = settings.scalar,

				.msaa = ext::vulkan::settings::msaa,
				.frameAccumulate = frameTick,
			};
			uniforms.settings.lighting = UniformDescriptor::Settings::Lighting{
				.ambient = settings.ambient,
				.indexSkybox = indexSkybox,

				.maxShadows = settings.maxShadows,
				.shadowSamples = settings.shadowSamples,
				.useLightmaps = settings.lightmaps,
			};
			const auto byte = []( float v ) { return uint32_t( std::clamp( v, 0.0f, 1.0f ) * 255.0f + 0.5f ); };
			uniforms.settings.fog = UniformDescriptor::Settings::Fog{
				.color = settings.fog.color,
				.stepScale = settings.fog.stepScale,

				.offset = settings.fog.offset,
				.densityScale = settings.fog.densityScale,

				.range = settings.fog.range,
				.densityThreshold = settings.fog.densityThreshold,
				.densityMultiplier = settings.fog.densityMultiplier,

				.absorbtion = settings.fog.absorption,
				.waterSurface = settings.water.under ? settings.water.surface : 0.0f,
				.waterColor = settings.water.under ? byte( settings.water.color.x ) | ( byte( settings.water.color.y ) << 8 ) | ( byte( settings.water.color.z ) << 16 ) | 0x1000000u : 0u,
				.waterEnd = settings.water.under ? settings.water.end : 0.0f,
			};
			uniforms.settings.bloom = UniformDescriptor::Settings::Bloom{
				.exposure = settings.exposure,
				.gamma = settings.gamma,
				.threshold = bloomThreshold,
			};
			// (a view that stands still, with the lights where they were and what is traced as it was: what the paths of a frame make is added to what the frames before it made, which is a mean of them, see `rt.accumulate`. Once a frame)
			uint32_t accumulated = 0xFFFFFFFFu;
			if ( metadataRt.settings.accumulate ) {
				auto& state = metadataRt.accumulation;
				if ( state.frame != uf::time::frame ) {
					state.frame = uf::time::frame;
					uint64_t hash = 0xcbf29ce484222325ull;
					const auto mix = [&]( const void* data, size_t size ) { const uint8_t* bytes = (const uint8_t*) data; for ( size_t i = 0; i < size; ++i ) hash = ( hash ^ bytes[i] ) * 0x100000001B3ull; };
					for ( auto i = 0; i < 2; ++i ) { mix( &uniforms.matrices[i].view, sizeof(uniforms.matrices[i].view) ); mix( &uniforms.matrices[i].projection, sizeof(uniforms.matrices[i].projection) ); }
					if ( !storage.lights.empty() ) mix( storage.lights.data(), storage.lights.size() * sizeof(storage.lights[0]) );
					mix( &metadataRt.epoch, sizeof(metadataRt.epoch) );
					{ const uint64_t drawn = uf::gi::dynamicVersion(); mix( &drawn, sizeof(drawn) ); } // (the skinned BLASes are refit by the GPU and nothing here sees it: the pose is what the graph's tick saw change)
					mix( &metadataRt.settings.samples, sizeof(metadataRt.settings.samples) ); mix( &metadataRt.settings.paths, sizeof(metadataRt.settings.paths) );
					mix( &settings.ambient, sizeof(settings.ambient) ); mix( &indexSkybox, sizeof(indexSkybox) );
					state.count = hash == state.hash ? state.count + 1 : 0;
					state.hash = hash;
				}
				accumulated = state.count;
			}
			// (the paths for one pixel in n by n are made by a pass that the renderer has when the light of the paths is kept, the frame is not multisampled and there is one eye: the shading gathers what it made only then)
			bool sparse = metadataRt.settings.sparse > 1 && metadataRt.settings.temporal > 0 && ext::vulkan::settings::msaa <= 1;
		#if UF_USE_OPENVR
			if ( ext::openvr::enabled ) sparse = false;
		#endif
			uniforms.settings.rt = UniformDescriptor::Settings::RT{
				.maxDistance = metadataRt.settings.maxDistance,
				.skyLight = metadataRt.settings.skyLight,
				.accumulated = accumulated,
				.accumulateLimit = metadataRt.settings.accumulateLimit,

				.samples = metadataRt.settings.samples,
				.paths = metadataRt.settings.paths,
				.temporalLength = metadataRt.settings.temporal,
				.lightmapsHaveGI = metadataRt.settings.bakedGI ? 1u : 0u,

				.lightClearance = metadataRt.settings.lightClearance,
				.fireflies = metadataRt.settings.fireflies,
				.checker = metadataRt.settings.checker,
				.sparse = sparse ? metadataRt.settings.sparse : 0u,

				.tail = metadataRt.settings.tail,
				.field = metadataRt.settings.field,
				.split = metadataRt.settings.split,
				.extrapolate = metadataRt.settings.extrapolate,

				.lagFrom = metadataRt.settings.lagFrom,
				.lagOver = metadataRt.settings.lagOver,
				.lagKeeps = metadataRt.settings.lagKeeps,
				.lightShare = metadataRt.settings.lightShare,
				.calibrate = metadataRt.settings.calibrate,
				.tailGrid = metadataRt.settings.tailGrid,
			};
			// (what moves, as the shapes the physics has of it: see uf::gi::gatherProxies)
			uniforms.settings.proxies = {};
			uniforms.settings.proxies.count = uf::gi::gatherProxies( uniforms.settings.proxies.center, uniforms.settings.proxies.extent, uniforms.settings.proxies.rotation, uniforms.settings.proxies.albedo, uf::gi::PROXIES, camera.position );
			uniforms.settings.proxies.dynamicFrozen = uf::gi::dynamicFrozen( camera.position, frameTick == 0xFFFFFFFFu ) ? 1u : 0u;
			uniforms.settings.proxies.lightEpoch = uf::gi::lightMasksOn() ? uf::gi::currentLightEpoch() : 0u;
			uniforms.settings.proxies.lightTick = uint32_t( uf::time::frame );
			{
				// (what the passes that make the field read of the frame beyond the buffers: the shapes of the bodies, and the ambient light that every surface is lit by)
				uint64_t inputs = uf::gi::proxiesHash( uniforms.settings.proxies.center, uniforms.settings.proxies.extent, uniforms.settings.proxies.rotation, uniforms.settings.proxies.albedo, uniforms.settings.proxies.count );
				const auto& lighting = uniforms.settings.lighting;
				const float ambient[3] = { lighting.ambient[0], lighting.ambient[1], lighting.ambient[2] };
				for ( float value : ambient ) { uint32_t bits; std::memcpy( &bits, &value, sizeof(bits) ); inputs = inputs * 0x100000001B3ull + bits; }
				inputs = inputs * 0x100000001B3ull + lighting.useLightmaps; inputs = inputs * 0x100000001B3ull + lighting.maxShadows; inputs = inputs * 0x100000001B3ull + lighting.shadowSamples;
				uniforms.settings.proxies.fieldIdle = uf::gi::fieldIdle( inputs, frameTick == 0xFFFFFFFFu ) ? 1u : 0u;
			}
		}

		// rewrite the descriptor sets only when what they point at changed (a different count, view, sampler or layout in any slot: `changed`, above)
		// (a change of the table is not a write of a set: it is the table's, and is written. It is a change of what is seen all the same, which the accumulation of frames starts again for)
		const bool accumulationReset = changed || tableChanged;

		if ( graphic.material.hasShader(shaderType, shaderPipeline) ) {
			auto& shader = graphic.material.getShader(shaderType, shaderPipeline);
			if ( changed ) {
				auto samplerNoiseDefinition = shader.getDefinition("samplerNoise"); // (the 2D images and the cube maps are the table's: what the graphic's list has is the noise)
				// the sets that are written are those of the pipeline of the shader: the graphic's own descriptor is its default pipeline's (for the deferred blitter, the blit to the swapchain), and the lighting is a compute pipeline of its own
				const uf::stl::vector<ext::vulkan::Shader::Metadata::Definition> filter = { samplerNoiseDefinition };
				if ( graphic.updateDescriptorSets( shaderPipeline, filter ) == 0 ) {
					auto descriptor = graphic.descriptor;
					graphic.getDescriptorSet( descriptor ).update( graphic, descriptor, filter );
				}
				// (the shader of the GI's passes reads the same textures, in the same list: its sets are written when the shading's are)
				if ( shaderPipeline == "deferred" ) for ( const char* name : { "deferred-gi", "gi", "pt-filter", "pt-paths" } ) if ( graphic.material.hasShader( shaderType, name ) ) graphic.updateDescriptorSets( name, filter );
			}
			if ( shader.hasUniform("UBO") ) {
				shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
				// (and the shader of the GI's passes has the same uniforms)
				if ( shaderPipeline == "deferred" ) for ( const char* name : { "deferred-gi", "gi", "pt-filter", "pt-paths" } ) if ( graphic.material.hasShader( shaderType, name ) ) {
					auto& giShader = graphic.material.getShader( shaderType, name );
					if ( giShader.hasUniform("UBO") ) giShader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), giShader.getUniformBuffer("UBO") );
				}
			}
		}

		const bool moved = !uf::matrix::equals( uniforms.matrices[0].view, previousUniforms.matrices[0].view, 0.0001f );
		if ( accumulationReset || moved ) {
			// (the engine starts its count again when the camera moved; what changed here starts it here)
			if ( accumulationReset && settings.frame != 0xFFFFFFFFu ) view.frameBase = settings.frame + 1;
			ext::vulkan::states::frameAccumulateReset = true;
			previousUniforms = uniforms;
		}
	}

	// the camera its scene's draws read: the eyes, the sky's camera's (a map's 3D skybox) after them with their projections, an upscaler's jitter on all, and the frame before's eyes last (culling reads
	// the depth of the frame before, made by them: zeros, none, on the first frames and after a cut)
	void writeCamera( View& view ) {
		pod::Camera::Viewports viewport;
		const auto& camera = view.camera;
		for ( size_t i = 0; i < 2; ++i ) {
			const auto& eye = camera.eyes[i < camera.count ? i : 0];
			viewport.matrices[i] = { eye.view, eye.projection };
			viewport.matrices[2 + i] = { camera.sky[i < camera.count ? i : 0], eye.projection };
			viewport.matrices[4 + i] = { eye.view, eye.projection };
		}
	#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
		if ( ext::fsr::initialized ) {
			auto jitter = ext::fsr::getJitterMatrix();
			for ( auto i = 0; i < uf::camera::maxViews; ++i ) viewport.matrices[i].projection = jitter * viewport.matrices[i].projection;
		}
	#endif
		if ( view.eyesFrame != uf::time::frame ) {
			view.eyesFrame = uf::time::frame; view.before = view.now;
			for ( size_t eye = 0; eye < 2; ++eye ) { view.now.view[eye] = viewport.matrices[eye].view; view.now.projection[eye] = viewport.matrices[eye].projection; }
			view.now.valid = true;
			view.eyesFrames = view.before.valid ? view.eyesFrames + 1 : 0;
			if ( view.eyesFrames > 0 ) {
				const auto place = [&]( const pod::Matrix4f& m ) { return uf::matrix::multiply( uf::matrix::inverse( m ), pod::Vector3f{ 0, 0, 0 }, 1.0f ); };
				const auto ahead = [&]( const pod::Matrix4f& m ) { return uf::matrix::multiply( uf::matrix::inverse( m ), pod::Vector3f{ 0, 0, 1 }, 0.0f ); };
				const bool jumped = uf::vector::magnitude( place( view.now.view[0] ) - place( view.before.view[0] ) ) > 2.0f || uf::vector::dot( uf::vector::normalize( ahead( view.now.view[0] ) ), uf::vector::normalize( ahead( view.before.view[0] ) ) ) < 0.94f;
				if ( jumped ) view.eyesFrames = 0;
			}
		}
		for ( size_t eye = 0; eye < 2; ++eye ) {
			auto& slot = viewport.matrices[4 + eye];
			if ( view.eyesFrames > 1 ) { slot.view = view.before.view[eye]; slot.projection = view.before.projection[eye]; }
			else { slot.view = pod::Matrix4f{}; slot.projection = pod::Matrix4f{}; } // all zeros: the shader takes it for none
		}
		ext::vulkan::uploadArray( view.scene, uf::renderer::SceneArray::CAMERA, (const void*) &viewport, sizeof( viewport ), {} );
	}

	// the view's blitter (the frame's time, its gamma and exposure) and its passes' uniforms
	void bind( View& view ) {
		::writeCamera( view );
		auto& renderMode = *view.mode;
		auto& blitter = renderMode.getBlitter();
		if ( ext::vulkan::settings::pipelines::deferred ) bindBuffers( view, blitter, blitter.material.hasShader( "compute", "deferred" ) ? "compute" : "fragment", "deferred" );
		if ( blitter.material.hasShader( "fragment" ) ) {
			auto& shader = blitter.material.getShader( "fragment" );
			struct {
				float curTime = 0;
				float gamma = 1.0;
				float exposure = 1.0;
				uint32_t padding = 0;
			} uniforms = {
				.curTime = uf::physics::time::current,
				.gamma = view.settings.gamma,
				.exposure = view.settings.exposure,
			};
			if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
		}
	}
}

uf::renderer::ViewId ext::vulkan::createView( const uf::renderer::ViewDesc& desc ) {
	auto* mode = new ext::vulkan::DeferredRenderMode(); // (value-initialized, as the component it was)
	auto& renderMode = *mode;
	renderMode.blitter.descriptor.renderMode = "Swapchain";
	renderMode.blitter.descriptor.subpass = 0;
	renderMode.scale = ::scaled( desc.scale );
	renderMode.metadata.eyes = desc.eyes;
	// the scene's post passes (with the renderer's: see DeferredRenderMode::Post)
	if ( desc.metadata && desc.metadata->contains( "post" ) ) renderMode.metadata.json["post"] = (*desc.metadata)["post"];
	UF_MSG_DEBUG_IN(Render, "Geometry render scale: {:.3f}", renderMode.scale);
#if UF_USE_OPENVR
	if ( ext::openvr::enabled ) renderMode.metadata.eyes = 2;
#endif
	if ( ext::vulkan::settings::pipelines::deferred ) renderMode.metadata.pipelines.emplace_back( ext::vulkan::settings::pipelines::names::deferred );
	if ( ext::vulkan::settings::pipelines::culling ) renderMode.metadata.pipelines.emplace_back( ext::vulkan::settings::pipelines::names::culling );
	if ( ext::vulkan::settings::pipelines::rt ) renderMode.metadata.pipelines.emplace_back( "skinning" );
	renderMode.metadata.name = "";
	if ( ext::vulkan::settings::experimental::registerRenderMode ) {
		ext::vulkan::addRenderMode( &renderMode, "" );
	} else {
		renderMode.initialize( ext::vulkan::device );
		renderMode.tick();
	}
	ext::vulkan::states::rebuild = true;
	ext::vulkan::Texture3D noise;
	::makeNoise( noise, desc.metadata );

	std::lock_guard<std::mutex> lock( ::viewsMutex );
	uf::renderer::ViewId id;
	if ( !::unusedViews.empty() ) { id = ::unusedViews.back(); ::unusedViews.pop_back(); }
	else { id = (uf::renderer::ViewId) ::views.size(); ::views.emplace_back(); }
	::views[id] = View{};
	::views[id].mode = mode;
	::views[id].metadata = desc.metadata;
	::views[id].noise = noise;
	return id;
}
void ext::vulkan::destroyView( uf::renderer::ViewId id ) {
	ext::vulkan::releaseShadows( id );
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	ext::vulkan::unregisterRenderMode( view->mode ); // (the next scene's makes its own: it finds none)
	::retired.emplace_back( Retired{ view->mode, view->noise } );
	*view = View{};
	::unusedViews.emplace_back( id );
}
// the sky box (a cube) the deferred pass reads where nothing was drawn
void ext::vulkan::setSky( uf::renderer::ViewId id, uf::renderer::TextureId sky ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	view->sky = sky;
}
void ext::vulkan::setScene( uf::renderer::ViewId id, uf::renderer::SceneId scene ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->scene = scene;
}
void ext::vulkan::setScale( uf::renderer::ViewId id, float scale ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->mode->scale = ::scaled( scale );
}
void ext::vulkan::setSettings( uf::renderer::ViewId id, const uf::renderer::ViewSettings& settings ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	if ( auto* view = ::viewOf( id ) ) view->settings = settings;
}
// once a frame, after its settings: what the view's passes read is written then
void ext::vulkan::setCamera( uf::renderer::ViewId id, const uf::renderer::Camera& camera ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	auto* view = ::viewOf( id );
	if ( !view ) return;
	view->camera = camera;
	::bind( *view );
}
// the given back ones a tick on; at the end, every one
void ext::vulkan::tickViews( bool all ) {
	std::lock_guard<std::mutex> lock( ::viewsMutex );
	for ( size_t i = 0; i < ::retired.size(); ) {
		auto& r = ::retired[i];
		if ( !all && r.ticks-- > 0 ) { ++i; continue; }
		ext::vulkan::removeRenderMode( r.mode, true );
		r.noise.destroy( !all );
		r = ::retired.back(); ::retired.pop_back();
	}
	ext::vulkan::tickShadows( all );
	if ( all ) ext::vulkan::tickDrawables( true ); // (each tick's is before the backend's tick records: the table's tick)
	ext::vulkan::tickScenes( all );
	if ( !all ) return;
	for ( auto& view : ::views ) if ( view.mode ) { ext::vulkan::removeRenderMode( view.mode, true ); view.noise.destroy( false ); view = View{}; }
	::views.resize( 1 ); ::unusedViews.clear();
}
#endif
