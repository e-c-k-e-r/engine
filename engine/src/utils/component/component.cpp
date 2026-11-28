#include <uf/utils/component/component.h>

#include <mutex>
#include <cmath>
#include <algorithm>

uf::MemoryPool uf::component::memoryPool;
void uf::Component::WakeQueue::push( const WakeToken* token ) {
	std::lock_guard<std::mutex> lock( m_mutex );
	m_list.emplace_back( token );
}
void uf::Component::WakeQueue::take( uf::stl::vector<const WakeToken*>& out ) {
	out.clear();
	std::lock_guard<std::mutex> lock( m_mutex );
	out.swap( m_list );
}
void uf::Component::WakeQueue::forget( const WakeToken* token ) {
	std::lock_guard<std::mutex> lock( m_mutex );
	m_list.erase( std::remove( m_list.begin(), m_list.end(), token ), m_list.end() );
}
void uf::Component::WakeQueue::clear() {
	std::lock_guard<std::mutex> lock( m_mutex );
	m_list.clear();
}
namespace {
	// the wakes that were asked for with Component::wakeAt, earliest first. Times are milliseconds of the engine's clock in 32 bits, compared as differences so that a clock that
	// wraps (after 49 days) still orders them
	struct Timer { uint32_t at; uf::Component::WakeToken* token; };
	bool later( const Timer& a, const Timer& b ) { return (int32_t) ( a.at - b.at ) > 0; }
	std::mutex timersMutex;
	uf::stl::vector<Timer>& timers() {
		static auto& list = *new uf::stl::vector<Timer>(); // (never destroyed, like the queue above)
		return list;
	}
}
void uf::Component::wakeAt( double seconds ) {
	uint32_t at = (uint32_t) std::ceil( seconds * 1000.0 );
	if ( at == 0 ) at = 1;
	const uint32_t pending = m_wake.timer.load( std::memory_order_relaxed );
	if ( pending != 0 && (int32_t) ( pending - at ) <= 0 ) return; // one at or before it is coming
	m_wake.timer.store( at, std::memory_order_relaxed );
	std::lock_guard<std::mutex> lock( timersMutex );
	auto& list = timers();
	list.push_back( { at, &m_wake } );
	std::push_heap( list.begin(), list.end(), later );
}
void uf::Component::wakeDue( double seconds ) {
	const uint32_t now = (uint32_t) ( seconds * 1000.0 );
	uf::stl::vector<WakeToken*> due;
	{
		std::lock_guard<std::mutex> lock( timersMutex );
		auto& list = timers();
		while ( !list.empty() && (int32_t) ( list.front().at - now ) <= 0 ) {
			std::pop_heap( list.begin(), list.end(), later );
			due.push_back( list.back().token );
			list.pop_back();
		}
	}
	for ( auto* token : due ) { // (outside the lock: waking may queue the entity for its scheduler)
		token->timer.store( 0, std::memory_order_relaxed );
		token->wake();
	}
}
uf::Component::~Component() {
	if ( m_wake.timer.load( std::memory_order_relaxed ) ) {
		std::lock_guard<std::mutex> lock( timersMutex );
		auto& list = timers();
		list.erase( std::remove_if( list.begin(), list.end(), [&]( const Timer& timer ){ return timer.token == &m_wake; } ), list.end() );
		std::make_heap( list.begin(), list.end(), later );
	}
	// a destroyed entity does not stay in its scheduler's queue (the scheduler reads what is in it). Unparked first: taking the components away wake()s it
	if ( WakeQueue* queue = m_wake.parkedIn.load( std::memory_order_seq_cst ) ) {
		m_wake.parkedIn.store( NULL, std::memory_order_seq_cst );
		queue->forget( &m_wake );
	}
	this->destroyComponents();
}

#if UF_COMPONENT_POINTERED_USERDATA
pod::PointeredUserdata uf::Component::addComponent( pod::PointeredUserdata& userdata ) {
	pod::Component::id_t id = userdata.type;
	componentsChanged();
	pod::Component& component = this->m_container[id];
	component.id = id;
	component.userdata = uf::pointeredUserdata::copy( userdata );
	return component.userdata;
}
pod::PointeredUserdata uf::Component::moveComponent( pod::PointeredUserdata& userdata ) {
	pod::Component::id_t id = userdata.type;
	componentsChanged();
	std::swap( this->m_container[id].userdata, userdata );
	return this->m_container[id].userdata;
/*
	pod::Component::id_t id = userdata.type;
	pod::Component& component = this->m_container[id];
	component.id = id;
	component.userdata = userdata;
	userdata.data = NULL;
	return component.userdata;
*/
}
#else
pod::Userdata* uf::Component::addComponent( pod::Userdata* userdata ) {
	pod::Component::id_t id = userdata->type;
	componentsChanged();
	pod::Component& component = this->m_container[id];
	component.id = id;
	component.userdata = uf::userdata::copy( userdata );
	return component.userdata;
}
pod::Userdata* uf::Component::moveComponent( pod::Userdata*& userdata ) {
	pod::Component::id_t id = userdata->type;
	componentsChanged();
	std::swap( this->m_container[id].userdata, userdata.userdata );
	return this->m_container[id].userdata;
/*
	pod::Component::id_t id = userdata->type;
	pod::Component& component = this->m_container[id];
	component.id = id;
	component.userdata = userdata;
	userdata = NULL;
	return component.userdata;
*/
}
#endif

void uf::Component::destroyComponents() {
	componentsChanged();
	for ( auto& kv : this->m_container ) {
		pod::Component& component = kv.second;
	#if UF_COMPONENT_POINTERED_USERDATA
		uf::pointeredUserdata::destroy(uf::component::memoryPool, component.userdata);
	#else
		uf::userdata::destroy(uf::component::memoryPool, component.userdata);
	#endif
	}
	this->m_container.clear();
}

#include <uf/utils/serialize/serializer.h>
// override serializers
template<>
uf::Serializer uf::Serializer::toBase64( const pod::Component& input ) {
	uf::Serializer serialized;
	return serialized;
}