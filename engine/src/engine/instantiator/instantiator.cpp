#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/object/object.h>
#include <uf/engine/object/behavior.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/memory/unordered_set.h>
#include <assert.h>

namespace {
	std::mutex queueMutex;
	uf::stl::vector<uf::Entity*> queued; // taken out since the last collect
	// taken out before it: the frame they were taken out in may have recorded and submitted draws of their buffers, the one after waited for those and recorded without them (queueDeletion asks for a rebuild)
	uf::stl::vector<uf::Entity*> held;
}

pod::NamedTypes<pod::Instantiator>* uf::instantiator::objects = NULL;
//pod::NamedTypes<pod::Behavior>* uf::instantiator::behaviors = NULL;
uf::stl::unordered_map<uf::stl::string, pod::Behavior>* uf::instantiator::behaviors = NULL;

uf::Entity* uf::instantiator::reuse( size_t size ) {
	uf::Entity* laxed = NULL;
/*
	auto& allocations = uf::Entity::memoryPool.allocations();
	for ( auto& allocation : allocations ) {
		uf::Entity* e = (uf::Entity*) (allocation.pointer);
		// no scenes
		if ( std::find( uf::scene::scenes.begin(), uf::scene::scenes.end(), (uf::Scene*) e ) != uf::scene::scenes.end() ) continue;
		if ( e->hasComponent<uf::ObjectBehavior::Metadata>() ) {
			auto& metadata = e->getComponent<uf::ObjectBehavior::Metadata>();
			if ( metadata.system.markedForDeletion ) {
				if ( allocation.size == size ) return e;
				if ( allocation.size > size ) laxed = e;
				continue;
			}
		}
		// only orphaned
		if ( e->hasParent() ) continue;
		// only destroyed entities 
		if ( e->getName() == "Entity" || e->getUid() > 0 ) continue;

		if ( allocation.size == size ) return e;
		if ( allocation.size > size ) laxed = e;
	}
*/
	return laxed;
}
size_t uf::instantiator::collect( bool everything ) {
/*
	uf::stl::vector<uf::Entity*> queued;
	size_t collected = 0;
	auto& allocations = uf::Entity::memoryPool.allocations();
	auto& scene = uf::scene::getCurrentScene();

	for ( auto& allocation : allocations ) {
		uf::Entity* e = (uf::Entity*) (allocation.pointer);
		// no scenes
		// if ( std::find( uf::scene::scenes.begin(), uf::scene::scenes.end(), (uf::Scene*) e ) != uf::scene::scenes.end() ) continue;
		// not current scene
		if ( e->getUid() == scene.getUid() ) continue;

		if ( e->hasComponent<uf::ObjectBehavior::Metadata>() ) {
			auto& metadata = e->getComponent<uf::ObjectBehavior::Metadata>();
			if ( metadata.system.markedForDeletion ) goto FREE;
		}
		// only orphaned
		if ( e->hasParent() ) continue;
		// uninitialized
		if ( e->getName() == "Entity" && !e->isValid() ) continue;
	FREE:
		// UF_MSG_DEBUG("Freeing: {}", uf::string::toString(e->as<uf::Object>()));
		queued.emplace_back( (uf::Entity*) allocation.pointer );
	}
*/
	uf::stl::vector<uf::Entity*> freeing;
	{
		std::lock_guard<std::mutex> lock( ::queueMutex );
		freeing = std::move( ::held );
		::held = std::move( ::queued );
		::queued.clear();
		if ( everything ) { freeing.insert( freeing.end(), ::held.begin(), ::held.end() ); ::held.clear(); }
	}
	// an entity must not be freed twice, however it ended up in the queue twice
	{
		uf::stl::unordered_set<uf::Entity*> seen;
		seen.reserve( freeing.size() );
		freeing.erase( std::remove_if( freeing.begin(), freeing.end(), [&]( uf::Entity* p ){ return !seen.insert( p ).second; } ), freeing.end() );
	}

	// scenes last, told apart before any is freed (a second pass asked the freed ones)
	std::stable_partition( freeing.begin(), freeing.end(), []( uf::Entity* p ){ return !p->hasComponent<uf::SceneBehavior::Metadata>(); } );
	for ( auto* p : freeing ) uf::instantiator::free( p );

	return freeing.size();
}

