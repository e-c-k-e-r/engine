#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/ext/json/json.h>

// A demo: what happened to a scene over time, or what is to happen to it. A recording is made of what the player did (the `camera` track, its pose a frame, and the `input` events of the player's
// controls) and what the dynamic bodies did (`entities`); a demo that is made by hand is a `camera` track of a few keyframes, which is how a path through a scene is made to be flown the same
// way on every machine (`demo bench`). Both are a file of JSON, and both play through the same code.
//
//   demo record [path] [entities=dynamic|all|none|name,name]   record the player's pose, controls and the bodies' poses until `demo stop` (which writes the file); `demo mark <name>` names this moment
//   demo play <path> [mode=camera|state|input] [step=s] [loop=1] [restore=0]
//        camera   the player is put where the track says, every frame (the controls are ignored)
//        state    the same, and the recorded bodies are put where they were
//        input    the recorded controls are fed to the player, who is put at the first pose and left to the simulation (it is only as faithful as the simulation is deterministic)
//        step     seconds a frame advances the demo (a fixed step plays the same poses on every machine whatever the frame rate; 0 is the time a frame really took, the default of `play`)
//        shots    a directory that a screenshot of every frame is saved in (00000.png, ...): with a step, the same frames on every run, which is how what depends on the frame before (the culling's depth, the temporal passes) is compared
//   demo bench <path> [step=s] [warmup=s] [limiter=keep]   play the camera track frame-locked, unthrottled, and write the frame times (and the profiler's zones) of each of its marked segments
//   demo stop | status | list
//
// {
//   "version": 1, "name": "yard", "scene": "mcdonalds-mds", "step": 0.016667, "warmup": 6.0, "smooth": true,
//   "camera": [ { "t": 0, "position": [25.4, 1.2, 8.7], "yaw": 180, "pitch": 5 }, ... ],       // the player's position (what the console prints), degrees: yaw 0 looks towards +z, pitch > 0 looks down
//                 "cut": true on a keyframe puts the camera there at once, and the curve starts again from it
//   "marks":  [ { "t": 0, "name": "corridor" }, { "t": 12, "name": "yard", "settle": 3 } ],     // segments of a benchmark (the frames before the first mark are the first segment's); `settle` seconds of one are not measured
//   "input":  [ [ t, moveX, moveY, lookX, lookY, magnitude, keys ], ... ],                      // what the player's controls were, when they changed or the mouse moved (keys: see DEMO_KEY_*)
//   "entities": [ { "uid": 206, "name": "prop", "samples": [ [ t, x, y, z, qx, qy, qz, qw ], ... ] } ]
// }
// A track's samples are rows of numbers `[ t, x, y, z, yaw, pitch ]` as well, which is what a recording is written as. `smooth` (default true) goes through the keyframes of the camera on a curve and not
// on straight lines; a recording is written with it off.
namespace pod {
	struct DemoPose {
		float t = 0.0f;
		pod::Vector3f position = {};
		float yaw = 0.0f; // degrees
		float pitch = 0.0f; // degrees
		bool cut = false; // the path does not come to this keyframe from the one before it: it is there at once (a benchmark of places that are not next to each other)
	};
	struct DemoMark {
		float t = 0.0f;
		uf::stl::string name;
		float settle = 0.0f; // seconds of the segment from here that are not measured (the GI of a place the camera has just been put in is not lit yet)
	};
	struct DemoInput {
		float t = 0.0f;
		pod::Vector2f movement = {};
		pod::Vector2f look = {}; // what the mouse moved by in the tick that made this: consumed once
		float magnitude = 1.0f;
		uint32_t keys = 0; // DEMO_KEY_*: held until the next sample
	};
	struct DemoEntityState {
		float t = 0.0f;
		pod::Vector3f position = {};
		pod::Quaternion<> orientation = { 0, 0, 0, 1 };
	};
	struct DemoEntity {
		size_t uid = 0;
		uf::stl::string name;
		uf::stl::vector<pod::DemoEntityState> samples;
	};
	struct Demo {
		uf::stl::string name;
		uf::stl::string scene;
		float step = 1.0f / 60.0f; // the time a frame stands for in a frame-locked playback
		float warmup = 0.0f; // seconds of a benchmark that are not measured (the GI lights every voxel every frame for its first 300)
		float length = 0.0f; // from the file: where the demo ends if its tracks end sooner
		bool smooth = true;
		uf::stl::vector<pod::DemoPose> camera;
		uf::stl::vector<pod::DemoMark> marks;
		uf::stl::vector<pod::DemoInput> input;
		uf::stl::vector<pod::DemoEntity> entities;
	};
	struct DemoStatistics {
		size_t frames = 0;
		float average = 0.0f, median = 0.0f, p95 = 0.0f, p99 = 0.0f, worst = 0.0f; // milliseconds
	};
}

namespace uf {
	namespace demo {
		constexpr uint32_t KEY_JUMP = 1u << 0, KEY_CROUCH = 1u << 1, KEY_RUN = 1u << 2, KEY_WALK = 1u << 3, KEY_USE = 1u << 4, KEY_NOCLIP = 1u << 5, KEY_MENU = 1u << 6;

		// --- the data (no engine needed) ---
		float UF_API duration( const pod::Demo& ); // where the last of the tracks ends, or `length`
		pod::DemoPose UF_API sample( const pod::Demo&, float t ); // the camera's pose at `t` (the first before it, the last after it): the keyframes joined on a curve or on lines (`smooth`), the angles the short way round
		pod::DemoEntityState UF_API sample( const pod::DemoEntity&, float t );
		pod::Quaternion<> UF_API yawOrientation( float degrees ); // what the player's transform is turned by (about y, 0 looks towards +z)
		pod::Quaternion<> UF_API pitchOrientation( float degrees ); // what the camera's own transform is turned by (about x, positive looks down)
		float UF_API yawOf( const pod::Quaternion<>& ); // ... and back
		float UF_API pitchOf( const pod::Quaternion<>& );
		pod::DemoStatistics UF_API statistics( uf::stl::vector<float> milliseconds );
		ext::json::Value UF_API toJson( const pod::Demo& );
		bool UF_API fromJson( pod::Demo&, const ext::json::Value&, uf::stl::string* error = NULL );
		bool UF_API load( pod::Demo&, const uf::stl::string& path, uf::stl::string* error = NULL ); // `path` as it is, or a name in {io root}/demos/ (with or without its .json)
		bool UF_API save( const pod::Demo&, const uf::stl::string& path );

		// --- the session (one at a time) ---
		bool UF_API recording();
		bool UF_API playing();
		bool UF_API overridesInput(); // a demo is playing: the player's controls are the demo's (none, but in `input` mode)
		void UF_API tick(); // once a frame, main thread, before the physics step
		void UF_API recordInput( const pod::DemoInput& ); // the player's controls of this tick (any thread); `t` is set here
		pod::DemoInput UF_API playInput(); // what the player's controls are this tick (any thread): the held controls, and the mouse movement since the last call
		uf::stl::string UF_API command( const uf::stl::string& arguments );
	}
}
