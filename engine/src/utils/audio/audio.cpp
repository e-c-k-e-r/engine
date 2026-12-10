#include <uf/utils/audio/audio.h>
#include <uf/utils/string/ext.h>
#include <uf/utils/thread/thread.h>
#include <uf/utils/math/physics.h>

#if UF_USE_OPENAL
	#include <uf/ext/openal/openal.h>
#endif
#if UF_USE_AICA
	#include <uf/ext/aica/aica.h>
#endif

#include <uf/ext/audio/vorbis.h>
#include <uf/ext/audio/wav.h>
#include <uf/ext/audio/pcm.h>
#include <uf/ext/audio/adp.h>

bool uf::audio::muted = false;

namespace {
	ext::al::Filter occlusionFilter;
	pod::Transform<> listener;
}

bool uf::audio::asyncUpdate = false;
bool uf::audio::streamsByDefault = true;
uint8_t uf::audio::buffers = 4;
size_t uf::audio::bufferSize = 1024 * 16;

#if UF_AUDIO_MAPPED_VOLUMES
	uf::stl::unordered_map<uf::stl::string, float> uf::audio::volumes;
#else
	float uf::audio::volumes::bgm = 1.0f;
	float uf::audio::volumes::sfx = 1.0f;
	float uf::audio::volumes::voice = 1.0f;
#endif

void uf::audio::initialize( pod::AudioClip& clip, uint8_t buffers ) {
	clip.alBuffer.initialize( buffers );
}
void uf::audio::initialize( pod::AudioSource& source ) {
	source.alSource.initialize();
	source.alSource.set( AL_PITCH, 1.0f );
	source.alSource.set( AL_GAIN, 1.0f );

#if UF_USE_AICA
	source.settings.buffers = 1;
#endif
#if !UF_ENV_DREAMCAST
	source.alFilter.initialize();
#endif
}

bool uf::audio::load( pod::AudioClip& clip, const uf::stl::string& filename ) {
	if ( uf::audio::muted ) return false;

	uf::audio::destroy( clip );
	clip.filename = uf::io::resolveURI( filename );
	clip.extension = uf::io::extension( clip.filename );

	if ( !clip.streamed ) uf::audio::initialize( clip, 1 );

	UF_AUDIO_DISPATCH( clip.extension, ogg, load, clip );
	UF_AUDIO_DISPATCH( clip.extension, wav, load, clip );
	UF_AUDIO_DISPATCH( clip.extension, adp, load, clip );
	UF_AUDIO_DISPATCH( clip.extension, pcm, load, clip );

	return true;
}

bool uf::audio::load( pod::AudioClip& clip, const pod::PCM& pcm ) {
	if ( uf::audio::muted ) return false;
#if UF_USE_PCM
	uf::audio::destroy( clip );
	clip.filename = "";
	clip.extension = "pcm";
	if ( !clip.streamed ) uf::audio::initialize( clip, 1 );
	ext::pcm::load( clip, pcm );
	return true;
#else
	return false;
#endif
}

void uf::audio::bind( pod::AudioSource& source, pod::AudioClip* clip ) {
	source.info.elapsed = 0.0f;
	source.info.timer.stop();
	source.info.timer.reset();

	source.clip = clip;
	if ( !clip ) return;
	// muted: clips never load (no AL buffers exist), so there is nothing to attach or open
	if ( uf::audio::muted ) return;

	if ( !clip->streamed ) {
		source.alSource.set( AL_BUFFER, (ALint)clip->alBuffer.getIndex(0) );
	} else {
		source.streamState.consumed = 0;

		UF_AUDIO_DISPATCH( clip->extension, ogg, open, source );
		UF_AUDIO_DISPATCH( clip->extension, wav, open, source );
		UF_AUDIO_DISPATCH( clip->extension, adp, open, source );
		UF_AUDIO_DISPATCH( clip->extension, pcm, open, source );
	}
}

void uf::audio::queue( pod::AudioSource& source, const uf::stl::string& filename ) {
	source.info.pending.emplace_back( filename );
}

void uf::audio::play( pod::AudioSource& source ) {
	if ( !source.alSource.playing() ) {
		source.info.elapsed += source.info.timer.elapsed().asDouble();
		source.info.timer.start();
	}
	source.alSource.play();
}

