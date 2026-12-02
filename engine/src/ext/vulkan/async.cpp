#include <uf/config.h>
#if UF_USE_VULKAN

#include <uf/ext/vulkan/async.h>
#include <uf/ext/vulkan/vulkan.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {
	struct Task {
		const void* owner = nullptr;
		uf::stl::string name;
		ext::vulkan::async::Work work;
		ext::vulkan::async::Done done;
		bool succeeded = true;
	};

	// (two at a time: what is waited on is a driver's compile, which is one thread of its own for each pipeline)
	constexpr size_t WORKERS = 2;

	std::mutex mutex;
	std::condition_variable wakeWorkers, changed;
	std::deque<std::shared_ptr<Task>> queued;
	std::vector<std::shared_ptr<Task>> running, finished;
	std::vector<std::thread> workers;
	bool stopping = false;

	void work() {
		std::unique_lock<std::mutex> lock( mutex );
		while ( true ) {
			wakeWorkers.wait( lock, []{ return stopping || !queued.empty(); } );
			if ( queued.empty() ) {
				if ( stopping ) return;
				continue;
			}
			auto task = queued.front();
			queued.pop_front();
			running.emplace_back( task );
			lock.unlock();

			task->succeeded = task->work();
			if ( !task->succeeded ) UF_MSG_ERROR("async task {} failed", task->name);
			task->work = {}; // (what it captured is let go of here, on the worker)

			lock.lock();
			running.erase( std::remove( running.begin(), running.end(), task ), running.end() );
			finished.emplace_back( task );
			changed.notify_all();
		}
	}

	bool pendingFor( const void* owner ) { // (with the lock)
		for ( auto& task : queued ) if ( !owner || task->owner == owner ) return true;
		for ( auto& task : running ) if ( !owner || task->owner == owner ) return true;
		return false;
	}
}

void ext::vulkan::async::schedule( const void* owner, const uf::stl::string& name, Work work, Done done ) {
	auto task = std::make_shared<Task>();
	task->owner = owner;
	task->name = name;
	task->work = std::move( work );
	task->done = std::move( done );
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		stopping = false;
		while ( workers.size() < WORKERS ) workers.emplace_back( &::work );
		queued.emplace_back( std::move( task ) );
	}
	wakeWorkers.notify_one();
}

void ext::vulkan::async::poll() {
	std::vector<std::shared_ptr<Task>> ready;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		if ( finished.empty() ) return;
		ready.swap( finished );
	}
	for ( auto& task : ready ) if ( task->done ) task->done( task->succeeded );
}

bool ext::vulkan::async::wait( const void* owner, size_t milliseconds ) {
	std::unique_lock<std::mutex> lock( ::mutex );
	const auto idle = [&]{ return !pendingFor( owner ); };
	if ( milliseconds == ~size_t( 0 ) ) {
		changed.wait( lock, idle );
		return true;
	}
	return changed.wait_for( lock, std::chrono::milliseconds( milliseconds ), idle );
}

void ext::vulkan::async::cancel( const void* owner ) {
	std::unique_lock<std::mutex> lock( ::mutex );
	queued.erase( std::remove_if( queued.begin(), queued.end(), [&]( const std::shared_ptr<Task>& task ){ return task->owner == owner; } ), queued.end() );
	changed.wait( lock, [&]{ return std::none_of( running.begin(), running.end(), [&]( const std::shared_ptr<Task>& task ){ return task->owner == owner; } ); } );
	finished.erase( std::remove_if( finished.begin(), finished.end(), [&]( const std::shared_ptr<Task>& task ){ return task->owner == owner; } ), finished.end() );
}

size_t ext::vulkan::async::pending( const void* owner ) {
	std::lock_guard<std::mutex> lock( ::mutex );
	size_t count = 0;
	for ( auto& task : queued ) if ( !owner || task->owner == owner ) ++count;
	for ( auto& task : running ) if ( !owner || task->owner == owner ) ++count;
	return count;
}

void ext::vulkan::async::shutdown() {
	std::vector<std::thread> joining;
	{
		std::lock_guard<std::mutex> lock( ::mutex );
		stopping = true;
		queued.clear();
		joining.swap( workers );
	}
	wakeWorkers.notify_all();
	for ( auto& worker : joining ) if ( worker.joinable() ) worker.join();
	std::lock_guard<std::mutex> lock( ::mutex );
	finished.clear();
	stopping = false;
}

#endif
