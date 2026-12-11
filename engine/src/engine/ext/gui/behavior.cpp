#include "behavior.h"
#include "./glyph/behavior.h"

#include <uf/utils/hook/hook.h>
#include <uf/utils/image/atlas.h>
#include <uf/utils/time/time.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/window/window.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/text/glyph.h>
#include <uf/engine/asset/asset.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/http/http.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/window/payloads.h>
#include <uf/engine/gui/gui.h>

#include "./payload.h"

#include <algorithm>
#include <mutex>

#if UF_USE_OPENGL
#define EXT_COLOR_FLOATS 0
#else
#define EXT_COLOR_FLOATS 1
#endif

namespace {
	struct GuiVertex {
		pod::Vector3f position;
		pod::Vector2f uv;

	#if EXT_COLOR_FLOATS
		pod::Vector4f color;
	#else
		pod::Vector4ub color;
	#endif

	#if !UF_USE_OPENGL
		pod::Vector2f offset;
	#endif

		static uf::stl::vector<uf::renderer::AttributeDescriptor> descriptor;
	};

	template<size_t N = uf::renderer::settings::maxViews>
	struct UniformDescriptor {
		struct Matrices {
			/*alignas(16)*/ pod::Matrix4f model;
		} matrices[N];
		struct Gui {
			/*alignas(16)*/ pod::Vector4f offset;
			/*alignas(16)*/ pod::Vector4f color;

			/*alignas(4)*/ int32_t mode = 0;
			/*alignas(4)*/ float depth = 0.0f;
			/*alignas(8)*/ float padding1;
			/*alignas(8)*/ float padding2;
		} gui;
	};

	// the widgets that take the mouse, in the order they came: one handler for all of them, the front-most under the mouse gets it
	std::mutex listenersMutex;
	uf::stl::vector<uf::Object*> listeners;

	pod::Vector2f toGui( const pod::Vector2i& position, const uf::stl::string& invoker ) {
		if ( invoker == "vr" ) return { (float) position.x, (float) position.y };
	#if UF_USE_OPENVR
		const pod::Vector2ui size = uf::renderer::device.window->getSize();
	#else
		const pod::Vector2ui size = { uf::renderer::settings::width, uf::renderer::settings::height };
	#endif
		return { (float) position.x / (float) size.x * 2.0f - 1.0f, (float) position.y / (float) size.y * 2.0f - 1.0f };
	}
	bool under( const ext::GuiBehavior::Metadata& m, const pod::Vector2f& at ) {
		if ( m.space != "screen" || m.boxMin.x > m.boxMax.x || m.boxMin.y > m.boxMax.y ) return false;
		return m.boxMin.x <= at.x && m.boxMin.y <= at.y && m.boxMax.x >= at.x && m.boxMax.y >= at.y;
	}
	// nearer depth first, then the later one (drawn over the earlier)
	uf::Object* front( const uf::stl::vector<uf::Object*>& widgets, const pod::Vector2f& at, bool ext::GuiBehavior::Metadata::* wants ) {
		uf::Object* best = NULL; float depth = 0.0f;
		for ( auto* widget : widgets ) {
			const auto& m = widget->getComponent<ext::GuiBehavior::Metadata>();
			if ( !( m.*wants ) || !under( m, at ) ) continue;
			if ( !best || m.depth <= depth ) { best = widget; depth = m.depth; }
		}
		return best;
	}
	uf::stl::vector<uf::Object*> snapshot() { std::lock_guard<std::mutex> lock( listenersMutex ); return listeners; }

