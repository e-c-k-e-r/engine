#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <functional>

namespace ext {
	namespace vulkan {
		// Work that is a driver's or the GPU's to wait on and not the main thread's (the compile of a pipeline is seconds of a driver that has no cache of it, and gigabytes): it is given to a worker, and what is to be done
		// with its result is done on the thread that calls poll(), the renderer's, at a point that is safe to touch what it was for. `owner` is what the work reads, a render mode whose blitter it is: what is destroyed
		// cancels its own and waits for the ones that are running (cancel), and not for everyone's
		namespace async {
			typedef std::function<bool()> Work; // (on a worker: whether it was made, which `done` is told: the engine has no exceptions)
			typedef std::function<void( bool succeeded )> Done; // (on the thread that polls)

			UF_API void schedule( const void* owner, const uf::stl::string& name, Work work, Done done = Done() );
			UF_API void poll(); // the `done` of what has finished, once a frame
			UF_API bool wait( const void* owner, size_t milliseconds = ~size_t( 0 ) ); // until what is scheduled for `owner` is not queued or running; whether it is, after the time
			UF_API void cancel( const void* owner ); // what has not started is dropped, what is running is waited for, and none of `owner`'s `done` is run
			UF_API size_t pending( const void* owner = nullptr ); // queued or running, of `owner` or of all
			UF_API void shutdown(); // the workers are joined (they start again when there is more)
		}
	}
}
