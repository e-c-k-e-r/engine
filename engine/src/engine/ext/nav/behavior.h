#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/nav/nav.h>
#include <uf/utils/math/vector.h>

namespace ext {
	namespace NavBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// The navigation mesh of a scene (uf/engine/nav/nav.h), read from the file that it says, and where characters can ask for a way. It goes on the entity that has the map's graph, or any entity of the scene (it
		// finds the graph that has a world, to know where the map is: the mesh is in the map's space).
		//
		//   "nav": { "file": "valve://maps/cs_office.nav",   // a Source navigation mesh (the games ship them with their maps, in the VPKs)
		//            "radius": 0.3,                             // how far from a corner a way keeps (the body of what walks it)
		//            "debug": { "draw": false, "range": 25 } } // the areas near the controller, and the way that `nav goto` found
		//
		// The console's `nav` says what it has (`nav`, `nav here`, `nav places`, `nav path x y z x y z`, `nav goto x y z`, `nav draw [on|off]`).
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				uf::stl::string file = "";
				float radius = 0.3f;
				struct {
					bool draw = false;
					float range = 25.0f;
				} debug;
			} settings;
			uf::nav::Mesh mesh;
			// mesh made of the physics world (`nav build`), kept until `nav use generated`
			uf::nav::Mesh generated;
			std::shared_ptr<uf::nav::Builder> builder;
			struct {
				float height = 1.8f, radius = 0.3f, step = 0.45f, slope = 0.7f;
				float top = 0.0f, bottom = 0.0f;
				double started = 0.0;
			} build;
			uf::stl::string loaded = "";
			uf::stl::string error = "";
			size_t host = 0;
			uf::nav::Path shown;
		);

		// Where the mesh of the scene is, if it has one (the first that was made)
		bool UF_API available();
		// route between two points, false without a mesh or area at either end
		bool UF_API route( const pod::Vector3f& from, const pod::Vector3f& to, uf::nav::Path& path );
		// The place (the room's name) of the area that a point of the world is on, "" for none
		uf::stl::string UF_API placeAt( const pod::Vector3f& at );
		// The middle of the area of a place that is nearest to a point (the world's); false if the mesh has no such place
		bool UF_API placeTarget( const pod::Vector3f& from, const uf::stl::string& place, pod::Vector3f& at );
		// y of the mesh surface under a point, within `above` over and `below` under
		bool UF_API floorAt( const pod::Vector3f& at, float above, float below, float& y );
	}
}