	void clicked( pod::payloads::windowMouseClick& payload ) {
		const auto widgets = snapshot();
		uf::Object* target = payload.mouse.state == -1 ? front( widgets, toGui( payload.mouse.position, payload.invoker ), &ext::GuiBehavior::Metadata::clickable ) : NULL;
		for ( auto* widget : widgets ) {
			auto& m = widget->getComponent<ext::GuiBehavior::Metadata>();
			if ( !m.clickable ) continue;
			const bool now = widget == target;
			if ( !m.clicked && now ) widget->callHook( "gui:ClickStart.%UID%", payload );
			else if ( m.clicked && !now ) widget->callHook( "gui:ClickEnd.%UID%", payload );
			m.clicked = now;
			if ( now ) widget->callHook( "gui:Clicked.%UID%", payload );
			widget->callHook( "gui:Mouse.Clicked.%UID%", payload );
		}
	}
	void moved( pod::payloads::windowMouseMoved& payload ) {
		const auto widgets = snapshot();
		uf::Object* target = front( widgets, toGui( payload.mouse.position, payload.invoker ), &ext::GuiBehavior::Metadata::hoverable );
		for ( auto* widget : widgets ) {
			auto& m = widget->getComponent<ext::GuiBehavior::Metadata>();
			if ( !m.hoverable ) continue;
			const bool now = widget == target;
			if ( !m.hovered && now ) widget->callHook( "gui:HoverStart.%UID%", payload );
			else if ( m.hovered && !now ) widget->callHook( "gui:HoverEnd.%UID%", payload );
			else if ( now ) widget->callHook( "gui:Hovered.%UID%", payload );
			m.hovered = now;
			widget->callHook( "gui:Mouse.Moved.%UID%", payload );
		}
	}
	void addListener( uf::Object& widget ) {
		static bool hooked = false;
		std::lock_guard<std::mutex> lock( listenersMutex );
		if ( !hooked ) {
			hooked = true;
			uf::hooks.addHook( "window:Mouse.Click", []( pod::payloads::windowMouseClick& payload ){ clicked( payload ); } );
			uf::hooks.addHook( "window:Mouse.Moved", []( pod::payloads::windowMouseMoved& payload ){ moved( payload ); } );
			uf::gui::setConsole( []( const uf::stl::vector<uf::stl::string>& arguments ) -> uf::stl::string {
				if ( arguments.size() >= 3 && ( arguments[0] == "move" || arguments[0] == "click" ) ) {
					const pod::Vector2i at = { std::atoi( arguments[1].c_str() ), std::atoi( arguments[2].c_str() ) };
					if ( arguments[0] == "move" ) { pod::payloads::windowMouseMoved payload; payload.mouse.position = at; moved( payload ); }
					else { pod::payloads::windowMouseClick payload; payload.mouse.position = at; payload.mouse.button = "Left"; payload.mouse.state = -1; clicked( payload ); payload.mouse.state = 1; clicked( payload ); }
				}
				const pod::Vector2f size = { (float) uf::renderer::settings::width, (float) uf::renderer::settings::height };
				uf::stl::string out = FMT_FORMAT( "{}x{}\n", size.x, size.y );
				for ( auto* widget : snapshot() ) {
					const auto& m = widget->getComponent<ext::GuiBehavior::Metadata>();
					const pod::Vector2f centre = { ( ( m.boxMin.x + m.boxMax.x ) * 0.25f + 0.5f ) * size.x, ( ( m.boxMin.y + m.boxMax.y ) * 0.25f + 0.5f ) * size.y };
					out += FMT_FORMAT( "{} uid={}{}{} box [{:.2f} {:.2f}]-[{:.2f} {:.2f}] at {} {} depth {}{}{}\n", widget->getName(), widget->getUid(), m.clickable ? " clickable" : "", m.hoverable ? " hoverable" : "", m.boxMin.x, m.boxMin.y, m.boxMax.x, m.boxMax.y, (int) centre.x, (int) centre.y, m.depth, m.hovered ? " HOVERED" : "", m.clicked ? " CLICKED" : "" );
				}
				return out;
			});
		}
		if ( std::find( listeners.begin(), listeners.end(), &widget ) == listeners.end() ) listeners.emplace_back( &widget );
	}
	void removeListener( uf::Object& widget ) {
		std::lock_guard<std::mutex> lock( listenersMutex );
		listeners.erase( std::remove( listeners.begin(), listeners.end(), &widget ), listeners.end() );
	}
}

UF_VERTEX_DESCRIPTOR(GuiVertex,
	UF_VERTEX_DESCRIPTION(GuiVertex, R32G32B32_SFLOAT, position)
	UF_VERTEX_DESCRIPTION(GuiVertex, R32G32_SFLOAT, uv)
#if EXT_COLOR_FLOATS
	UF_VERTEX_DESCRIPTION(GuiVertex, R32G32B32A32_SFLOAT, color)
#else
	UF_VERTEX_DESCRIPTION(GuiVertex, R8G8B8A8_UNORM, color)
#endif
#if !UF_USE_OPENGL
	UF_VERTEX_DESCRIPTION(GuiVertex, R32G32_SFLOAT, offset)
#endif
)

