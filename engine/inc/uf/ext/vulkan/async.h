#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <functional>

namespace ext {
	namespace vulkan {
		// slow driver work goes to a worker, its result is handled on the poll() thread
		namespace async {
			typedef std::function<bool()> Work;
			typedef std::function<void( bool succeeded )> Done; // on the thread that polls

			UF_API void schedule( const void* owner, const uf::stl::string& name, Work work, Done done = Done() );
			UF_API void poll();
			UF_API bool wait( const void* owner, size_t milliseconds = ~size_t( 0 ) );
			UF_API void cancel( const void* owner );
			UF_API size_t pending( const void* owner = nullptr ); // queued or running, of `owner` or of all
			UF_API void shutdown();
		}
	}
}
