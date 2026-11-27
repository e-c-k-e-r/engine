#include <uf/engine/scene/scene.h>
#include <uf/engine/scene/behavior.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/camera/camera.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/debug/draw.h>
#include <uf/utils/io/fmt.h>
#include <uf/utils/io/vfs.h>
#include <uf/engine/ext.h>
#include <uf/utils/memory/cow.h>

#include <mutex>
#include <ranges>

UF_OBJECT_REGISTER_BEGIN(uf::Scene)
//	UF_OBJECT_REGISTER_BEHAVIOR(uf::EntityBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(uf::ObjectBehavior)
	UF_OBJECT_REGISTER_BEHAVIOR(uf::SceneBehavior)
UF_OBJECT_REGISTER_END()
uf::Scene::Scene() UF_BEHAVIOR_ENTITY_CPP_ATTACH(uf::Scene)

#define UF_SCENE_GLOBAL_GRAPH 1
#define UF_TICK_SINGLETHREAD_OVERRIDE 0
#define UF_TICK_MULTITHREAD_OVERRIDE 0
#define UF_SCENE_INVALIDATE_IMMEDIATE 1

#if UF_ENV_DREAMCAST
	#define UF_TICK_FROM_TASKS 0
#else
	#define UF_TICK_FROM_TASKS 1
#endif

#if UF_SCENE_GLOBAL_GRAPH
namespace {
	uf::SceneBehavior::Metadata metadata;

	// the entity list and the tick task lists built from it, published together as one immutable snapshot
	struct GraphCache {
		uf::stl::vector<uf::Entity*> entities;
		pod::Thread::Tasks serial;
		pod::Thread::Tasks parallel;
	};
	uf::stl::cow<GraphCache> graphCache;
	std::atomic<bool> graphInvalidated{false};
	std::mutex graphRebuildMutex;
}
#endif

uf::Entity& uf::Scene::getController() {
#if !UF_SCENE_GLOBAL_GRAPH
	auto& metadata = this->getComponent<uf::SceneBehavior::Metadata>();
#endif
	auto& cache = metadata.cache.controllers;

	auto currentRenderMode = uf::renderer::getCurrentRenderMode();
	if ( currentRenderMode ) {
		auto& name = currentRenderMode->getName();
		if ( auto it = cache.find(name); it != cache.end() && it->second->isValid() ) {
			return *(it->second);
		}
		if ( name.rfind("RT:", 0) == 0 ) {
			auto uid = std::stoi(name.substr(3));
			if ( auto controller = this->findByUid(uid); controller && controller->isValid() ) {
				return *(cache[name] = controller);
			}
		}
	}
	if (auto it = cache.find(""); it != cache.end() && it->second->isValid()) {
		return *(it->second);
	}

	auto controller = this->findByName("Player");
	return *(cache[""] = (controller ? controller : this));
}
const uf::Entity& uf::Scene::getController() const {
	uf::Scene& scene = *const_cast<uf::Scene*>(this);
	return scene.getController();
}

uf::Camera& uf::Scene::getCamera( uf::Entity& controller ) {
#if !UF_SCENE_GLOBAL_GRAPH
	auto& metadata = this->getComponent<uf::SceneBehavior::Metadata>();
#endif
	auto uid = controller.getUid();
	auto& cache = metadata.cache.cameras[uid];
	auto& cachedCamera = cache.camera;
	auto& lastFrame = cache.lastFrame;

	if ( lastFrame != uf::time::frame ) {
		auto& sourceCamera = controller.getComponent<uf::Camera>();
		auto& controllerName = controller.getName();
		if ( controllerName == "Player" ) sourceCamera.update();
		// copy all matrices
		for ( auto i = 0; i < uf::camera::maxViews; ++i ) {
			cachedCamera.setView(sourceCamera.getView(i), i);
			cachedCamera.setProjection(sourceCamera.getProjection(i), i);
		}
		// flatten the transform in the event the parent transform updates later
		auto transform = uf::transform::flatten(sourceCamera.getTransform());
		cachedCamera.setTransform(transform);
		lastFrame = uf::time::frame;

		// handle sky_camera
		if ( auto entity = this->findByName("sky_camera"); entity && controllerName == "Player" ) {
			auto& metadatavalve = entity->getComponent<uf::Serializer>()["valve"];
			float scale = metadatavalve["scale"].as<float>(16.0f);

			auto cameraTransform = entity->getComponent<pod::Transform<>>();
			cameraTransform.position += (transform.position / scale);
			cameraTransform.orientation = transform.orientation;

			uf::Camera skyCamera = sourceCamera;
			skyCamera.setTransform(cameraTransform);
			skyCamera.update();

			int auxOffset = 2;
			for ( auto i = 0; i < 2; ++i ) {
				if ( (i + auxOffset) < uf::camera::maxViews ) {
					cachedCamera.setView(skyCamera.getView(i), i + auxOffset);
					cachedCamera.setProjection(sourceCamera.getProjection(i), i + auxOffset);
				}
			}
		}
	}
	return cachedCamera;
}