namespace {
	// default to center
	pod::Vector2f parseAnchor( const uf::stl::string& anchor, const pod::Vector2f& def = {0.5f, 0.5f} ) {
		if ( anchor == "top-center" || anchor == "top" ) return {0.5f, 0.0f};
		if ( anchor == "top-left" ) return {0.0f, 0.0f};
		if ( anchor == "top-right" ) return {1.0f, 0.0f};

		if ( anchor == "center" ) return {0.5f, 0.5f};
		if ( anchor == "center-left" || anchor == "left" ) return {0.0f, 0.5f};
		if ( anchor == "center-right" || anchor == "right" ) return {1.0f, 0.5f};

		if ( anchor == "bottom-center" || anchor == "bottom" ) return {0.5f, 1.0f};
		if ( anchor == "bottom-left" ) return {0.0f, 1.0f};
		if ( anchor == "bottom-right" ) return {1.0f, 1.0f};

		return def;
	}

	uf::Mesh& generateMesh( uf::Mesh& mesh, const pod::Vector4f& color, const pod::Vector2f& center ) {
	#if EXT_COLOR_FLOATS
		auto& c = color;
	#else
		pod::Vector4ub c = uf::vector::clamp( color, 0, 1 ) * 255;
		auto& cent = center;

		/*
		pod::Vector4ub c = {
			(uint8_t)(CLAMP(color[0], 0, 1) * 255),
			(uint8_t)(CLAMP(color[1], 0, 1) * 255),
			(uint8_t)(CLAMP(color[2], 0, 1) * 255),
			(uint8_t)(CLAMP(color[3], 0, 1) * 255),
		};
		pod::Vector3f cent = { center.x, center.y, 0.0f };
		*/
	#endif
		mesh.bind<::GuiVertex, uint16_t>();
		mesh.insertVertices<::GuiVertex>({
		#if UF_USE_OPENGL
			{ pod::Vector3f{-1.0f,  1.0f, 0.0f} - cent, pod::Vector2f{0.0f, 0.0f}, c },
			{ pod::Vector3f{-1.0f, -1.0f, 0.0f} - cent, pod::Vector2f{0.0f, 1.0f}, c },
			{ pod::Vector3f{ 1.0f, -1.0f, 0.0f} - cent, pod::Vector2f{1.0f, 1.0f}, c },
		
			{ pod::Vector3f{ 1.0f, -1.0f, 0.0f} - cent, pod::Vector2f{1.0f, 1.0f}, c },
			{ pod::Vector3f{ 1.0f,  1.0f, 0.0f} - cent, pod::Vector2f{1.0f, 0.0f}, c },
			{ pod::Vector3f{-1.0f,  1.0f, 0.0f} - cent, pod::Vector2f{0.0f, 0.0f}, c },
		#else
			{ pod::Vector3f{-1.0f,  1.0f, 0.0f}, pod::Vector2f{0.0f, 0.0f}, c, center },
			{ pod::Vector3f{-1.0f, -1.0f, 0.0f}, pod::Vector2f{0.0f, 1.0f}, c, center },
			{ pod::Vector3f{ 1.0f, -1.0f, 0.0f}, pod::Vector2f{1.0f, 1.0f}, c, center },
		
			{ pod::Vector3f{ 1.0f, -1.0f, 0.0f}, pod::Vector2f{1.0f, 1.0f}, c, center },
			{ pod::Vector3f{ 1.0f,  1.0f, 0.0f}, pod::Vector2f{1.0f, 0.0f}, c, center },
			{ pod::Vector3f{-1.0f,  1.0f, 0.0f}, pod::Vector2f{0.0f, 0.0f}, c, center },
		#endif
		});
		mesh.insertIndices<uint16_t>({
			0, 1, 2, 3, 4, 5
		});

		return mesh;
	}

	uf::Mesh& generateMesh( uf::Mesh& mesh, const pod::Vector4f& color = {1, 1, 1, 1}, const uf::stl::string& alignment = "center" ) {
		return ::generateMesh( mesh, color, ::parseAnchor( alignment ) * 2.0f - 1.0f );
	}
}

// YUCK
UF_OBJECT_REGISTER_BEGIN(ext::Gui)
//	UF_OBJECT_REGISTER_BEHAVIOR(uf::EntityBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(uf::ObjectBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(ext::GuiBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(ext::GuiGlyphBehavior)
UF_OBJECT_REGISTER_END()

