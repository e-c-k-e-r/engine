#include "behavior.h"

#include <uf/utils/serialize/serializer.h>
#include <uf/utils/audio/audio.h>
#include <uf/utils/math/transform.h>
#include <uf/engine/asset/asset.h>

#include <mutex>
#include <uf/utils/singletons/pre_main.h>
#include <uf/engine/property/entity.h>

UF_BEHAVIOR_REGISTER_CPP(ext::AudioEmitterBehavior)
// TICK IS NOW TRUE!
UF_BEHAVIOR_TRAITS_CPP(ext::AudioEmitterBehavior, ticks = true, renders = false, thread = uf::thread::asyncThreadName)
#define this ((uf::Object*) &self)

namespace {
	struct Spoken { pod::AudioClip clip; };
}

void ext::AudioEmitterBehavior::initialize( uf::Object& self ) {
	auto& metadataJson = this->getComponent<uf::Serializer>();
	auto& metadata = this->getComponent<ext::AudioEmitterBehavior::Metadata>();
	auto& emitter = this->getComponent<uf::SoundEmitter>();

	UF_BEHAVIOR_METADATA_BIND_SERIALIZER_HOOKS(metadata, metadataJson);

	this->addHook( "sound:Stop.%UID%", [&](ext::json::Value& json){
		this->wake();
		uf::stl::string filename = json["filename"].as<uf::stl::string>();
		auto& pools = emitter.get();
		if ( pools.count(filename) > 0 ) {
			for ( auto& source : pools[filename] ) uf::audio::stop( source );
		}
	});

	// a waveform from memory (speech): one at a time, a new one cuts the last
	this->addHook( "sound:Emit.%UID%", [&]( pod::PCM& waveform ){
		this->wake();
		auto& spoken = this->getComponent<Spoken>();
		if ( emitter.has( "pcm" ) ) { auto& last = emitter.get( "pcm" ); uf::audio::stop( last ); last.alSource.set( AL_BUFFER, (ALint) 0 ); }
		if ( !uf::audio::load( spoken.clip, waveform ) ) return;
		pod::AudioSource& source = emitter.emit( "pcm", &spoken.clip, true );
		uf::audio::spatial( source, metadata.audio.spatial.as<bool>( true ) );
	#if UF_AUDIO_MAPPED_VOLUMES
		const float volume = uf::audio::volumes.count( "voice" ) > 0 ? uf::audio::volumes.at( "voice" ) : 1.0f;
	#else
		const float volume = uf::audio::volumes::voice;
	#endif
		uf::audio::gain( source, volume * metadata.audio.gain );
		uf::audio::play( source );
	});

	this->addHook( "sound:Emit.%UID%", [&](ext::json::Value& json){
		this->wake();
		//if ( uf::audio::muted ) return;

		// what it does not say is what its own `audio` says
		const auto& audio = metadata.audio;
		if ( ext::json::isNull(json["volume"]) ) json["volume"] = audio.volume;
		if ( ext::json::isNull(json["pitch"]) ) json["pitch"] = audio.pitch;
		if ( ext::json::isNull(json["gain"]) ) json["gain"] = audio.gain;
		if ( ext::json::isNull(json["rolloffFactor"]) ) json["rolloffFactor"] = audio.rolloffFactor;
		if ( ext::json::isNull(json["maxDistance"]) ) json["maxDistance"] = audio.maxDistance;
		if ( ext::json::isNull(json["referenceDistance"]) ) json["referenceDistance"] = audio.referenceDistance;
		if ( ext::json::isNull(json["epsilon"]) ) json["epsilon"] = audio.epsilon;
		if ( ext::json::isNull(json["loop"]) ) json["loop"] = audio.loop;
		if ( ext::json::isNull(json["streamed"]) ) json["streamed"] = audio.streamed;
		if ( ext::json::isNull(json["unique"]) ) json["unique"] = audio.unique;
		if ( ext::json::isNull(json["spatial"]) ) json["spatial"] = audio.spatial;

		uf::stl::string filename = json["filename"].as<uf::stl::string>();
		bool unique = json["unique"].as<bool>();

		if ( !uf::asset::has( filename ) ) {
			auto payload = uf::asset::resolveToPayload(filename, "");
			payload.type = uf::asset::Type::AUDIO;
			payload.metadata["streamed"] = false; // json["streamed"];
			filename = uf::asset::load( payload );
		}
		if ( filename.empty() ) {
			return;
		}

		pod::AudioClip* clip = &uf::asset::get<pod::AudioClip>( filename );
		pod::AudioSource& source = emitter.emit( filename, clip, unique );

		if ( json["pitch"].is<double>() ) uf::audio::pitch(source, json["pitch"].as<float>());
		if ( json["gain"].is<double>() ) uf::audio::gain(source, json["gain"].as<float>());
		if ( json["rolloffFactor"].is<double>() ) uf::audio::rolloff(source, json["rolloffFactor"].as<float>());
		if ( json["maxDistance"].is<double>() ) uf::audio::maxDistance(source, json["maxDistance"].as<float>());
		if ( json["referenceDistance"].is<double>() ) uf::audio::referenceDistance(source, json["referenceDistance"].as<float>());
		if ( json["spatial"].is<bool>() ) uf::audio::spatial( source, json["spatial"].as<bool>() );
		if ( json["loop"].is<bool>() ) uf::audio::loop(source, json["loop"].as<bool>()); // explicitly set it
		else if ( json["wants loop"].is<bool>() ) { // requests looping, but only if the audio file has it (for Valve-sourced WAVs)
			auto wants = json["wants loop"].as<bool>(true);
			uf::audio::loop(source, wants && clip && clip->info.loop.has);
		}

		float volume = 1.0f;
		if ( json["volume"].is<double>() ) volume = json["volume"].as<float>();
		else if ( json["volume"].is<uf::stl::string>() ) {
			uf::stl::string key = json["volume"].as<uf::stl::string>();
		#if UF_AUDIO_MAPPED_VOLUMES
			if ( uf::audio::volumes.count(key) > 0 ) volume = uf::audio::volumes.at(key);
		#else
			if ( key == "bgm" ) volume = uf::audio::volumes::bgm;
			else if ( key == "sfx" ) volume = uf::audio::volumes::sfx;
			else if ( key == "voice" ) volume = uf::audio::volumes::voice;
		#endif
		}

		uf::audio::gain(source, volume * json["gain"].as<float>(1.0f));
		uf::audio::play(source);
	});

	this->addHook( "sound:QueueTrack.%UID%", [&](ext::json::Value& payload){
		this->wake();
		uf::stl::string filename = payload["filename"].as<uf::stl::string>();
		int layer = payload["layer"].as<int>(1);
		uf::stl::string channelName = FMT_FORMAT("managed_bgm_channel_{}", layer);

		if ( emitter.has( channelName ) ) {
			auto& source = emitter.get(channelName);
			uf::audio::queue( source, filename );
		}
	});

	this->addHook( "sound:PlayTrack.%UID%", [&](ext::json::Value& payload){
		this->wake();
		auto filename = payload["filename"].as<uf::stl::string>();

		if ( filename == "" && !metadata.tracks.empty() ) {
			filename = uf::stl::random_it( metadata.tracks.begin(), metadata.tracks.end() )->first;
		}

		if ( metadata.tracks.count( filename ) == 0 && filename != "" ) {
			metadata.tracks[filename] = {};
			metadata.tracks[filename].filename = filename;
		}

		auto& track = metadata.tracks[filename];
		if ( track.intro != "" ) filename = track.intro;
		track.epsilon = metadata.audio.epsilon;

		auto pload = this->resolveToPayload( filename );
		pload.metadata["layer"] = payload["layer"];
		pload.metadata["streamed"] = payload["streamed"].as<bool>(true);

		if ( payload["loop"].is<bool>() ) pload.metadata["loop"] = payload["loop"];
		if ( payload["notify"].is<bool>() ) pload.metadata["notify"] = payload["notify"];

		this->callHook( "asset:QueueLoad.%UID%", pload );
	});

	this->addHook( "asset:Load.%UID%", [&](pod::payloads::assetLoad& payload){
		this->wake();
		if ( !uf::asset::isExpected( payload, uf::asset::Type::AUDIO ) ) return;
		if ( !uf::asset::has( payload ) ) uf::asset::load( payload );

		if ( metadata.tracks.count(payload.uri) > 0 || metadata.tracks.count(metadata.current) > 0 ) {
			auto& track = metadata.tracks[payload.uri];
			pod::AudioClip* clip = &uf::asset::get<pod::AudioClip>( payload.filename );
			int layer = payload.metadata["layer"].as<int>(1);
			uf::stl::string channelName = FMT_FORMAT("managed_bgm_channel_{}", layer);

			if ( emitter.has( channelName ) ) {
				uf::audio::stop( emitter.get( channelName ) );
			}
			pod::AudioSource& source = emitter.emit( channelName, clip, true );

		#if UF_AUDIO_MAPPED_VOLUMES
			auto volume = uf::audio::volumes.count("bgm") > 0 ? uf::audio::volumes.at("bgm") : 1.0f;
		#else
			auto volume = uf::audio::volumes::bgm;
		#endif

			bool shouldLoop = payload.metadata["loop"].as<bool>(payload.uri != track.intro);
			uf::audio::gain(source, track.fade.x > 0 ? 0 : volume);
			uf::audio::loop(source, shouldLoop);
			uf::audio::play(source);

			metadata.current = payload.uri;
			track.active = true;
		} else {
			ext::json::Value json; // (what it does not say, its `audio` says)
			json["filename"] = payload.filename;
			this->lazyCallHook("sound:Emit.%UID%", json);
		}
	});

	if ( !metadata.tracks.empty() || metadata.current != "" ) {
		ext::json::Value payload;
		payload["filename"] = metadata.current;
		this->queueHook( "sound:PlayTrack.%UID%", payload );
	}
}