// ick
const uf::Camera& uf::Scene::getCamera( const uf::Entity& controller ) const {
	uf::Scene& scene = const_cast<uf::Scene&>(*this);
	uf::Entity& entity = const_cast<uf::Entity&>(controller);
	return scene.getCamera( entity );
}

void uf::Scene::invalidateGraph() {
	graphInvalidated.store( true );
	metadata.cache.controllers.clear();
	metadata.cache.cameras.clear();
}
uf::Scene::Graph uf::Scene::getGraph() {
	auto snapshot = graphCache.snapshot();
	if ( graphInvalidated.load() || snapshot->entities.empty() ) {
		// one thread rebuilds, the rest wait for it and then take what it published
		std::lock_guard<std::mutex> lock( graphRebuildMutex );
		snapshot = graphCache.snapshot();
		if ( graphInvalidated.exchange( false ) || snapshot->entities.empty() ) {
			metadata.cache.controllers.clear();

			GraphCache next;
			next.serial = uf::thread::schedule(false);
			next.parallel = uf::thread::schedule(true, false);

			this->process([&]( uf::Entity* entity ) {
				if ( !entity->hasComponent<uf::ObjectBehavior::Metadata>() ) return;
				auto& eMetadata = entity->getComponent<uf::ObjectBehavior::Metadata>();
				if ( eMetadata.system.ignoreGraph ) return;

				next.entities.emplace_back(entity);

			#if UF_TICK_FROM_TASKS
				auto* self = (uf::Object*) entity;
				auto/*&*/ behaviorGraph = entity->getGraph();

				#if UF_TICK_MULTITHREAD_OVERRIDE
					for ( auto fun : behaviorGraph.tick.serial ) next.parallel.queue([=]{ fun(*self); });
					for ( auto fun : behaviorGraph.tick.parallel ) next.parallel.queue([=]{ fun(*self); });
				#elif UF_TICK_SINGLETHREAD_OVERRIDE
					for ( auto fun : behaviorGraph.tick.serial ) next.serial.queue([=]{ fun(*self); });
					for ( auto fun : behaviorGraph.tick.parallel ) next.serial.queue([=]{ fun(*self); });
				#else
					for ( auto fun : behaviorGraph.tick.serial ) next.serial.queue([=]{ fun(*self); });
					// one task per entity for its async behaviours, run in order: queued one by one they ran concurrently with each other on the same
					// entity (TSAN: PlayerInput writing while Movement/Camera/Interaction read it); different entities still run in parallel
					if ( !behaviorGraph.tick.parallel.empty() ) next.parallel.queue([=, funs = behaviorGraph.tick.parallel]{ for ( auto& fun : funs ) fun(*self); });
				#endif
			#endif
			});

			graphCache.publish( std::move( next ) );
			snapshot = graphCache.snapshot();
			uf::renderer::states::rebuild = true;
		}
	}
	return Graph( std::shared_ptr<const Graph::container_t>( snapshot, &snapshot->entities ) );
}

uf::stl::vector<uf::Scene*> uf::scene::scenes;
bool uf::scene::printTaskCalls = false;

