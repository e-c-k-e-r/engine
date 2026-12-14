#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/utils/camera/camera.h>

namespace binds {
	pod::Transform<>& getTransform( uf::Camera& self ) {
		return self.getTransform();
	}
	pod::Matrix4f getView( const uf::Camera& self, sol::variadic_args va ) {
		auto it = va.begin();
		if ( va.size() > 0 ) {
			size_t i = *it++;
			return self.getView(i);
		}
		return self.getView();
	}
	pod::Matrix4f getProjection( const uf::Camera& self, sol::variadic_args va ) {
		auto it = va.begin();
		if ( va.size() > 0 ) {
			size_t i = *it++;
			return self.getProjection(i);
		}
		return self.getProjection();
	}
	void setView( uf::Camera& self, const pod::Matrix4f& matrix, sol::variadic_args va ) {
		auto it = va.begin();
		if ( va.size() > 0 ) {
			size_t i = *it++;
			self.setView(matrix, i);
		} else {
			self.setView(matrix);
		}
	}
	void setProjection( uf::Camera& self, const pod::Matrix4f& matrix, sol::variadic_args va ) {
		auto it = va.begin();
		if ( va.size() > 0 ) {
			size_t i = *it++;
			self.setProjection(matrix, i);
		} else {
			self.setProjection(matrix);
		}
	}
	void update( uf::Camera& self ) {
		self.update();
	}
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_COMPONENT(uf::Camera)

// bound by the Lua C API (native.h), as Sol had it: no constructor but Sol's default `new`
namespace {
	using namespace ext::lua::native;
	static uf::StaticInitialization nativeCamera( []{
		ext::lua::onInitialization( []{
			Class<uf::Camera>( ext::lua::state.lua_state(), "Camera" )
				.method<&binds::getTransform>( "getTransform" )
				.method<&binds::getView>( "getView" )
				.method<&binds::setView>( "setView" )
				.method<&binds::getProjection>( "getProjection" )
				.method<&binds::setProjection>( "setProjection" )
				.method<&binds::update>( "update" )
				.method<&make<uf::Camera>>( "new" )
				.global( "Camera" )
				.done();
		} );
	} );
}
#endif