void ext::AudioEmitterBehavior::tick( uf::Object& self ) {
	const uint32_t token = this->wakeToken();
	auto& metadata = this->getComponent<ext::AudioEmitterBehavior::Metadata>();
	auto& emitter = this->getComponent<uf::SoundEmitter>();


	auto& transform = this->getComponent<pod::Transform<>>();
	float distance = uf::audio::distance( transform.position );

	bool bgmFound = false;

	for ( auto& [ name, sources ] : emitter.get() ) {
		for ( auto& source : sources ) {
			if ( name.starts_with("managed_bgm_channel") ) {
				bgmFound = true;
			#if UF_AUDIO_MAPPED_VOLUMES
				auto volume = uf::audio::volumes.count("bgm") > 0 ? uf::audio::volumes.at("bgm") : 1.0f;
			#else
				auto volume = uf::audio::volumes::bgm;
			#endif

				if ( source.clip ) {
					float current = uf::audio::time(source);
					float end = source.clip->info.duration;

					bool fileChanged = (source.clip->filename != metadata.current);
					bool timerWrapped = (metadata.tracks.count(metadata.current) && !metadata.tracks[metadata.current].active && current < 1.0f);

					if ( fileChanged || timerWrapped ) {
						metadata.current = source.clip->filename;
						metadata.tracks[metadata.current].active = true;
					}

					if ( metadata.tracks.count( metadata.current ) > 0 ) {
						auto& track = metadata.tracks[metadata.current];

						if ( track.active ) {
							bool isIntro = metadata.current == track.intro;

							float a = volume;
							if ( track.fade.x > 0.0f && current < track.fade.x ) {
								a *= current / track.fade.x;
							} else if ( track.fade.y > 0.0f && !source.settings.loop && end - current < track.fade.y ) {
								a *= 1.0f - (end - current) / track.fade.y;
							}
							uf::audio::gain(source, a);

							bool timeReached = (current + track.epsilon >= end);
							bool stoppedPlaying = (!source.settings.loop && !source.alSource.playing());

							if ( end > 0 && (timeReached || stoppedPlaying) ) {
								track.active = false;
								if ( isIntro ) {
									auto payload = this->resolveToPayload( track.filename );
									this->callHook( "asset:QueueLoad.%UID%", payload );
								} else if ( !source.settings.loop ) {
									ext::json::Value msg;
									msg["filename"] = metadata.current;
									this->callHook("sound:TrackEnded.%UID%", msg);
								}
							}
						}
					}
				}
				continue;
			}

			if ( source.settings.spatial ) {
				float maxDist = uf::audio::maxDistance(source);
				if ( distance > maxDist * 1.1f ) {
					if ( source.alSource.playing() ) uf::audio::pause( source );
				} else {
					if ( uf::audio::paused(source) ) uf::audio::play( source );
				}
			}
		}
	}

	if ( metadata.tracks.count( metadata.current ) > 0 ) {
		auto& track = metadata.tracks[metadata.current];
		if ( track.active && !bgmFound ) {
			track.active = false;

			bool isIntro = metadata.current == track.intro;
			if ( isIntro ) {
				auto payload = this->resolveToPayload( track.filename );
				this->callHook( "asset:QueueLoad.%UID%", payload );
			} else {
				ext::json::Value msg;
				msg["filename"] = metadata.current;
				this->callHook("sound:TrackEnded.%UID%", msg);
			}
		}
	}

	// nothing playing and no track to follow: nothing to do until a handler above wakes it
	bool trackActive = metadata.tracks.count( metadata.current ) > 0 && metadata.tracks[metadata.current].active;
	if ( emitter.empty() && !trackActive ) this->sleepAt( uf::scene::SLEEP_AUDIO, token ); else this->stayAwake( uf::scene::SLEEP_AUDIO );
}

