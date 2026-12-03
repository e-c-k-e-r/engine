#pragma once

#include <uf/config.h>
#include <functional>
#include <atomic>

#if UF_USE_IMGUI

namespace ext {
	namespace imgui {
		extern UF_API bool focused;
		extern UF_API bool capturingMouse; // the mouse is over one of imgui's windows (or dragging in one): what it does is not for the GUI that is under it
		extern UF_API std::atomic<int> menus; // the menus that show the console and the thread metrics that are open (an ImguiBehavior each): imgui runs while there is one, and not at all when there is none

		void initialize();
		void tick();
		void render();
		void terminate();
	}
}

#endif