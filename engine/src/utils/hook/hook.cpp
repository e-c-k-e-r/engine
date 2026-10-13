#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h> 	// uf::iostream

size_t uf::Hooks::uids = 0;
uf::Hooks uf::hooks;

size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const pod::Hook::function_t& callback, const pod::Hook::Type& type ) {
	auto& hook = this->m_container[name].emplace_back();
	hook.uid = ++uids;
	hook.type = type;
	hook.callback = callback;

	return hook.uid;
}
void uf::Hooks::removeHook( const uf::Hooks::name_t& name, size_t uid ) {
	auto entry = this->m_container.find( name );
	if ( entry == this->m_container.end() ) return; // subscripting here used to create an entry for every name ever removed
	auto& container = entry->second;
	for ( auto it = container.begin(); it != container.end(); ++it ) {
		if ( it->uid == uid ) {
			it = container.erase(it);
			break;
		}
	}
}
void uf::Hooks::removeHooks() {
	this->m_container.clear();
}
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
	auto entry = this->m_container.find( name );
	if ( entry == this->m_container.end() ) return {}; // entity hooks are named with a fresh uid, so the subscript leaked a node per entity ever called
	auto& container = entry->second;
	uf::stl::vector<pod::Hook::userdata_t> results;
	results.reserve( container.size() );
	bool found = false;
	for ( auto& hook : container ) {
		if ( payload.size() != hook.type.size /*&& hook.type.size > 0*/ ) continue;

		pod::Hook::userdata_t& unconst_payload = const_cast<pod::Hook::userdata_t&>(payload);
		pod::Hook::userdata_t hookResult = hook.callback(unconst_payload);
		auto& returnResult = results.emplace_back();
		returnResult.move( hookResult );
		found = true;
	}

//	if ( !found ) UF_MSG_DEBUG("Hook not found: {}", name);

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
	return this->m_container.count(name) > 0;
}