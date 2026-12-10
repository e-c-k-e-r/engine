#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/nav/nav.h>
#include <uf/engine/agent/agent.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/unordered_map.h>

namespace ext {
	namespace NavAgentBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		// a character that walks where the nav mesh (ext::NavBehavior) lets it: finds the way to a point or place, follows it, plays walk and idle
		// it is moved, not simulated: no body, so what the mesh doesn't know of is not in the way
		struct Stop { uf::stl::string place; float from = 0.0f, to = 24.0f; bool timed = false; };
		UF_BEHAVIOR_DEFINE_METADATA(
			struct {
				float speed = 1.4f;
				float turn = 6.0f; // radians a second
				float arrive = 0.3f; // metres: a step is reached within this
				float stride = 1.4f;
				uf::stl::string idle = "idle_subtle";
				uf::stl::string walk = "walk_all";
				uf::stl::string bed, chair;
				uf::stl::vector<uf::stl::string> idles;
				uf::stl::string rest, gesture;
				struct { bool enabled = false; float pauseMin = 2.0f, pauseMax = 8.0f; uf::stl::vector<uf::stl::string> places; uf::stl::vector<Stop> routine; } wander;
				uf::stl::string home;
				bool startHome = false; // `agent.start: "home"`: placed in its house once the mesh is there
				bool voice = false; // says its lines aloud through llm:VALL-E.synthesize
				struct {
					bool enabled = false;
					bool model = false;
					float timeout = 30.0f;
					bool traits = false, randomTraits = false;
					uf::agent::Traits character;
				} brain;
				struct { float radius = 0.7f; } avoid;
				struct { float range = 1.6f; float cooldown = 5.0f; } doors;
			} settings;
			uf::agent::Brain brain; // what it needs, remembers and has decided
			uf::stl::string said;
			double saidUntil = 0.0;
			double restUntil = 0.0; // until when it rests
			uf::stl::string settled;
			pod::Vector3f standAt = {}; float standYaw = 0.0f;
			uf::stl::string idleNow; // the idle that it is standing in
			uint64_t request = 0;
			double asked = 0.0;
			bool characterSet = false;
			double brainTime = -1.0; // the town's time that its needs are of
			size_t stop = 0; // where it is in its routine
			float waiting = -1.0f;
			uint32_t random = 0;
			uf::stl::unordered_map<size_t, double> opened;
			double doorsLooked = 0.0;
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
		// Whether it goes to places of its own when it has nowhere to go (and `places`: only to these)
		void UF_API wander( uf::Object& agent, bool on );
		float UF_API hour();
		double UF_API time();
	}
}
