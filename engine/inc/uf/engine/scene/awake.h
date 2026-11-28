#pragma once

#include <uf/config.h>
#include <uf/utils/component/component.h>
#include <uf/utils/memory/vector.h>

#include <algorithm>

namespace uf {
	namespace scene {
		// The entities that may have a tick to run. The scene used to ask every entity every frame whether its behaviors were asleep: a read of the entity for each of them, which
		// is a cache miss on an SH4 (a lot more than the compare costs). An entity whose behaviors all sleep is parked here instead and is not visited at all until something
		// wake()s it; a wake() of a parked entity queues it (on the queue of the Awake that parked it) and drain() puts it back on the list.
		// Not thread safe: reset(), drain() and park() are the scheduler's (the thread that runs the scene tick); wake() may be called from any thread. It has to outlive the
		// entities it parks (a wake() of one pushes to its queue).
		class UF_API Awake {
		public:
			typedef uf::Component::WakeToken token_t;
		protected:
			uf::stl::vector<const token_t*> m_tokens; // entry i's token (entries are numbered in the order their ticks run)
			uf::stl::vector<uint32_t> m_list;         // the entries that may have a tick to run, ascending
			uf::stl::vector<uint32_t> m_added;        // (scratch)
			uf::stl::vector<uint32_t> m_merged;
			uf::stl::vector<const token_t*> m_woken;
			uf::Component::WakeQueue m_queue;
		public:
			// starts over with these entries, all awake; what had been woken is forgotten (it is on the list already)
			void reset( const uf::stl::vector<const token_t*>& tokens );
			// puts back the entries that were woken since the last call
			void drain();
			// takes off the list, and parks, the entries `asleep( entry )` says have nothing to do
			template<typename F> void park( F&& asleep ) {
				size_t keep = 0;
				for ( size_t n = 0; n < m_list.size(); ++n ) {
					const uint32_t entry = m_list[n];
					if ( asleep( entry ) ) {
						const token_t* token = m_tokens[entry];
						token->parkedIn.store( &m_queue, std::memory_order_seq_cst );
						// a wake() between the check and the store did not see `parkedIn` and will not queue the entity: look again, it is on the list until this passes
						if ( asleep( entry ) ) continue;
						token->parkedIn.store( NULL, std::memory_order_seq_cst );
					}
					m_list[keep++] = entry;
				}
				m_list.resize( keep );
			}
			const uf::stl::vector<uint32_t>& entries() const { return m_list; }
			size_t size() const { return m_tokens.size(); }
		};
	}
}
