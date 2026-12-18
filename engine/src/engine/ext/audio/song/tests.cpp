#include <uf/engine/description/description.h>
#include "behavior.h"

#include <uf/utils/tests/tests.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/utils/math/transform.h>

// a song plays its sections one after another as its events go: its begin as the player is found (what is likely next queued after it), a section again as
// many times as it says, its end's event queued after it, a theme's event as the player comes into a marker's place (`test Song`)
TEST_WHEN(Song_ItsSectionsPlayAsItsEventsGoAndAsThePlayerComesIntoAPlace, !uf::scene::scenes.empty() && !uf::scene::getCurrentScene().findByName( "Player" ), {
	auto& scene = uf::scene::getCurrentScene();
	auto* player = new uf::Object;
	scene.addChild( *player );
	player->setName( "Player" );
	auto* song = new uf::Object;
	scene.addChild( *song );
	song->setName( "zz song test" );
	ext::json::Value said;
	ext::json::decode( said, uf::stl::string( R"({ "music": { "song": "s", "songs": { "s": {
		"events": [ { "event": "begin", "gotos": [ { "section": 0, "probability": 100 } ] }, { "event": "theme danger", "gotos": [ { "section": 2, "probability": 100 } ] } ],
		"sections": [
			{ "samples": [ "Intro" ], "loop_count": 1, "events": [ { "event": "", "gotos": [ { "section": 1, "probability": 100 } ] } ] },
			{ "samples": [ "calm.wav" ], "events": [ { "event": "", "gotos": [ { "section": 1, "probability": 100 } ] } ] },
			{ "samples": [ "Danger" ] }
		] } }, "markers": [ { "position": [ 10, 0, 0 ], "radius": 2, "theme": "DANGER" } ] } })" ) );
	uf::description::describe( *song, said );
	uf::instantiator::bind( "SongBehavior", *song );
	song->initialize();
	uf::stl::vector<uf::stl::string> played, queued; // (what its emitter is told: its hooks named by its uid, which it has once it is made)
	song->addHook( "sound:PlayTrack.%UID%", [&]( ext::json::Value& payload ){ played.emplace_back( payload["filename"].as<uf::stl::string>( "" ) ); } );
	song->addHook( "sound:QueueTrack.%UID%", [&]( ext::json::Value& payload ){ queued.emplace_back( payload["filename"].as<uf::stl::string>( "" ) ); } );

	song->callHook( "song:Look.%UID%" ); // (found: its begin)
	EXPECT_EQ( played.size(), (size_t) 1 );
	EXPECT_EQ( queued.size(), (size_t) 1 );
	if ( played.size() == 1 ) EXPECT_EQ( played[0], uf::stl::string( "SND://songs/intro.wav" ) );
	if ( queued.size() == 1 ) EXPECT_EQ( queued[0], uf::stl::string( "SND://songs/intro.wav" ) ); // (once again: its loop)
	song->callHook( "sound:TrackEnded.%UID%", ext::json::Value() ); // (played again)
	song->callHook( "sound:TrackEnded.%UID%", ext::json::Value() ); // (its end: the next)
	EXPECT_EQ( queued.size(), (size_t) 3 );
	if ( queued.size() == 3 ) { EXPECT_EQ( queued[1], uf::stl::string( "SND://songs/intro.wav" ) ); EXPECT_EQ( queued[2], uf::stl::string( "SND://songs/calm.wav" ) ); }
	song->callHook( "song:Look.%UID%" ); // (out of the place: nothing)
	EXPECT_EQ( played.size(), (size_t) 1 );
	player->getComponent<pod::Transform<>>().position = { 9, 0, 0 };
	song->callHook( "song:Look.%UID%" ); // (into it: its theme, now)
	EXPECT_EQ( played.size(), (size_t) 2 );
	if ( played.size() == 2 ) EXPECT_EQ( played[1], uf::stl::string( "SND://songs/danger.wav" ) );
	song->callHook( "song:Look.%UID%" ); // (still in it: not again)
	EXPECT_EQ( played.size(), (size_t) 2 );
	EXPECT_EQ( queued.size(), (size_t) 3 ); // (danger has no end to queue)

	song->queueDeletion();
	player->queueDeletion();
})
