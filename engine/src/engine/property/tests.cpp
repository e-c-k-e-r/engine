#include <uf/engine/property/property.h>
#include <uf/utils/tests/tests.h>

namespace {
	// a behaviour's metadata as one is: numbers, a colour, an enum kept as a number and said by name, a nested struct, a fixed array, a list, and what it holds while running
	struct Mock {
		enum Changes : uint32_t { NOTHING = 0, MAP = 1, DRAW = 2 };
		pod::Vector3f color = { 1, 1, 1 };
		float power = 0.0f;
		int32_t type = 1;
		bool shadows = false;
		float attenuation[3] = { 0, 0, 0 };
		uf::stl::vector<float> cascades = { 6.0f, 20.0f, 60.0f };
		struct { uf::stl::string mode = "in-range"; } renderer;
		struct { uint64_t frame = 0; bool dirty = true; } drawn; // (what it holds while running: not a property)

		static const uf::property::Table& properties() {
			using Self = Mock;
			static const auto table = uf::property::table<Self>( "mock", {
				UF_PROPERTY( color, "light.color", "its colour" ).effects( DRAW ),
				UF_PROPERTY( power, "light.power", "how bright" ).min( 0 ).effects( DRAW ),
				UF_PROPERTY( type, "light.type", "what it is" ).named( { { "point", 1 }, { "spot", 2 }, { "directional", 4 } } ).effects( MAP ),
				UF_PROPERTY( shadows, "light.shadows", "whether it casts them" ).effects( MAP ),
				UF_PROPERTY( attenuation, "light.attenuation", "its falloff (all 0: the engine's own)" ),
				UF_PROPERTY( cascades, "light.cascades", "a sun's cascades, metres from the eye" ).effects( MAP ),
				UF_PROPERTY( renderer.mode, "system.renderer.mode", "when its map is drawn" ).among( { "in-range", "round robin", "once" } ),
			} );
			return table;
		}
	};
	template<typename T> ext::json::Value v( const T& x ) { ext::json::Value j; j = x; return j; }
	ext::json::Value parsed( const char* text ) { ext::json::Value v; ext::json::decode( v, uf::stl::string( text ) ); return v; }
}

// what the JSON says is read, what it does not keeps its default, and what is not one of its kind is not taken (`test Property`)
TEST(Property_ALoadReadsWhatItSaysAndKeepsTheRest, {
	Mock m;
	uf::property::load( m, parsed( R"({ "light": { "power": 250, "shadows": true, "color": [ 1, 0.5, 0.25 ], "cascades": [ 4, 12 ], "attenuation": "no" },
		"system": { "renderer": { "mode": "once" } }, "other": 1 })" ) );
	EXPECT_FLOAT_EQ( m.power, 250.0f );
	EXPECT_TRUE( m.shadows );
	EXPECT_FLOAT_EQ( m.color[1], 0.5f ); EXPECT_FLOAT_EQ( m.color[2], 0.25f );
	EXPECT_EQ( m.cascades.size(), (size_t) 2 ); EXPECT_FLOAT_EQ( m.cascades[1], 12.0f );
	EXPECT_EQ( m.renderer.mode, uf::stl::string( "once" ) );
	EXPECT_EQ( m.type, 1 ); // (not said)
	EXPECT_FLOAT_EQ( m.attenuation[0], 0.0f ); // (not a list: kept)
	EXPECT_TRUE( m.drawn.dirty ); // (not a property)
})

// an enum kept as a number is read by its name (any case) or its number, and written by its name (`test Property`)
TEST(Property_ANamedNumberIsReadAndWrittenByName, {
	Mock m;
	uf::property::load( m, parsed( R"({ "light": { "type": "Spot" } })" ) );
	EXPECT_EQ( m.type, 2 );
	uf::property::load( m, parsed( R"({ "light": { "type": 4 } })" ) );
	EXPECT_EQ( m.type, 4 );
	EXPECT_EQ( uf::property::get( m, "light.type" ).as<uf::stl::string>( "" ), uf::stl::string( "directional" ) );
	uf::property::load( m, parsed( R"({ "light": { "type": "laser" } })" ) );
	EXPECT_EQ( m.type, 4 ); // (no such name: kept)
})

