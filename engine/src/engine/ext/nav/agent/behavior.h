#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/nav/nav.h>
#include <uf/utils/math/vector.h>

namespace ext {
	namespace NavAgentBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// A character that walks where the scene's navigation mesh (ext::NavBehavior) lets it: asked to go to a point or a place it finds the way, follows it at its speed, turns to face where it is going, keeps to the floor of the
		// area that it is on, and plays its walk while it moves and its idle when it does not (the animations of its graph: `uf::graph::animate`). It does nothing, and sleeps, until it is asked. It is moved, not simulated:
		// it has no body, so what is in the way that the mesh did not know of is not (a door, a prop that was put there).
		//
		//   "agent": { "speed": 1.4, "turn": 6, "arrive": 0.3, "idle": "idle_subtle", "walk": "walk_all", "stride": 1.4 }
		//
		// `stride` is the speed that the walk animation is of (its own speed is the agent's over it). The console's `agent` lists the agents of the scene and sends them (`agent <name|all> goto <x y z|place>`, `agent <name|all> stop`)
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				float speed = 1.4f;
				float turn = 6.0f; // radians a second
				float arrive = 0.3f; // metres: a step is reached within this
				float stride = 1.4f;
				uf::stl::string idle = "idle_subtle";
				uf::stl::string walk = "walk_all";
			} settings;
			uf::nav::Path path;
			size_t next = 0; // the step that it is going to
			pod::Vector3f from = {}; // where the leg that it is on began
			pod::Vector3f goal = {};
			bool moving = false;
			bool grounded = false; // put on the floor of the mesh, once
			bool yawKnown = false;
			float yaw = 0.0f;
			uf::stl::string status = "idle"; // idle | walking | arrived | no way
			uf::stl::string playing = "";
		);

		// To a point of the world; false when there is no way (no mesh, or an end that is not on it)
		bool UF_API goTo( uf::Object& agent, const pod::Vector3f& at );
		// To the nearest area of a place of the map, by name
		bool UF_API goToPlace( uf::Object& agent, const uf::stl::string& place );
		void UF_API stop( uf::Object& agent );
	}
}
