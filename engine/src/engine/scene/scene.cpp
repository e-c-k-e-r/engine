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
#include <uf/utils/debug/profile.h>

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

	// the entity list and the behaviours to tick on them, published together as one immutable snapshot
	struct GraphCache {
		// one entity's tick functions, taken from its behaviour graph; run in order
		struct Ticker {
			uf::Object* self;
			uf::stl::vector<pod::Behavior::function_t> functions;
		};
		uf::stl::vector<uf::Entity*> entities;
		uf::stl::vector<Ticker> serial;   // run on the calling thread, entity by entity
		uf::stl::vector<Ticker> parallel; // handed out to the worker threads one entity at a time; an entity's behaviours never overlap each other
	};
	uf::stl::cow<GraphCache> graphCache;
	std::atomic<bool> graphInvalidated{false};
	std::mutex graphRebuildMutex;

	// getController()/getCamera() are called from the main thread, render threads and async behaviours at once; these guard the two caches in metadata.cache
	std::mutex controllerCacheMutex;
	std::mutex cameraCacheMutex;
}
#endif

uf::Entity& uf::Scene::getController() {
#if !UF_SCENE_GLOBAL_GRAPH
	auto& metadata = this->getComponent<uf::SceneBehavior::Metadata>();
#endif
	std::lock_guard<std::mutex> lock( controllerCacheMutex );
	auto& cache = metadata.cache.controllers;

	auto currentRenderMode = uf::renderer::getCurrentRenderMode();
	if ( currentRenderMode ) {
		auto& name = currentRenderMode->getName();
		if ( auto it = cache.find(name); it != cache.end() && uf::Entity::alive( it->second.first, it->second.second ) ) {
			return *(it->second.first);
		}
		if ( name.rfind("RT:", 0) == 0 ) {
			auto uid = std::stoi(name.substr(3));
			if ( auto controller = this->findByUid(uid); controller && controller->isValid() ) {
				cache[name] = { controller, controller->getUid() };
				return *controller;
			}
		}
	}
	if ( auto it = cache.find(""); it != cache.end() && uf::Entity::alive( it->second.first, it->second.second ) ) {
		return *(it->second.first);
	}

	auto controller = this->findByName("Player");
	uf::Entity* chosen = controller ? controller : this;
	cache[""] = { chosen, chosen->getUid() };
	return *chosen;
}
const uf::Entity& uf::Scene::getController() const {
	uf::Scene& scene = *const_cast<uf::Scene*>(this);
	return scene.getController();
}

