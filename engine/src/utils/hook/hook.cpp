#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h> 	// uf::iostream

#include <algorithm>

std::atomic<size_t> uf::Hooks::uids{0};
uf::Hooks uf::hooks;

// Hooks are dispatched from several threads (the asset thread, the main thread's tick, workers) while others add and remove them, and a hook may add or remove hooks, its
// own name's included, while it runs. Dispatch therefore never walks the live list: a name's hooks are an immutable-while-shared vector that call() takes a reference to
// under the lock and walks without it, and a change made while a dispatch holds the list is made to a copy. A hook removed in the meantime is flagged so the dispatch
// that already holds it skips it; one added in the meantime runs from the next call.
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& type ) {
	auto entry = std::make_shared<Entry>();
	entry->hook.uid = ++uids;
	entry->hook.type = type;
	entry->hook.callback = callback;
	auto uid = entry->hook.uid;

	std::unique_lock lock( this->m_mutex );
	auto& list = this->m_container[name];
	if ( !list ) list = std::make_shared<entries_t>();
	else if ( list.use_count() > 1 ) list = std::make_shared<entries_t>( *list ); // a dispatch is walking this one
	list->emplace_back( std::move( entry ) );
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
	if ( list.use_count() > 1 ) {
		auto copy = std::make_shared<entries_t>();
		copy->reserve( list->size() - 1 );
		for ( auto& entry : *list ) if ( entry != *it ) copy->emplace_back( entry );
		list = std::move( copy );
	} else {
		list->erase( it );
	}
	if ( list->empty() ) this->m_container.erase( found ); // names do not pile up as entities come and go
}
void uf::Hooks::removeHooks() {
	std::unique_lock lock( this->m_mutex );
	for ( auto& [ name, list ] : this->m_container ) for ( auto& entry : *list ) entry->removed.store( true, std::memory_order_release );
	this->m_container.clear();
}
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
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
