template<typename Arg>
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const std::function<void(Arg)>& callback ) {
	typedef TYPE_SANITIZE(Arg) Argument;

	return addHook(name, [=]( const pod::Hook::userdata_t& userdata ){
		pod::Hook::userdata_t ret;
		// the caller's own payload (what a handler writes in it is seen by the caller), else one made (of another type, of its size)
		if ( !userdata.is<Argument>() ) { Argument made{}; callback( made ); return ret; }
		callback( const_cast<Argument&>( userdata.get<Argument>() ) );
		return ret;
	}, pod::Hook::Type{UF_USERDATA_CTTI(Argument), sizeof(Argument)});
}
template<typename R, typename Arg>
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const std::function<R(Arg)>& callback ) {
	typedef TYPE_SANITIZE(Arg) Argument;

	return addHook(name, [=]( const pod::Hook::userdata_t& userdata ){
		pod::Hook::userdata_t ret;
		if ( !userdata.is<Argument>() ) { Argument made{}; ret.create<R>( callback( made ) ); return ret; }
		ret.create<R>( callback( const_cast<Argument&>( userdata.get<Argument>() ) ) );
		return ret;
	}, pod::Hook::Type{UF_USERDATA_CTTI(Argument), sizeof(Argument)});
}

template<typename Function>
size_t uf::Hooks::addHook( const uf::Hooks::name_t& name, const Function& lambda ) {
	typedef function_traits<Function> Traits;
	typename Traits::type function = lambda;
	return addHook(name, function);
}
template<typename T>
uf::Hooks::return_t uf::Hooks::call( const uf::Hooks::name_t& name, const T& p ) {
	// alias directly to save an allocation
	pod::Hook::userdata_t payload;
	payload.alias<T>(const_cast<T&>(p));
	return call( name, payload );
	/*
	pod::Hook::userdata_t payload;
	payload.create<T>(p);
	auto results = call( name, payload );
	payload.destruct<T>();
	return results;
	*/
}