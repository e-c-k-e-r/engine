#if UF_USE_IMGUI
#include <uf/ext/imgui/imgui.h>
#include <uf/utils/math/vector.h>
#include <imgui/imgui.h>
#include <imgui/imgui_stdlib.h>
#include <uf/spec/renderer/universal.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/window/payloads.h>
#include <uf/utils/window/window.h>
#include <uf/utils/io/inputs.h>
#include <uf/utils/io/file.h>
#include <uf/engine/gui/gui.h>

#if UF_USE_VULKAN
	#include <imgui/backends/imgui_impl_vulkan.h>
#endif
#if UF_USE_OPENGL
	#include <imgui/backends/imgui_impl_opengl2.h>
#endif

bool ext::imgui::focused = false;
bool ext::imgui::capturingMouse = false;
std::atomic<int> ext::imgui::menus{ 0 };

namespace {
#if UF_USE_VULKAN
	uf::renderer::RenderMode* boundRenderMode = NULL;
	VkRenderPass boundRenderPass = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
#endif
	bool initialized = false;
	bool drawn = false; // the last frame had a menu's panels in it
	const char typing = 0; // what has the keyboard while a text field does
	float builtAt = 0.0f; // the Gui scale its font and style were made at

	// the font made at the Gui scale (a TTF stays sharp; the built-in one is a 13 pixel bitmap), and the style's sizes with it
	void fonts() {
		const float scale = uf::gui::scale();
		ImGuiIO& io = ImGui::GetIO();
		io.Fonts->Clear();
		// read through the engine's files (a path of its own is not one fopen knows), the atlas owns the copy
		uf::stl::vector<uint8_t> bytes;
		ImFontConfig config;
		config.OversampleH = 2;
		if ( uf::io::readAsBuffer( bytes, uf::io::root + "/fonts/consola.ttf" ) && !bytes.empty() ) {
			void* data = IM_ALLOC( bytes.size() );
			memcpy( data, bytes.data(), bytes.size() );
			io.Fonts->AddFontFromMemoryTTF( data, (int) bytes.size(), std::round( 15.0f * scale ), &config );
		} else {
			config.SizePixels = std::round( 13.0f * scale );
			io.Fonts->AddFontDefault( &config );
		}
		ImGui::GetStyle() = ImGuiStyle();
		ImGui::StyleColorsDark();
		ImGui::GetStyle().ScaleAllSizes( scale );
		::builtAt = scale;
	}

	ImGuiKey keyOf( const uf::stl::string& name ) {
		static const uf::stl::unordered_map<uf::stl::string, ImGuiKey> keys = {
			{ "Enter", ImGuiKey_Enter }, { "BackSpace", ImGuiKey_Backspace }, { "Tab", ImGuiKey_Tab }, { "Escape", ImGuiKey_Escape }, { "Delete", ImGuiKey_Delete }, { "Insert", ImGuiKey_Insert },
			{ "Left", ImGuiKey_LeftArrow }, { "Right", ImGuiKey_RightArrow }, { "Up", ImGuiKey_UpArrow }, { "Down", ImGuiKey_DownArrow },
			{ "Home", ImGuiKey_Home }, { "End", ImGuiKey_End }, { "PageUp", ImGuiKey_PageUp }, { "PageDown", ImGuiKey_PageDown }, { "Space", ImGuiKey_Space }, { "space", ImGuiKey_Space },
		};
		if ( auto it = keys.find( name ); it != keys.end() ) return it->second;
		// letters for the shortcuts (X11 names them in lower case)
		if ( name.size() == 1 && std::isalpha( (unsigned char) name[0] ) ) return (ImGuiKey) ( ImGuiKey_A + ( std::toupper( (unsigned char) name[0] ) - 'A' ) );
		return ImGuiKey_None;
	}
	// the engine's input on every platform (the headless `mouse`, `key` and `type` too): the mouse polled, keys and text from the frame's events, unless something else has the keyboard (the console)
	void feed( ImGuiIO& io ) {
		if ( auto* window = uf::Window::get() ) { const auto at = window->getMousePosition(); io.AddMousePosEvent( (float) at.x, (float) at.y ); }
		io.AddMouseButtonEvent( ImGuiMouseButton_Left, uf::inputs::kbm::states::Mouse1 );
		io.AddMouseButtonEvent( ImGuiMouseButton_Right, uf::inputs::kbm::states::Mouse2 );
		io.AddMouseButtonEvent( ImGuiMouseButton_Middle, uf::inputs::kbm::states::Mouse3 );
		if ( uf::inputs::kbm::states::MouseWheel != 0 ) io.AddMouseWheelEvent( 0.0f, uf::inputs::kbm::states::MouseWheel / 120.0f ); // (a notch is 120)

		const void* owner = uf::inputs::focused();
		if ( owner && owner != &::typing ) return;
		if ( !owner ) {
			using namespace uf::inputs::kbm::states;
			io.AddKeyEvent( ImGuiKey_ModCtrl, LControl || RControl ); io.AddKeyEvent( ImGuiKey_ModShift, LShift || RShift ); io.AddKeyEvent( ImGuiKey_ModAlt, LAlt || RAlt );
		}
		for ( const auto& event : uf::inputs::events() ) {
			if ( event.type == uf::inputs::Event::TEXT ) { io.AddInputCharactersUTF8( event.text.c_str() ); continue; }
			io.AddKeyEvent( ImGuiKey_ModCtrl, event.ctrl ); io.AddKeyEvent( ImGuiKey_ModShift, event.shift ); io.AddKeyEvent( ImGuiKey_ModAlt, event.alt );
			if ( auto key = ::keyOf( event.text ); key != ImGuiKey_None ) io.AddKeyEvent( key, event.pressed );
		}
	}