uf::Camera& uf::Scene::getCamera( uf::Entity& controller ) {
#if !UF_SCENE_GLOBAL_GRAPH
	auto& metadata = this->getComponent<uf::SceneBehavior::Metadata>();
#endif
	// the returned camera lives in the map (nodes are never erased, see invalidateGraph) but is rewritten once per frame under this lock
	std::lock_guard<std::mutex> lock( cameraCacheMutex );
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
	{ std::lock_guard<std::mutex> lock( controllerCacheMutex ); metadata.cache.controllers.clear(); }
	// not clear(): another thread may be holding a reference to a cached camera; make every entry refresh on its next use instead
	{ std::lock_guard<std::mutex> lock( cameraCacheMutex ); for ( auto& pair : metadata.cache.cameras ) pair.second.lastFrame = ~(decltype(pair.second.lastFrame)) 0; }
}
uf::Scene::Graph uf::Scene::getGraph() {
	auto snapshot = graphCache.snapshot();
	if ( graphInvalidated.load() || snapshot->entities.empty() ) {
		// one thread rebuilds, the rest wait for it and then take what it published
		std::lock_guard<std::mutex> lock( graphRebuildMutex );
		snapshot = graphCache.snapshot();
		if ( graphInvalidated.exchange( false ) || snapshot->entities.empty() ) {
			{ std::lock_guard<std::mutex> lock( controllerCacheMutex ); metadata.cache.controllers.clear(); }

			GraphCache next;

			this->process([&]( uf::Entity* entity ) {
				if ( !entity->hasComponent<uf::ObjectBehavior::Metadata>() ) return;
				auto& eMetadata = entity->getComponent<uf::ObjectBehavior::Metadata>();
				if ( eMetadata.system.ignoreGraph ) return;

				next.entities.emplace_back(entity);

			#if UF_TICK_FROM_TASKS
				auto* self = (uf::Object*) entity;
				auto& behaviorGraph = entity->getGraph();
				// not queued behaviour by behaviour: the ones that ran concurrently on the same entity raced (TSAN: PlayerInput writing while Movement/Camera/Interaction read it)
				if ( !behaviorGraph.tick.serial.empty() ) next.serial.push_back({ self, behaviorGraph.tick.serial });
				if ( !behaviorGraph.tick.parallel.empty() ) next.parallel.push_back({ self, behaviorGraph.tick.parallel });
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
		uf::physics::terminate( *current );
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
	uf::profile::count( "entities in graph", graph.size() );
	
//	uf::physics::tick( scene );

#if !UF_SCENE_GLOBAL_GRAPH
	auto& metadata = scene.getComponent<uf::SceneBehavior::Metadata>();
#endif

#if UF_TICK_FROM_TASKS
	// only dispatch if we have tasks that requested parallelization
	// (the cache is the one the graph above came from unless something invalidated it in between, which only changes next frame's lists)
	auto cache = graphCache.snapshot();
	if ( !cache->parallel.empty() ) {
		// the async behaviours: one task per worker, each pulling the next entity off a shared counter (no per-entity task object, and the load balances itself)
		std::atomic<size_t> next{0};
		auto tasks = uf::thread::schedule( true, false );
		size_t count = std::min<size_t>( uf::thread::workers, cache->parallel.size() );
		for ( size_t i = 0; i < count; ++i ) tasks.queue([&next, &cache]{
			UF_PROFILE_ZONE("scene async behavior task"); // (one per worker per frame: it is what the allocations of the behaviours run there are counted against)
			const auto& parallel = cache->parallel;
			for ( size_t i = next.fetch_add( 1 ); i < parallel.size(); i = next.fetch_add( 1 ) ) {
				auto& ticker = parallel[i];
				for ( auto fun : ticker.functions ) {
					if ( uf::profile::enabled ) { auto start = uf::profile::now(); fun( *ticker.self ); uf::profile::behavior( (const void*) fun, uf::profile::now() - start ); } // (`profile behaviors`)
					else fun( *ticker.self );
				}
			}
		});
		// two rings, in order: the async behaviours (all workers), then the serial ones on this thread. They used to overlap, which let a serial behaviour read an entity's state
		// (player camera and input, audio emitters) while its async behaviours wrote it: TSAN found them. The overlap bought ~0.05 ms in dark, so it is not worth the races.
		{
			UF_PROFILE_ZONE("scene async behaviors");
			auto workers = uf::thread::execute( tasks );
			uf::thread::wait( workers );
		}
		{
			UF_PROFILE_ZONE("scene serial behaviors");
			uf::profile::count( "entities ticked: serial", cache->serial.size() );
			for ( auto& ticker : cache->serial ) for ( auto fun : ticker.functions ) {
				if ( uf::profile::enabled ) { auto start = uf::profile::now(); fun( *ticker.self ); uf::profile::behavior( (const void*) fun, uf::profile::now() - start ); }
				else fun( *ticker.self );
			}
		}
		uf::profile::count( "entities ticked: parallel", cache->parallel.size() );
	} else
#endif
	for ( auto entity : std::views::reverse( graph ) ) entity->tick();
	{ UF_PROFILE_ZONE("graph tick"); uf::graph::tick(); }

	uf::debug::draw( uf::time::delta );
}
void uf::scene::render() {
	if ( scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto graph = scene.getGraph();
	{ UF_PROFILE_ZONE("scene render"); for ( auto entity : std::views::reverse( graph ) ) entity->render(); }
	{ UF_PROFILE_ZONE("graph render"); uf::graph::render(); }
}
void uf::scene::destroy() {
	while ( !scenes.empty() ) unloadScene();
}