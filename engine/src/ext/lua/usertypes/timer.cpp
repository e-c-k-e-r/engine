#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/utils/math/physics.h>

namespace binds {
	double elapsed( uf::Timer<>& self ) { return self.elapsed().asDouble(); }
	void start( uf::Timer<>& self ) { return self.start(); }
	void stop( uf::Timer<>& self ) { return self.stop(); }
	void reset( uf::Timer<>& self ) { return self.reset(); }
	void update( uf::Timer<>& self ) { return self.update(); }
	bool running( uf::Timer<>& self ) { return self.running(); }
}

namespace binds {
	// (Timer::start's argument has a default Lua cannot see: start() was an error under Sol, which the valve scripts call)
	void startNow( uf::Timer<>& self ) { self.start(); }
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(uf::Timer<>)

// bound by the Lua C API (native.h), as Sol had it: no constructor but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeTimer( []{
		ext::lua::onInitialization( []{
			Class<uf::Timer<>>( ext::lua::state.lua_state(), "Timer" )
				.method<&binds::elapsed>( "elapsed" )
				.method<&binds::startNow>( "start" )
				.method<&binds::stop>( "stop" )
				.method<&binds::reset>( "reset" )
				.method<&binds::update>( "update" )
				.method<&binds::running>( "running" )
				.method<&make<uf::Timer<>>>( "new" )
				.global( "Timer" )
				.done();
		} );
	} );
}
#endif
