#pragma once

#include <atomic>
#include <mutex>

#include <uf/config.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/utils/io/iostream.h>

#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>
#include <typeinfo>

#define UF_COMPONENT_POINTERED_USERDATA 1 //

namespace pod {
	struct UF_API Component {
		typedef TYPE_HASH_T id_t;
		typedef uf::stl::unordered_map<pod::Component::id_t, pod::Component> container_t;

	#if UF_COMPONENT_POINTERED_USERDATA
		typedef pod::PointeredUserdata userdata_t;
	#else
		typedef pod::Userdata* userdata_t;
	#endif

		pod::Component::id_t id;
		pod::Component::userdata_t userdata;
	};
}
namespace uf {
	namespace component {
		extern UF_API uf::MemoryPool memoryPool;
		template<typename T> pod::Component::id_t type();
		template<typename T> bool is( const pod::Component& );
	}

	class UF_API Component {
	protected:
		static const bool m_addOn404 = true;
		pod::Component::container_t m_container;
		uint32_t m_revision = 0; // bumped whenever a component is added, removed or moved in or out: what has been looked up about the set of components is good until it changes
		void componentsChanged() { ++m_revision; wake(); }
		// What happened to this entity since its behaviors last looked, as a number: bumped by whatever wants them to look again (a hook queued, a collision, a sound started, a component
		// added or removed, ent:wake() from a script). A behavior with nothing to do records the token it read at the start of its tick and is not called again while the token is
		// still that one (see uf::scene::registerSleeper). Plain loads and stores rather than an atomic increment: two threads waking at once can lose one, which still leaves the token
		// different from what a sleeper recorded, and the SH4 has no atomic read-modify-write to spend on it.
		// The verdicts of the behaviors that sleep are kept next to it, one per channel (uf::scene::registerSleeper), so the scene's check for a sleeping tick reads one cache line
		// of the entity and nothing of the behavior's data (a cache miss costs a lot more on the SH4 than the compare does)
	public:
		static constexpr size_t sleepChannels = 5;
		struct WakeToken;
		// the entities that were woken while parked (see WakeToken::parkedIn): pushed by whichever thread woke them, taken by the scheduler
		class UF_API WakeQueue {
		public:
			void push( const WakeToken* token );
			void take( uf::stl::vector<const WakeToken*>& out ); // (out: what was queued since the last call)
			void forget( const WakeToken* token );
			void clear();
		protected:
			std::mutex m_mutex;
			uf::stl::vector<const WakeToken*> m_list;
		};
		struct WakeToken {
			std::atomic<uint32_t> value{ 0 };
			uint32_t sleptAt[sleepChannels] = { (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1, (uint32_t) -1 };
			// the scheduler's (uf::scene::Awake): the scene does not visit an entity whose behaviors all sleep, it parks it, and a wake() of a parked entity is what puts it back on
			// the list (an entity that is not parked is on it already). `parkedIn` is the queue the wake() goes to (null: not parked), `slot` where the scheduler keeps the entity
			mutable std::atomic<WakeQueue*> parkedIn{ NULL };
			mutable uint32_t slot = (uint32_t) -1;
			// when the wake scheduled for this entity comes, in milliseconds of the engine's clock (0: none), see Component::wakeAt
			std::atomic<uint32_t> timer{ 0 };
			// (sequentially consistent so that this and the scheduler's park, which stores `parkedIn` and then reads the token, cannot both miss each other: either the scheduler sees
			// the new token and leaves the entity on its list, or this sees `parkedIn` and queues it. On the SH4 that is the same plain load and store as a relaxed one)
			void wake() {
				value.store( value.load( std::memory_order_relaxed ) + 1, std::memory_order_seq_cst );
				if ( WakeQueue* queue = parkedIn.load( std::memory_order_seq_cst ) ) queue->push( this );
			}
			WakeToken() = default;
			WakeToken( const WakeToken& ) {} // (a copy is a new entity's: starts at 0)
			WakeToken& operator=( const WakeToken& ) { return *this; }
		};
	protected:
		WakeToken m_wake;
	//	pod::Component::alias_t m_aliases;
	public:
		~Component();
	/*
		template<typename T> bool hasAlias() const;
		template<typename T, typename U> bool addAlias();
	*/
		template<typename T> pod::Component::id_t getType() const;
		template<typename T> bool hasComponent() const;
		uint32_t componentRevision() const { return m_revision; }
		void wake() { m_wake.wake(); }
		// Wake the entity at `seconds` of the engine's clock (uf::time::current): what a behavior that has nothing to do until a time (a hot reload check, a delayed hook, a script
		// that said "look again in half a second") asks for instead of staying awake to look at the clock. One wake is kept for an entity, the earliest asked for: a later one is
		// not queued while an earlier is, and a wake that comes of an earlier one only makes the behaviors look and, if it is still not time, ask again. The scene calls wakeDue()
		// once a frame. An entity that is destroyed takes its wake with it.
		void wakeAt( double seconds );
		static void UF_API wakeDue( double seconds );
		// the behavior on `channel` found nothing to do at `token` until `seconds`
		void sleepUntil( size_t channel, uint32_t token, double seconds ) { sleepAt( channel, token ); wakeAt( seconds ); }
		uint32_t wakeToken() const { return m_wake.value.load( std::memory_order_relaxed ); }
		// the behavior on `channel` found nothing to do at `token` (read at the start of its tick); the entity's behavior on that channel is not ticked until it is woken
		void sleepAt( size_t channel, uint32_t token ) { m_wake.sleptAt[channel] = token; }
		void stayAwake( size_t channel ) { m_wake.sleptAt[channel] = (uint32_t) -1; }
		bool sleeping( size_t channel ) const { return m_wake.sleptAt[channel] == m_wake.value.load( std::memory_order_relaxed ); }
		const WakeToken* wakeBlock() const { return &m_wake; }

		template<typename T> pod::Component* getRawComponentPointer();
		template<typename T> const pod::Component* getRawComponentPointer() const;

		template<typename T> T* getComponentPointer();
		template<typename T> const T* getComponentPointer() const;

		template<typename T> T& getComponent();
		template<typename T> const T& getComponent() const;

		template<typename T> T& addComponent( const T& = T() );
		template<typename T> void deleteComponent();

	#if UF_COMPONENT_POINTERED_USERDATA
		pod::PointeredUserdata addComponent( pod::PointeredUserdata& userdata );
		pod::PointeredUserdata moveComponent( pod::PointeredUserdata& userdata );
		
		template<typename T>
		pod::PointeredUserdata detachComponent() {
			pod::Component::id_t id = uf::component::type<T>();
			auto userdata = this->m_container[id].userdata;
			this->m_container.erase( id );
			componentsChanged();
			return userdata;
		}

		template<typename T> T& moveComponent( pod::PointeredUserdata& userdata ) {
			this->moveComponent( userdata );
			return this->getComponent<T>();
		}
	#else
		pod::Userdata* addComponent( pod::Userdata* userdata );
		pod::Userdata* moveComponent( pod::Userdata*& userdata );
		template<typename T>
		pod::Userdata* detachComponent() {
			pod::Component::id_t id = uf::component::type<T>();
			auto userdata = this->m_container[id].userdata;
			this->m_container.erase( id );
			componentsChanged();
			return userdata;
		}

		template<typename T> T& moveComponent( pod::Userdata*& userdata ) {
			this->moveComponent( userdata );
			return this->getComponent<T>();
		}
	#endif

		void destroyComponents();
	};
}

#include "component.inl"