#include <uf/engine/scene/awake.h>
#include <uf/utils/time/time.h>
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

#if UF_SCENE_GLOBAL_GRAPH
namespace {
	uf::SceneBehavior::Metadata metadata;

	// the entity list and the behaviours to tick on them, published together as one immutable snapshot
	struct GraphCache {
		// one entity's tick functions, taken from its behaviour graph; run in order
		struct Ticker {
			uf::Object* self;
			uf::stl::vector<pod::Behavior::function_t> functions;
			// the sleep channel of each function that has one (parallel to `functions`, empty when none does) and the entity's wake block: a tick is skipped while the entity's verdict
			// for its channel is its current token (see uf::scene::registerSleeper). The pointer is good while the entity is: the graph is made again when one goes
			uf::stl::vector<uint8_t> channels;
			const uf::Component::WakeToken* wake = NULL;
			bool asleep( size_t i ) const { return !channels.empty() && channels[i] != 0xff && wake->sleptAt[channels[i]] == wake->value.load( std::memory_order_seq_cst ); }
			bool allAsleep() const {
				if ( channels.empty() ) return false;
				for ( size_t i = 0; i < channels.size(); ++i ) if ( !asleep( i ) ) return false;
				return true;
			}
		};
		// an entity with something to tick: where its tickers are (-1: none of that kind). Numbered in the order the ticks run: the scheduler (uf::scene::Awake) works in these
		struct Entry {
			const uf::Component::WakeToken* wake = NULL;
			int32_t serial = -1;
			int32_t parallel = -1;
		};

		uint64_t generation = 0; // (which list this is: the scheduler starts over when it changes)
		uf::stl::vector<uf::Entity*> entities;
		uf::stl::vector<Entry> entries;
		uf::stl::vector<Ticker> serial;   // run on the calling thread, entity by entity
		uf::stl::vector<Ticker> parallel; // handed out to the worker threads one entity at a time; an entity's behaviours never overlap each other
		// whether every tick of entry `i` is asleep (so the scheduler can park it)
		bool asleep( size_t i ) const {
			const auto& entry = entries[i];
			return ( entry.serial < 0 || serial[entry.serial].allAsleep() ) && ( entry.parallel < 0 || parallel[entry.parallel].allAsleep() );
		}
		uf::stl::vector<uf::Object*> render; // the entities with something to render, in graph order (nearly none do: the render pass used to ask every one)
	};
	uf::stl::cow<GraphCache> graphCache;
	// which of those entities may have a tick to run, for the list above (`awakeFor` is its generation); only the scene tick, on the main thread, touches them
	uf::scene::Awake& awake = *new uf::scene::Awake; // (never destroyed: an entity destroyed at exit still looks at its queue)
	uint64_t awakeFor = 0;
	uint64_t generations = 0; // (under graphRebuildMutex)
	// the behaviors whose ticks can sleep (registered by the behaviors themselves, at static initialization)
	uf::stl::unordered_map<void(*)( uf::Object& ), size_t>& sleepers() {
		static uf::stl::unordered_map<void(*)( uf::Object& ), size_t> map;
		return map;
	}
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
				if ( !entity->getGraph().render.empty() ) next.render.emplace_back( (uf::Object*) entity );