// a save writes only what differs from the defaults, takes out what is back at its default (and what that leaves empty), keeps the rest of the file, and reads back the same (`test Property`)
TEST(Property_ASaveWritesOnlyWhatDiffersFromTheDefaults, {
	Mock m;
	ext::json::Value json = parsed( R"({ "light": { "power": 3, "bias": 0.5 }, "system": { "renderer": { "mode": "once" } }, "name": "lamp" })" );
	m.color = { 1, 0, 0 };
	m.type = 2;
	m.cascades = {};
	uf::property::save( m, json );
	EXPECT_FALSE( json["light"].contains( "power" ) ); // (0: its default)
	EXPECT_FALSE( json.contains( "system" ) ); // (in-range: its default, and nothing else was there)
	EXPECT_FALSE( json["light"].contains( "shadows" ) );
	EXPECT_EQ( json["light"]["type"].as<uf::stl::string>( "" ), uf::stl::string( "spot" ) );
	EXPECT_TRUE( json["light"]["cascades"].is_array() ); EXPECT_EQ( json["light"]["cascades"].size(), (size_t) 0 ); // (none, not null)
	EXPECT_FLOAT_EQ( json["light"]["bias"].as<float>( 0.0f ), 0.5f ); // (not its: kept)
	EXPECT_EQ( json["name"].as<uf::stl::string>( "" ), uf::stl::string( "lamp" ) );

	Mock n;
	uf::property::load( n, json );
	for ( const auto& property : Mock::properties().properties ) EXPECT_TRUE( property.codec->equal( property.in( &m ), property.in( &n ) ) );
})

// a set by name says why not (no such one, not of its kind, out of its range, not one of its values) and says which it was, for what it changes (`test Property`)
TEST(Property_ASetSaysWhyNotAndWhatItChanges, {
	Mock m;
	const uf::property::Property* which = NULL;
	EXPECT_EQ( uf::property::set( m, "light.power", v( 12.5 ), &which ), uf::stl::string( "" ) );
	EXPECT_FLOAT_EQ( m.power, 12.5f );
	EXPECT_TRUE( which && ( which->changes & Mock::DRAW ) );
	EXPECT_EQ( uf::property::set( m, "light.type", v( uf::stl::string( "directional" ) ), &which ), uf::stl::string( "" ) );
	EXPECT_EQ( m.type, 4 ); EXPECT_TRUE( which && ( which->changes & Mock::MAP ) );

	EXPECT_FALSE( uf::property::set( m, "light.colour", parsed( "[1,1,1]" ), &which ).empty() ); EXPECT_TRUE( which == NULL );
	EXPECT_FALSE( uf::property::set( m, "light.power", v( -1 ) ).empty() ); EXPECT_FLOAT_EQ( m.power, 12.5f );
	EXPECT_FALSE( uf::property::set( m, "light.power", v( uf::stl::string( "bright" ) ) ).empty() );
	EXPECT_FALSE( uf::property::set( m, "light.type", v( uf::stl::string( "laser" ) ) ).empty() ); EXPECT_EQ( m.type, 4 );
	EXPECT_FALSE( uf::property::set( m, "system.renderer.mode", v( uf::stl::string( "always" ) ) ).empty() );
	EXPECT_EQ( uf::property::set( m, "system.renderer.mode", v( uf::stl::string( "round robin" ) ) ), uf::stl::string( "" ) );
	EXPECT_EQ( m.renderer.mode, uf::stl::string( "round robin" ) );
	EXPECT_FALSE( uf::property::set( m, "light.color", parsed( "\"red\"" ) ).empty() ); // (not numbers)
	EXPECT_EQ( uf::property::set( m, "light.color", parsed( "[0.5,0.25]" ) ), uf::stl::string( "" ) ); // (fewer: the rest kept)
	EXPECT_FLOAT_EQ( m.color[1], 0.25f ); EXPECT_FLOAT_EQ( m.color[2], 1.0f );
})

// the table says what an inspector shows: each property's path, kind, description and values, in order (`test Property`)
TEST(Property_ATableDescribesItsProperties, {
	const auto& table = Mock::properties();
	EXPECT_EQ( table.properties.size(), (size_t) 7 );
	EXPECT_EQ( table.properties[0].name, uf::stl::string( "light.color" ) );
	EXPECT_EQ( uf::stl::string( table.properties[0].codec->type ), uf::stl::string( "vec3" ) );
	EXPECT_EQ( table.properties[6].path.size(), (size_t) 3 );
	EXPECT_EQ( uf::stl::string( table.find( "light.power" )->codec->type ), uf::stl::string( "float" ) );
	EXPECT_FLOAT_EQ( table.find( "light.power" )->values["min"].as<float>( -1.0f ), 0.0f );
	EXPECT_EQ( table.find( "light.type" )->values.size(), (size_t) 3 );
	EXPECT_EQ( uf::stl::string( table.find( "light.cascades" )->codec->type ), uf::stl::string( "list" ) );
	EXPECT_TRUE( table.find( "drawn.frame" ) == NULL );
})
