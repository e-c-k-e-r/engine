#include "behavior.h"

#include "../behavior.h"
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/time/time.h>
#include <uf/utils/renderer/renderer.h>

#include <algorithm>
#include <cmath>

UF_BEHAVIOR_REGISTER_CPP(ext::GuiLabelBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::GuiLabelBehavior, ticks = true, renders = false, thread = "")
#define this (&self)

void ext::GuiLabelBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::GuiLabelBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
void ext::GuiLabelBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::GuiLabelBehavior::Metadata>();
	auto& gui = this->getComponent<ext::GuiBehavior::Metadata>();
	auto& transform = this->getComponent<pod::Transform<>>();
	auto& scene = uf::scene::getCurrentScene();
	auto& camera = scene.getController().getComponent<uf::Camera>();
	const auto eye = uf::transform::flatten( camera.getTransform() );

	metadata.age += (float) uf::time::delta;
	if ( metadata.settings.ttl > 0.0f && metadata.age >= metadata.settings.ttl ) { this->queueDeletion(); return; }

	if ( metadata.settings.owner ) {
		auto* owner = uf::Entity::find( metadata.settings.owner );
		if ( !owner ) { this->queueDeletion(); return; }
		const auto at = uf::transform::flatten( owner->getComponent<pod::Transform<>>() ).position;
		transform.position = { at.x, at.y + metadata.settings.height, at.z };
	} else {
		if ( !metadata.based ) { metadata.based = true; metadata.base = transform.position; }
		transform.position = metadata.base;
	}
	const auto& string = this->getComponent<uf::Serializer>()["string"].as<uf::stl::string>( "" );
	const float characters = std::max<float>( (float) string.size(), 1.0f );
	float scale = std::min( metadata.settings.size, metadata.settings.width / ( 0.0296f * characters ) );
	const auto here = uf::transform::flatten( transform ).position;
	const float distance = uf::vector::distance( here, eye.position );
	if ( metadata.settings.range > 0.0f && distance > metadata.settings.range ) scale = 0.0f; // too far to read
	transform.orientation = eye.orientation;
	transform.scale = { 1.6f * scale, -scale, scale };
	// text is drawn right of and below its origin, middle it on the point
	if ( scale > 0.0f ) {
		const auto right = uf::quaternion::rotate( eye.orientation, pod::Vector3f{ 1, 0, 0 } ), up = uf::quaternion::rotate( eye.orientation, pod::Vector3f{ 0, 1, 0 } );
		const float half = 0.5f * 0.0296f * characters * scale, rise = 0.069f * scale;
		transform.position = transform.position - right * half + up * rise;
	}
	(void) gui;
}
void ext::GuiLabelBehavior::render( uf::Object& self ){}
void ext::GuiLabelBehavior::destroy( uf::Object& self ){}
void ext::GuiLabelBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	serializer["label"]["owner"] = /*this->*/settings.owner;
	serializer["label"]["height"] = /*this->*/settings.height;
	serializer["label"]["size"] = /*this->*/settings.size;
	serializer["label"]["width"] = /*this->*/settings.width;
	serializer["label"]["range"] = /*this->*/settings.range;
	serializer["label"]["ttl"] = /*this->*/settings.ttl;
}
void ext::GuiLabelBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	/*this->*/settings.owner = serializer["label"]["owner"].as( /*this->*/settings.owner );
	/*this->*/settings.height = serializer["label"]["height"].as( /*this->*/settings.height );
	/*this->*/settings.size = serializer["label"]["size"].as( /*this->*/settings.size );
	/*this->*/settings.width = serializer["label"]["width"].as( /*this->*/settings.width );
	/*this->*/settings.range = serializer["label"]["range"].as( /*this->*/settings.range );
	/*this->*/settings.ttl = serializer["label"]["ttl"].as( /*this->*/settings.ttl );
}
