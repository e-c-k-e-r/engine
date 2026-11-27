#include <uf/utils/debug/profile.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/time/time.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#if defined(__linux__)
	#include <pthread.h>
#endif

bool uf::profile::enabled = false;

namespace {
	struct Event { const char* name; uint64_t start, end; };

	// one per thread that ever recorded a zone; never freed (a few hundred KB each), so a dump can't race a thread exiting
	struct Buffer {
		static constexpr size_t capacity = 1 << 14;
		std::mutex mutex; // the owning thread is the only writer; this only orders it against summary/dump/reset
		std::vector<Event> events = std::vector<Event>( capacity );
		size_t head = 0; // total events ever written
		int id = 0;
		std::string name;
	};
	std::mutex buffersMutex;
	std::vector<Buffer*> buffers;

	Buffer& local() {
		thread_local Buffer* buffer = nullptr;
		if ( !buffer ) {
			buffer = new Buffer;
			std::lock_guard<std::mutex> lock( buffersMutex );
			buffer->id = (int) buffers.size();
			buffer->name = "thread " + std::to_string( buffer->id );
		#if defined(__linux__)
			char name[32] = {};
			if ( pthread_getname_np( pthread_self(), name, sizeof(name) ) == 0 && name[0] ) buffer->name = name;
		#endif
			buffers.push_back( buffer );
		}
		return *buffer;
	}

	// zones in time order per thread, oldest first
	template<typename F> void forEachEvent( F&& fun ) {
		std::lock_guard<std::mutex> lock( buffersMutex );
		for ( auto* b : buffers ) {
			std::lock_guard<std::mutex> inner( b->mutex );
			size_t count = std::min( b->head, Buffer::capacity );
			for ( size_t i = b->head - count; i < b->head; ++i ) fun( *b, b->events[i % Buffer::capacity] );
		}
	}

	// frame timing
	constexpr size_t frameCapacity = 1 << 12;
	std::mutex frameMutex;
	std::vector<double> frameTimes( frameCapacity ); // ms
	size_t frameHead = 0;
	uint64_t lastFrame = 0;
	uint64_t zonesSinceFrames = 0; // frames counted since `start`/`reset`, for per-frame averages
	size_t framesWhileEnabled = 0;

	std::string json( const char* s ) {
		std::string out;
		for ( ; *s; ++s ) { if ( *s == '"' || *s == '\\' ) out += '\\'; out += *s; }
		return out;
	}
}

uint64_t uf::profile::now() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

void uf::profile::record( const char* name, uint64_t start, uint64_t end ) {
	auto& b = local();
	std::lock_guard<std::mutex> lock( b.mutex );
	b.events[b.head++ % Buffer::capacity] = { name, start, end };
}

const char* uf::profile::intern( const uf::stl::string& name ) {
	static std::mutex mutex; static std::map<std::string, std::unique_ptr<std::string>> names;
	std::lock_guard<std::mutex> lock( mutex );
	auto& slot = names[name.c_str()];
	if ( !slot ) slot = std::make_unique<std::string>( name.c_str() );
	return slot->c_str();
}

void uf::profile::gpu( const char* name, double ms ) {
	if ( !enabled ) return;
	// results arrive a frame or two late, so the placement on the track is approximate; the durations are exact
	static Buffer* track = [] { auto* b = new Buffer; std::lock_guard<std::mutex> lock( buffersMutex ); b->id = (int) buffers.size(); b->name = "gpu"; buffers.push_back( b ); return b; }();
	uint64_t end = now(), dur = (uint64_t)( ms * 1e6 );
	std::lock_guard<std::mutex> lock( track->mutex );
	track->events[track->head++ % Buffer::capacity] = { name, end - dur, end };
}

namespace {
	std::mutex counterMutex;
	std::map<std::string, int64_t> counters; // keyed by text so the same literal in two translation units is one counter
}
void uf::profile::count( const char* name, int64_t amount ) {
	if ( !enabled ) return;
	// tiny critical section; counters are for per-frame quantities (tasks, entities), not per-element hot loops
	std::lock_guard<std::mutex> lock( counterMutex );
	counters[name] += amount;
}

void uf::profile::frame() {
	uint64_t t = now();
	std::lock_guard<std::mutex> lock( frameMutex );
	if ( lastFrame ) frameTimes[frameHead++ % frameCapacity] = ( t - lastFrame ) / 1e6;
	lastFrame = t;
	if ( enabled ) ++framesWhileEnabled;
}

