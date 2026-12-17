#include <uf/config.h>
#include "behavior.h"

#include <uf/utils/window/window.h>
#include <uf/utils/thread/thread.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/ext/texconv/texconv.h>

#include "../scene/behavior.h"
#include "../light/behavior.h"
#include <uf/utils/time/time.h>
#include <limits>

#define UF_BAKER_SAVE_MULTITHREAD 0 // really slow

// a graph's lightmaps baked: the renderer draws them (uf::renderer::bake), with the scene's shadows limited to what it is lit by meanwhile; when they are drawn (and the trigger says), they are written as images and the scene goes on (or quits)
UF_BEHAVIOR_REGISTER_CPP(ext::BakingBehavior)
UF_BEHAVIOR_TRAITS_CPP(ext::BakingBehavior, ticks = true, renders = false, thread = "")
#define this (&self)
void ext::BakingBehavior::initialize( uf::Object& self ) {
	auto& metadataJson = this->getComponent<uf::Serializer>();
	auto& metadata = this->getComponent<ext::BakingBehavior::Metadata>();
	if ( !uf::renderer::caps().bake ) {
		UF_MSG_WARNING( "lightmap baking: the renderer cannot bake" );
		return;
	}
	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadata = scene.getComponent<ext::ExtSceneBehavior::Metadata>();

	metadata.previous.lights = sceneMetadata.light.max;
	metadata.previous.shadows = sceneMetadata.shadow.max;
	metadata.previous.update = sceneMetadata.shadow.update;

	sceneMetadata.light.max = metadata.max.shadows;
	sceneMetadata.shadow.max = metadata.max.shadows;
	sceneMetadata.shadow.update = metadata.max.shadows;
	sceneMetadata.shadow.world.covers = true; // (its box: the scene's models', as they come in, see the start)
	UF_MSG_DEBUG_IN(Scene, "Temporarily altering shadow limits...");

	this->addHook( "entity:PostInitialization.%UID%", [&](){
		auto& scene = uf::scene::getCurrentScene();
		auto& sceneMetadata = scene.getComponent<ext::ExtSceneBehavior::Metadata>();
		metadata.output = this->resolveURI( metadataJson["baking"]["output"].as<uf::stl::string>(), metadataJson["baking"]["root"].as<uf::stl::string>() );

		metadata.trigger.mode = metadataJson["baking"]["trigger"]["mode"].as( metadata.trigger.mode );
		metadata.trigger.value = metadataJson["baking"]["trigger"]["value"].as( metadata.trigger.value );
		metadata.trigger.quits = metadataJson["baking"]["trigger"]["quits"].as( metadata.trigger.quits );

		if ( metadataJson["baking"]["resolution"].is<size_t>() )
			metadata.size = { metadataJson["baking"]["resolution"].as<size_t>(), metadataJson["baking"]["resolution"].as<size_t>() };

		metadata.max.shadows = metadataJson["baking"]["shadows"].as<size_t>(metadata.max.shadows);
		metadata.max.layers = std::max<size_t>( metadataJson["baking"]["layers"].as<size_t>(metadata.max.layers), 1 );

		metadata.cull = metadataJson["baking"]["cull"].as<bool>();

		uf::renderer::BakeDesc desc;
		desc.size = metadata.size;
		desc.layers = metadata.max.layers;
		desc.samples = metadataJson["baking"]["samples"].as<uint32_t>( desc.samples );
		desc.bounces = metadataJson["baking"]["bounces"].as<uint32_t>( desc.bounces );
		desc.frame = metadataJson["baking"]["frame"].as<uint32_t>( desc.frame );
		desc.rays = metadataJson["baking"]["rays"].as<bool>( desc.rays );
		metadata.bake = uf::renderer::bake( uf::graph::getStorage( scene ).scene, desc );
		if ( !metadata.bake ) { UF_MSG_WARNING( "lightmap baking: the renderer did not start it" ); }
		else { UF_MSG_DEBUG_IN(Scene, "Baking {} lightmaps", metadata.max.layers); }
	});

	// a restart: a bake drawing went with the renderer, asked for again with the next
	this->addHook( "renderer:Lost", [&](){
		if ( !metadata.bake ) return;
		metadata.bake = 0;
		metadata.start.asked = false;
		metadata.start.at = uf::time::current + 2.0;
	});

	metadata.start.at = uf::time::current + 2.0;
	metadata.start.settle = metadataJson["baking"]["settle"].as<float>( metadata.start.settle );
	metadata.start.wait = metadataJson["baking"]["wait"].as<float>( metadata.start.wait );
}
void ext::BakingBehavior::tick( uf::Object& self ) {
	auto& metadata = this->getComponent<ext::BakingBehavior::Metadata>();
	// not started: the static lights (the ones it bakes) are all there and their maps drawn, or it has waited long enough
	if ( !metadata.start.asked && metadata.start.at > 0 && uf::time::current >= metadata.start.at ) {
		size_t lights = 0;
		bool drawn = true;
		for ( auto* entity : uf::scene::getCurrentScene().getGraph() ) {
			if ( !entity->hasComponent<ext::LightBehavior::Metadata>() ) continue;
			auto& light = entity->getComponent<ext::LightBehavior::Metadata>();
			if ( light.dynamic || light.type <= 0 || light.power <= 0 ) continue; // (dynamic or dark: not baked)
			++lights;
			if ( light.shadows && light.map.enabled && light.drawn.frame == 0 ) drawn = false; // (asked for at least once: drawn that frame or the next, before the bake's pass, which is made a frame before it draws)
		}
		if ( lights != metadata.start.lights ) { metadata.start.lights = lights; metadata.start.changed = uf::time::current; }
		// (the world's box, for a sun's map while it goes on: the scene's models' bounds as they are now; one that grew is settled again)
		{
			auto& world = uf::scene::getCurrentScene().getComponent<ext::ExtSceneBehavior::Metadata>().shadow.world;
			constexpr float big = std::numeric_limits<float>::max();
			pod::AABB box{ .min = { big, big, big }, .max = { -big, -big, -big } };
			uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
				if ( !entity->hasComponent<pod::Graph>() ) return;
				const auto bounds = uf::graph::bounds( entity->getComponent<pod::Graph>() );
				if ( bounds.min.x <= bounds.max.x ) { box.min = uf::vector::min( box.min, bounds.min ); box.max = uf::vector::max( box.max, bounds.max ); }
			});
			if ( box.min.x <= box.max.x && ( world.min.x > world.max.x || uf::vector::norm( box.min - world.min ) + uf::vector::norm( box.max - world.max ) > 0.01f ) ) { world.min = box.min; world.max = box.max; metadata.start.changed = uf::time::current; }
		}
		const bool settled = uf::time::current - metadata.start.changed >= metadata.start.settle;
		const bool late = uf::time::current - metadata.start.at >= metadata.start.wait;
		const bool ready = lights > 0 && settled && drawn; // (none yet: a scene's lights may come after it, as assets)
		if ( ready || late ) {
			if ( !ready ) UF_MSG_WARNING( "lightmap baking: starting after {} s without every light ready ({} static lights)", metadata.start.wait, lights );
			metadata.start.asked = true;
			this->callHook( "entity:PostInitialization.%UID%" );
		}
		return;
	}
	if ( !metadata.bake || metadata.initialized.map ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto& sceneMetadata = scene.getComponent<ext::ExtSceneBehavior::Metadata>();

	if ( !uf::renderer::baked( metadata.bake ) ) return;
	if ( !metadata.accumulated ) {
		metadata.accumulated = true;
		UF_MSG_DEBUG_IN(Scene, "Finished the lightmaps");
	}
	bool save = false;
	TIMER(1.0, metadata.trigger.mode == "rendered" || (metadata.trigger.mode == "key" && uf::Window::isKeyPressed(metadata.trigger.value)) ) {
		save = true;
	}
	if ( !save ) return;

	UF_MSG_DEBUG_IN(Scene, "Baking...");
	uf::stl::vector<uf::Image> images;
	for ( size_t i = 0; i < metadata.max.layers; ++i ) images.emplace_back( uf::renderer::bakedLayer( metadata.bake, i ) );
	uf::renderer::destroyBake( metadata.bake );
	metadata.bake = 0;
	// (what is between charts and past their slanted edges, as the light beside it: `baking.dilate` texels out)
	const size_t dilate = this->getComponent<uf::Serializer>()["baking"]["dilate"].as<size_t>( 2 );
	for ( auto& image : images ) uf::lightmap::dilate( image, dilate );

	// the light about places, from what they say of the surfaces of the models they are of (beside them, `<model>.probes`, read with them), for what moves;
	// before they are written (the Dreamcast's copy is made in them)
	{
		const auto directory = uf::io::directory( metadata.output );
		uf::scene::getCurrentScene().process( [&]( uf::Entity* entity ) {
			if ( !entity->hasComponent<pod::Graph>() ) return;
			auto& graph = entity->getComponent<pod::Graph>();
			if ( uf::io::directory( graph.name ) == directory ) uf::graph::bakeAmbient( graph, images );
		});
	}

#if UF_BAKER_SAVE_MULTITHREAD
	auto tasks = uf::thread::schedule(true);
#else
	auto tasks = uf::thread::schedule(false);
#endif
	for ( size_t i = 0; i < images.size(); ++i ) {
		tasks.queue([&, i]{
			auto& image = images[i];
			uf::stl::string filename = uf::string::replace( metadata.output, "%i", TO_STRING(i) );
			bool status = image.save(filename);
			UF_MSG_DEBUG_IN(Scene, "Writing to {}: {}", filename, status);

		// export DC's .dtex (as the Dreamcast gets a lightmap: ext::texconv::dreamcast)
		#if UF_USE_DC_TEXCONV
			ext::texconv::save( ext::texconv::dreamcast( image, true ), filename, false ); // (lightmap.N.dtex: it takes the name's last extension for its own)
		#endif
		});
	}
	uf::thread::execute( tasks );

	UF_MSG_DEBUG_IN(Scene, "Baked.");
	metadata.initialized.map = true;

	sceneMetadata.light.max = metadata.previous.lights;
	sceneMetadata.shadow.max = metadata.previous.shadows;
	sceneMetadata.shadow.update = metadata.previous.update;
	sceneMetadata.shadow.world.covers = false;

	UF_MSG_DEBUG_IN(Scene, "Reverted shadow limits");

	// done: it takes itself off what it is on (a graph's root, or a baker made for it, which whoever made it takes out), once the tick it is in is over
	const size_t uid = this->getUid();
	uf::thread::queue( uf::thread::mainThreadName, [uid]{
		if ( auto* entity = uf::Entity::find( uid ) ) uf::instantiator::unbind( "BakingBehavior", *entity );
	});

	if ( metadata.trigger.quits ) {
		ext::json::Value payload;
		payload["message"] = "Termination after lightmap baking requested.";
		uf::scene::getCurrentScene().queueHook("system:Quit", payload);
	}
}
void ext::BakingBehavior::render( uf::Object& self ){}
void ext::BakingBehavior::destroy( uf::Object& self ){
	auto& metadata = this->getComponent<ext::BakingBehavior::Metadata>();
	if ( !metadata.initialized.map && uf::scene::getCurrentScene().hasComponent<ext::ExtSceneBehavior::Metadata>() ) uf::scene::getCurrentScene().getComponent<ext::ExtSceneBehavior::Metadata>().shadow.world.covers = false; // (given up before it was done)
	uf::renderer::destroyBake( metadata.bake );
	metadata.bake = 0;
}
void ext::BakingBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ) {}
void ext::BakingBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ) {}
#undef this
