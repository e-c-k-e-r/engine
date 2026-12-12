#include "behavior.h"
#include <optional>
#include <chrono>

#include <uf/utils/time/time.h>
#include <uf/engine/gi/static.h>
#include <uf/utils/debug/profile.h>
#include <uf/utils/io/iostream.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/window/window.h>
#include <uf/utils/graphic/graphic.h>

#include <uf/utils/audio/audio.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>

#include <uf/engine/asset/asset.h>
#include <uf/engine/asset/masterdata.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/residency.h>

#include <uf/utils/io/fmt.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/noise/noise.h>

#include <uf/ext/gltf/gltf.h>

#include <uf/utils/window/payloads.h>

#include <uf/ext/ext.h>
#include <uf/ext/ffx/fsr.h>
#include <uf/ext/openvr/openvr.h>

#include "../light/behavior.h"
#include "../raytrace/behavior.h"

#include <uf/engine/ext.h>
#include <uf/engine/editor/editor.h>
#include <uf/engine/gui/panel.h>

//#include "../../ext.h"
// #include "../../gui/gui.h"

UF_BEHAVIOR_REGISTER_CPP(ext::ExtSceneBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::ExtSceneBehavior, ticks = true, renders = false, thread = "") // hangs on initialization
#define this ((uf::Scene*) &self)

namespace {
	uf::stl::vector<pod::Component::userdata_t> detachedAudios;
#if UF_USE_OPENGL
	// GL samples no cube map: the sky box's faces are six quads round the eye, drawn first (the scene's render mode's underlay) with the camera's turn and no depth
	struct Sky {
		struct Vertex { pod::Vector3f position; pod::Vector2f uv; pod::Vector4f color; };
		uf::renderer::Texture2D faces[6];
		uf::stl::vector<Vertex> vertices;
		uf::stl::vector<uint32_t> indices;
		uf::renderer::CommandBuffer commands;
		pod::Matrix4f view = uf::matrix::identity(), projection = uf::matrix::identity(); // the frame's, which its draws point at
		bool made = false;
		const uf::renderer::RenderMode* drawnBy = NULL;
	};
#endif
	// last cursor-visibility we broadcast; hooks are state-change signals, not per-frame pulses
	bool lastCursorVisible = false;
}