	void initRenderer() {
#if UF_USE_VULKAN
		auto& renderMode = uf::renderer::getRenderMode("Gui", true);
		::boundRenderMode = &renderMode;
		::boundRenderPass = renderMode.renderTarget.renderPass;

		// create descriptor pool
		VkDescriptorPoolSize poolSizes[] = {
			{ VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
			{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
			{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
			{ VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
			{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
			{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
			{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
			{ VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 }
		};
		VkDescriptorPoolCreateInfo poolInfo = {};
		poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
		poolInfo.maxSets = 1000 * IM_ARRAYSIZE(poolSizes);
		poolInfo.poolSizeCount = (uint32_t)IM_ARRAYSIZE(poolSizes);
		poolInfo.pPoolSizes = poolSizes;
		VK_CHECK_RESULT(vkCreateDescriptorPool(uf::renderer::device, &poolInfo, NULL, &descriptorPool));

		// initialize ImGui vulkan backend
		ImGui_ImplVulkan_InitInfo imguiInitInfo = {};
		imguiInitInfo.Instance = uf::renderer::device.instance;
		imguiInitInfo.PhysicalDevice = uf::renderer::device.physicalDevice;
		imguiInitInfo.Device = uf::renderer::device.logicalDevice;
		imguiInitInfo.QueueFamily = uf::renderer::device.queueFamilyIndices.graphics;
		imguiInitInfo.Queue = uf::renderer::device.getQueue(uf::renderer::QueueEnum::GRAPHICS);
		imguiInitInfo.PipelineCache = uf::renderer::device.pipelineCache;
		imguiInitInfo.DescriptorPool = descriptorPool;
		imguiInitInfo.Subpass = 0;
		imguiInitInfo.MinImageCount = uf::renderer::swapchain.buffers;
		imguiInitInfo.ImageCount = uf::renderer::swapchain.buffers;
		imguiInitInfo.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
		imguiInitInfo.Allocator = nullptr;
		// (what the backend's own calls say: it was told to say nothing, and without validation layers nothing else does)
		imguiInitInfo.CheckVkResultFn = []( VkResult result ) { if ( result != VK_SUCCESS ) UF_MSG_ERROR( "ImGui Vulkan backend: {}", uf::renderer::errorString( result ) ); };
		ImGui_ImplVulkan_Init(&imguiInitInfo, renderMode.renderTarget.renderPass);

		// upload fonts: the staging buffer is destroyed as soon as the upload is done, so the upload has to be done when it is destroyed. A command buffer is not waited for unless it is fetched as immediate
		// (the default is not to: it is submitted and its fence is looked at later), and the buffer was freed under the copy that was still to run, which a driver that is strict about it (NVIDIA's) answers with a lost device
		auto commandBuffer = uf::renderer::device.fetchCommandBuffer(uf::renderer::QueueEnum::GRAPHICS, true);
		ImGui_ImplVulkan_CreateFontsTexture(commandBuffer.handle);
		uf::renderer::device.flushCommandBuffer(commandBuffer);
		ImGui_ImplVulkan_DestroyFontUploadObjects();

		// bind render callback
		renderMode.bindCallback(0, [&]( VkCommandBuffer cb, size_t _ ) {
			ImDrawData* drawData = ImGui::GetDrawData();
			if (drawData) ImGui_ImplVulkan_RenderDrawData(drawData, cb);
		});

#elif UF_USE_OPENGL
		ImGui_ImplOpenGL2_Init();
#endif
	}

	void newFrameRenderer() {
#if UF_USE_VULKAN
		auto& renderMode = uf::renderer::getRenderMode("Gui", true);
		renderMode.rerecord = true;
		ImGui_ImplVulkan_NewFrame();
#elif UF_USE_OPENGL
		ImGui_ImplOpenGL2_NewFrame();
#endif
	}

	void shutdownRenderer() {
#if UF_USE_VULKAN
		ImGui_ImplVulkan_Shutdown();
		if ( descriptorPool != VK_NULL_HANDLE ) {
			vkDestroyDescriptorPool(uf::renderer::device, descriptorPool, nullptr);
			descriptorPool = VK_NULL_HANDLE;
		}
#elif UF_USE_OPENGL
		ImGui_ImplOpenGL2_Shutdown();
#endif
	}
}

void ext::imgui::initialize() {
#if UF_USE_VULKAN
	if ( !uf::renderer::hasRenderMode("Gui", true) ) return;
#endif

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
	io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
	io.DisplaySize = ImVec2((float) uf::renderer::settings::width, (float) uf::renderer::settings::height);
	io.MouseDrawCursor = false;
	io.IniFilename = nullptr;
	io.BackendPlatformName = "uf"; // (fed by feed(), from the engine's input)

	::fonts();
	::initRenderer();

	::initialized = true;
}

void ext::imgui::tick() {
	// the console and the thread metrics are in a menu (the start menu, the pause menu) and nowhere else: with none open there is no frame, no GUI commands to re-record (which waits for the GPU, every frame) and
	// imgui is not even started; the frame after the last one that had panels in it is one with none, which is what takes them off the screen
	const bool open = ext::imgui::menus.load() > 0;
	if ( !open && !::drawn ) { ext::imgui::focused = false; ext::imgui::capturingMouse = false; if ( uf::inputs::focused() == &::typing ) uf::inputs::release( &::typing ); return; }

	if ( !::initialized ) ext::imgui::initialize();
	if ( !::initialized ) return;
	// no GUI render mode found
	if ( !uf::renderer::hasRenderMode("Gui", true) ) return;
	auto& renderMode = uf::renderer::getRenderMode("Gui", true);

	// check if rendermode changed
#if UF_USE_VULKAN
	// (a render mode that was destroyed and made again can be where the old one was and have the render pass that one had, and what imgui had bound to the old one is not on it: the callback that draws is, which a new one never has)
	// (or the Gui scale changed: the font is made again, and its texture)
	if ( ::boundRenderMode != &renderMode || ::boundRenderPass != renderMode.renderTarget.renderPass || renderMode.commandBufferCallbacks.find( 0 ) == renderMode.commandBufferCallbacks.end() || ::builtAt != uf::gui::scale() ) {
		uf::renderer::synchronize(); // (the pipeline and the buffers it is about to destroy are in command buffers that may be executing)
		::shutdownRenderer();
		if ( ::builtAt != uf::gui::scale() ) ::fonts();
		::initRenderer();
	}
#endif

	ImGuiIO& io = ImGui::GetIO();
	io.DeltaTime = uf::time::delta > 0 ? uf::time::delta : 1.0f / 60.0f;
	// laid out in the window's pixels, where the mouse is, and scaled to the render target by the framebuffer scale (the Vulkan backend puts it in its viewport and clip rectangles) when the renderer is told another size
	io.DisplaySize = ImVec2( (float) uf::renderer::settings::width, (float) uf::renderer::settings::height );
	if ( auto* window = uf::Window::get() ) { const auto size = window->getSize(); if ( size.x > 0 && size.y > 0 ) io.DisplaySize = ImVec2( (float) size.x, (float) size.y ); }
	io.DisplayFramebufferScale = ImVec2( (float) uf::renderer::settings::width / io.DisplaySize.x, (float) uf::renderer::settings::height / io.DisplaySize.y );
	if ( open ) ::feed( io );

	::newFrameRenderer();
	ImGui::NewFrame();

	if ( open ) uf::hooks.call("gui:IMGUI.tick");

	ImGui::Render();
	::drawn = open;

	ext::imgui::focused = open && ( io.WantCaptureKeyboard || io.WantCaptureMouse );
	ext::imgui::capturingMouse = open && io.WantCaptureMouse;
	// a text field has the keyboard (and not the mouse, which clicks out of it)
	const void* owner = uf::inputs::focused();
	if ( open && io.WantTextInput ) { if ( !owner ) uf::inputs::focus( &::typing, false ); }
	else if ( owner == &::typing ) uf::inputs::release( &::typing );
}

void ext::imgui::render() {
	if (!::initialized) return;

#if UF_USE_OPENGL
	auto renderMode = uf::renderer::getCurrentRenderMode();
	if ( !renderMode || renderMode->getName() != "Gui" ) return;

	ImDrawData* data = ImGui::GetDrawData();
	if (data) ImGui_ImplOpenGL2_RenderDrawData(data);
#endif
}

void ext::imgui::terminate() {
	if (!::initialized) return;

	uf::renderer::synchronize(); // (as when it is made again: what it destroys is in command buffers that may be executing)
	::shutdownRenderer();
	ImGui::DestroyContext();

	::initialized = false;
}
#endif