				auto* self = (uf::Object*) entity;
				auto& behaviorGraph = entity->getGraph();
				// not queued behaviour by behaviour: the ones that ran concurrently on the same entity raced (TSAN: PlayerInput writing while Movement/Camera/Interaction read it)
				auto sleepChannelsOf = [&]( GraphCache::Ticker& ticker ) {
					ticker.wake = self->wakeBlock();
					bool any = false;
					ticker.channels.assign( ticker.functions.size(), 0xff );
					for ( size_t i = 0; i < ticker.functions.size(); ++i ) {
						auto it = ::sleepers().find( ticker.functions[i] );
						if ( it != ::sleepers().end() ) { ticker.channels[i] = (uint8_t) it->second; any = true; }
					}
					if ( !any ) ticker.channels.clear();
				};
				GraphCache::Entry entry{ self->wakeBlock() };
				if ( !behaviorGraph.tick.serial.empty() ) { entry.serial = (int32_t) next.serial.size(); sleepChannelsOf( next.serial.emplace_back( GraphCache::Ticker{ self, behaviorGraph.tick.serial } ) ); }
				if ( !behaviorGraph.tick.parallel.empty() ) { entry.parallel = (int32_t) next.parallel.size(); sleepChannelsOf( next.parallel.emplace_back( GraphCache::Ticker{ self, behaviorGraph.tick.parallel } ) ); }
				if ( entry.serial >= 0 || entry.parallel >= 0 ) next.entries.emplace_back( entry );
			});

			next.generation = ++generations;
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
void uf::scene::registerSleeper( void (*tick)( uf::Object& ), size_t channel ) {
	::sleepers()[tick] = channel;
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

	// (the cache is the one the graph above came from unless something invalidated it in between, which only changes next frame's lists)
	auto cache = graphCache.snapshot();
	// the entities that may have a tick to run: a new list starts with every entity that is not asleep, after that the ones whose behaviors all sleep are parked after their tick and
	// not visited again until a wake() puts them back (what used to be one read of every entity, every frame, to find that it was asleep)
	{
		UF_PROFILE_ZONE("scene awake");
		uf::Component::wakeDue( uf::time::current ); // (the entities that asked to be woken at a time: see Component::wakeAt)
		if ( awakeFor != cache->generation ) {
			uf::stl::vector<const uf::Component::WakeToken*> tokens;
			tokens.reserve( cache->entries.size() );
			for ( auto& entry : cache->entries ) tokens.emplace_back( entry.wake );
			awake.reset( tokens );
			awakeFor = cache->generation;
			awake.park( [&]( size_t i ){ return cache->asleep( i ); } );
		} else awake.drain();
	}
	if ( uf::profile::enabled ) {
		size_t serial = 0, parallel = 0;
		for ( auto i : awake.entries() ) { serial += cache->entries[i].serial >= 0; parallel += cache->entries[i].parallel >= 0; }
		uf::profile::count( "entities awake: serial", serial );
		uf::profile::count( "entities awake: parallel", parallel );
	}
	// the async behaviours: one task per worker, each pulling the next entity off a shared counter (no per-entity task object, and the load balances itself). The ring is waited
	// for before the serial one starts, so with one worker (or none: the Dreamcast has one) a task has nothing to run beside and the entities are ticked here instead
	if ( !cache->parallel.empty() ) {
		const auto& awakeList = awake.entries();
		auto tickAsync = [&cache]( size_t index ) {
			const auto& entry = cache->entries[index];
			if ( entry.parallel < 0 ) return;
			auto& ticker = cache->parallel[entry.parallel];
			for ( size_t k = 0; k < ticker.functions.size(); ++k ) {
				if ( ticker.asleep( k ) ) continue;
				auto fun = ticker.functions[k];
				if ( uf::profile::enabled ) { auto start = uf::profile::now(); fun( *ticker.self ); uf::profile::behavior( (const void*) fun, uf::profile::now() - start ); } // (`profile behaviors`)
				else fun( *ticker.self );
			}
		};
		const size_t count = uf::thread::workers > 1 ? std::min<size_t>( uf::thread::workers, awakeList.size() ) : 0;
		if ( count == 0 ) {
			UF_PROFILE_ZONE("scene async behaviors");
			for ( auto index : awakeList ) tickAsync( index );
		} else {
			std::atomic<size_t> next{0};
			auto tasks = uf::thread::schedule( true, false );
			for ( size_t i = 0; i < count; ++i ) tasks.queue([&next, &awakeList, &tickAsync]{
				UF_PROFILE_ZONE("scene async behavior task"); // (one per worker per frame: it is what the allocations of the behaviours run there are counted against)
				for ( size_t n = next.fetch_add( 1 ); n < awakeList.size(); n = next.fetch_add( 1 ) ) tickAsync( awakeList[n] );
			});
			// two rings, in order: the async behaviours (all workers), then the serial ones on this thread. They used to overlap, which let a serial behaviour read an entity's state
			// (player camera and input, audio emitters) while its async behaviours wrote it: TSAN found them. The overlap bought ~0.05 ms in dark, so it is not worth the races.
			UF_PROFILE_ZONE("scene async behaviors");
			auto workers = uf::thread::execute( tasks );
			uf::thread::wait( workers );
		}
	}
	awake.drain(); // (what the async behaviours woke gets its serial tick this frame)
	{
		UF_PROFILE_ZONE("scene serial behaviors");
		for ( auto index : awake.entries() ) {
			const auto& entry = cache->entries[index];
			if ( entry.serial < 0 ) continue;
			auto& ticker = cache->serial[entry.serial];
			for ( size_t i = 0; i < ticker.functions.size(); ++i ) {
				if ( ticker.asleep( i ) ) continue;
				auto fun = ticker.functions[i];
				if ( uf::profile::enabled ) { auto start = uf::profile::now(); fun( *ticker.self ); uf::profile::behavior( (const void*) fun, uf::profile::now() - start ); }
				else fun( *ticker.self );
			}
		}
	}
	{ UF_PROFILE_ZONE("scene awake"); awake.park( [&]( size_t i ){ return cache->asleep( i ); } ); }
	{ UF_PROFILE_ZONE("graph tick"); uf::graph::tick(); }

	uf::debug::draw( uf::time::delta );
}
void uf::scene::render() {
	if ( scenes.empty() ) return;
	auto& scene = uf::scene::getCurrentScene();
	auto graph = scene.getGraph();
	{ UF_PROFILE_ZONE("scene render"); auto cache = graphCache.snapshot(); for ( auto entity : std::views::reverse( cache->render ) ) entity->render(); }
	{ UF_PROFILE_ZONE("graph render"); uf::graph::render(); }
}
void uf::scene::destroy() {
	while ( !scenes.empty() ) unloadScene();
}