#pragma once

#if UF_USE_FMT
	#if UF_ENV_DREAMCAST || UF_ENV_LINUX
		#define FMT_HEADER_ONLY
	#endif
	#include <fmt/core.h>
	#include <fmt/format.h>
	#include <fmt/chrono.h>
#endif
#include <uf/utils/memory/string.h>
#include <cstdint>


namespace uf {
#if UF_USE_FMT
	using namespace fmt;
#endif
	namespace io {
	//	void UF_API exception( const uf::stl::string& message );

		// what a UF_MSG_DEBUG_IN( Category, ... ) line belongs to. Each category is on or off at run time (config: engine.debug.log.<name>, console: `log <name> on|off`) and they all start on
		namespace category {
			enum : uint32_t {
				General = 1 << 0, 	// UF_MSG_DEBUG without a category, the timer traces and the tests' own reports
				Engine = 1 << 1, 	// start up, config, frame pacing, the instantiator
				Asset = 1 << 2, 	// asset loads and conversions, the model / map / audio-file loaders
				Graph = 1 << 3, 	// graph processing and saving
				Scene = 1 << 4, 	// scene behaviors: regions, baking, lights, the player, object payloads
				Render = 1 << 5, 	// the renderer, shaders, upscaling, VR
				Audio = 1 << 6,		// the audio backends
				Input = 1 << 7,		// controller state dumps
				Memory = 1 << 8,	// pools, garbage collection, leak reports
				Thread = 1 << 9,	// worker threads
			};
		}
		extern UF_API uint32_t debugCategories; // the categories that print, a plain word: it is read at every call site
		inline bool wanted( uint32_t category ) { return debugCategories & category; }
		size_t UF_API categoryCount();
		const char* UF_API categoryName( size_t index );
		bool UF_API setCategory( const uf::stl::string& name, bool on ); // "all" sets every one; false if the name is not a category
		uf::stl::string UF_API describeCategories(); // "name=on name=off ..." one per category
		uf::stl::string UF_API log( const uf::stl::string& category, const uf::stl::string& file, const uf::stl::string& function, size_t line, const uf::stl::string& message );
	}
}

namespace uf {
	template <typename... Args>
	inline uf::stl::string _fmt_format(fmt::format_string<Args...> fmt_str, Args&&... args) {
		fmt::memory_buffer buffer;
		fmt::format_to(std::back_inserter(buffer), fmt_str, std::forward<Args>(args)...);
		return uf::stl::string(buffer.data(), buffer.size());
	}
}