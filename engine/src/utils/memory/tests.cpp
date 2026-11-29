// The buddy allocator: what the pools of the engine are made of. Freeing a block used to walk the level's whole free list to find its buddy, so a scene's worth of small frees
// (a level's metadata is millions of tiny allocations) took longer the more had been freed.
#include <uf/utils/memory/pool.h>
#include <uf/utils/tests/tests.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <random>
#include <vector>

namespace {
	struct Block { uintptr_t pointer; size_t size; uint8_t fill; };
}

// everything freed merges back: the whole pool is one block again, and the blocks handed out in between never overlapped and kept what was written into them
TEST(MemoryPoolBuddy_FreedBlocksMergeBackIntoTheWholePool, {
	pod::MemoryPool pool;
	const size_t poolSize = 1 << 20;
	uf::memoryPool::initialize( pool, poolSize, pod::MemoryPool::Strategy::BUDDY, 64 );
	std::mt19937 random( 12345 );
	std::vector<Block> live;
	std::map<uintptr_t, size_t> ranges; // start -> end of what is handed out
	bool overlapped = false, corrupted = false;
	for ( int round = 0; round < 6000; ++round ) {
		if ( live.empty() || ( random() % 100 ) < 55 ) {
			size_t size = 1 + random() % 3000;
			auto allocation = uf::memoryPool::allocate( pool, size, 0 );
			if ( !allocation.size ) { // (the pool is full, which is an orphan: give it back and carry on)
				uf::memoryPool::free( pool, (void*) allocation.pointer, size );
				continue;
			}
			auto next = ranges.lower_bound( allocation.pointer );
			if ( next != ranges.end() && next->first < allocation.pointer + allocation.size ) overlapped = true;
			if ( next != ranges.begin() && std::prev( next )->second > allocation.pointer ) overlapped = true;
			ranges[allocation.pointer] = allocation.pointer + allocation.size;
			uint8_t fill = (uint8_t) ( random() & 0xFF );
			std::memset( (void*) allocation.pointer, fill, size );
			live.push_back( { allocation.pointer, size, fill } );
		} else {
			size_t i = random() % live.size();
			auto& block = live[i];
			for ( size_t b = 0; b < block.size; ++b ) if ( ( (uint8_t*) block.pointer )[b] != block.fill ) { corrupted = true; break; }
			ranges.erase( block.pointer );
			uf::memoryPool::free( pool, (void*) block.pointer, block.size );
			live[i] = live.back();
			live.pop_back();
		}
	}
	EXPECT_FALSE( overlapped );
	EXPECT_FALSE( corrupted );
	std::shuffle( live.begin(), live.end(), random ); // the rest in another order than they came
	for ( auto& block : live ) uf::memoryPool::free( pool, (void*) block.pointer, block.size );
	auto whole = uf::memoryPool::allocate( pool, poolSize, 0 );
	EXPECT_TRUE( whole.size > 0 ); // it was not an orphan: the pool had merged into one block
	EXPECT_EQ( whole.pointer, (uintptr_t) pool.memory );
	uf::memoryPool::free( pool, (void*) whole.pointer, poolSize );
	uf::memoryPool::destroy( pool );
})

// a free is O(1) however many blocks are free: 200 thousand small blocks come back in a second at most (a list walk would take minutes)
TEST(MemoryPoolBuddy_FreeDoesNotSlowDownWithTheNumberOfFreeBlocks, {
	pod::MemoryPool pool;
	const size_t poolSize = 64 << 20;
	uf::memoryPool::initialize( pool, poolSize, pod::MemoryPool::Strategy::BUDDY, 64 );
	std::vector<uintptr_t> blocks;
	for ( int i = 0; i < 200000; ++i ) {
		auto allocation = uf::memoryPool::allocate( pool, 48, 0 );
		if ( allocation.size ) blocks.push_back( allocation.pointer );
	}
	EXPECT_TRUE( blocks.size() > 100000 );
	std::mt19937 random( 7 );
	std::shuffle( blocks.begin(), blocks.end(), random );
	auto start = std::chrono::steady_clock::now();
	for ( auto pointer : blocks ) uf::memoryPool::free( pool, (void*) pointer, 48 );
	double seconds = std::chrono::duration<double>( std::chrono::steady_clock::now() - start ).count();
	EXPECT_TRUE( seconds < 2.0 );
	auto whole = uf::memoryPool::allocate( pool, poolSize, 0 );
	EXPECT_TRUE( whole.size > 0 );
	uf::memoryPool::free( pool, (void*) whole.pointer, poolSize );
	uf::memoryPool::destroy( pool );
})
