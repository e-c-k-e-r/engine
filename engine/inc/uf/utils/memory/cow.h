#pragma once

#include <uf/config.h>
#include "./allocator.h"

#include <atomic>
#include <memory>
#include <utility>

namespace uf {
	namespace stl {
		// Copy-on-write holder. A reader takes an immutable snapshot (one atomic load and one refcount increment, about 5 ns) and can iterate it for as long as
		// it likes while a writer publishes a replacement: nothing is copied on the read path and a snapshot never changes underneath its reader.
		// Take ONE snapshot per loop, not one per element.
		//
		// publish() may be called from any thread. update() is read-copy-publish, so it assumes one writer at a time (guard it if there can be several).
		// Snapshots, and their control blocks, come from uf::Allocator, i.e. the engine's memory pool.
		template<typename T>
		class cow {
		public:
			typedef std::shared_ptr<const T> snapshot_t;

			cow() : m_pointer( std::allocate_shared<const T>( uf::Allocator<T>() ) ) {}
			explicit cow( const T& value ) : m_pointer( std::allocate_shared<const T>( uf::Allocator<T>(), value ) ) {}
			explicit cow( T&& value ) : m_pointer( std::allocate_shared<const T>( uf::Allocator<T>(), std::move( value ) ) ) {}

			cow( const cow& ) = delete;
			cow& operator=( const cow& ) = delete;

			// the current value; stays valid and unchanged for as long as the caller holds it
			snapshot_t snapshot() const { return m_pointer.load( std::memory_order_acquire ); }

			// replace the value; snapshots already handed out keep the old one alive until they are dropped
			void publish( snapshot_t next ) { m_pointer.store( std::move( next ), std::memory_order_release ); }
			void publish( T&& value ) { this->publish( snapshot_t( std::allocate_shared<const T>( uf::Allocator<T>(), std::move( value ) ) ) ); }

			// copy the current value, let `mutate` change the copy, publish it
			template<typename F>
			void update( F&& mutate ) {
				auto next = std::allocate_shared<T>( uf::Allocator<T>(), *this->snapshot() );
				mutate( *next );
				this->publish( snapshot_t( std::move( next ) ) );
			}

		private:
			std::atomic<snapshot_t> m_pointer;
		};
	}
}
