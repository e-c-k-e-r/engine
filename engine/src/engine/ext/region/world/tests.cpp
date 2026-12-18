// What a world's regions are told by its scene's file (`test Region`)
#include "behavior.h"
#include <uf/utils/renderer/renderer.h>
#include <uf/utils/tests/tests.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>

// `stream` is true, false or "auto" (as the renderer streams), and is written back as it was said; the rest are read and written as they are (`test Region`)
TEST(Region_AWorldsStreamIsTrueFalseOrAutoAndIsWrittenBackAsItWasSaid, {
	using Streaming = ext::WorldRegionBehavior::Streaming;
	uf::Object self;
	const auto check = [&]( const char* text, Streaming streaming, bool stream, const char* written ) {
		ext::WorldRegionBehavior::Metadata metadata;
		uf::Serializer json; json.deserialize( uf::stl::string( text ) );
		uf::description::read( json, metadata );
		metadata.loaded();
		EXPECT_TRUE( metadata.settings.streaming == streaming );
		EXPECT_EQ( metadata.settings.stream, stream );
		uf::Serializer saved;
		uf::property::save( metadata, saved, true );
		EXPECT_EQ( ext::json::encode( saved["regions"]["stream"] ), uf::stl::string( written ) );
	};
	check( R"({ "regions": { "stream": "auto" } })", Streaming::AUTO, uf::renderer::caps().streams, R"("auto")" );
	check( R"({ "regions": { "stream": true } })", Streaming::ON, true, "true" );
	check( R"({ "regions": { "stream": false } })", Streaming::OFF, false, "false" );
	check( R"({ "regions": {} })", Streaming::OFF, false, "false" );
	check( R"({ "regions": { "stream": "sometimes" } })", Streaming::OFF, false, "false" ); // (not one: kept)

	ext::WorldRegionBehavior::Metadata metadata;
	uf::Serializer json; json.deserialize( uf::stl::string( R"({ "regions": { "policy": "path+view", "load": 30, "despawn": true, "entities": { "budget": 3, "ms": 1.5 }, "world": { "lod": true, "arrival": 6 }, "debug": { "log": true } } })" ) );
	uf::description::read( json, metadata );
	metadata.loaded();
	EXPECT_EQ( metadata.settings.policy, uf::stl::string( "path+view" ) );
	EXPECT_NEAR( metadata.settings.load, 30.0f, 1.0e-6f ); EXPECT_NEAR( metadata.settings.keep, -1.0f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.despawn ); EXPECT_FALSE( metadata.settings.evict );
	EXPECT_EQ( metadata.settings.entities.budget, 3u ); EXPECT_EQ( metadata.settings.entities.nodes, 6u ); EXPECT_NEAR( metadata.settings.entities.ms, 1.5f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.world.lod ); EXPECT_NEAR( metadata.settings.world.arrival, 6.0f, 1.0e-6f );
	EXPECT_TRUE( metadata.settings.debug.log );
	ext::json::Value saved;
	uf::property::save( metadata, saved );
	ext::WorldRegionBehavior::Metadata again;
	uf::Serializer back; (ext::json::Value&) back = saved;
	uf::description::read( back, again );
	again.loaded();
	for ( const auto& property : ext::WorldRegionBehavior::Metadata::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &metadata ), property.in( &again ) ) );
})

// a scene's world is set to stream by its property's name, which makes whether it streams again (`test Region`)
TEST(Region_AScenesWorldIsSetToStreamByItsPropertysName, {
	uf::Object self;
	auto& metadata = self.getComponent<ext::WorldRegionBehavior::Metadata>();
	EXPECT_EQ( uf::property::set( self, "regions.stream", ext::json::Value( true ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( metadata.settings.stream );
	EXPECT_EQ( uf::property::set( self, "regions.stream", ext::json::Value( false ) ), uf::stl::string( "" ) );
	EXPECT_FALSE( metadata.settings.stream );
	EXPECT_EQ( uf::property::get( self, "regions.stream" ).as<bool>( true ), false );
	EXPECT_EQ( uf::property::set( self, "regions.stream", ext::json::Value( "auto" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( metadata.settings.stream, uf::renderer::caps().streams );
	EXPECT_EQ( uf::property::get( self, "regions.stream" ).as<uf::stl::string>( "" ), uf::stl::string( "auto" ) );
	EXPECT_FALSE( uf::property::set( self, "regions.stream", ext::json::Value( "sometimes" ) ).empty() );
})
