#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <cstdint>

// In-engine profiler: scoped zones recorded into per-thread ring buffers, frame-time statistics, a Chrome-trace export. Driven over the io socket / stdin with the `profile` command:
//   profile start | stop | reset      record zones (off by default; a disabled zone costs one relaxed atomic load)
//   profile summary                   per zone: calls, total (inclusive) ms, mean, max, and mean ms per frame
//   profile counters                  counters (tasks dispatched, entities ticked, ...): total and per frame since `start`
//   profile allocations               allocations made through uf::allocator while recording, by the innermost zone open on the allocating thread: how many, how many KiB, per frame
//   profile frames                    frame-time percentiles and hitches (recorded whether or not zones are on)
//   profile dump [path]               Chrome trace JSON (chrome://tracing, ui.perfetto.dev), default profile_<frame>.json
// Zone names must be string literals (the pointer is stored, not the text).
namespace uf {
	namespace profile {
		extern UF_API bool enabled;

		uint64_t UF_API now(); // ns, steady clock
		void UF_API record( const char* name, uint64_t start, uint64_t end );
		const char* UF_API intern( const uf::stl::string& ); // a stable pointer for a runtime-built zone name
		void UF_API behavior( const void* function, uint64_t ns ); // one call of a behavior's tick took `ns`: accumulated per function (not a zone, there are thousands a tick), `profile behaviors`
		void UF_API behaviorName( const void* function, const char* name ); // what `profile behaviors` calls a key that is not a code address (a Lua closure); `name` is copied
		const char* UF_API enter( const char* name ); // makes `name` the innermost zone of this thread (returns the one it replaces; Zone does this)
		void UF_API leave( const char* previous );
		uint64_t UF_API allocations(); // how many allocations have been counted since `start` / `reset`, all threads (what a test measures a path with)
		void UF_API allocation( size_t bytes ); // called by the allocator while recording: counted against the innermost zone of the calling thread (no allocation of its own)
		void UF_API gpu( const char* name, double ms ); // a GPU duration measured by timestamp queries (recorded as a zone on the "gpu" track, ending now)
		void UF_API count( const char* name, int64_t amount = 1 ); // named counter (string literal), only counted while recording; `profile counters` shows total and per frame
		void UF_API frame(); // call once per frame: feeds `profile frames` and the per-frame averages in `summary`
		uf::stl::string UF_API command( const uf::stl::string& arguments );

		struct Zone {
			const char* name; uint64_t start; const char* parent = nullptr;
			explicit Zone( const char* name ) : name( name ), start( 0 ) { if ( enabled ) { parent = enter( name ); start = now(); } }
			~Zone() { if ( start ) { record( name, start, now() ); leave( parent ); } }
			Zone( const Zone& ) = delete; Zone& operator=( const Zone& ) = delete;
		};
	}
}

#define UF_PROFILE_CAT2(a, b) a##b
#define UF_PROFILE_CAT(a, b) UF_PROFILE_CAT2(a, b)
#define UF_PROFILE_ZONE(NAME) uf::profile::Zone UF_PROFILE_CAT(ufProfileZone, __LINE__)( NAME )
