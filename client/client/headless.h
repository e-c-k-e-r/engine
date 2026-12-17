#pragma once

#include <uf/utils/math/vector.h>
#include <uf/engine/ext.h>
#include <uf/ext/lucid/lucid.h>

namespace client {
	namespace headless {
		// yuck
		inline bool active() {
			return uf::headless;
		}

		// agentic I/O is decoupled from the render mode: --io-socket drives a headful game too, and lucid's link a Dreamcast
		inline bool ioActive() {
			return uf::headless || uf::socketRequested || ext::lucid::linked;
		}

		inline constexpr pod::Vector2i defaultSize = { 1280, 720 };

		void configure();
		void tick();
		void terminate();
	}
}
