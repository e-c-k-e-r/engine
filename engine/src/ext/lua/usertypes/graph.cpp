#include <uf/ext/lua/lua.h>
#if UF_USE_LUA
#include <uf/engine/graph/graph.h>

namespace binds {
	uf::stl::string getMaterialName( pod::Graph& self, size_t id ) {
		return uf::graph::getMaterialName( self, id );
	}
	pod::Material getMaterial( pod::Graph& self, size_t id ) {
		return uf::graph::getMaterial( self, id );
	}
	pod::Primitive getPrimitive( pod::Graph& self, size_t id ) {
		return uf::graph::getPrimitive( self, id );
	}
	pod::Instance getInstance( pod::Graph& self, size_t id ) {
		return uf::graph::getInstance( self, id );
	}
	// a chain of the graph's `ik` metadata (a Source model's "rfoot", "lhand"...) put at a place in the world, by `weight` of the way from the animation's pose; false if the graph has no such chain
	bool ikTarget( pod::Graph& self, const uf::stl::string& chain, const pod::Vector3f& target, float weight ) {
		return uf::graph::ikTarget( self, chain, target, weight );
	}
	bool ikRotation( pod::Graph& self, const uf::stl::string& chain, const pod::Quaternion<>& rotation, float weight ) {
		return uf::graph::ikRotation( self, chain, rotation, weight );
	}
	bool ikRelease( pod::Graph& self, const uf::stl::string& chain ) {
		return uf::graph::ikRelease( self, chain );
	}
	// the end of a chain of a ragdoll held at a place by the physics (what drags the ragdoll by a hand)
	bool ragdollPin( pod::Graph& self, const uf::stl::string& chain, const pod::Vector3f& target, float frequency, float damping ) {
		return uf::graph::ragdollPin( self, chain, target, frequency, damping );
	}
	bool ragdollRelease( pod::Graph& self, const uf::stl::string& chain ) {
		return uf::graph::ragdollRelease( self, chain );
	}
}

#include <uf/ext/lua/component.h>
UF_LUA_REGISTER_USERTYPE(pod::DrawCommand,
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::DrawCommand::indices),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::DrawCommand::instances),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::DrawCommand::indexID),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::DrawCommand::vertexID),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::DrawCommand::instanceID),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::DrawCommand::total)
)

UF_LUA_REGISTER_USERTYPE(pod::Instance,
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Instance::materialID),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Instance::primitiveID),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Instance::objectID)
)

UF_LUA_REGISTER_USERTYPE(pod::Primitive,
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Primitive::drawCommand),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Primitive::instance)
)

UF_LUA_REGISTER_USERTYPE(pod::Material,
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::colorBase),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::colorEmissive),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorMetallic),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorRoughness),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorOcclusion),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorAlphaCutoff),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::indexAlbedo),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::indexNormal),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::indexEmissive),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::indexOcclusion),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::indexMetallicRoughness),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::modeCull),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::modeAlpha),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorTransmission),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorIor),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorThickness),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::indexTransmission),
	UF_LUA_REGISTER_USERTYPE_MEMBER(pod::Material::factorAbsorption)
)

UF_LUA_REGISTER_USERTYPE_AND_COMPONENT(pod::Graph,
	UF_LUA_REGISTER_USERTYPE_DEFINE( getMaterialName, UF_LUA_C_FUN( ::binds::getMaterialName ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( getMaterial, UF_LUA_C_FUN( ::binds::getMaterial ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( getPrimitive, UF_LUA_C_FUN( ::binds::getPrimitive ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( getInstance, UF_LUA_C_FUN( ::binds::getInstance ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( ikTarget, UF_LUA_C_FUN( ::binds::ikTarget ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( ikRotation, UF_LUA_C_FUN( ::binds::ikRotation ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( ikRelease, UF_LUA_C_FUN( ::binds::ikRelease ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( ragdollPin, UF_LUA_C_FUN( ::binds::ragdollPin ) ),
	UF_LUA_REGISTER_USERTYPE_DEFINE( ragdollRelease, UF_LUA_C_FUN( ::binds::ragdollRelease ) )
)
#endif