UF_BEHAVIOR_REGISTER_CPP(ext::GuiBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::GuiBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void ext::GuiBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::GuiBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();

	auto& transform = this->getComponent<pod::Transform<>>();
	auto& mesh = this->getComponent<uf::Mesh>();

	auto& scene = uf::scene::getCurrentScene();
	
	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);

	// shown only while the player has control (a crosshair): not while the cursor is out, for a menu or the editor
	if ( metadataJson["with control"].as<bool>( false ) ) this->addHook( "window:Mouse.CursorVisibility", [&]( pod::payloads::windowMouseCursorVisibility& payload ){
		if ( !this->hasComponent<uf::Graphic>() ) return;
		auto& graphic = this->getComponent<uf::Graphic>();
		if ( graphic.process == !payload.mouse.visible ) return;
		graphic.process = !payload.mouse.visible;
		uf::renderer::states::rebuild = true;
	});

	this->addHook( "gui:Update.%UID%", [&](ext::payloads::GuiInitializationPayload& payload){
		auto& graphic = this->getComponent<uf::Graphic>();

		if ( ext::json::isNull(metadataJson["cull mode"]) ) metadataJson["cull mode"] = "back";

		// 
		graphic.descriptor.parse( metadataJson );

		// bind texture data
		if ( payload.image ) {
			if ( metadata.initialized ) {
				for ( auto& texture : graphic.material.textures ) texture.destroy();
				graphic.material.textures.clear();
			}

			auto& image = *payload.image;
	
			metadata.size = image.getDimensions();

			auto& texture = graphic.material.textures.emplace_back();
			texture.loadFromImage( image );

			if ( payload.free ) {
				delete payload.image;
				payload.image = {};
			}
		}

		// bind mesh data
		if ( payload.mesh ) {
			auto& mesh = *payload.mesh;

			uf::Mesh::Attribute positionAttribute;
			uf::Mesh::Attribute uvAttribute;
			for ( auto& attribute : mesh.vertex.attributes ) {
				if ( attribute.descriptor.name == "position" ) positionAttribute = attribute;
				if ( attribute.descriptor.name == "uv" ) uvAttribute = attribute;
			}

			if ( !metadata.initialized ) {
				graphic.initialize( metadata.renderMode );
				graphic.initializeMesh( mesh );

				struct {
					uf::stl::string vertex = uf::io::root+"/shaders/gui/base/vert.spv";
					uf::stl::string fragment = uf::io::root+"/shaders/gui/base/frag.spv";
				} filenames;
				uf::stl::string suffix = ""; {
					uf::stl::string _ = scene.getComponent<uf::Serializer>()["shaders"]["gui"]["suffix"].as<uf::stl::string>();
					if ( _ != "" ) suffix = _ + ".";
				}
				if ( metadataJson["shaders"]["vertex"].is<uf::stl::string>() ) filenames.vertex = metadataJson["shaders"]["vertex"].as<uf::stl::string>();
				if ( metadataJson["shaders"]["fragment"].is<uf::stl::string>() ) filenames.fragment = metadataJson["shaders"]["fragment"].as<uf::stl::string>();
				else if ( suffix != "" ) filenames.fragment = uf::io::root+"/shaders/gui/"+suffix+"base/frag.spv";

				graphic.material.initializeShaders({
					{filenames.vertex, uf::renderer::enums::Shader::VERTEX},
					{filenames.fragment, uf::renderer::enums::Shader::FRAGMENT},
				});
			#if UF_USE_VULKAN
				{
					auto& shader = graphic.material.getShader("vertex");
					struct SpecializationConstant {
						uint32_t passes = 6;
					};
					auto& specializationConstants = shader.specializationConstants.get<SpecializationConstant>();
					specializationConstants.passes = uf::renderer::settings::maxViews;
				}
			#endif
			} else {
				graphic.initializeMesh( mesh );
				graphic.update();
			}
			
			if ( payload.free ) {
				delete payload.mesh;
				payload.mesh = {};
			}
		}

		if ( metadata.space == "screen" ) {
			auto anchor = ::parseAnchor( metadata.anchor, metadata.pivot ) * 2.0f - 1.0f;
			transform.position.x += anchor.x;
			transform.position.y += anchor.y;
		}


		metadata.initialized = true;
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		if ( !uf::asset::isExpected( payload, uf::asset::Type::IMAGE ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );

		auto& image = uf::asset::get<uf::Image>( payload );

		// generate default mesh
		auto color = metadata.color; color[3] = 1.0f; // force opaque
		::generateMesh( mesh, color, metadata.alignment );

		{
			ext::payloads::GuiInitializationPayload payload;
			payload.image = &image;
			payload.mesh = &mesh;
			this->callHook("gui:Update.%UID%", payload);
		}
	});


	if ( metadata.clickable ) {
		this->addHook( "gui:ClickStart.%UID%", [&]( pod::payloads::windowMouseClick& payload ){
			uf::Serializer jsonPayload;
			this->callHook("gui:ClickStart.%UID%", jsonPayload);
		});
		this->addHook( "gui:ClickEnd.%UID%", [&]( pod::payloads::windowMouseClick& payload ){
			uf::Serializer jsonPayload;
			this->callHook("gui:ClickEnd.%UID%", jsonPayload);
		});
		this->addHook( "gui:Clicked.%UID%", [&](ext::json::Value& json){
			if ( ext::json::isNull( json ) ) return;

			pod::payloads::windowMouseClick payload;
			this->callHook("gui:Clicked.%UID%", payload);
		});
		this->addHook( "gui:Clicked.%UID%", [&](pod::payloads::windowMouseClick& payload){
			uf::Serializer jsonPayload;
			this->callHook("gui:Clicked.%UID%", jsonPayload);

			if ( ext::json::isObject( metadataJson["events"]["click"] ) ) {
				ext::json::Value event = metadataJson["events"]["click"];
				metadataJson["events"]["click"] = ext::json::array();
				metadataJson["events"]["click"][0] = event;
			} else if ( !ext::json::isArray( metadataJson["events"]["click"] ) ) {
				this->getParent().as<uf::Object>().callHook("gui:Clicked.%UID%", payload);
				return;
			}
			for ( int i = 0; i < metadataJson["events"]["click"].size(); ++i ) {
				ext::json::Value event = metadataJson["events"]["click"][i];
				ext::json::Value payload = event["payload"];
				if ( event["delay"].is<float>() ) {
					this->queueHook(event["name"].as<uf::stl::string>(), payload, event["delay"].as<float>());
				} else {
					this->callHook(event["name"].as<uf::stl::string>(), payload );
				}
			}
		});
	}
	if ( metadata.hoverable ) {

		this->addHook( "gui:HoverStart.%UID%", [&]( pod::payloads::windowMouseMoved& payload ){
			uf::Serializer jsonPayload;
			this->callHook("gui:HoverStart.%UID%", jsonPayload);
		});
		this->addHook( "gui:HoverEnd.%UID%", [&]( pod::payloads::windowMouseMoved& payload ){
			uf::Serializer jsonPayload;
			this->callHook("gui:HoverEnd.%UID%", jsonPayload);
		});
		this->addHook( "gui:Hovered.%UID%", [&](ext::json::Value& json){
			if ( ext::json::isNull( json ) ) return;

			pod::payloads::windowMouseMoved payload;
			this->callHook("gui:Hovered.%UID%", payload);
		});
		this->addHook( "gui:Hovered.%UID%", [&](pod::payloads::windowMouseMoved& payload){
			uf::Serializer jsonPayload;
			this->callHook("gui:Hovered.%UID%", jsonPayload);

			if ( ext::json::isObject( metadataJson["events"]["hover"] ) ) {
				ext::json::Value event = metadataJson["events"]["hover"];
				metadataJson["events"]["hover"] = ext::json::array();
				metadataJson["events"]["hover"][0] = event;
			} else if ( !ext::json::isArray( metadataJson["events"]["hover"] ) ) {
				this->getParent().as<uf::Object>().callHook("gui:Hovered.%UID%", payload);
				return;
			}
			for ( int i = 0; i < metadataJson["events"]["hover"].size(); ++i ) {
				ext::json::Value event = metadataJson["events"]["hover"][i];
				ext::json::Value payload = event["payload"];
				if ( event["delay"].is<float>() ) {
					this->queueHook(event["name"].as<uf::stl::string>(), payload, event["delay"].as<float>());
				} else {
					this->callHook(event["name"].as<uf::stl::string>(), payload );
				}
			}
		});
	}
	if ( metadata.clickable || metadata.hoverable ) ::addListener( self );
}
void ext::GuiBehavior::tick( uf::Object& self ) {
	if ( !this->hasComponent<uf::Graphic>() ) return;

	auto& transform = this->getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<ext::GuiBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	auto& mesh = this->getComponent<uf::Mesh>();
	auto& graphic = this->getComponent<uf::Graphic>();
	
	auto model = uf::matrix::identity();
	auto flatten = uf::transform::flatten( transform );
	
	auto& scene = uf::scene::getCurrentScene();
	auto& controller = scene.getController();
	auto& camera = controller.getComponent<uf::Camera>();

	if ( metadata.space == "screen" ) {
	#if UF_USE_OPENVR
		pod::Vector2ui guiSize = uf::renderer::device.window->getSize();
	#else
		pod::Vector2f guiSize = pod::Vector2f{ uf::renderer::settings::width, uf::renderer::settings::height };
	#endif
		pod::Vector2f scale = { 1, 1 };	

		if ( metadata.scaling == "fixed" || metadata.scaling == "fixed-x" ) scale.x = (float) metadata.size.x / guiSize.x;
		if ( metadata.scaling == "fixed" || metadata.scaling == "fixed-y" ) scale.y = (float) metadata.size.x / guiSize.y;

		if ( metadata.scaling == "relative" || metadata.scaling == "relative-x" ) scale.x = (float) guiSize.y / guiSize.x;
		if ( metadata.scaling == "relative" || metadata.scaling == "relative-y" ) scale.y = (float) guiSize.x / guiSize.y;
		
		flatten.scale.x *= scale.x;
		flatten.scale.y *= scale.y;
	}

	// bind UBO
	#if UF_USE_OPENGL
	{
		// "flip" the viewport because I can't be assed to do it within the rendermode
		if ( metadata.mode == 0 ) {
			flatten.scale.y = -flatten.scale.y;
			flatten.position.y = -flatten.position.y;
		}
		model = uf::transform::model( transform );
		auto& shader = graphic.material.getShader("vertex");
		pod::Uniform uniform;
		uniform.color = metadata.color;

		if ( metadata.mode == 1 ) {
			uniform.modelView = model; 
			uniform.projection = uf::matrix::identity();
		} else if ( metadata.mode == 2 ) {
			uniform.modelView = camera.getView() * uf::transform::model( transform );
			uniform.projection = camera.getProjection();
		} else if ( metadata.mode == 3 ) {
			uniform.modelView = 
				uf::matrix::translate( uf::matrix::identity(), flatten.position ) *
				uf::matrix::scale( uf::matrix::identity(), flatten.scale ) *
				uf::quaternion::matrix( flatten.orientation );
			uniform.projection = camera.getProjection();
		} else {
			uniform.modelView = 
				uf::matrix::translate( uf::matrix::identity(), flatten.position ) *
				uf::matrix::scale( uf::matrix::identity(), flatten.scale ) *
				uf::quaternion::matrix( flatten.orientation );
			uniform.projection = uf::matrix::identity();
		}

		shader.updateUniform( "UBO", (const void*) &uniform, sizeof(uniform) );
	}
	#else
	if ( graphic.material.hasShader("vertex") ) {
		auto& shader = graphic.material.getShader("vertex");
		if ( shader.hasUniform("UBO") ) {
			auto& uniformBuffer = shader.getUniformBuffer("UBO");

			UniformDescriptor<> uniforms{};

			for ( auto i = 0; i < uf::renderer::settings::maxViews; ++i ) {
				if ( metadata.mode == 1 ) {
					uniforms.matrices[i].model = uf::transform::model( transform ); 
				} else if ( metadata.mode == 2 ) {
					auto& scene = uf::scene::getCurrentScene();
					auto& controller = scene.getController();
					auto& camera = controller.getComponent<uf::Camera>();
					uniforms.matrices[i].model = camera.getProjection(i) * camera.getView(i) * uf::transform::model( transform );
				} else if ( metadata.mode == 3 ) {
					uniforms.matrices[i].model = 
						camera.getProjection(i) *
						uf::matrix::translate( uf::matrix::identity(), flatten.position ) *
						uf::matrix::scale( uf::matrix::identity(), flatten.scale ) *
						uf::quaternion::matrix( flatten.orientation );
				} else {
					uniforms.matrices[i].model = 
						uf::matrix::translate( uf::matrix::identity(), flatten.position ) *
						uf::matrix::scale( uf::matrix::identity(), flatten.scale ) *
						uf::quaternion::matrix( flatten.orientation );
				}
			}

			uniforms.gui = ::UniformDescriptor<>::Gui{
				.offset = metadata.uv,
				.color = metadata.color,

				.mode = 0, // metadata.shader,
				.depth = metadata.depth,
			};
			shader.updateBuffer( (const void*) &uniforms, sizeof(uniforms), uniformBuffer );

			model = uniforms.matrices[0].model;
		}
	}
	#endif

	// calculate bounding box
	{
		pod::Vector2f min = {  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max() };
		pod::Vector2f max = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };

		for ( const auto& view : mesh.buffer_views ) {
			auto posView	= view["position"];
			auto offView	= view.has("offset") ? view["offset"] : uf::Mesh::AttributeView{};
			for ( auto i = 0; i < view.vertex.count; ++i ) {
				auto pos = uf::mesh::fetchVertex( view, posView, i );
				auto off = offView.valid() ? uf::mesh::fetchVertexAttribute<pod::Vector2f>( view, offView, i ) : pod::Vector2f{};
				auto position = pod::Vector4f{ pos.x + off.x, pos.y + off.y, 0, 1 };

				auto translated = uf::matrix::multiply( model, position );
				min.x = std::min( min.x, translated.x );
				max.x = std::max( max.x, translated.x );
				
				min.y = std::min( min.y, translated.y );
				max.y = std::max( max.y, translated.y );
			}
		}
		
		metadata.boxMin.x = min.x;
		metadata.boxMin.y = min.y;
		metadata.boxMax.x = max.x;
		metadata.boxMax.y = max.y;
	}
}
void ext::GuiBehavior::render( uf::Object& self ){}
void ext::GuiBehavior::destroy( uf::Object& self ){ ::removeListener( self ); }
void ext::GuiBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	serializer["depth"] = /*this->*/depth;
	serializer["mode"] = /*this->*/mode;

	serializer["clickable"] = /*this->*/clickable;
	serializer["clicked"] = /*this->*/clicked;
	serializer["hoverable"] = /*this->*/hoverable;
	serializer["hovered"] = /*this->*/hovered;

	serializer["size"] = uf::vector::encode( /*this->*/size );
	serializer["uv"] = uf::vector::encode( /*this->*/uv );
	serializer["color"] = uf::vector::encode( /*this->*/color );

	serializer["renderMode"] = /*this->*/renderMode;
	serializer["scaling"] = /*this->*/scaling;
	//
	serializer["anchor"] = /*this->*/anchor;
	serializer["alignment"] = /*this->*/alignment;
	serializer["space"] = /*this->*/space;
	serializer["pivot"] = uf::vector::encode(/*this->*/pivot);

}
void ext::GuiBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	/*this->*/depth = serializer["depth"].as( /*this->*/depth );
	/*this->*/mode = serializer["mode"].as( /*this->*/mode );

	/*this->*/clickable = serializer["clickable"].as( /*this->*/clickable );
