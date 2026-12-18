#pragma once

#include <uf/config.h>
#include <uf/ext/ext.h>
#include <uf/engine/entity/entity.h>
#include <uf/engine/scene/scene.h>
#include <uf/engine/property/property.h>

namespace ext {
	namespace AudioEmitterBehavior {
		// what a change of a property makes again (uf::property)
		enum Changes : uint32_t { TRACKS = 1, PLAY = 2 }; // its tracks, what it plays
		UF_BEHAVIOR_DEFINE_TYPE();
		EXT_BEHAVIOR_DEFINE_TRAITS();
		EXT_BEHAVIOR_DEFINE_FUNCTIONS();
		UF_BEHAVIOR_DEFINE_METADATA(
			struct BGM {
				pod::Component::userdata_t userdata;
				uf::stl::string filename;

				uf::stl::string intro;
				float epsilon = 0.0001f;
				pod::Vector2f fade = {};
				float prevTime = 0.0f;

				bool active = false;
			};

			uf::stl::string current = ""; // the track it plays
			
			uf::stl::unordered_map<uf::stl::string, BGM> tracks; // (what its bgm's tracks say, and what it was asked to play)

			// its music: the tracks it may play, by file ({ intro, epsilon, fade }), and the one it plays as it is made
			struct {
				ext::json::Value tracks;
				uf::stl::string load;
			} bgm;
			// what a sound it emits is where the emit does not say (null: the source's own)
			struct {
				ext::json::Value volume; // a number, or a volume's name: sfx, bgm, voice
				ext::json::Value pitch, rolloffFactor, maxDistance, referenceDistance;
				ext::json::Value loop, spatial; // (a waveform's spatial: true)
				float gain = 1.0f;
				float epsilon = 2.5f; // a track's: it is over this many seconds before its end
				bool unique = false;
				bool streamed = false;
			} audio;
			bool loaded = false; // (its first load tells nothing of a change)

			static const uf::property::Table& properties();
		);
	}
}