static uf::StaticInitialization AudioEmitterBehaviorSleeper( []{ uf::scene::registerSleeper( &ext::AudioEmitterBehavior::tick, uf::scene::SLEEP_AUDIO ); } );
void ext::AudioEmitterBehavior::render( uf::Object& self ){}
void ext::AudioEmitterBehavior::destroy( uf::Object& self ){
	if ( !this->hasComponent<Spoken>() ) return;
	auto& emitter = this->getComponent<uf::SoundEmitter>();
	if ( emitter.has( "pcm" ) ) { auto& last = emitter.get( "pcm" ); uf::audio::stop( last ); last.alSource.set( AL_BUFFER, (ALint) 0 ); }
	uf::audio::destroy( this->getComponent<Spoken>().clip );
}
#undef this
const uf::property::Table& ext::AudioEmitterBehavior::Metadata::properties() {
	using Self = ext::AudioEmitterBehavior::Metadata;
	static const auto table = uf::property::table<Self>( "audio", {
		UF_PROPERTY( audio.volume, "audio.volume", "how loud a sound it emits is: a number, or a volume's name (sfx, bgm, voice)" ),
		UF_PROPERTY( audio.gain, "audio.gain", "what its volume is multiplied by" ),
		UF_PROPERTY( audio.pitch, "audio.pitch", "its pitch (null: the source's own)" ),
		UF_PROPERTY( audio.rolloffFactor, "audio.rolloffFactor", "how fast it fades with distance (null: the source's own)" ),
		UF_PROPERTY( audio.maxDistance, "audio.maxDistance", "past this it is not heard, metres (null: the source's own)" ),
		UF_PROPERTY( audio.referenceDistance, "audio.referenceDistance", "within this it is heard whole, metres (null: the source's own)" ),
		UF_PROPERTY( audio.loop, "audio.loop", "it loops (null: as the emit asks)" ),
		UF_PROPERTY( audio.spatial, "audio.spatial", "it is heard from where it is (null: the source's own, a waveform's is)" ),
		UF_PROPERTY( audio.unique, "audio.unique", "a file is played by one source: again, not over itself" ),
		UF_PROPERTY( audio.streamed, "audio.streamed", "it is streamed (not read: what it emits is read whole)" ),
		UF_PROPERTY( audio.epsilon, "audio.epsilon", "a track is over this many seconds before its end" ).min( 0 ),
		UF_PROPERTY( bgm.tracks, "bgm.tracks", "the music it may play, by file: { intro (played first), epsilon, fade (seconds in and out, or true) }" ).effects( TRACKS ),
		UF_PROPERTY( bgm.load, "bgm.load", "the track it plays (none: one of its tracks)" ).effects( PLAY ),
	} );
	return table;
}
namespace {
	// its tracks as its bgm says them (each said is a track of its file, and its intro one of the same; what it has of them while they play is kept)
	void tracked( ext::AudioEmitterBehavior::Metadata& metadata ) {
		const auto& said = metadata.bgm.tracks;
		if ( !said.is_object() ) return;
		for ( const auto& key : ext::json::keys( said ) ) {
			ext::json::Value value = said[key]; // (a copy: what it does not say is read as nothing)
			if ( !value.is_object() ) value = ext::json::Value();
			auto& track = metadata.tracks[key];
			track.filename = key;
			track.intro = value["intro"].as(track.intro);
			track.epsilon = value["epsilon"].as(track.epsilon);
			if ( value["fade"].is<bool>() ) {
				track.fade = { track.epsilon, track.epsilon };
			} else if ( value["fade"].is<float>() ) {
				track.fade = { value["fade"].as<float>(), value["fade"].as<float>() };
			} else {
				track.fade = ext::json::decode<float,2>( value["fade"], track.fade );
			}
			if ( track.intro != "" ) metadata.tracks[track.intro] = track;
		}
	}
	// what a change of one of its properties makes again: its tracks, and what it plays (what it loads, else one of its tracks when it plays none)
	void changed( uf::Entity& self, const uf::property::Property& property ) {
		auto& metadata = self.getComponent<ext::AudioEmitterBehavior::Metadata>();
		if ( property.changes & ext::AudioEmitterBehavior::TRACKS ) ::tracked( metadata );
		const bool loads = ( property.changes & ext::AudioEmitterBehavior::PLAY ) && !metadata.bgm.load.empty();
		const bool any = ( property.changes & ext::AudioEmitterBehavior::TRACKS ) && metadata.current.empty() && !metadata.tracks.empty();
		if ( loads ) metadata.current = metadata.bgm.load;
		if ( !loads && !any ) return;
		ext::json::Value payload;
		payload["filename"] = metadata.current;
		self.queueHook( "sound:PlayTrack.%UID%", payload );
		self.wake();
	}
	static uf::StaticInitialization audioEmitterProperties( []{ uf::property::bind<ext::AudioEmitterBehavior::Metadata>( ::changed ); } );
}
// written out as its table says (all of it: what its bgm said, not what it was asked to play), read in from what is said; after its first load, what changed
// makes again what it is made into
void ext::AudioEmitterBehavior::Metadata::serialize( uf::Object& self, uf::Serializer& serializer ){
	uf::property::save( properties(), this, serializer, true );
}
void ext::AudioEmitterBehavior::Metadata::deserialize( uf::Object& self, uf::Serializer& serializer ){
	if ( !loaded ) {
		uf::property::load( properties(), this, serializer );
		::tracked( *this );
		if ( !bgm.load.empty() ) current = bgm.load;
	} else uf::property::load( properties(), this, serializer, [&]( const uf::property::Property& property ){ ::changed( self, property ); } );
	loaded = true;
}
