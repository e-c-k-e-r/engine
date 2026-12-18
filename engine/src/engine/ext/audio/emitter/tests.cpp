// What a sound emitter is told by its file (`test Audio`)
#include "behavior.h"
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>

namespace {
	uf::Serializer parsed( const char* text ) { uf::Serializer json; json.deserialize( uf::stl::string( text ) ); return json; }
}

// what a sound it emits is (its `audio`: a volume's name or a number, what it does not say null), its music's tracks (a fade of true, a number or
// [ in, out ], an intro played first) and the one it plays; written back as they were said, its intros not as tracks of their own (`test Audio`)
TEST(Audio_AnEmittersSoundsAndMusicAreReadAndWrittenBackAsTheyWereSaid, {
	uf::Object self;
	ext::AudioEmitterBehavior::Metadata metadata;
	auto json = ::parsed( R"({ "audio": { "spatial": false, "loop": false, "volume": "sfx", "rolloffFactor": 2, "epsilon": 0.5 },
		"bgm": { "load": "/b.ogg", "tracks": { "/a.ogg": { "intro": "/a_intro.ogg", "epsilon": 0.25, "fade": true }, "/b.ogg": { "fade": 3 }, "/c.ogg": { "fade": [ 1, 2 ] }, "/d.ogg": {} } } })" );
	metadata.deserialize( self, json );
	const auto& audio = metadata.audio;
	EXPECT_EQ( audio.volume.as<uf::stl::string>( "" ), uf::stl::string( "sfx" ) );
	EXPECT_TRUE( audio.spatial.is_boolean() ); EXPECT_FALSE( audio.spatial.as<bool>( true ) );
	EXPECT_TRUE( audio.pitch.is_null() ); EXPECT_TRUE( audio.maxDistance.is_null() );
	EXPECT_NEAR( audio.rolloffFactor.as<float>( 0.0f ), 2.0f, 1.0e-6f );
	EXPECT_NEAR( audio.gain, 1.0f, 1.0e-6f ); EXPECT_NEAR( audio.epsilon, 0.5f, 1.0e-6f ); EXPECT_FALSE( audio.unique );

	EXPECT_EQ( metadata.tracks.size(), size_t( 5 ) ); // (and the intro's)
	EXPECT_EQ( metadata.tracks["/a_intro.ogg"].filename, uf::stl::string( "/a.ogg" ) );
	EXPECT_NEAR( metadata.tracks["/a.ogg"].fade.x, 0.25f, 1.0e-6f ); EXPECT_NEAR( metadata.tracks["/a.ogg"].fade.y, 0.25f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/b.ogg"].fade.y, 3.0f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/c.ogg"].fade.x, 1.0f, 1.0e-6f ); EXPECT_NEAR( metadata.tracks["/c.ogg"].fade.y, 2.0f, 1.0e-6f );
	EXPECT_NEAR( metadata.tracks["/d.ogg"].epsilon, 0.0001f, 1.0e-7f );
	EXPECT_EQ( metadata.current, uf::stl::string( "/b.ogg" ) );

	uf::Serializer saved;
	metadata.serialize( self, saved );
	EXPECT_EQ( saved["bgm"]["tracks"].size(), size_t( 4 ) );
	EXPECT_EQ( saved["bgm"]["load"].as<uf::stl::string>( "" ), uf::stl::string( "/b.ogg" ) );
	EXPECT_EQ( saved["audio"]["volume"].as<uf::stl::string>( "" ), uf::stl::string( "sfx" ) );
	ext::AudioEmitterBehavior::Metadata again;
	again.deserialize( self, saved );
	EXPECT_EQ( again.tracks.size(), size_t( 5 ) ); // (a round trip adds none)
	for ( const auto& property : ext::AudioEmitterBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})
