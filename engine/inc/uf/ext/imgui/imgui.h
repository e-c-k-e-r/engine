#pragma once

#include <uf/config.h>
#include <functional>
#include <atomic>

#if UF_USE_IMGUI

namespace ext {
	namespace imgui {
		extern UF_API bool focused;
		extern UF_API bool capturingMouse;
		extern UF_API std::atomic<int> menus;

		void initialize();
		void tick();
		void render();
		void terminate();
	}
}

#endif