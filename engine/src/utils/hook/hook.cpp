#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h> 	// uf::iostream
#include <uf/utils/debug/profile.h>

#include <algorithm>

std::atomic<size_t> uf::Hooks::uids{0};
uf::Hooks uf::hooks;

// Hooks are dispatched from several threads (the asset thread, the main thread's tick, workers) while others add and remove them, and a hook may add or remove hooks, its
// own name's included, while it runs. Dispatch therefore never walks a list that can change: the hooks of a name are a vector that is never modified once it is in the map (a
// change replaces it with a modified copy; it is a vector of shared_ptr, so a copy is cheap), call() takes a reference to it under the lock and walks it without. A hook
// removed in the meantime is flagged so the dispatch that already holds it skips it; one added in the meantime runs from the next call.
// (Modifying it in place whenever nobody else held it looks safe and is a data race: use_count() is a relaxed load, so the reader that has just let go of its reference is not
// ordered before the writer's change. TSAN reports it, and on a weakly ordered CPU it is real.)
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& type ) {
	auto entry = std::make_shared<Entry>();
	entry->hook.uid = ++uids;
	entry->hook.type = type;
	entry->hook.callback = callback;
	auto uid = entry->hook.uid;

	std::unique_lock lock( this->m_mutex );
	auto& list = this->m_container[name];
	auto next = list ? std::make_shared<entries_t>( *list ) : std::make_shared<entries_t>();
	next->emplace_back( std::move( entry ) );
	list = std::move( next );
	return uid;
}
void uf::Hooks::removeHook( const uf::Hooks::name_t& name, size_t uid ) {
	std::unique_lock lock( this->m_mutex );
	auto found = this->m_container.find( name );
	if ( found == this->m_container.end() ) return; // subscripting here used to create an entry for every name ever removed
	auto& list = found->second;
	auto it = std::find_if( list->begin(), list->end(), [&]( const std::shared_ptr<Entry>& entry ){ return entry->hook.uid == uid; } );
	if ( it == list->end() ) return;

	(*it)->removed.store( true, std::memory_order_release );
	auto copy = std::make_shared<entries_t>();
	copy->reserve( list->size() - 1 );
	for ( auto& entry : *list ) if ( entry != *it ) copy->emplace_back( entry );
	if ( copy->empty() ) this->m_container.erase( found ); // names do not pile up as entities come and go
	else list = std::move( copy );
}
void uf::Hooks::removeHooks() {
	std::unique_lock lock( this->m_mutex );
	for ( auto& [ name, list ] : this->m_container ) for ( auto& entry : *list ) entry->removed.store( true, std::memory_order_release );
	this->m_container.clear();
}
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
	// (`profile behaviors`: what the hooks cost altogether, and how many times a frame; the time of the hooks that call others is counted in both)
	static char profileKey; static const bool profileNamed = ( uf::profile::behaviorName( &profileKey, "hooks: call (every name, nested included)" ), true );
	const uint64_t profileStart = uf::profile::enabled ? uf::profile::now() : 0;
	struct Profile { const uint64_t start; ~Profile() { if ( start ) uf::profile::behavior( &profileKey, uf::profile::now() - start ); } } profile{ profileStart };
	std::shared_ptr<entries_t> list; {
		std::shared_lock lock( this->m_mutex );
		auto found = this->m_container.find( name );
		if ( found == this->m_container.end() ) return {}; // entity hooks are named with a fresh uid, so the subscript leaked a node per entity ever called
		list = found->second;
	}
	uf::stl::vector<pod::Hook::userdata_t> results;
	results.reserve( list->size() );
	for ( auto& entry : *list ) {
		if ( entry->removed.load( std::memory_order_acquire ) ) continue;
		auto& hook = entry->hook;
		if ( payload.size() != hook.type.size /*&& hook.type.size > 0*/ ) continue;

		pod::Hook::userdata_t& unconst_payload = const_cast<pod::Hook::userdata_t&>(payload);
		pod::Hook::userdata_t hookResult = hook.callback(unconst_payload);
		auto& returnResult = results.emplace_back();
		returnResult.move( hookResult );
	}

	if ( callObserver ) callObserver( name, payload );

	return results;
}

// specialization: void function
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const std::function<void()>& callback ) {
	return addHook( name, [=]( const pod::Hook::userdata_t& userdata ){
		callback();
		pod::Hook::userdata_t ret;
		return ret;
	});
}

bool uf::Hooks::exists( const uf::Hooks::name_t& name ) {
	std::shared_lock lock( this->m_mutex );
	return this->m_container.count(name) > 0;
}