void uf::audio::stop( pod::AudioSource& source ) {
	source.alSource.stop();
	source.info.timer.stop();
	if ( source.clip && source.clip->streamed ) {
		// to-do: reset stream cursor
	}
}

void uf::audio::pause( pod::AudioSource& source ) {
	source.alSource.pause();
	source.info.timer.stop();
}

bool uf::audio::paused( const pod::AudioSource& source ) {
	int state = 0;
	source.alSource.get( AL_SOURCE_STATE, state );
	return state == AL_PAUSED;
}

void uf::audio::update( pod::AudioSource& source ) {
	if ( uf::audio::muted ) return;
	if ( !source.clip || !source.clip->streamed ) return;

	auto update = [&]{
		UF_AUDIO_DISPATCH( source.clip->extension, ogg, update, source );
		UF_AUDIO_DISPATCH( source.clip->extension, wav, update, source );
		UF_AUDIO_DISPATCH( source.clip->extension, adp, update, source );
		UF_AUDIO_DISPATCH( source.clip->extension, pcm, update, source );
	};

	if ( uf::audio::asyncUpdate ) uf::thread::queue( uf::thread::fetchWorker(), update );
	else update();
}

void uf::audio::update( pod::AudioSource& source, const pod::Vector3f& position, const pod::Quaternion<>& orientation ) {
	if ( source.settings.spatial ) {
		uf::audio::position( source, position );
		uf::audio::orientation( source, orientation );
	}
	uf::audio::update( source );
}

void uf::audio::destroy( pod::AudioSource& source ) {
	uf::audio::stop( source );
	source.alSource.set( AL_BUFFER, 0 );

	if ( !uf::audio::muted && source.clip && source.clip->streamed ) {
		UF_AUDIO_DISPATCH( source.clip->extension, ogg, close, source );
		UF_AUDIO_DISPATCH( source.clip->extension, wav, close, source );
		UF_AUDIO_DISPATCH( source.clip->extension, adp, close, source );
		UF_AUDIO_DISPATCH( source.clip->extension, pcm, close, source );
	}

	source.clip = nullptr;
	source.alSource.destroy();
#if !UF_ENV_DREAMCAST
	source.alFilter.destroy();
#endif
}

bool uf::audio::decode( const uf::stl::string& filename, pod::PCM& pcm ) {
	bool success = false;
	auto extension = uf::io::extension( filename );
	UF_AUDIO_DISPATCH_SET( extension, adp, success, decode, filename, pcm );
	UF_AUDIO_DISPATCH_SET( extension, ogg, success, decode, filename, pcm );
	UF_AUDIO_DISPATCH_SET( extension, wav, success, decode, filename, pcm );
	return success;
}

uf::stl::vector<uint8_t> uf::audio::encode( const uf::stl::string& extension, pod::PCM& pcm ) {
	uf::stl::vector<uint8_t> buffer;
#if UF_USE_AUDIO_ENCODER
	UF_AUDIO_DISPATCH_SET( extension, adp, buffer, encode, pcm );
	UF_AUDIO_DISPATCH_SET( extension, ogg, buffer, encode, pcm );
	UF_AUDIO_DISPATCH_SET( extension, wav, buffer, encode, pcm );
#endif
	return buffer;
}

void uf::audio::destroy( pod::AudioClip& clip ) {
	clip.alBuffer.destroy();
	UF_AUDIO_DISPATCH( clip.extension, ogg, close, clip );
	UF_AUDIO_DISPATCH( clip.extension, wav, close, clip );
	UF_AUDIO_DISPATCH( clip.extension, adp, close, clip );
	UF_AUDIO_DISPATCH( clip.extension, pcm, close, clip );
}

void uf::audio::listener( const pod::Transform<>& transform ) {
	if ( uf::audio::muted ) return;
	::listener = transform;
	auto axes = uf::transform::axes( transform );
	axes.forward *= -1;
	float o[6] = { axes.forward.x, axes.forward.y, axes.forward.z, axes.up.x, axes.up.y, axes.up.z };
	
	ext::al::Listener::set( AL_POSITION, transform.position.x, transform.position.y, transform.position.z );
	ext::al::Listener::set( AL_VELOCITY, 0.0f, 0.0f, 0.0f );
	ext::al::Listener::set( AL_ORIENTATION, &o[0] );
}

void uf::audio::loop( pod::AudioSource& source, bool state ) {
	source.settings.loop = state;
	if ( source.clip && !source.clip->streamed ) {
		source.alSource.set( AL_LOOPING, state ? AL_TRUE : AL_FALSE );
	}
}

