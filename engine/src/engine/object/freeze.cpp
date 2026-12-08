#include <uf/engine/object/freeze.h>

#include <uf/utils/math/physics.h>

void uf::object::freeze( uf::Object& entity, bool frozen ) {
	if ( entity.frozen() == frozen ) return;
	entity.freeze( frozen );
	if ( entity.hasComponent<pod::PhysicsBody>() ) uf::physics::freeze( entity.getComponent<pod::PhysicsBody>(), frozen );
}

bool uf::object::persists( uf::Object& entity ) {
	if ( !entity.hasComponent<uf::Serializer>() ) return false;
	auto& json = entity.getComponent<uf::Serializer>()["region"];
	return ext::json::isObject( json ) && json["persist"].as<bool>( false );
}
