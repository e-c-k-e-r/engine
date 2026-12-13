#include <uf/config.h>
#if UF_USE_VULKAN

#include "behavior.h"

#include <uf/utils/renderer/renderer.h>

#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/camera/camera.h>
#include <uf/ext/gltf/gltf.h>
#include <uf/engine/asset/asset.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/ext/xatlas/xatlas.h>

#include "../light/behavior.h"
#include "../scene/behavior.h"
#include "../../../ext/vulkan/backend.h" // (drawableGraphics: the ray tracing is the backend's at .agents/RENDERER.md 3.7)

UF_BEHAVIOR_REGISTER_CPP(ext::RayTraceSceneBehavior)
// ticked by the frame after the scene (ext::tick), not with the scene's behaviors, which tick before the graph makes the object matrices the TLAS needs
UF_BEHAVIOR_TRAITS_CPP(ext::RayTraceSceneBehavior, ticks = false, renders = false, thread = uf::thread::asyncThreadName)
#define this (&self)
void ext::RayTraceSceneBehavior::initialize( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RayTraceSceneBehavior::Metadata>();
	auto& metadataJson = this->getComponent<uf::Serializer>();
	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);
}
void ext::RayTraceSceneBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::RayTraceSceneBehavior::Metadata>();
	auto& scene = uf::scene::getCurrentScene();
	auto& storage = uf::graph::getStorage( scene );
	uf::stl::vector<pod::Instance> instances; instances.reserve(storage.flattenedPrimitives.size());
	uf::stl::vector<pod::Matrix4f> models; models.reserve(storage.objects.map.size());
	
	// BLAS instance ids index the instance buffer, one entry per instance of every primitive
	for ( auto& primitive : storage.flattenedPrimitives ) {
		instances.emplace_back( primitive.instance );
	}
	if ( instances.empty() ) return;

	for ( auto& key : storage.objects.keys ) {
		models.emplace_back( storage.objects.map[key].model );
	}
	if ( models.empty() ) return;

	uf::stl::vector<int32_t> notOpaque; notOpaque.reserve( storage.materials.keys.size() );
	for ( auto& key : storage.materials.keys ) {
		const auto& material = storage.materials.map[key];
		const auto mode = material.modeAlpha;
		const bool thinGlass = material.factorTransmission > 0.0f && mode == pod::Material::AlphaMode::OPAQUE && ( material.factorThickness > 0.0f || material.factorRoughness <= 0.15f );
		notOpaque.emplace_back( mode == pod::Material::AlphaMode::MASK || mode == pod::Material::AlphaMode::BLEND || thinGlass ? 1 : 0 );
	}

	static uf::stl::vector<pod::Matrix4f> previousModels;
	static uf::stl::vector<int32_t> previousNotOpaque;
	static uf::stl::vector<uf::Graphic*> previousGraphics;
	static uf::stl::vector<uf::renderer::AccelerationStructure> previousBlases;

	uf::stl::vector<uf::Graphic*> graphics; graphics.reserve( previousGraphics.size() );
	uf::stl::vector<uf::renderer::AccelerationStructure> blases; blases.reserve( previousBlases.size() );

	auto graph = scene.getGraph();
	for ( auto entity : graph ) {
		if ( !entity->hasComponent<uf::Graphic>() ) continue;
		auto& graphic = entity->getComponent<uf::Graphic>();
		if ( graphic.accelerationStructures.bottoms.empty() ) continue;
		graphics.emplace_back(&graphic);
		
		for ( auto& as : graphic.accelerationStructures.bottoms ) blases.emplace_back(as);
	}
	{
		// the graph's drawables (the backend's: the ray tracing is too at .agents/RENDERER.md 3.7)
		uf::stl::vector<uf::Graphic*> drawn;
		ext::vulkan::drawableGraphics( drawn );
		for ( auto* graphic : drawn ) {
			if ( graphic->accelerationStructures.bottoms.empty() ) continue;
			graphics.emplace_back( graphic );
			for ( auto& as : graphic->accelerationStructures.bottoms ) blases.emplace_back( as );
		}
	}
	if ( graphics.empty() ) return;
	
	bool update = metadata.settings.rebuild;
	metadata.settings.rebuild = false;
	auto& renderMode = uf::renderer::getRenderMode("", true);
	auto& graphic = renderMode.getBlitter();
	if ( !metadata.bound ) {
		metadata.bound = true;
		update = true;
	} else if ( !update ) {
		if ( previousModels.size() != models.size() ) update = true;
		else if ( previousGraphics.size() != graphics.size() ) update = true;
		else if ( previousBlases.size() != blases.size() ) update = true;
		else if ( previousNotOpaque != notOpaque ) update = true;
		else if ( memcmp( previousModels.data(), models.data(), models.size() * sizeof(pod::Matrix4f) ) != 0 ) update = true;
		else if ( memcmp( previousGraphics.data(), graphics.data(), graphics.size() * sizeof(decltype(graphics)::value_type) ) != 0 ) update = true;
		else if ( memcmp( previousBlases.data(), blases.data(), blases.size() * sizeof(decltype(blases)::value_type) ) != 0 ) update = true;
		/*
		else for ( size_t i = 0; i < models.size() && !update; ++i ) {
			if ( !uf::matrix::equals( models[i], previousModels[i], 0.0001f ) )
				update = true;
		}
		*/
	}
	if ( update ) {
		// BLASes are made with the graphs, skinned ones refit by the frame; this tells which are in the scene
		graphic.updateTopAccelerationStructure( graphics, instances, models, notOpaque );

		auto& sceneMetadata = this->getComponent<ext::ExtSceneBehavior::Metadata>();
		sceneMetadata.shader.frameAccumulateReset = true;
		uf::renderer::states::frameAccumulateReset = true;
		++metadata.epoch;

		previousModels = models;
		previousNotOpaque = notOpaque;
		previousGraphics = graphics;
		previousBlases = blases;
	}
}
void ext::RayTraceSceneBehavior::render( uf::Object& self ){}
void ext::RayTraceSceneBehavior::destroy( uf::Object& self ){}
void ext::RayTraceSceneBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {

}
void ext::RayTraceSceneBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {
	// merge rt settings with global settings
	{
		const auto& globalSettings = uf::config["engine"]["scenes"]["rt"];
		ext::json::forEach( globalSettings, [&]( const uf::stl::string& key, const ext::json::Value& value ){
			if ( !ext::json::isNull( serializer["rt"][key] ) ) return;
			serializer["rt"][key] = value;
		} );
	}

	/*this->*/settings.maxDistance = serializer["rt"]["maxDistance"].as(/*this->*/settings.maxDistance);
	/*this->*/settings.skyLight = serializer["rt"]["skyLight"].as(/*this->*/settings.skyLight);
	/*this->*/settings.lightClearance = serializer["rt"]["lightClearance"].as(/*this->*/settings.lightClearance);
	/*this->*/settings.fireflies = serializer["rt"]["fireflies"].as(/*this->*/settings.fireflies);
	/*this->*/settings.checker = serializer["rt"]["checker"].as(/*this->*/settings.checker);
	/*this->*/settings.sparse = serializer["rt"]["sparse"].as(/*this->*/settings.sparse);
	/*this->*/settings.tail = serializer["rt"]["tail"].as(/*this->*/settings.tail);
	/*this->*/settings.field = serializer["rt"]["field"].as(/*this->*/settings.field);
	/*this->*/settings.extrapolate = serializer["rt"]["extrapolate"].as(/*this->*/settings.extrapolate);
	/*this->*/settings.split = serializer["rt"]["split"].as(/*this->*/settings.split);
	/*this->*/settings.lightShare = serializer["rt"]["lightShare"].as(/*this->*/settings.lightShare);
	/*this->*/settings.calibrate = serializer["rt"]["calibrate"].as(/*this->*/settings.calibrate);
	/*this->*/settings.tailGrid = serializer["rt"]["tailGrid"].as(/*this->*/settings.tailGrid);
	/*this->*/settings.lagFrom = serializer["rt"]["lagFrom"].as(/*this->*/settings.lagFrom);
	/*this->*/settings.lagOver = serializer["rt"]["lagOver"].as(/*this->*/settings.lagOver);
	/*this->*/settings.lagKeeps = serializer["rt"]["lagKeeps"].as(/*this->*/settings.lagKeeps);
	/*this->*/settings.samples = serializer["rt"]["samples"].as(/*this->*/settings.samples);
	/*this->*/settings.paths = serializer["rt"]["paths"].as(/*this->*/settings.paths);
	/*this->*/settings.temporal = serializer["rt"]["temporal"].as(/*this->*/settings.temporal);
	/*this->*/settings.bakedGI = serializer["rt"]["bakedGI"].as(/*this->*/settings.bakedGI);
	/*this->*/settings.accumulate = serializer["rt"]["accumulate"].as(/*this->*/settings.accumulate);
	/*this->*/settings.accumulateLimit = serializer["rt"]["accumulateLimit"].as(/*this->*/settings.accumulateLimit);

	/*this->*/settings.rebuild = serializer["rt"]["rebuild"].as(/*this->*/settings.rebuild);
}
#undef this
#endif