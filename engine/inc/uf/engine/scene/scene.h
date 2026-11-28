#pragma once

#include <uf/engine/object/object.h>
#include <uf/utils/camera/camera.h>

#include <memory>

#define UF_SCENE_USE_GRAPH 1

namespace uf {
	class UF_API Scene : public uf::Object {
	public:
		Scene();

		uf::Entity& getController();
		const uf::Entity& getController() const;

		// A stable, immutable view of the scene's entities (copy-on-write): invalidateGraph() makes the next getGraph() rebuild and publish a new one, and a Graph
		// that was already handed out never changes, so it is safe to iterate while entities are added or removed. Copying one is a refcount.
		// Reverse order: `for ( auto entity : std::views::reverse( graph ) )`.
		class Graph {
		public:
			typedef uf::stl::vector<uf::Entity*> container_t;

			explicit Graph( std::shared_ptr<const container_t> pointer ) : m_pointer( std::move( pointer ) ) {}

			container_t::const_iterator begin() const { return m_pointer->begin(); }
			container_t::const_iterator end() const { return m_pointer->end(); }
			size_t size() const { return m_pointer->size(); }
			bool empty() const { return m_pointer->empty(); }
			uf::Entity* operator[]( size_t i ) const { return (*m_pointer)[i]; }
			const container_t& get() const { return *m_pointer; }
		private:
			std::shared_ptr<const container_t> m_pointer;
		};
		Graph getGraph();
		void invalidateGraph();

		template<typename T> T& getController() {
			return this->getController().as<T>();
		}
		template<typename T> const T& getController() const {
			return this->getController().as<T>();
		}

		uf::Camera& getCamera( uf::Entity& );
		const uf::Camera& getCamera( const uf::Entity& ) const;
	};

	namespace scene {
		extern UF_API uf::stl::vector<uf::Scene*> scenes;
		extern UF_API bool printTaskCalls;
	//	extern UF_API uf::stl::vector<uf::Entity*> graph;
	//	extern UF_API bool queuedInvalidation;
	//	extern UF_API bool useGraph;
	//	void UF_API invalidateGraph();
	//	uf::stl::vector<uf::Entity*> UF_API generateGraph( bool = false );
		
		void UF_API invalidateGraphs();

		// A behavior whose tick can be skipped, on one of the entity's sleep channels (uf::Component::sleepChannels): when its tick finds nothing to do it calls
		// entity.sleepAt( channel, token ) with the token it read at the start (uf::Component::wakeToken()), and the scene does not call it again until the entity is woken
		// (entity.wake(): a hook queued, a collision, a component added or removed, a sound started...).
		enum SleepChannel : size_t { SLEEP_OBJECT = 0, SLEEP_LUA = 1, SLEEP_AUDIO = 2, SLEEP_LIGHT = 3, SLEEP_GRAPH = 4 };
		void UF_API registerSleeper( void (*tick)( uf::Object& ), size_t channel );

		Scene& UF_API getCurrentScene();
		Scene& UF_API loadScene( const uf::stl::string& name, const uf::stl::string& filename = "" );
		Scene& UF_API loadScene( const uf::stl::string& name, const uf::Serializer& );
		void UF_API unloadScene();

		void UF_API tick();
		void UF_API render();
		void UF_API destroy();
	}
}

#include "behavior.h"