//	/*this->*/clicked = serializer["clicked"].as( /*this->*/clicked );
	/*this->*/hoverable = serializer["hoverable"].as( /*this->*/hoverable );
//	/*this->*/hovered = serializer["hovered"].as( /*this->*/hovered );

	/*this->*/size = uf::vector::decode( serializer["size"], /*this->*/size );
	/*this->*/uv = uf::vector::decode( serializer["uv"], /*this->*/uv );
	/*this->*/color = uf::vector::decode( serializer["color"], /*this->*/color );

	/*this->*/renderMode = serializer["renderMode"].as( /*this->*/renderMode );
	/*this->*/scaling = serializer["scaling"].as( /*this->*/scaling );
	
	/*this->*/anchor = serializer["anchor"].as( /*this->*/anchor );
	/*this->*/alignment = serializer["alignment"].as( /*this->*/alignment );
	/*this->*/space = serializer["space"].as( /*this->*/space );
	/*this->*/pivot = uf::vector::decode( serializer["pivot"], /*this->*/pivot );
	
}
#undef this

// yikes
#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_USERTYPE_AND_COMPONENT(ext::GuiBehavior::Metadata,
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::initialized),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::depth),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::mode),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::clickable),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::clicked),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::hoverable),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::hovered),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::size),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::uv),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::color),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::renderMode),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::scaling),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::boxMin),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::boxMax),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::anchor),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::alignment),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::space),
	UF_LUA_REGISTER_USERTYPE_MEMBER(ext::GuiBehavior::Metadata::pivot)
)