#include "behavior.h"
#include <uf/engine/graph/graph.h>

#include <uf/utils/serialize/serializer.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/time/time.h>
#include <uf/utils/userdata/userdata.h>
#include <uf/ext/openvr/openvr.h>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

UF_BEHAVIOR_REGISTER_CPP(ext::PlayerModelBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::PlayerModelBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this ((uf::Scene*) &self)
void ext::PlayerModelBehavior::initialize( uf::Object& self ) {
	auto& scene = uf::scene::getCurrentScene();
	auto& controller = scene.getPlayer();
	auto& controllerTransform = controller.getComponent<pod::Transform<>>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& metadata = this->getComponent<ext::PlayerModelBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
//	transform.reference = &controllerTransform;
//	metadata.reference = &controllerTransform;

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
void ext::PlayerModelBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::PlayerModelBehavior::Metadata>();

	if ( metadata.track ) {
		auto& scene = uf::scene::getCurrentScene();
		auto& controller = scene.getPlayer();
		auto& controllerTransform = controller.getComponent<pod::Transform<>>();
	
		auto& transform = this->getComponent<pod::Transform<>>();
		
		transform.reference = &controllerTransform;
		metadata.reference = &controllerTransform;
	}

	if ( !metadata.hide || metadata.set || this->getChildren().size() != 1 ) return;
	this->process([&](uf::Entity* entity){
		if ( !entity->hasComponent<pod::Drawable>() || !entity->getComponent<pod::Drawable>().id ) return;
		uf::renderer::setVisible( entity->getComponent<pod::Drawable>().id, !metadata.hide );
		metadata.set = true;
	});
}

void ext::PlayerModelBehavior::render( uf::Object& self ){}
void ext::PlayerModelBehavior::destroy( uf::Object& self ){}
#undef this
const uf::property::Table& ext::PlayerModelBehavior::Metadata::properties() {
	using Self = ext::PlayerModelBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "player model", {
		UF_PROPERTY( track, "track", "it follows the player" ),
		UF_PROPERTY( hide, "hide", "it is not drawn (the player's own body, seen from inside)" ),
	} );
	return table;
}
namespace {
	// what it is made of them: hidden again as it says, and on the player or not
	void given( uf::Entity& self ) {
		auto& metadata = self.getComponent<ext::PlayerModelBehavior::Metadata>();
		auto& transform = self.getComponent<pod::Transform<>>();
		metadata.scale = transform.scale;
		metadata.set = false;
		transform.reference = metadata.track ? metadata.reference : NULL;
	}
	// what a change of one of its properties makes again
	void changed( uf::Entity& self, const uf::property::Property& ) { ::given( self ); }
	static uf::StaticInitialization playerModelProperties( []{ uf::property::bind<ext::PlayerModelBehavior::Metadata>( ::changed ); } );
}
// written out as its table says (all of it), read in from what is said, and made into what it is
void ext::PlayerModelBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	uf::property::save( properties(), this, serializer, true );
}
void ext::PlayerModelBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	uf::property::load( properties(), this, serializer );
	::given( self );
}