void uf::audio::position( pod::AudioSource& source, const pod::Vector3f& v ) {
	source.transform.position = v;
	source.alSource.set( AL_POSITION, v[0], v[1], v[2] );
}

void uf::audio::orientation( pod::AudioSource& source, const pod::Quaternion<>& q ) {
	source.transform.orientation = q;
}

float uf::audio::time( pod::AudioSource& source ) {
	return source.info.elapsed + source.info.timer.elapsed().asDouble();
}
float uf::audio::time( const pod::AudioSource& source ) {
	return source.info.elapsed + source.info.timer.elapsed().asDouble();
}
void uf::audio::time( pod::AudioSource& source, float v ) {
	source.alSource.set( AL_SEC_OFFSET, v ); 
}
float uf::audio::pitch( const pod::AudioSource& source ) {
	float v;
	source.alSource.get( AL_PITCH, v );
	return v;
}
void uf::audio::pitch( pod::AudioSource& source, float v ) {
	source.alSource.set( AL_PITCH, v );
}
float uf::audio::gain( const pod::AudioSource& source ) {
	float v;
	source.alSource.get( AL_GAIN, v );
	return v;
}
void uf::audio::gain( pod::AudioSource& source, float v ) {
	source.alSource.set( AL_GAIN, v );
}
float uf::audio::rolloff( const pod::AudioSource& source ) {
	float v;
	source.alSource.get( AL_ROLLOFF_FACTOR, v );
	return v;
}
void uf::audio::rolloff( pod::AudioSource& source, float v ) {
	source.alSource.set( AL_ROLLOFF_FACTOR, v );
}
float uf::audio::maxDistance( const pod::AudioSource& source ) {
	float v;
	source.alSource.get( AL_MAX_DISTANCE, v );
	return v;
}
void uf::audio::maxDistance( pod::AudioSource& source, float v ) {
	source.alSource.set( AL_MAX_DISTANCE, v );
}

float uf::audio::referenceDistance( const pod::AudioSource& source ) {
	float v;
	source.alSource.get( AL_REFERENCE_DISTANCE, v );
	return v;
}
void uf::audio::referenceDistance( pod::AudioSource& source, float v ) {
	source.alSource.set( AL_REFERENCE_DISTANCE, v );
}

void uf::audio::spatial( pod::AudioSource& source, bool s ) {
	if ( (source.settings.spatial = s) ) {
		source.alSource.set( AL_SOURCE_RELATIVE, AL_FALSE );
	} else {
		source.alSource.set( AL_SOURCE_RELATIVE, AL_TRUE );
		source.alSource.set( AL_POSITION, 0.0f, 0.0f, 0.0f );
	}
}

//
float uf::audio::distance( const pod::Vector3f& position ) {
	return uf::vector::distance( ::listener.position, position );
}

float uf::audio::occlusion( const pod::Vector3f& position ) {
	return uf::physics::occlusion( ::listener.position, position );
}

void uf::audio::occlude( pod::AudioSource& source, float factor ) {
#if UF_ENV_DREAMCAST
	uf::audio::gain( source, factor );
#else
	if ( factor >= 0.99f ) {
		source.alSource.set( AL_DIRECT_FILTER, AL_FILTER_NULL );
	} else {
		ALuint filterId = source.alFilter.getIndex();

		AL_CHECK_RESULT(alFilterf( filterId, AL_LOWPASS_GAINHF, factor ));
		AL_CHECK_RESULT(alFilterf( filterId, AL_LOWPASS_GAIN, 0.8f ));

		source.alSource.set( AL_DIRECT_FILTER, (ALint)filterId );
	}
#endif
}

void uf::audio::acoustics( const pod::Vector3f& position, const pod::Quaternion<>& orientation, float& energy, float& distance, int& bounces ) {
#if !UF_ENV_DREAMCAST
	static uf::stl::vector<pod::Vector3f> sphere = uf::math::fibonacciSphere( 32 );
	for ( const auto& dir : sphere ) {
		auto bounce = uf::physics::acousticReflection( position, dir, ::listener.position, 50.0f );
		if ( bounce.valid ) {
			energy += bounce.retainedEnergy;
			distance += bounce.totalDistance;
			bounces++;
		}
	}
#endif
}