uf::Scene& uf::scene::loadScene( const uf::stl::string& name, const uf::stl::string& _filename ) {
	uf::Scene* scene = uf::instantiator::objects->has( name ) ? (uf::Scene*) &uf::instantiator::instantiate( name ) : new uf::Scene;
	uf::scene::scenes.emplace_back( scene );

	uf::stl::string filename = _filename;
	if ( _filename == "" ) filename = FMT_FORMAT("/{}/scene.json", uf::string::lowercase(name));
	scene->load(filename);

	auto& metadata = scene->getComponent<uf::SceneBehavior::Metadata>();
	auto& metadataObject = scene->getComponent<uf::ObjectBehavior::Metadata>();
	auto mountUri = FMT_FORMAT("://{}", uf::vfs::resolveBase( metadataObject.system.root ) );
	auto mount = uf::vfs::mount( uf::vfs::createDiskMount( mountUri, 200 ) );
	metadata.mount.hash = mount.hash;

	auto& metadataJson = scene->getComponent<uf::Serializer>();
	metadataJson["system"]["scene"] = name;


#if UF_USE_VULKAN
	if ( uf::renderer::settings::pipelines::rt ) uf::instantiator::bind( "RayTraceSceneBehavior", *scene );
	if ( uf::renderer::settings::pipelines::vxgi ) uf::instantiator::bind( "VoxelizerSceneBehavior", *scene );
#endif
	scene->initialize();

	return *scene;
}
uf::Scene& uf::scene::loadScene( const uf::stl::string& name, const uf::Serializer& data ) {
	uf::Scene* scene = uf::instantiator::objects->has( name ) ? (uf::Scene*) &uf::instantiator::instantiate( name ) : new uf::Scene;
	uf::scene::scenes.emplace_back( scene );
	if ( data != "" ) scene->load(data);

	auto& metadataJson = scene->getComponent<uf::Serializer>();
	metadataJson["system"]["scene"] = name;
#if UF_USE_VULKAN
	if ( uf::renderer::settings::pipelines::rt ) uf::instantiator::bind( "RayTraceSceneBehavior", *scene );
	if ( uf::renderer::settings::pipelines::vxgi ) uf::instantiator::bind( "VoxelizerSceneBehavior", *scene );
#endif
	scene->initialize();

	return *scene;
}
void uf::scene::unloadScene() {
	uf::Scene* current = uf::scene::scenes.back();
	current->queueDeletion();

	{
		auto& metadataScene = current->getComponent<uf::SceneBehavior::Metadata>();
		uf::vfs::unmount( metadataScene.mount.hash );
	}
	
	// destroy graph
	if ( current->hasComponent<pod::Graph::Storage>() ) {
		uf::graph::destroy( current->getComponent<pod::Graph::Storage>() );
	}
	// destroy physics state
	if ( current->hasComponent<pod::World>() ) {
		uf::physics::destroy( *current );
	}

	// mark rendermodes as disabled immediately
	auto graph = current->getGraph();
	for ( auto entity : std::views::reverse( graph ) ) {
		if ( entity->hasComponent<uf::renderer::RenderTargetRenderMode>() ) {
			auto& renderMode = entity->getComponent<uf::renderer::RenderTargetRenderMode>();
			auto& blitter = renderMode.getBlitter();
			renderMode.execute = false;
			blitter.process = false;
		}
		if ( entity->hasComponent<uf::renderer::DeferredRenderMode>() ) {
			auto& renderMode = entity->getComponent<uf::renderer::DeferredRenderMode>();
			auto& blitter = renderMode.getBlitter();
			renderMode.execute = false;
			blitter.process = false;
		}
	}

	uf::renderer::states::rebuild = true;
	uf::renderer::states::resized = true;
	
	uf::scene::scenes.pop_back();
}
uf::Scene& uf::scene::getCurrentScene() {
	if ( uf::scene::scenes.empty() ) {
		return uf::Entity::null.as<uf::Scene>();
	}

	return *uf::scene::scenes.back();
}
void uf::scene::invalidateGraphs() {
	for ( auto scene : uf::scene::scenes ) {
		if ( !scene ) continue;
		scene->invalidateGraph();
	}
}

void uf::scene::tick() {
	if ( scenes.empty() ) return;

	auto& scene = uf::scene::getCurrentScene();
	auto graph = scene.getGraph();
	
//	uf::physics::tick( scene );

#if !UF_SCENE_GLOBAL_GRAPH
	auto& metadata = scene.getComponent<uf::SceneBehavior::Metadata>();
#endif

#if UF_TICK_FROM_TASKS
	// only dispatch if we have tasks that requested parallelization
	// (the cache is the one the graph above came from unless something invalidated it in between, which only changes next frame's lists)
	auto cache = graphCache.snapshot();
	// copy because executing from the tasks erases them all
	auto tasks = *cache;
	if ( !tasks.parallel.empty() ) {
		auto workers = uf::thread::execute( tasks.parallel );
		uf::thread::execute( tasks.serial );
		uf::thread::wait( workers );
	} else
#endif
	for ( auto entity : std::views::reverse( graph ) ) entity->tick();
	uf::graph::tick();

	uf::debug::draw( uf::time::delta );
}
void uf::scene::render() {
	if ( scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto graph = scene.getGraph();
	for ( auto entity : std::views::reverse( graph ) ) entity->render();
	uf::graph::render();
}
void uf::scene::destroy() {
	while ( !scenes.empty() ) unloadScene();
}