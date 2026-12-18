#pragma once

#include <uf/config.h>
#include <uf/ext/json/json.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/behavior/behavior.h>

#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/hook/hook.h>
#include <uf/engine/property/property.h>

namespace pod { struct PhysicsBody; }
namespace uf {
	namespace ObjectBehavior {
		UF_BEHAVIOR_DEFINE_TYPE();
		UF_BEHAVIOR_DEFINE_TRAITS();
		UF_BEHAVIOR_DEFINE_FUNCTIONS();
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { BODY = 1, MEDIA = 2, WAKE = 4 }; // its body, the volumes it is, its tick (what it follows, its file's checks)
		// a shape of a body, as `physics.type` says it (none: it has none)
		enum Shape : uint8_t { NONE, OBB, AABB, PLANE, SPHERE, CAPSULE, MESH, HULL };
		// a volume it is (`medium`, one or a list): water that holds a body up and slows it, or a ladder (pod::Medium), a box in the world
		struct Medium {
			uint8_t kind = 1; // pod::Medium::Kind: 1 water, 2 a ladder
			pod::Vector3f min = {}, max = {};
			float surface = NAN; // its water's top (not said: its box's)
			float density = 1000.0f; // kg / m^3
			float drag = 2.0f, angularDrag = 1.5f;
			pod::Vector3f flow = {};
			pod::Vector3f fog = { 0.04f, 0.16f, 0.18f }; // what is seen through it from within, and how far
			float fogEnd = 12.0f;
			pod::Vector3f normal = {}; // a ladder's face, outwards
			static const uf::property::Table& properties();
		};
		// its body from its metadata's `physics` (initialize makes it; a box of no size given on what loads a model of its own waits for the model: GraphBehavior fits it)
		void UF_API body( uf::Object& );
		void UF_API rebody( uf::Object& ); // (made again, from what its metadata says now)
		void UF_API media( uf::Object& ); // the volumes it is, from its metadata's `medium`
		bool UF_API fitsItsModel( uf::Object& );
		UF_BEHAVIOR_DEFINE_METADATA(
			// its body as `physics` says it; what it does not say is as the physics makes a body (pod::PhysicsBody, pod::PhysicsMaterial)
			struct Physics {
				uint8_t type = NONE; // Shape
				float mass = 0.0f; // (0: it does not move)
				bool modelMass = false; // its model's own, when its model says one (a Source model's): GraphBehavior
				bool recenter = false; // a box about its origin, whatever its centre says
				pod::Vector3f offset = {}; // where the body is from the entity
				pod::Vector3f center = { NAN, NAN, NAN }, extent = { NAN, NAN, NAN }; // an OBB's (not said: its model's, else half a metre)
				pod::Vector3f min = { NAN, NAN, NAN }, max = { NAN, NAN, NAN }; // an AABB's (the same)
				pod::Vector3f direction = {}; float distance = 0.0f; // a plane's
				float radius = 0.0f; // a sphere's or a capsule's
				pod::Vector3f up = { 0, 1, 0 }; float height = 0.0f; // a capsule's axis (a height: up is its half, made that long)
				pod::Vector3f gravity = { NAN, NAN, NAN }; // (not said: the world's)
				uf::stl::string category = "", mask = ""; // (not said: as its mass says, static or dynamic)
				pod::Vector3f velocity = {}, angularVelocity = {};
				bool inertia = true; // it turns
				pod::Vector3f linearFactor = { 1, 1, 1 }, angularFactor = { 1, 1, 1 };
				bool allowSleep = true;
				float friction = 0.5f, dynamicFriction = 0.3f, rollingFriction = 0.0f, spinningFriction = 0.0f, restitution = 0.2f;
				uint8_t frictionCombine = 0, restitutionCombine = 1; // pod::CombineMode: average, min, multiply, max
				float linearDamping = 0.0f, angularDamping = 0.02f;

				bool ofItsMesh() const { return type == MESH || type == HULL; } // (made by its graph, of its mesh or its collision model)
			} physics;
			uf::stl::vector<Medium> medium;
			bool holdable = false; // the player picks it up and carries it (a prop that moves, light enough)
			struct { bool persist = false; } region; // it stays when its region is let go
		#if !UF_ENV_DREAMCAST
			struct { pod::Vector3f albedo = { NAN, NAN, NAN }; } gi; // its colour to the GI as a body that moves (not said: grey)
		#endif
			struct Queued {
				uf::stl::string name = "";
				size_t hash = 0;
				double timeout = 0;
				int type = 0;

				pod::Hook::userdata_t userdata{};
				ext::json::Value json{};
			};
			struct {
				uf::stl::unordered_map<uf::Hooks::name_t, uf::stl::vector<size_t>> bound;
				uf::stl::vector<Queued> queue;
			} hooks;
			struct {
				uf::stl::string root = "";
				uf::stl::string filename = "";
				struct {
					size_t mtime = 0;
					double nextCheck = 0;
					bool enabled = false; // (`system.hot reload.enabled`)
				} hotReload;

				bool loaded = false;
				struct {
					bool ignore = false;
					size_t progress{};
					size_t total{};
				} load;
				
				bool ignoreGraph = false;
				bool invalid = false;
				bool markedForDeletion = false;
			} system;
			struct {
				pod::Transform<> initial;
				bool trackParent = false; // (`system.transform.track`, "parent" said: where its parent is and where it was from it)
			} transform;
			// which components the tick cares about, as of `revision` (looked up once, not every frame)
			struct {
				uint32_t revision = (uint32_t) -1;
				bool audioSource = false;
				bool audioEmitter = false;
				bool graph = false;
			} components;
			bool deserialized = false; // (its first load tells nothing of a change)

			static const uf::property::Table& properties();
		);
		// its body's description, read from what it is made with when it has not been initialized yet (a graph's node whose mesh came in first)
		const Metadata::Physics& UF_API physicsOf( uf::Object& );
		void UF_API configure( pod::PhysicsBody&, const Metadata::Physics& ); // a body's gravity, material, damping and turning, as said
	}
}