namespace {
	std::string summary() {
		struct Row { uint64_t calls = 0; double total = 0, max = 0; };
		std::map<std::string, Row> rows;
		forEachEvent([&]( Buffer&, const Event& e ) {
			double ms = ( e.end - e.start ) / 1e6;
			auto& r = rows[e.name]; ++r.calls; r.total += ms; r.max = std::max( r.max, ms );
		});
		size_t frames; { std::lock_guard<std::mutex> lock( frameMutex ); frames = framesWhileEnabled; }
		std::vector<std::pair<std::string, Row>> sorted( rows.begin(), rows.end() );
		std::sort( sorted.begin(), sorted.end(), []( auto& a, auto& b ) { return a.second.total > b.second.total; } );
		std::string out = fmt::format( "{} zones, {} frames while recording (ring buffers hold the last {} zones per thread; totals are inclusive of nested zones)\n", sorted.size(), frames, Buffer::capacity );
		out += fmt::format( "{:<36} {:>8} {:>10} {:>9} {:>9} {:>10}\n", "zone", "calls", "total ms", "mean ms", "max ms", "ms/frame" );
		for ( auto& [name, r] : sorted ) out += fmt::format( "{:<36} {:>8} {:>10.2f} {:>9.4f} {:>9.3f} {:>10.4f}\n", name, r.calls, r.total, r.total / r.calls, r.max, frames ? r.total / frames : 0.0 );
		return out;
	}

	std::string counterReport() {
		size_t frames; { std::lock_guard<std::mutex> lock( frameMutex ); frames = framesWhileEnabled; }
		std::lock_guard<std::mutex> lock( counterMutex );
		std::string out = fmt::format( "{} counters over {} frames\n{:<36} {:>12} {:>12}\n", counters.size(), frames, "counter", "total", "per frame" );
		for ( auto& [name, total] : counters ) out += fmt::format( "{:<36} {:>12} {:>12.2f}\n", name, total, frames ? (double) total / frames : 0.0 );
		return out;
	}

	std::string frames() {
		std::vector<double> v;
		{ std::lock_guard<std::mutex> lock( frameMutex ); v.assign( frameTimes.begin(), frameTimes.begin() + std::min( frameHead, frameCapacity ) ); }
		if ( v.empty() ) return "no frames recorded yet";
		std::vector<double> s = v; std::sort( s.begin(), s.end() );
		auto pct = [&]( double p ) { return s[std::min( s.size() - 1, (size_t)( p * s.size() ) )]; };
		double mean = 0; for ( double x : v ) mean += x; mean /= v.size();
		size_t hitches = 0; for ( double x : v ) if ( x > 2 * pct( 0.5 ) ) ++hitches;
		return fmt::format( "frames={} (last {}) mean={:.3f}ms p50={:.3f} p95={:.3f} p99={:.3f} max={:.3f} hitches(>2x median)={}", v.size(), frameCapacity, mean, pct( 0.5 ), pct( 0.95 ), pct( 0.99 ), s.back(), hitches );
	}

	std::string dump( std::string path ) {
		if ( path.empty() ) path = fmt::format( "profile_{}.json", uf::time::frame );
		FILE* f = fopen( path.c_str(), "wb" );
		if ( !f ) return "error: cannot open " + path;
		uint64_t origin = ~0ull; size_t count = 0;
		forEachEvent([&]( Buffer&, const Event& e ) { origin = std::min( origin, e.start ); ++count; });
		fputs( "{\"traceEvents\":[\n", f );
		bool first = true;
		{
			std::lock_guard<std::mutex> lock( buffersMutex );
			for ( auto* b : buffers ) { fprintf( f, "%s{\"ph\":\"M\",\"pid\":1,\"tid\":%d,\"name\":\"thread_name\",\"args\":{\"name\":\"%s\"}}", first ? "" : ",\n", b->id, json( b->name.c_str() ).c_str() ); first = false; }
		}
		forEachEvent([&]( Buffer& b, const Event& e ) {
			fprintf( f, ",\n{\"ph\":\"X\",\"pid\":1,\"tid\":%d,\"name\":\"%s\",\"ts\":%.3f,\"dur\":%.3f}", b.id, json( e.name ).c_str(), ( e.start - origin ) / 1e3, ( e.end - e.start ) / 1e3 );
		});
		fputs( "\n]}\n", f );
		fclose( f );
		return fmt::format( "wrote {} zones to {}", count, path );
	}

	void reset() {
		{ std::lock_guard<std::mutex> lock( buffersMutex ); for ( auto* b : buffers ) { std::lock_guard<std::mutex> inner( b->mutex ); b->head = 0; } }
		{ std::lock_guard<std::mutex> lock( counterMutex ); counters.clear(); }
		std::lock_guard<std::mutex> lock( frameMutex ); framesWhileEnabled = 0;
	}
}

uf::stl::string uf::profile::command( const uf::stl::string& arguments ) {
	std::string a( arguments.c_str() );
	std::string verb = a.substr( 0, a.find( ' ' ) ), rest = a.find( ' ' ) == std::string::npos ? "" : a.substr( a.find( ' ' ) + 1 );
	if ( verb == "start" ) { reset(); enabled = true; return "profiling on"; }
	if ( verb == "stop" ) { enabled = false; return "profiling off"; }
	if ( verb == "reset" ) { reset(); return "cleared"; }
	if ( verb == "summary" ) return summary().c_str();
	if ( verb == "counters" ) return counterReport().c_str();
	if ( verb == "frames" ) return frames().c_str();
	if ( verb == "dump" ) return dump( rest ).c_str();
	return "usage: profile start | stop | reset | summary | counters | frames | dump [path]";
}