uf::Entity* uf::instantiator::alloc( size_t size ) {
	// auto* reused = reuse( size ); if ( reused ) return reused;
#if UF_MEMORYPOOL_INVALID_MALLOC
	uf::MemoryPool& memoryPool = uf::Entity::memoryPool.size() > 0 ? uf::Entity::memoryPool : uf::memoryPool::global;
	return (uf::Entity*) memoryPool.alloc( size );
#else
	uf::Entity* pointer = NULL;
	uf::MemoryPool* memoryPool = NULL;
	if ( uf::Entity::memoryPool.size() > 0 ) memoryPool = &uf::Entity::memoryPool;
	else if ( uf::memoryPool::global.size() > 0 ) memoryPool = &uf::memoryPool::global;

	if ( memoryPool ) pointer = (uf::Entity*) memoryPool->alloc( size );
	else pointer = (uf::Entity*) uf::allocator::malloc_m( size );

	return pointer;
#endif
}
void uf::instantiator::free( uf::Entity* pointer ) {
	if ( !pointer ) return;
	if ( pointer->isValid() ) pointer->destroy();
	pointer->~Entity();

#if UF_MEMORYPOOL_INVALID_FREE
	uf::MemoryPool& memoryPool = uf::Entity::memoryPool.size() > 0 ? uf::Entity::memoryPool : uf::memoryPool::global;
	memoryPool.free( (void*) pointer );
#else
	uf::MemoryPool* memoryPool = NULL;
	if ( uf::Entity::memoryPool.size() > 0 ) memoryPool = &uf::Entity::memoryPool;
	else if ( uf::memoryPool::global.size() > 0 ) memoryPool = &uf::memoryPool::global;

	if ( memoryPool ) memoryPool->free( (void*) pointer );
	else uf::allocator::free_m( (void*) pointer );

#endif
}
bool uf::instantiator::valid( uf::Entity* pointer ) {
#if UF_MEMORYPOOL_INVALID_FREE
	uf::MemoryPool& memoryPool = uf::Entity::memoryPool.size() > 0 ? uf::Entity::memoryPool : uf::memoryPool::global;
	return memoryPool.exists( pointer );
#else
	uf::MemoryPool* memoryPool = NULL;
	if ( uf::Entity::memoryPool.size() > 0 ) memoryPool = &uf::Entity::memoryPool;
	else if ( uf::memoryPool::global.size() > 0 ) memoryPool = &uf::memoryPool::global;

	return memoryPool ? memoryPool->exists( pointer ) : pointer && pointer->isValid();
#endif
}

void uf::instantiator::registerBehavior( const uf::stl::string& name, const pod::Behavior& behavior ) {
	if ( !uf::instantiator::behaviors ) uf::instantiator::behaviors = new uf::stl::unordered_map<uf::stl::string, pod::Behavior>;
	(*uf::instantiator::behaviors)[name] = behavior;
#if UF_INSTANTIATOR_ANNOUNCE
	UF_MSG_DEBUG_IN(Engine, "Registered behavior for {} | {}", name, behavior.type.name().str());
#endif
}
void uf::instantiator::registerBinding( const uf::stl::string& object, const uf::stl::string& behavior ) {
	if ( !objects ) objects = new pod::NamedTypes<pod::Instantiator>;
	if ( !behaviors ) behaviors = new uf::stl::unordered_map<uf::stl::string, pod::Behavior>;
	auto& instantiator = uf::instantiator::objects->get( object );
	instantiator.behaviors.emplace_back( behavior );
	
#if UF_INSTANTIATOR_ANNOUNCE
	UF_MSG_DEBUG_IN(Engine, "Registered binding: {} and {}: {}", object, behavior, instantiator.behaviors.size());
#endif
}

uf::Entity& uf::instantiator::instantiate( const uf::stl::string& name ) {
	if ( !uf::instantiator::objects->has( name ) ) {
		auto& object = uf::instantiator::instantiate<uf::Object>();
		return *((uf::Entity*) &object);
	}
	auto& instantiator = uf::instantiator::objects->get( name );
	auto& entity = *instantiator.function();
	bind( name, entity );
	return entity;
}

void UF_API uf::instantiator::queueDeletion( uf::Entity& entity ) {
	std::lock_guard<std::mutex> lock( ::queueMutex );
	::queued.emplace_back( &entity );
}

void uf::instantiator::bind( const uf::stl::string& name, uf::Entity& entity ) {
	// was actually a behavior name, single bind
	if ( !uf::instantiator::objects->has( name, false ) ) {
		if ( uf::instantiator::behaviors->count( name ) == 0 ) return;
		auto& behavior = (*uf::instantiator::behaviors)[name];
	#if UF_INSTANTIATOR_ANNOUNCE
		UF_MSG_DEBUG_IN(Engine, "Attaching {} | {} to {}", name, behavior.type.name().str(), entity.getName());
	#endif
		entity.addBehavior(behavior);
		return;
	}
	auto& instantiator = uf::instantiator::objects->get( name );
	for ( auto& name : instantiator.behaviors ) {
		auto& behavior = (*uf::instantiator::behaviors)[name];
	#if UF_INSTANTIATOR_ANNOUNCE
		UF_MSG_DEBUG_IN(Engine, "Attaching {} | {} to {}", name, behavior.type.name().str(), entity.getName());
	#endif
		entity.addBehavior(behavior);
	}
}

void uf::instantiator::unbind( const uf::stl::string& name, uf::Entity& entity ) {
	// was actually a behavior name, single bind
	if ( !uf::instantiator::objects->has( name, false ) ) {
		if ( uf::instantiator::behaviors->count( name ) == 0 ) return; // mirrored from bind: bail on unknown, the subscript below inserts a default behavior
		auto& behavior = (*uf::instantiator::behaviors)[name];
		entity.removeBehavior(behavior);
		return;
	}
	auto& instantiator = uf::instantiator::objects->get( name );
	for ( auto& name : instantiator.behaviors ) {
		auto& behavior = (*uf::instantiator::behaviors)[name];
		entity.removeBehavior(behavior);
	}
}