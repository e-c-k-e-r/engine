#pragma once

#include <uf/engine/property/property.h>
#include <uf/engine/entity/entity.h>

namespace uf {
	namespace property {
		// a component's table bound to the entities that have it, with what a change of one of its properties makes again (a behavior's metadata, once)
		template<Described C> void bind( void (*changed)( uf::Entity&, const Property& ) = nullptr, void (*upgrade)( ext::json::Value& ) = nullptr ) {
			uf::property::bind( Binding{ &C::properties(), []( uf::Entity& entity ) -> void* { return entity.hasComponent<C>() ? (void*) &entity.getComponent<C>() : nullptr; }, changed, upgrade } );
		}
	}
}