void ext::ExtSceneBehavior::initialize( uf::Object& self ) {
//	auto& assetLoader = this->getComponent<uf::asset>();
	auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();

	this->addHook( "system:Quit.%UID%", [&](ext::json::Value& payload){
		uf::renderer::settings::experimental::dedicatedThread = false;
		uf::ready = false;
	});

	this->addHook( "menu:Open", [&](ext::json::Value& payload){
		pod::payloads::menuOpen forward;
		forward.name = payload["name"];
		forward.metadata = payload["metadata"];
		this->callHook("menu:Open", forward);
	});
	this->addHook( "menu:Open", [&](pod::payloads::menuOpen& payload){
		TIMER(2) {
			uf::stl::string key = payload.name;
			uf::Object& gui = this->loadChild(metadataJson["menus"][key].as<uf::stl::string>("/gui/"+key+"/main.json"), false);
			if ( ext::json::isObject( payload.metadata ) ) {
				uf::Serializer& metadataJson = gui.getComponent<uf::Serializer>();
				metadataJson.import( payload.metadata );
			}
			gui.initialize();

			// an example to synthesize and playback speech
		/*
			ext::json::Value payload;
			payload["text"] = "Opening menu.";
			payload["prom"] = "./data/tmp/prom.wav";
			payload["callback"] = this->formatHookName("sound:Emit.%UID%");
			uf::hooks.call("llm:VALL-E.synthesize", payload);
		*/
		};
	});

	// I don't think this ever gets called
	this->addHook( "world:Entity.LoadAsset", [&](pod::payloads::assetLoad& payload){
		if ( !payload.object ) return;

		uf::asset::load(this->formatHookName("asset:Load.%UID%", payload.object.uid), payload);
	});
	this->addHook( "shader:Update.%UID%", [&](ext::json::Value& json){
		metadata.shader.mode = json["mode"].as<uint32_t>();
		metadata.shader.scalar = json["scalar"].as<uint32_t>();
		metadata.shader.parameters = uf::vector::decode( json["parameters"], metadata.shader.parameters );
		ext::json::forEach( metadataJson["system"]["renderer"]["shader"]["parameters"], [&]( uint32_t i, const ext::json::Value& value ){
			if ( value.as<uf::stl::string>() == "time" ) metadata.shader.time = i;
		});
		if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) {
			metadata.shader.parameters[metadata.shader.time] = uf::physics::time::current;
		}
	});
	/* store viewport size */	
	/* Spawn an entity */
	this->addHook( "entity:Spawn", [&](pod::payloads::entitySpawn& payload){
		if ( payload.parent.uid ) {
			payload.parent.pointer = (uf::Object*) this->globalFindByUid(payload.parent.uid);
		}
		if ( !payload.parent.pointer ) payload.parent.pointer = this;

		uf::Object* child = NULL;

		if ( payload.filename != "" ) child = payload.parent.pointer->loadChildPointer( payload.filename );
		else child = payload.parent.pointer->loadChildPointer( payload.metadata );


		if ( !child ) return;
		auto& transform = child->getComponent<pod::Transform<>>();
		if ( payload.transform.position != pod::Vector3f{0,0,0} ) transform.position = payload.transform.position;
		if ( payload.transform.orientation != uf::quaternion::identity() ) transform.orientation = payload.transform.orientation;
		if ( !payload.transform.reference ) transform.reference = payload.transform.reference;
	});

	this->addHook( "engine:Init3D.%UID%", [&](){
		if ( !uf::renderer::hasRenderMode( "", true ) ) {
		//	auto* renderMode = new uf::renderer::DeferredRenderMode;
			auto& renderMode = this->getComponent<uf::renderer::DeferredRenderMode>();
					
			/*
			if ( ::json["engine"]["ext"]["vulkan"]["pipelines"]["postProcess"].is<uf::stl::string>() )
				renderMode->metadata.json["postProcess"] = ::json["engine"]["ext"]["vulkan"]["pipelines"]["postProcess"];
			*/

			renderMode.blitter.descriptor.renderMode = "Swapchain";
			renderMode.blitter.descriptor.subpass = 0;
		#if UF_USE_VULKAN
			// the scene's post passes (with the renderer's: see DeferredRenderMode::Post)
			if ( metadataJson.contains( "post" ) ) renderMode.metadata.json["post"] = metadataJson["post"];
		#endif
		#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
			if ( uf::renderer::settings::pipelines::fsr ) {
				auto mode = uf::string::lowercase( ext::fsr::preset );
				if ( mode == "native" ) renderMode.scale = 1;
				else if ( mode == "quality" ) renderMode.scale = 1.0f / (1.5f);
				else if ( mode == "balanced" ) renderMode.scale = 1.0f / (1.7f);
				else if ( mode == "performance" ) renderMode.scale = 1.0f / (2.0f);
				else if ( mode == "ultra" ) renderMode.scale = 1.0f / (3.0f);
				else {
					renderMode.scale = 1;
					UF_MSG_WARNING("Invalid FFX FSR preset enum string specified: {}", mode);
				}
				UF_MSG_DEBUG_IN(Render, "Using FFX FSR Preset: {} ({:.3f}% render scale)", mode, (100.0f / renderMode.scale));
			} else
		#endif
			renderMode.scale = 1.0f; // ::json["engine"]["ext"]["vulkan"]["framebuffer"]["size"].as(1.0f);
			UF_MSG_DEBUG_IN(Render, "Geometry render scale: {:.3f}", renderMode.scale);
		#if UF_USE_OPENVR
			if ( ext::openvr::enabled ) {
				renderMode.metadata.eyes = 2;
			}
		#endif
		#if UF_USE_VULKAN
			if ( uf::renderer::settings::pipelines::deferred ) {
				renderMode.metadata.pipelines.emplace_back(uf::renderer::settings::pipelines::names::deferred);
			}
			if ( uf::renderer::settings::pipelines::culling ) {
				renderMode.metadata.pipelines.emplace_back(uf::renderer::settings::pipelines::names::culling);
			}
			if ( uf::renderer::settings::pipelines::rt ) {
				renderMode.metadata.pipelines.emplace_back("skinning");
			}
		#endif
			
			renderMode.metadata.name = "";
			if ( uf::renderer::settings::experimental::registerRenderMode ) {
				uf::renderer::addRenderMode( &renderMode, "" );
			} else {
				renderMode.initialize(uf::renderer::device);
				renderMode.tick();
			}
		}

		uf::renderer::states::rebuild = true;
	});


	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);

	if ( metadata.shader.init3D ) this->callHook("engine:Init3D.%UID%");

	// lock control
	{
		pod::payloads::windowMouseCursorVisibility payload;
		payload.mouse.visible = false;
		::lastCursorVisible = false;
		uf::hooks.call("window:Mouse.CursorVisibility", payload);
		uf::hooks.call("window:Mouse.Lock");
	}

	auto& sceneTextures = this->getComponent<pod::SceneTextures>();
	// initialize perlin noise
	#if UF_USE_VULKAN
	{
		auto& texture = sceneTextures.noise; //this->getComponent<uf::renderer::Texture3D>();
		texture.sampler.descriptor.addressMode = {
			uf::renderer::enums::AddressMode::MIRRORED_REPEAT,
			uf::renderer::enums::AddressMode::MIRRORED_REPEAT,
			uf::renderer::enums::AddressMode::MIRRORED_REPEAT
		};

		auto& noiseGenerator = this->getComponent<uf::PerlinNoise>();
		noiseGenerator.seed(rand());

		float high = std::numeric_limits<float>::min();
		float low = std::numeric_limits<float>::max();
		float amplitude = metadataJson["noise"]["amplitude"].is<float>() ? metadataJson["noise"]["amplitude"].as<float>() : 1.5;
		pod::Vector3ui size = uf::vector::decode(metadataJson["noise"]["size"], pod::Vector3ui{64, 64, 64});
		pod::Vector3d coefficients = uf::vector::decode(metadataJson["noise"]["coefficients"], pod::Vector3d{3.0, 3.0, 3.0});

		uf::stl::vector<uint8_t> pixels(size.x * size.y * size.z);
		uf::stl::vector<float> perlins(size.x * size.y * size.z);
	#pragma omp parallel for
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
	// initialize cubemap
	{
		const uf::stl::vector<uf::stl::string> filenames = {
			"front",
			"back",
			"up",
			"down",
			"right",
			"left",
		};
		pod::Image::container_t pixels;
		uf::stl::vector<uf::Image> images(filenames.size());

		pod::Vector2ui size = {0,0};
		auto& texture = sceneTextures.skybox;
		for ( uint32_t i = 0; i < filenames.size(); ++i ) {
			auto filename = uf::string::replace( this->resolveURI(metadata.sky.box.filename), "%d", filenames[i] );
			auto& image = images[i];
			image.open(filename);
			image.flip();

			if ( size.x == 0 && size.y == 0 ) size = image.getDimensions();
			else if ( size != image.getDimensions() ) UF_EXCEPTION("ERROR: MISMATCH CUBEMAP FACE SIZE");

			auto& p = image.getPixels();
			pixels.reserve( pixels.size() + p.size() );
			pixels.insert( pixels.end(), p.begin(), p.end() );
		}
	//	texture.mips = 0;
		if ( size.x > 0 && size.y > 0 ) {
			texture.fromBuffers( (void*) pixels.data(), pixels.size(), uf::renderer::enums::Format::R8G8B8A8_UNORM, size.x, size.y, 1, filenames.size() );
		}
	}
	#elif UF_USE_OPENGL
	{
		// the cube map's faces in its order (+x -x +y -y +z -z), each a quad where the deferred shader's ray would sample it: the face's middle along its axis, its s and t along
		// the cube map's (as the spec has them), its image flipped as the Vulkan path's
		const char* names[6] = { "front", "back", "up", "down", "right", "left" };
		const pod::Vector3f axes[6][3] = {
			{ { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },
			{ { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
			{ { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 } }, { { 0, 0, -1 }, { -1, 0, 0 }, { 0, -1, 0 } },
		};
		auto& sky = this->getComponent<::Sky>();
		for ( uint32_t i = 0; i < 6; ++i ) {
			uf::Image image;
			if ( !image.open( uf::string::replace( this->resolveURI( metadata.sky.box.filename ), "%d", names[i] ) ) ) continue;
			image.flip();
			sky.faces[i].loadFromImage( image );
			const uint32_t at = (uint32_t) sky.vertices.size();
			for ( const pod::Vector2f st : { pod::Vector2f{ 0, 0 }, pod::Vector2f{ 1, 0 }, pod::Vector2f{ 1, 1 }, pod::Vector2f{ 0, 1 } } ) {
				sky.vertices.emplace_back( ::Sky::Vertex{ axes[i][0] + axes[i][1] * ( st.x * 2 - 1 ) + axes[i][2] * ( st.y * 2 - 1 ), st, { 1, 1, 1, 1 } } );
			}
			sky.indices.insert( sky.indices.end(), { at, at + 1, at + 2, at, at + 2, at + 3 } );
		}
		if ( !sky.vertices.empty() ) {
			// recorded once: it is the same each frame but for the camera, whose matrices it points at
			sky.commands.initialize( uf::renderer::device );
			sky.commands.start();
			uf::renderer::CommandBuffer::InfoDraw base = {};
			base.type = uf::renderer::enums::Command::DRAW;
			base.descriptor.depth.test = false;
			base.descriptor.depth.write = false;
			base.descriptor.cullMode = uf::renderer::enums::CullMode::NONE;
			base.descriptor.inputs.vertex.count = sky.vertices.size();
			const auto attribute = [&]( const char* name, size_t components, size_t offset ) {
				uf::Mesh::Attribute a;
				a.descriptor.name = name; a.descriptor.components = components; a.descriptor.type = uf::renderer::enums::Type::FLOAT;
				a.descriptor.size = components * sizeof( float ); a.descriptor.offset = offset;
				a.stride = sizeof( ::Sky::Vertex ); a.length = sky.vertices.size() * sizeof( ::Sky::Vertex );
				a.pointer = (uint8_t*) sky.vertices.data() + offset;
				return a;
			};
			base.attributes.position = attribute( "position", 3, offsetof( ::Sky::Vertex, position ) );
			base.attributes.uv = attribute( "uv", 2, offsetof( ::Sky::Vertex, uv ) );
			base.attributes.color = attribute( "color", 4, offsetof( ::Sky::Vertex, color ) );
			base.attributes.index.pointer = (uint8_t*) sky.indices.data();
			base.attributes.index.stride = sizeof( uint32_t );
			base.attributes.index.length = sky.indices.size() * sizeof( uint32_t );
			base.matrices.view = &sky.view;
			base.matrices.projection = &sky.projection;
			for ( uint32_t i = 0, quad = 0; i < 6; ++i ) {
				if ( !sky.faces[i].generated() ) continue;
				auto draw = base;
				draw.descriptor.inputs.index.first = quad++ * 6;
				draw.descriptor.inputs.index.count = 6;
				draw.textures.primary = sky.faces[i].descriptor;
				sky.commands.record( draw );
			}
			sky.commands.end();
			sky.made = true;
		}
	}
	#endif
}
namespace {
	// what tick does, a part at a time
	void accumulateFrames( ext::ExtSceneBehavior::Metadata& metadata ) {
		++metadata.shader.frameAccumulate;
		if ( !metadata.shader.frameAccumulateReset && metadata.shader.frameAccumulateLimit && metadata.shader.frameAccumulate > metadata.shader.frameAccumulateLimit ) {
			metadata.shader.frameAccumulateReset = true;
		}
		if ( metadata.shader.frameAccumulateReset ) {
			metadata.shader.frameAccumulate = 0;
			metadata.shader.frameAccumulateReset = false;
		}
	}

	void playLagSound( uf::Object& self ) {
		static bool lagged = false;
		/* funi sound */ if ( lagged || uf::time::current - uf::time::previous > 5 ) {
			lagged = true;
			auto& controller = this->getController().as<uf::Object>();
			if ( controller.getUid() != this->getUid() ) {
				lagged = false;
				ext::json::Value payload;
				payload["filename"] = "/ui/pl_drown1.ogg";
				payload["volume"] = "sfx";
				payload["spatial"] = true;
				controller.queueHook("sound:Emit.%UID%", payload);
			}
		}
	}

	void printWorldTree() {
		TIMER(1, uf::inputs::kbm::states::U || uf::scene::printTaskCalls )
		{
			/*
			std::function<void(uf::Entity*, int)> filter = []( uf::Entity* entity, int indent ) {
				for ( int i = 0; i < indent; ++i ) uf::iostream << "\t";
				uf::iostream << uf::string::toString(entity->as<uf::Object>()) << " ";
				if ( entity->hasComponent<pod::Transform<>>() ) {
					pod::Transform<> t = uf::transform::flatten(entity->getComponent<pod::Transform<>>());
					uf::iostream << uf::string::toString(t.position) << " " << uf::string::toString(t.orientation);
				}
				uf::iostream << "\n";
			};
			for ( uf::Scene* scene : uf::scene::scenes ) {
				if ( !scene ) continue;
				uf::iostream << "Scene: " << scene->getName() << ": " << scene << "\n";
				scene->process(filter, 1);
			}
			*/

			for ( uf::Scene* scene : uf::scene::scenes ) {
				if ( !scene ) continue;
				uf::iostream << FMT_FORMAT("Scene: {}\n", uf::string::toString( *scene ));
				scene->process([]( uf::Entity* entity, int depth ) {
					uf::stl::string indent = ""; for ( auto i = 1; i < depth; ++i ) indent += "\t";
					uf::stl::string location = "";
					
					if ( entity->hasComponent<pod::Transform<>>() ) {
						pod::Transform<> t = uf::transform::flatten(entity->getComponent<pod::Transform<>>());
						location = uf::string::toString( t.position ) + " " + uf::string::toString( t.orientation );
					}

					uf::iostream << FMT_FORMAT("{} {} {}\n", indent, uf::string::toString( *entity ), location );
				}, 1);
			}
		}
	}

#if UF_USE_VULKAN
	void takeScreenshot() {
		TIMER(1, uf::inputs::kbm::states::F11 ) {
			auto& renderMode = uf::renderer::getRenderMode("Swapchain", true);
			auto image = renderMode.screenshot(uf::renderer::states::currentBuffer ? 0 : 1);

			std::time_t t = std::time(nullptr);
			const uf::stl::string filename = FMT_FORMAT("{}/screenshots/{:%Y-%m-%d_%H-%M-%S}.png", uf::io::root, ::fmt::localtime(t));
			image.save(filename);
			UF_MSG_DEBUG_IN(Render, "Screenshot saved to {}", filename);
		}
	}
#endif

#if UF_USE_OPENAL
	void updateSoundListener( uf::Object& self ) {
			auto& controller = this->getController();
			// copy
			pod::Transform<> transform = controller.getComponent<pod::Transform<>>();
			if ( controller.hasComponent<uf::Camera>() ) {
				auto& camera = controller.getComponent<uf::Camera>();
				transform = camera.getTransform();
			/*
				transform.position += camera.getTransform().position;
				transform = uf::transform::reorient( transform );
			*/
			}
			transform = uf::transform::flatten( transform );		
			uf::audio::listener( transform );
	}
#endif

#if !UF_ENV_DREAMCAST
	void regainControl( uf::Object& self ) {
			// change-driven, like the real window backends broadcast focus/resize:
			// only announce when the desired visibility actually flips, not every frame
			pod::payloads::windowMouseCursorVisibility payload;
			payload.mouse.visible = uf::gui::modal() || uf::editor::editing();
			if ( payload.mouse.visible != ::lastCursorVisible ) {
				::lastCursorVisible = payload.mouse.visible;
				if ( !payload.mouse.visible ) uf::hooks.call("window:Mouse.Lock");
				uf::hooks.call("window:Mouse.CursorVisibility", payload);
			}
	}
#endif

#if UF_USE_VULKAN
	struct SceneLight {
		uf::Entity* entity = NULL;
		pod::Vector3f position = {0,0,0};
		float range = 0.0f;
		pod::Vector3f color = {0,0,0};
		float intensity = 0.0f;
		float distance = 0;
		float bias = 0;
		int32_t type = 0;
		bool shadows = false;
		bool global = false;
		// a spot: where it points (world space) and its cone's cosines (-1: no cone)
		pod::Vector3f direction = {0,0,1};
		float cosOuter = -1.0f;
		float cosInner = -1.0f;
		float exponent = 1.0f;
		float spread = 0.0f; // (a sun's, radians)
		float attenuation[3] = { 0.0f, 0.0f, 0.0f }; // (Source's falloff of a point or a spot, or none)
	};
	struct SceneLights {
		uf::stl::vector<SceneLight> entities;
		uint32_t texture2dOffset = 0;
		uint32_t textureCubeOffset = 0;
	};

	// the lights of the scene in the order of its graph, with what the shadow maps of the images already in the graph leave for them
	void gatherSceneLights( uf::Object& self, pod::Graph::Storage& storage, SceneLights& lights ) {
		auto graph = this->getGraph();
		auto& controller = this->getController();
		auto& controllerTransform = controller.getComponent<pod::Transform<>>();
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		auto& entities = lights.entities; entities.reserve(graph.size() / 2);

		storage.lights.clear(); storage.lights.reserve(metadata.light.max);
		storage.shadow2Ds.clear(); storage.shadow2Ds.reserve(metadata.light.max);
		storage.shadowCubes.clear(); storage.shadowCubes.reserve(metadata.light.max);

		auto& texture2dOffset = lights.texture2dOffset;
		auto& textureCubeOffset = lights.textureCubeOffset;

		for ( size_t i = 0; i < storage.images.keys.size(); ++i ) {
			auto& key = storage.images.keys[i];
			auto& image = storage.images.map[key].handle;

			if ( image.viewType == uf::renderer::enums::Image::VIEW_TYPE_CUBE ) {
				textureCubeOffset++;
			} else if ( image.viewType == uf::renderer::enums::Image::VIEW_TYPE_2D ) {
				texture2dOffset++;
			}
		}

		// The lights of the scene graph, in its order: they were found by walking the whole graph (every entity, a component lookup each) every frame to get at a couple of hundred.
		// The list is made again when the scene graph is a new snapshot or a light is made or destroyed.
		struct LightList {
			std::optional<decltype(graph)> snapshot;
			size_t revision = (size_t) -1;
			uf::stl::vector<uf::Entity*> lights;
		};
		static thread_local LightList lightList;
		if ( !lightList.snapshot || &lightList.snapshot->get() != &graph.get() || lightList.revision != ext::LightBehavior::revision.load() ) {
			lightList.revision = ext::LightBehavior::revision.load();
			lightList.snapshot.emplace( graph );
			lightList.lights.clear();
			for ( auto entity : graph ) if ( entity->hasComponent<ext::LightBehavior::Metadata>() ) lightList.lights.emplace_back( entity );
		}
		for ( auto entity : lightList.lights ) {
			// ignore this scene, our controller, and anything that isn't actually a light
			if ( entity == this || entity == &controller || !entity->hasComponent<ext::LightBehavior::Metadata>() ) continue;
			auto& metadata = entity->getComponent<ext::LightBehavior::Metadata>();
			// disables shadow mappers that activate when in range
			bool hasRT = entity->hasComponent<uf::renderer::RenderTargetRenderMode>();
			if ( hasRT ) {
				auto& renderMode = entity->getComponent<uf::renderer::RenderTargetRenderMode>();
				if ( metadata.renderer.mode == "in-range" ) {
					renderMode.execute = false;
					renderMode.metadata.limiter.execute = false;
				}
			}
			// (a light that is off is still in the buffer, with none: a light is the place in the buffer it has, which the masks of the grid are of: when a style turns one off the ones after it are not another)
			auto flatten = uf::transform::flatten( entity->getComponent<pod::Transform<>>() );
			SceneLight& info = entities.emplace_back(SceneLight{
				.entity = entity,
				.position = flatten.position,
				.range = MAX(metadata.radius.x, metadata.radius.y),
				.color = metadata.color,
				.intensity = metadata.power,
				.distance = uf::vector::magnitude( uf::vector::subtract( flatten.position, controllerTransform.position ) ),
				.bias = metadata.bias,
				.type = metadata.type,
				.shadows = metadata.shadows && hasRT && metadata.power > 0,
				.global = metadata.global,
			});
			// a spot lights a cone about its axis, which is its own forward (the way its shadow map looks); the rest light all around
			if ( std::abs(metadata.type) == 2 ) {
				constexpr float DEG_TO_RAD = 3.14159265358979f / 180.0f;
				const float outer = std::clamp( metadata.coneOuter, 0.01f, 180.0f );
				const float inner = std::clamp( metadata.coneInner, 0.0f, outer );
				info.direction = uf::vector::normalize( uf::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
				info.cosOuter = outer >= 180.0f ? -1.0f : std::cos( outer * DEG_TO_RAD );
				info.cosInner = std::cos( inner * DEG_TO_RAD );
				info.exponent = metadata.coneExponent;
			}
			info.spread = std::clamp( metadata.spread, 0.0f, 45.0f ) * 3.14159265358979f / 180.0f;
			for ( size_t i = 0; i < 3; ++i ) info.attenuation[i] = metadata.attenuation[i];
			// a sun: its light travels along its forward
			if ( std::abs(metadata.type) == 4 ) {
				info.direction = uf::vector::normalize( uf::quaternion::rotate( flatten.orientation, pod::Vector3f{ 0, 0, 1 } ) );
			}
		}
		// The lights are in the buffer in the order of what they are and where, and not of the order that they came in (the graph's, which is the order that the entities were made in, and that is not the same twice): the masks of the
		// grid are of the place of each light in the buffer, and are kept from one run to the next. The lights that move, which the masks leave alone, come last, so that what comes and goes of them is not a place that any other has.
		std::stable_sort( entities.begin(), entities.end(), []( const SceneLight& a, const SceneLight& b ) {
			const bool movesA = a.type <= 0, movesB = b.type <= 0;
			if ( movesA != movesB ) return movesB;
			const float ka[] = { (float) a.type, a.position.x, a.position.y, a.position.z, a.direction.x, a.direction.y, a.direction.z, a.range, a.cosOuter };
			const float kb[] = { (float) b.type, b.position.x, b.position.y, b.position.z, b.direction.x, b.direction.y, b.direction.z, b.range, b.cosOuter };
			return std::lexicographical_compare( std::begin( ka ), std::end( ka ), std::begin( kb ), std::end( kb ) );
		});
	}

	// how many frames a shadow map that changed may wait for the nearer ones to be drawn first (see ext::LightBehavior::chooseRedraws)
	constexpr uint64_t SHADOW_STARVE_FRAMES = 30;

	// the closest lights come first, and only so many of them keep their shadow maps (the ones that are in range are switched on)
	void chooseShadowedLights( uf::Object& self, SceneLights& lights ) {
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		auto& entities = lights.entities;
		uf::stl::vector<size_t> indices(entities.size());
		std::iota(indices.begin(), indices.end(), 0);

		// prioritize closer lights; it would be nice to also prioritize lights in view, but because of VXGI it's not really something to do
		std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
			auto& l = entities[a];
			auto& r = entities[b];
			if ( l.global && !r.global ) return true;
			if ( !l.global && r.global ) return false;
			return l.distance < r.distance;
		});

		int32_t shadowUpdateThreshold = metadata.shadow.update; // how many shadow maps we should update, based on range
		int32_t shadowCount = metadata.shadow.max; // how many shadow maps we should pass, based on range
		if ( shadowCount <= 0 ) shadowCount = std::numeric_limits<int32_t>::max();

		// the lights that keep a shadow map and are drawn as they come in range
		uf::stl::vector<size_t> updates;
		for ( auto idx : indices ) {
			auto& info = entities[idx];
			if ( !info.shadows ) continue;
			// outside of top-k, disable
			if ( shadowCount-- <= 0 ) info.shadows = false;
			else if ( info.entity->hasComponent<uf::renderer::RenderTargetRenderMode>() && info.entity->getComponent<ext::LightBehavior::Metadata>().renderer.mode == "in-range" ) updates.emplace_back( idx );
		}
		// A map is drawn again when what it holds could be different: it never was, the light moved (or, for a sun, its cascades followed the eye by a texel), something that is drawn changed in the reach of the light (an object moved
		// there, or came or went, see `changed` of the graph's storage), or `refresh` frames have gone by (for whatever is not seen). As many of those are drawn in a frame as `update` says, the ones that never were first (until it is
		// drawn its light has no shadow) and then the ones that have gone the longest without; one whose map is as it was costs nothing, where each was drawn again every frame for the nearest few and never for the others
		auto& storage = uf::graph::getStorage( *this );
		auto& scene = uf::scene::getCurrentScene();
		const pod::Vector3f eye = uf::transform::flatten( scene.getCamera( scene.getController() ).getTransform() ).position;
		const size_t now = uf::time::frame;
		uf::stl::vector<ext::LightBehavior::ShadowCandidate> candidates;
		for ( auto idx : updates ) {
			auto& info = entities[idx];
			auto& renderMode = info.entity->getComponent<uf::renderer::RenderTargetRenderMode>();
			auto& lightMetadata = info.entity->getComponent<ext::LightBehavior::Metadata>();
			const bool sun = std::abs(info.type) == 4;
			// where the light is, and where it points (what its cone and its box are made of)
			uint64_t key = 0xCBF29CE484222325ull;
			const auto mix = [&]( float value ) { uint32_t bits; std::memcpy( &bits, &value, sizeof(bits) ); key = ( key ^ bits ) * 0x100000001B3ull; };
			mix( info.position.x ); mix( info.position.y ); mix( info.position.z ); mix( info.direction.x ); mix( info.direction.y ); mix( info.direction.z ); mix( info.range ); mix( info.cosOuter );
			// what the map reaches: the light's range, and a sun's the cascades about the eye
			pod::Vector4f reach = { info.position.x, info.position.y, info.position.z, info.range };
			if ( sun ) {
				const auto& cascades = lightMetadata.cascades;
				key = ( key ^ ext::LightBehavior::cascadeKey( cascades, uf::transform::flatten( info.entity->getComponent<pod::Transform<>>() ).orientation, eye, renderMode.width ) ) * 0x100000001B3ull;
				reach = { eye.x, eye.y, eye.z, cascades.empty() ? 1.0e9f : cascades.back() * 1.02f + std::max( cascades.back() * 2.0f, 80.0f ) };
			}
			const bool never = !renderMode.executed;
			auto& drawn = lightMetadata.drawn;
			if ( !metadata.shadow.cache || never || drawn.key != key || ( metadata.shadow.refresh > 0 && now - drawn.frame >= metadata.shadow.refresh ) || uf::graph::changedWithin( storage, reach ) ) drawn.dirty = true;
			// (with the cache off every map is drawn every frame, the nearest first, as it was)
			candidates.emplace_back( ext::LightBehavior::ShadowCandidate{ idx, never, drawn.dirty, metadata.shadow.cache ? uint64_t( drawn.frame ) : 0ull } );
			drawn.key = key;
		}
		for ( auto idx : ext::LightBehavior::chooseRedraws( candidates, shadowUpdateThreshold > 0 ? size_t( shadowUpdateThreshold ) : 0, now, SHADOW_STARVE_FRAMES ) ) {
			auto& renderMode = entities[idx].entity->getComponent<uf::renderer::RenderTargetRenderMode>();
			ext::LightBehavior::updateViews( *entities[idx].entity ); // (the map is of the light where it is now)
			renderMode.execute = true;
			renderMode.metadata.limiter.execute = true;
			auto& drawn = entities[idx].entity->getComponent<ext::LightBehavior::Metadata>().drawn;
			drawn.frame = now;
			drawn.dirty = false;
		}
		// a map that has not been drawn, and is not about to be (its pass comes before the lighting in the frame it is), is not read: what it holds is whatever the memory had
		for ( auto& info : entities ) {
			if ( !info.shadows || !info.entity->hasComponent<uf::renderer::RenderTargetRenderMode>() ) continue;
			auto& renderMode = info.entity->getComponent<uf::renderer::RenderTargetRenderMode>();
			if ( !renderMode.executed && !( renderMode.execute && renderMode.metadata.limiter.execute ) ) info.shadows = false;
		}
	}

	// the light buffer: every light, and the shadow maps they ended up with
	void fillLightBuffer( uf::Object& self, pod::Graph::Storage& storage, SceneLights& lights ) {
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		auto& entities = lights.entities;
		auto& texture2dOffset = lights.texture2dOffset;
		auto& textureCubeOffset = lights.textureCubeOffset;
		constexpr uint32_t MODE_SPLIT = 0;
		constexpr uint32_t MODE_CUBEMAP = 1;
		constexpr uint32_t MODE_SEPARATE_2DS = 2;
		// (the cap is of the lights that give light: the ones that are off are in the buffer too, up to what the shaders list for a tile)
		size_t active = 0;
		const auto room = [&]( float power ) { return storage.lights.size() < 256 && ( power <= 0.0f || active < metadata.light.max ); };

		for ( uint32_t i = 0; i < entities.size(); ++i ) {
			auto& info = entities[i];
		//for ( auto idx : indices ) {
		//	auto& info = entities[idx];
			uf::Entity* entity = info.entity;

			int32_t boundIndexMap = -1;
			int32_t boundTypeMap = 0;
			uint32_t views = 1;

			bool hasRT = entity->hasComponent<uf::renderer::RenderTargetRenderMode>();
			if ( hasRT ) {
				auto& renderMode = entity->getComponent<uf::renderer::RenderTargetRenderMode>();
				auto& lightMetadata = entity->getComponent<ext::LightBehavior::Metadata>();

				views = renderMode.renderTarget.views;
				lightMetadata.renderer.rendered = true;

				if ( metadata.shadow.typeMap > MODE_SPLIT && views == 6 ) {
					// split cubemap (shouldn't actually get used)
					if ( metadata.shadow.typeMap == MODE_SEPARATE_2DS ) {
						UF_MSG_WARNING("deprecated feature used: separate Texture2Ds for shadow maps");
						boundIndexMap = texture2dOffset + storage.shadow2Ds.size();
						boundTypeMap = MODE_SEPARATE_2DS;
						for ( auto& attachment : renderMode.renderTarget.attachments ) {
							if (!(attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
							for ( size_t view = 0; view < views; ++view ) {
								storage.shadow2Ds.emplace_back().aliasAttachment(attachment, view);
							}
							break;
						}
					// cubemap
					} else if ( metadata.shadow.typeMap == MODE_CUBEMAP ) {
						boundIndexMap = textureCubeOffset + storage.shadowCubes.size();
						boundTypeMap = MODE_CUBEMAP;
						for ( auto& attachment : renderMode.renderTarget.attachments ) {
							if (!(attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
							storage.shadowCubes.emplace_back().aliasAttachment(attachment);
							break;
						}
					}
				} else {
					// separate 2D maps
					boundIndexMap = texture2dOffset + storage.shadow2Ds.size();
					for ( auto& attachment : renderMode.renderTarget.attachments ) {
						if ( !(attachment.descriptor.usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
						if (attachment.descriptor.layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) continue;
						for (size_t view = 0; view < views; ++view) {
							storage.shadow2Ds.emplace_back().aliasAttachment(attachment, view);
						}
					}
				}
			}

			if ( room( info.intensity ) ) {
				auto& lightCamera = entity->getComponent<uf::Camera>();

				if ( !info.shadows ) boundIndexMap = -1;

				if ( boundTypeMap > MODE_SPLIT && views == 6 ) {
					if ( info.intensity > 0.0f ) ++active;
					storage.lights.emplace_back(pod::Light{
						.view = lightCamera.getView(0),
						.projection = lightCamera.getProjection(0),
						.position = info.position,
						.range = info.range,
						.color = info.color,
						.intensity = info.intensity,
						.type = info.type,
						.typeMap = boundTypeMap,
						.indexMap = boundIndexMap,
						.depthBias = info.bias,
						.direction = info.direction,
						.cosOuter = info.cosOuter,
						.cosInner = info.cosInner,
						.exponent = info.exponent,
						.attenuation = { info.attenuation[0], info.attenuation[1], info.attenuation[2] },
					});
				} else {
					// a sun with a shadow map for each of its cascades has an entry for each of them: each one lights the points between its distance and the next one's (the last, all the rest)
					const uf::stl::vector<float>* cascades = hasRT && std::abs(info.type) == 4 && views > 1 ? &entity->getComponent<ext::LightBehavior::Metadata>().cascades : nullptr;
					for ( size_t view = 0; view < views; ++view ) {
						if ( !room( info.intensity ) ) break;
						const float cascadeNear = cascades && view > 0 && view - 1 < cascades->size() ? (*cascades)[view - 1] : 0.0f;
						const float cascadeFar = !cascades ? 0.0f : ( view + 1 < views && view < cascades->size() ? (*cascades)[view] : 1.0e9f );

						if ( info.intensity > 0.0f ) ++active;
						storage.lights.emplace_back(pod::Light{
							.view = hasRT ? lightCamera.getView(view) : uf::matrix::identity(),
							.projection = hasRT ? lightCamera.getProjection(view) : uf::matrix::identity(),
							.position = info.position,
							.range = info.range,
							.color = info.color,
							.intensity = info.intensity,
							.type = info.type,
							.typeMap = 0,
							.indexMap = info.shadows ? (boundIndexMap == -1 ? -1 : boundIndexMap + view) : -1,
							.depthBias = info.bias,
							.direction = info.direction,
							.cosOuter = info.cosOuter,
							.cosInner = info.cosInner,
							.exponent = info.exponent,
							.cascadeNear = cascadeNear,
							.cascadeFar = cascadeFar,
							.spread = info.spread,
							.attenuation = { info.attenuation[0], info.attenuation[1], info.attenuation[2] },
						});
					}
				}
			}
		}

		// null-terminator
		storage.lights.emplace_back(pod::Light{});

		for ( auto& texture : storage.shadowCubes ) {
			texture.sampler.descriptor.filter.min = uf::renderer::enums::Filter::LINEAR;
			texture.sampler.descriptor.filter.mag = uf::renderer::enums::Filter::LINEAR;
		}
		for ( auto& texture : storage.shadow2Ds ) {
			texture.sampler.descriptor.filter.min = uf::renderer::enums::Filter::LINEAR;
			texture.sampler.descriptor.filter.mag = uf::renderer::enums::Filter::LINEAR;
		}
		
		storage.buffers.light.update( (const void*) storage.lights.data(), storage.lights.size() * sizeof(pod::Light) );
		// (what the field is lit by: when the lights are not the ones of the frame before, whatever order they came in, it is looked at again, see uf::gi::fieldIdle)
		{
			static uint64_t before = 0;
			uf::gi::setLightEpoch( uf::gi::lightEpoch( storage.lights.data(), storage.lights.size() ) ); // (what the masks of the grid are made for: the lights that do not move, and where they are in the buffer)
			uf::gi::wantLightWords( storage.lights.size() ); // (and how many lights they are to have room for: the graph's tick makes the buffer bigger when it has not)
			const uint64_t now = uf::gi::lightsHash( storage.lights.data(), storage.lights.size() );
			if ( now != before ) { before = now; uf::gi::fieldTouched(); }
		}
	}

#endif

	void updateLights( uf::Object& self ) {
		auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
#if UF_USE_OPENGL
		if ( false && metadata.light.enabled ) {
			auto graph = this->getGraph();
			auto& controller = this->getController();
		//	auto& camera = controller.getComponent<uf::Camera>();
		//	auto& camera = this->getCamera( controller );
			auto& controllerMetadata = controller.getComponent<uf::Serializer>();
			auto& controllerTransform = controller.getComponent<pod::Transform<>>();
			auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
			auto& metadataJson = this->getComponent<uf::Serializer>();

			struct LightInfo {
				uf::Entity* entity = NULL;
				pod::Vector4f position = {0,0,0,1}; // OpenGL requires a W
				pod::Vector4f color = {0,0,0,1}; // OpenGL requires an alpha
				float distance = 0;
				float power = 0;
				bool global = 0;
			};
			uf::stl::vector<LightInfo> entities;
			for ( auto entity : graph ) {
				if ( entity == this || entity == &controller || !entity->hasComponent<ext::LightBehavior::Metadata>() ) continue;
				auto& metadata = entity->getComponent<ext::LightBehavior::Metadata>();
				if ( metadata.power <= 0 ) continue;
				auto flatten = uf::transform::flatten( entity->getComponent<pod::Transform<>>() );
				LightInfo& info = entities.emplace_back(LightInfo{
					.entity = entity,
					.position = flatten.position,
					.color = metadata.color,
					.distance = uf::vector::magnitude( uf::vector::subtract( flatten.position, controllerTransform.position ) ),
					.power = metadata.power,
					.global = metadata.global,
				});
				info.position.w = 1;
				info.color.w = 1;
			}
			std::sort( entities.begin(), entities.end(), [&]( LightInfo& l, LightInfo& r ){
				if ( l.global && !r.global ) return true;
				if ( !l.global && r.global ) return false;
				return l.distance < r.distance;
			});

			static GLint glMaxLights = 0;
			if ( !glMaxLights ) glGetIntegerv(GL_MAX_LIGHTS, &glMaxLights);
			metadata.light.max = std::min( (uint32_t) glMaxLights, metadata.light.max );

			// add lighting
			{
				uint32_t i = 0;	
				for ( ; i < entities.size() && i < metadata.light.max; ++i ) {
					auto& info = entities[i];
				//	uf::Entity* entity = info.entity;
					GLenum target = GL_LIGHT0+i;
					GL_ERROR_CHECK(glEnable(target));
					GL_ERROR_CHECK(glLightfv(target, GL_AMBIENT, &metadata.light.ambient[0]));
					GL_ERROR_CHECK(glLightfv(target, GL_SPECULAR, &metadata.light.specular[0]));
					GL_ERROR_CHECK(glLightfv(target, GL_DIFFUSE, &info.color[0]));
					GL_ERROR_CHECK(glLightfv(target, GL_POSITION, &info.position[0]));
					GL_ERROR_CHECK(glLightf(target, GL_CONSTANT_ATTENUATION, 0.0f));
					GL_ERROR_CHECK(glLightf(target, GL_LINEAR_ATTENUATION, 0));
					GL_ERROR_CHECK(glLightf(target, GL_QUADRATIC_ATTENUATION, 1.0f / info.power));
				}
				for ( ; i < metadata.light.max; ++i ) GL_ERROR_CHECK(glDisable(GL_LIGHT0+i));
			}
		}
#elif UF_USE_VULKAN
		{
			auto& storage = uf::graph::getStorage( *this );
			SceneLights lights;
			gatherSceneLights( self, storage, lights );
			chooseShadowedLights( self, lights );
			fillLightBuffer( self, storage, lights );
		}
#endif
	}

#if UF_USE_VULKAN
	void rebindDeferredBuffers( uf::Object& self ) {
		if ( uf::renderer::settings::pipelines::deferred ) {
			auto& renderMode = this->hasComponent<uf::renderer::DeferredRenderMode>() ? this->getComponent<uf::renderer::DeferredRenderMode>() : uf::renderer::getRenderMode("", true);
			auto& deferredBlitter = renderMode.getBlitter();
			if ( deferredBlitter.material.hasShader("compute", "deferred") ) {
				ext::ExtSceneBehavior::bindBuffers( *this, "", "compute", "deferred" );
			} else {
				ext::ExtSceneBehavior::bindBuffers( *this, "", "fragment", "deferred" );
			}
		}
	}
#endif

	void updatePostProcessing( uf::Object& self, ext::ExtSceneBehavior::Metadata& metadata ) {
		auto& renderMode = this->hasComponent<uf::renderer::DeferredRenderMode>() ? this->getComponent<uf::renderer::DeferredRenderMode>() : uf::renderer::getRenderMode("", true);
		auto& blitter = renderMode.getBlitter();
		if ( blitter.material.hasShader("fragment") ) {
			auto& shader = blitter.material.getShader("fragment");

			struct {
				float curTime = 0;
				float gamma = 1.0;
				float exposure = 1.0;
				uint32_t padding = 0;
			} uniforms = {
				.curTime = uf::physics::time::current,
				.gamma = metadata.light.gamma,
				.exposure = metadata.light.exposure
			};

			if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
		}
	}
}

void ext::ExtSceneBehavior::tick( uf::Object& self ) {
	uf::asset::processQueue();
	uf::asset::processIO();
	
	auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	uf::hooks.call("game:Frame.Start");

	accumulateFrames( metadata );
	playLagSound( self );
//	uf::renderer::states::frameAccumulate = metadata.shader.frameAccumulate;
//	uf::renderer::states::frameAccumulateReset = metadata.shader.frameAccumulateReset;
	printWorldTree();
#if UF_USE_VULKAN
	takeScreenshot();
#endif
#if UF_USE_OPENAL
	updateSoundListener( self );
#endif
#if !UF_ENV_DREAMCAST
	regainControl( self );
#endif
	if ( 0 <= metadata.shader.time && metadata.shader.time < 4 ) {
		metadata.shader.parameters[metadata.shader.time] = uf::physics::time::current;
	}
	updateLights( self );
#if UF_USE_VULKAN
	rebindDeferredBuffers( self );
#endif
#if UF_USE_OPENGL
	if ( this->hasComponent<::Sky>() && this->getComponent<::Sky>().made && this->hasComponent<uf::renderer::DeferredRenderMode>() ) {
		auto& sky = this->getComponent<::Sky>();
		auto& camera = this->getCamera( this->getController() );
		sky.view = camera.getView();
		sky.view(0,3) = sky.view(1,3) = sky.view(2,3) = 0; // (its turn only: the sky is as far as anything)
		sky.projection = camera.getProjection();
		auto& renderMode = this->getComponent<uf::renderer::DeferredRenderMode>();
		if ( sky.drawnBy != &renderMode ) {
			::Sky* drawn = &sky;
			renderMode.underlays.emplace_back( [drawn]{ drawn->commands.submit(); } );
			sky.drawnBy = &renderMode;
			uf::renderer::states::rebuild = true;
		}
	}
#endif

	updatePostProcessing( self, metadata );
}
void ext::ExtSceneBehavior::render( uf::Object& self ) {}
void ext::ExtSceneBehavior::destroy( uf::Object& self ) {
	if ( this->hasComponent<uf::renderer::DeferredRenderMode>() ) {
	//	auto& renderMode = this->getComponent<uf::renderer::DeferredRenderMode>();
	//	uf::renderer::removeRenderMode( &renderMode, false );
	//	this->deleteComponent<uf::renderer::DeferredRenderMode>();
	}
	if ( this->hasComponent<pod::SceneTextures>() ) {
		auto& sceneTextures = this->getComponent<pod::SceneTextures>();
		

		sceneTextures.noise.destroy();
		sceneTextures.skybox.destroy();
	}
#if UF_USE_OPENGL
	if ( this->hasComponent<::Sky>() ) {
		auto& sky = this->getComponent<::Sky>();
		if ( sky.made ) sky.commands.destroy();
		for ( auto& face : sky.faces ) face.destroy();
		sky.made = false;
	}
#endif
}
void ext::ExtSceneBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {
	serializer["light"]["enabled"] = /*this->*/light.enabled;
	serializer["light"]["ambient"] = uf::vector::encode( /*this->*/light.ambient );
	serializer["light"]["exposure"] = /*this->*/light.exposure;
	serializer["light"]["gamma"] = /*this->*/light.gamma;
	serializer["light"]["lightmaps"] = /*this->*/light.useLightmaps;

	serializer["light"]["fog"]["color"] = uf::vector::encode( /*this->*/fog.color );
	serializer["light"]["fog"]["step scale"] = /*this->*/fog.stepScale;
	serializer["light"]["fog"]["absorbtion"] = /*this->*/fog.absorbtion;
	serializer["light"]["fog"]["range"] = uf::vector::encode( /*this->*/fog.range );
	serializer["light"]["fog"]["density"]["offset"] = uf::vector::encode( /*this->*/fog.density.offset );
	serializer["light"]["fog"]["density"]["timescale"] = /*this->*/fog.density.timescale;
	serializer["light"]["fog"]["density"]["threshold"] = /*this->*/fog.density.threshold;
	serializer["light"]["fog"]["density"]["multiplier"] = /*this->*/fog.density.multiplier;
	serializer["light"]["fog"]["density"]["scale"] = /*this->*/fog.density.scale;
	serializer["sky"]["box"]["filename"] = /*this->*/sky.box.filename;

	serializer["system"]["renderer"]["shader"]["mode"] = /*this->*/shader.mode;
	serializer["system"]["renderer"]["shader"]["scalar"] = /*this->*/shader.scalar;
	serializer["system"]["renderer"]["shader"]["parameters"] = uf::vector::encode( /*this->*/shader.parameters );
	serializer["system"]["renderer"]["shader"]["init 3D"] = /*this->*/shader.init3D;
}
void ext::ExtSceneBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {
	// merge light settings with global settings
	{
		const auto& globalSettings = uf::config["engine"]["scenes"]["lights"];
		ext::json::forEach( globalSettings, [&]( const uf::stl::string& key, const ext::json::Value& value ){
			if ( !ext::json::isNull( serializer["light"][key] ) ) return;
			serializer["light"][key] = value;
		} );
	}
	// merge bloom settings with global settings
	{
		const auto& globalSettings = uf::config["engine"]["scenes"]["lights"]["bloom"];
		ext::json::forEach( globalSettings, [&]( const uf::stl::string& key, const ext::json::Value& value ){
			if ( !ext::json::isNull( serializer["light"]["bloom"][key] ) ) return;
			serializer["light"]["bloom"][key] = value;
		} );
	}
	// merge dof settings with global settings
	{
		const auto& globalSettings = uf::config["engine"]["scenes"]["lights"]["dof"];
		ext::json::forEach( globalSettings, [&]( const uf::stl::string& key, const ext::json::Value& value ){
			if ( !ext::json::isNull( serializer["light"]["dof"][key] ) ) return;
			serializer["light"]["dof"][key] = value;
		} );
	}
	// merge shadows settings with global settings
	{
		const auto& globalSettings = uf::config["engine"]["scenes"]["lights"]["shadows"];
		ext::json::forEach( globalSettings, [&]( const uf::stl::string& key, const ext::json::Value& value ){
			if ( !ext::json::isNull( serializer["light"]["shadows"][key] ) ) return;
			serializer["light"]["shadows"][key] = value;
		} );
	}
	// merge fog settings with global settings
	{
		const auto& globalSettings = uf::config["engine"]["scenes"]["lights"]["fog"];
		ext::json::forEach( globalSettings, [&]( const uf::stl::string& key, const ext::json::Value& value ){
			if ( !ext::json::isNull( serializer["light"]["fog"][key] ) ) return;
			serializer["light"]["fog"][key] = value;
		} );
	}

	/*this->*/max.textures2D   = uf::config["engine"]["scenes"]["textures"]["max"]["2D"].as(/*this->*/max.textures2D);
	/*this->*/max.texturesCube = uf::config["engine"]["scenes"]["textures"]["max"]["cube"].as(/*this->*/max.texturesCube);
	/*this->*/max.textures3D   = uf::config["engine"]["scenes"]["textures"]["max"]["3D"].as(/*this->*/max.textures3D);

	/*this->*/shadow.enabled = serializer["light"]["shadows"]["enabled"].as(/*this->*/shadow.enabled);
	/*this->*/shadow.samples = serializer["light"]["shadows"]["samples"].as(/*this->*/shadow.samples);
	/*this->*/shadow.max = serializer["light"]["shadows"]["max"].as(/*this->*/shadow.max);
	/*this->*/shadow.update = serializer["light"]["shadows"]["update"].as(/*this->*/shadow.update);
	/*this->*/shadow.refresh = serializer["light"]["shadows"]["refresh"].as(/*this->*/shadow.refresh);
	/*this->*/shadow.cache = serializer["light"]["shadows"]["cache"].as(/*this->*/shadow.cache);
	/*this->*/shadow.typeMap = serializer["light"]["shadows"]["map type"].as(/*this->*/shadow.typeMap);

	/*this->*/light.enabled = serializer["light"]["enabled"].as(/*this->*/light.enabled) && serializer["light"]["enabled"].as(/*this->*/light.enabled);
	/*this->*/light.max = serializer["light"]["max"].as(/*this->*/light.max);
	/*this->*/light.max = std::min<uint32_t>( /*this->*/light.max, 256u ); // (what the deferred shading lists for a tile of the frame: TILE_LIGHTS_MAX of common/lighttiles.slangh; the lights after it would not be lit)
	/*this->*/light.ambient = uf::vector::decode( serializer["light"]["ambient"], /*this->*/light.ambient);

//	if ( uf::renderer::settings::pipelines::fsr ) serializer["light"]["exposure"] = 1;
	/*this->*/light.exposure = serializer["light"]["exposure"].as(/*this->*/light.exposure);
	/*this->*/light.gamma = serializer["light"]["gamma"].as(/*this->*/light.gamma);
	/*this->*/light.useLightmaps = serializer["light"]["lightmaps"].as(/*this->*/light.useLightmaps);

	/*this->*/bloom.threshold = serializer["light"]["bloom"]["threshold"].as(/*this->*/bloom.threshold);
	/*this->*/bloom.size = serializer["light"]["bloom"]["size"].as(/*this->*/bloom.size);
	/*this->*/bloom.smoothness = serializer["light"]["bloom"]["smoothness"].as(/*this->*/bloom.smoothness);

	/*this->*/dof.distance = serializer["light"]["dof"]["distance"].as(/*this->*/dof.distance);
	/*this->*/dof.range = serializer["light"]["dof"]["range"].as(/*this->*/dof.range);
	/*this->*/dof.maxCoc = serializer["light"]["dof"]["maxCoc"].as(/*this->*/dof.maxCoc);
	/*this->*/dof.autofocus = serializer["light"]["dof"]["autofocus"].as(/*this->*/dof.autofocus);
	/*this->*/dof.speed = serializer["light"]["dof"]["speed"].as(/*this->*/dof.speed);

	/*this->*/fog.color = uf::vector::decode( serializer["light"]["fog"]["color"], /*this->*/fog.color );
	/*this->*/fog.stepScale = serializer["light"]["fog"]["step scale"].as( /*this->*/fog.stepScale );
	/*this->*/fog.absorbtion = serializer["light"]["fog"]["absorbtion"].as( /*this->*/fog.absorbtion );
	/*this->*/fog.range = uf::vector::decode( serializer["light"]["fog"]["range"], /*this->*/fog.range );
	/*this->*/fog.density.offset = uf::vector::decode( serializer["light"]["fog"]["density"]["offset"], /*this->*/fog.density.offset );
	/*this->*/fog.density.timescale = serializer["light"]["fog"]["density"]["timescale"].as(/*this->*/fog.density.timescale);
	/*this->*/fog.density.threshold = serializer["light"]["fog"]["density"]["threshold"].as(/*this->*/fog.density.threshold);
	/*this->*/fog.density.multiplier = serializer["light"]["fog"]["density"]["multiplier"].as(/*this->*/fog.density.multiplier);
	/*this->*/fog.density.scale = serializer["light"]["fog"]["density"]["scale"].as(/*this->*/fog.density.scale);
	
	/*this->*/sky.box.filename = serializer["sky"]["box"]["filename"].as(/*this->*/sky.box.filename);

	/*this->*/shader.mode = serializer["system"]["renderer"]["shader"]["mode"].as(/*this->*/shader.mode);
	/*this->*/shader.scalar = serializer["system"]["renderer"]["shader"]["scalar"].as(/*this->*/shader.scalar);
	/*this->*/shader.parameters = uf::vector::decode( serializer["system"]["renderer"]["shader"]["parameters"], /*this->*/shader.parameters );
	/*this->*/shader.frameAccumulateLimit = serializer["system"]["renderer"]["shader"]["frame accumulate limit"].as(/*this->*/shader.frameAccumulateLimit);
	/*this->*/shader.init3D = serializer["system"]["renderer"]["shader"]["init 3D"].as(/*this->*/shader.init3D);
	
#if UF_AUDIO_MAPPED_VOLUMES
	ext::json::forEach( serializer["volumes"], []( const uf::stl::string& key, ext::json::Value& value ){
		float volume; volume = value.as(volume);
		uf::audio::volumes[key] = volume;
	});
#else
	if ( ext::json::isObject( serializer["volumes"] ) ) {
		uf::audio::volumes::bgm = serializer["volumes"]["bgm"].as(uf::audio::volumes::bgm);
		uf::audio::volumes::sfx = serializer["volumes"]["sfx"].as(uf::audio::volumes::sfx);
		uf::audio::volumes::voice = serializer["volumes"]["voice"].as(uf::audio::volumes::voice);
	}
#endif

	ext::json::forEach( serializer["system"]["renderer"]["shader"]["parameters"], [&]( uint32_t i, const ext::json::Value& value ){
		if ( value.as<uf::stl::string>() == "time" ) /*this->*/shader.time = i;
	});

	if ( 0 <= /*this->*/shader.time && /*this->*/shader.time < 4 ) {
		/*this->*/shader.parameters[/*this->*/shader.time] = uf::physics::time::current;
	}
#if UF_USE_OPENGL_FIXED_FUNCTION
	uf::renderer::states::rebuild = true;
/*
	if ( light.enabled ) {
		GL_ERROR_CHECK(glEnable(GL_LIGHTING));
	} else {
		GL_ERROR_CHECK(glDisable(GL_LIGHTING));
	}
*/
#endif
#if UF_USE_VULKAN
	auto& renderMode = this->hasComponent<uf::renderer::DeferredRenderMode>() ? this->getComponent<uf::renderer::DeferredRenderMode>() : uf::renderer::getRenderMode("", true);
#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
	/*this->*/framebuffer.scale = serializer["system"]["renderer"]["scale"].as(/*this->*/framebuffer.scale);

	if ( uf::renderer::settings::pipelines::fsr ) {
		auto mode = uf::string::lowercase( ext::fsr::preset );
		if ( mode == "native" ) framebuffer.scale = 1;
		else if ( mode == "quality" ) framebuffer.scale = 1.0f / (1.5f);
		else if ( mode == "balanced" ) framebuffer.scale = 1.0f / (1.7f);
		else if ( mode == "performance" ) framebuffer.scale = 1.0f / (2.0f);
		else if ( mode == "ultra" ) framebuffer.scale = 1.0f / (3.0f);
		else {
			framebuffer.scale = 1;
			UF_MSG_WARNING("Invalid FFX FSR preset enum string specified: {}", mode);
		}
		UF_MSG_DEBUG_IN(Render, "Using FFX FSR Preset: {} ({:.3f}% render scale)", mode, (100.0f / framebuffer.scale));
	}
#endif
	renderMode.scale = /*this->*/framebuffer.scale;
#endif
}

void ext::ExtSceneBehavior::bindBuffers( uf::Object& self, const uf::stl::string& renderModeName, const uf::stl::string& shaderType, const uf::stl::string& shaderPipeline ) {
	auto& renderMode = uf::renderer::getRenderMode(renderModeName, true);
	bindBuffers( self, renderMode.getBlitter(), renderMode, shaderType, shaderPipeline );
}
void ext::ExtSceneBehavior::bindBuffers( uf::Object& self, uf::renderer::Graphic& graphic, const uf::stl::string& renderModeName, const uf::stl::string& shaderType, const uf::stl::string& shaderPipeline ) {
	auto& renderMode = uf::renderer::getRenderMode(renderModeName, true);
	bindBuffers( self, graphic, renderMode, shaderType, shaderPipeline );
}
void ext::ExtSceneBehavior::bindBuffers( uf::Object& self, uf::renderer::Graphic& graphic, uf::renderer::RenderMode& renderMode, const uf::stl::string& shaderType, const uf::stl::string& shaderPipeline ) {
	UF_PROFILE_ZONE("scene: bind buffers"); // (a descriptor rewrite in here is what makes the render mode re-record, see `profile counters`)
	auto graph = this->getGraph();
	auto& controller = this->getController();
//	auto& camera = controller.getComponent<uf::Camera>();
	auto& camera = this->getCamera( controller );
	auto& controllerMetadata = controller.getComponent<uf::Serializer>();
	auto& controllerTransform = controller.getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
	auto& metadataRt = this->getComponent<ext::RayTraceSceneBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();

	if ( !graphic.initialized ) return;

#if UF_USE_VULKAN
	// only update this when requested
	// done outside of deserialize because the rendermode might not be initialized in time
	if ( uf::renderer::settings::pipelines::bloom && metadata.bloom.outOfDate && graphic.material.hasShader("compute", "bloom-down") ) {
		auto& shader = graphic.material.getShader("compute", "bloom-down");

		struct UniformDescriptor {
			float threshold;
			float smoothness;
			uint32_t size;
			uint32_t padding;

			float weights[32];
		};

		UniformDescriptor uniforms = {
			.threshold = metadata.bloom.threshold,
			.smoothness = metadata.bloom.smoothness,
			.size = metadata.bloom.size,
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

		metadata.bloom.outOfDate = false;
		if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
	}

	if ( uf::renderer::settings::pipelines::dof && graphic.material.hasShader("compute", "dof-down") ) {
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
		auto projection = ext::fsr::getJitterMatrix() * camera.getProjection();
	#else
		auto projection = camera.getProjection();
	#endif

		// The depth is made a distance by the near plane of the projection (reversed and infinite: the depth is near / distance), which the camera does not have when the scene is made: it is the identity then, and the uniform was
		// made once, with a near plane of 0, so that nothing was ever out of focus. It is looked at every frame, and the uniform is made again when it is not what it was (or a setting changed)
		const float nearPlane = projection(2,3);
		if ( nearPlane > 0.0f ) {
			// (every frame: the time the eye has to move to what it looks at is of the frame)
			const uint64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
			const float dt = metadata.dof.last ? std::clamp( float( double( now - metadata.dof.last ) * 1.0e-9 ), 0.0f, 0.25f ) : 0.0f;
			metadata.dof.last = now;
			// (the scale of the sky's camera, as the camera of the scene is made with it: it does not change, so it is looked for now and then, and the one that was found is kept where it is not found)
			if ( metadata.dof.skyFrame == 0 || uf::time::frame - metadata.dof.skyFrame >= 120 ) {
				metadata.dof.skyFrame = std::max<size_t>( uf::time::frame, 1 );
				if ( auto entity = this->findByName("sky_camera") ) metadata.dof.skyScale = entity->getComponent<uf::Serializer>()["valve"]["scale"].as<float>(16.0f);
				else metadata.dof.skyScale = 0.0f;
			}
			UniformDescriptor uniforms = {
				.distance = metadata.dof.distance,
				.range = metadata.dof.range,
				.maxCoc = metadata.dof.maxCoc,
				.nearPlane = nearPlane,
				.speed = metadata.dof.speed,
				.dt = dt,
				.autofocus = metadata.dof.autofocus ? 1u : 0u,
				.skyScale = metadata.dof.skyScale,
			};

			metadata.dof.nearPlane = nearPlane;
			metadata.dof.outOfDate = false;
			if ( shader.hasUniform("UBO") ) shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
		}
	}

	struct UniformDescriptor {
		struct Matrices {
			alignas(16) pod::Matrix4f view;
			alignas(16) pod::Matrix4f projection;

			alignas(16) pod::Matrix4f model;
			alignas(16) pod::Matrix4f previous;

			alignas(16) pod::Matrix4f iView;
			alignas(16) pod::Matrix4f iProjection;
		//	alignas(16) pod::Matrix4f iProjectionView;
			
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
				// (the water that the camera is under, which is what the whole of the view is seen through: the height of its surface, its colour at the depth that its light has gone (8 bits each, the bit 24 set when the camera is under water at all),
				// and how many metres that depth is)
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
				alignas(4) uint32_t dynamicFrozen; // (1 when the volume of what moves is what the frame before made of it: see uf::gi::dynamicFrozen)
				alignas(4) uint32_t fieldIdle; // (1 when the field has settled, and is looked at a part of the time: see uf::gi::fieldIdle)
				alignas(4) uint32_t lightEpoch; // (the lights the masks of the grid are good for, 0 for none: see uf::gi::lightEpoch)
				alignas(4) uint32_t lightTick; // (a count of frames that does not stop while the field is made whole: the masks of the grid are made a part of the voxels a frame)
				alignas(4) uint32_t padding4, padding5, padding6;
			} proxies;
		} settings;
	};

	// struct that contains our skybox cubemap, and noise texture
	auto& sceneTextures = this->getComponent<pod::SceneTextures>();
	auto& storage = uf::graph::getStorage( *this );
	// What is bound is the 2D textures, then the cube maps, then the 3D ones, each group padded to its maximum with the empty one, in the graphic's own list: a slot is only
	// written when what it should alias is not what it aliases already (view, sampler and layout), which is also how it is known whether the descriptor sets have to be
	// rewritten (below). It used to build three vectors of full Texture structs every call, copy them into the graphic after a clear, and compare that with a copy of the old
	// list: ~700 struct copies and ~560 KiB of allocations a call, a few calls a frame, to find out that nothing had changed.
	auto& bound = graphic.material.textures;
	size_t slot = 0;
	bool changed = false;
	auto put = [&]( const uf::renderer::Texture& source ) {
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

	// the 2D images and the cube maps are the table that every pass reads (ext::vulkan::TextureTable), made of the same wherever it is asked: what is left for the graphic's own list is the noise, a 3D texture
	size_t indexSkybox = 0;
	const bool tableChanged = uf::graph::updateTextureTable( storage, sceneTextures, &indexSkybox );
	size_t indexNoise = 0;
	if ( shaderPipeline == "deferred" ) {
		// bind noise texture
		indexNoise = slot;
		put( sceneTextures.noise );
	}
	while ( slot < metadata.max.textures3D ) put( uf::renderer::Texture3D::empty );
	if ( bound.size() > slot ) { bound.erase( bound.begin() + slot, bound.end() ); changed = true; } // (fewer than before)

	static uf::stl::unordered_map<uf::stl::string, UniformDescriptor> previousUniformsMap;
	auto& previousUniforms = previousUniformsMap[FMT_FORMAT("{}:{}:{}", shaderType, shaderPipeline, (size_t)&graphic)];

	// update uniform information
	// hopefully write combining kicks in
	UniformDescriptor uniforms; {
		for ( auto i = 0; i < 2; ++i ) {
		#if UF_USE_FFX_FSR || UF_USE_FFX_SDK
			auto projection = ext::fsr::getJitterMatrix() * camera.getProjection(i);
		#else
			auto projection = camera.getProjection(i);
		#endif
			// (where the sky's camera is: its view is in the slot after the eyes' and the camera's own position is the player's, so it is read from the view)
			const auto skyView = uf::matrix::inverse( camera.getView( i + 2 < uf::camera::maxViews ? i + 2 : i ) );
			uniforms.matrices[i] = UniformDescriptor::Matrices{
				.view = camera.getView(i),
				.projection = projection,
				
				.model = projection * camera.getView(i),
				.previous = previousUniforms.matrices[i].model,

				.iView = uf::matrix::inverse( camera.getView(i) ),
				.iProjection = uf::matrix::inverse( projection ),
			//	.iProjectionView = uf::matrix::inverse( projection * camera.getView(i) ),

				.eyePos = camera.getEye( i ),
				.skyEye = pod::Vector4f{ skyView(0,3), skyView(1,3), skyView(2,3), 1.0f },
			};
		}
		uniforms.settings.lengths = UniformDescriptor::Settings::Lengths{
			.lights = storage.lights.size(), // (every entry of the buffer, which is more than `max` when lights are off: those keep their place, and the ones that are on come after them. It is never more than the 256 a tile lists)
			.materials = MIN( storage.materials.keys.size(), metadata.max.textures2D ),
			.textures = MIN( storage.textures.keys.size(), metadata.max.textures2D ),
			.drawCommands = MIN( 0, metadata.max.textures2D ),
		};
		// (the frame, for what is made a part at a time: all ones for a while after the grid of the static world is made, see uf::gi::warmFrames)
		uint32_t frameTick = metadata.shader.frameAccumulate;
		if ( uf::gi::warmFrames > 0 ) { --uf::gi::warmFrames; frameTick = 0xFFFFFFFFu; }
		uniforms.settings.mode = UniformDescriptor::Settings::Mode{
			.parameters = metadata.shader.parameters,
			
			.mode = metadata.shader.mode,
			.scalar = metadata.shader.scalar,
			
			.msaa = ext::vulkan::settings::msaa,
			.frameAccumulate = frameTick,
		};
		uniforms.settings.lighting = UniformDescriptor::Settings::Lighting{
			.ambient = metadata.light.ambient,
			.indexSkybox = indexSkybox,

			.maxShadows = metadata.shadow.max,
			.shadowSamples = std::max( 0, metadata.shadow.samples ),
			.useLightmaps = metadata.light.useLightmaps,
		};
		float waterSurface = 0.0f, waterEnd = 0.0f;
		uint32_t waterColor = 0;
		{
			pod::Medium water;
			const auto& eye = uniforms.matrices[0].eyePos;
			if ( uf::physics::waterAt( uf::physics::getWorld(), pod::Vector3f{ eye.x, eye.y, eye.z }, water, 0.3f ) ) {
				const auto byte = []( float v ) { return uint32_t( std::clamp( v, 0.0f, 1.0f ) * 255.0f + 0.5f ); };
				waterSurface = std::min( water.surface, water.max.y );
				waterEnd = water.fogEnd;
				waterColor = byte( water.fog.x ) | ( byte( water.fog.y ) << 8 ) | ( byte( water.fog.z ) << 16 ) | 0x1000000u;
			}
		}
		uniforms.settings.fog = UniformDescriptor::Settings::Fog{
			.color = metadata.fog.color,
			.stepScale = metadata.fog.stepScale,

			.offset = metadata.fog.density.offset * (float) metadata.fog.density.timescale * (float) uf::physics::time::current,
			.densityScale = metadata.fog.density.scale,

			.range = metadata.fog.range,
			.densityThreshold = metadata.fog.density.threshold,
			.densityMultiplier = metadata.fog.density.multiplier,

			.absorbtion = metadata.fog.absorbtion,
			.waterSurface = waterSurface,
			.waterColor = waterColor,
			.waterEnd = waterEnd,
		};
		uniforms.settings.bloom = UniformDescriptor::Settings::Bloom{
			.exposure = metadata.light.exposure,
			.gamma = metadata.light.gamma,
			.threshold = metadata.bloom.threshold,
		};
		// (a view that stands still, with the lights where they were and what is traced as it was: what the paths of a frame make is added to what the frames before it made, which is a mean of them, see `rt.accumulate`. Once a frame, by
		// whichever of the graphics comes first)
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
				mix( &metadata.light.ambient, sizeof(metadata.light.ambient) ); mix( &indexSkybox, sizeof(indexSkybox) );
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

			.samples = metadataRt.settings.samples, // 1,
			.paths = metadataRt.settings.paths, // 1,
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
		uniforms.settings.proxies.count = uf::gi::gatherProxies( uniforms.settings.proxies.center, uniforms.settings.proxies.extent, uniforms.settings.proxies.rotation, uniforms.settings.proxies.albedo, uf::gi::PROXIES, camera.getEye( 0 ) );
		uniforms.settings.proxies.dynamicFrozen = uf::gi::dynamicFrozen( camera.getEye( 0 ), frameTick == 0xFFFFFFFFu ) ? 1u : 0u;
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

	// rewrite the descriptor sets only when what they point at changed (a different count, view, sampler or layout in any slot: `changed`, above).
	// It used to be `metadata.shader.invalidated`, which starts true and is never cleared, so every graphic that comes through here had its sets rewritten every frame
	// and, because writing a set re-records the render mode (DescriptorSets::update), the swapchain and VXGI render modes re-recorded their whole command buffers every frame
	// (a change of the table is not a write of a set: it is the table's, and is written. It is a change of what is seen all the same, which the accumulation of frames starts again for)
	bool shouldUpdate = changed;
	const bool accumulationReset = changed || tableChanged;
/*
	if ( shouldUpdate ) {
	//	graphic.updatePipelines();
		graphic.update();
		renderMode.rebuild = true;
		metadata.shader.invalidated = false;
	}
*/
	
	if ( !graphic.material.hasShader(shaderType, shaderPipeline) ) return;
	auto& shader = graphic.material.getShader(shaderType, shaderPipeline);

	if ( shouldUpdate ) {
		auto samplerNoiseDefinition = shader.getDefinition("samplerNoise"); // (the 2D images and the cube maps are the table's: what the graphic's list has is the noise)
		// the sets that are written are those of the pipeline of the shader: the graphic's own descriptor is its default pipeline's (for the deferred blitter, the blit to the swapchain), and the lighting is a compute pipeline of its own with sets of its own,
		// so a shadow map put in the list after they were made was never in what the lighting read: a light's shadows were whatever texture sat in its slot
		const uf::stl::vector<uf::renderer::Shader::Metadata::Definition> filter = { samplerNoiseDefinition };
		if ( graphic.updateDescriptorSets( shaderPipeline, filter ) == 0 ) {
			auto descriptor = graphic.descriptor;
			graphic.getDescriptorSet( descriptor ).update( graphic, descriptor, filter );
		}
		// (the shader of the GI's passes reads the same textures, in the same list: its sets are written when the shading's are)
		if ( shaderPipeline == "deferred" ) for ( const char* name : { "deferred-gi", "gi", "pt-filter", "pt-paths" } ) if ( graphic.material.hasShader( shaderType, name ) ) graphic.updateDescriptorSets( name, filter );
	}

	if ( !shader.hasUniform("UBO") ) return;
	//UF_MSG_DEBUG( "{}: {} {} // {}", uf::string::toString( self ), shaderType, shaderPipeline, uf::string::toString( uf::scene::getCurrentScene() ) );

//	if ( controller.getName() == "Player" ) UF_MSG_DEBUG("frame={}, camera={}", uf::time::frame, uf::matrix::toString( uniforms.matrices[0].view ));

	shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), shader.getUniformBuffer("UBO") );
	// (and the shader of the GI's passes has the same uniforms)
	if ( shaderPipeline == "deferred" ) for ( const char* name : { "deferred-gi", "gi", "pt-filter", "pt-paths" } ) if ( graphic.material.hasShader( shaderType, name ) ) {
		auto& giShader = graphic.material.getShader( shaderType, name );
		if ( giShader.hasUniform("UBO") ) giShader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), giShader.getUniformBuffer("UBO") );
	}

	bool shouldUpdate2 = !uf::matrix::equals( uniforms.matrices[0].view, previousUniforms.matrices[0].view, 0.0001f );
	if ( accumulationReset || shouldUpdate2 ) {
		metadata.shader.frameAccumulateReset = true;
		uf::renderer::states::frameAccumulateReset = true;
		previousUniforms = uniforms;
	}
#endif
}
#undef this