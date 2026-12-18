// switched and patterned lights on a clock of their own (`test LightControl`): the level each letter says, on and off, a fade, a power edit under a pattern,
// a Dark host's lights and its use, what a record keeps
#include "control.h"
#include <uf/engine/description/description.h>
#include "behavior.h"
#include <uf/engine/io/io.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <memory>

namespace {
	ext::json::Value json( const uf::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }

	struct Bench {
		size_t key;
		double clock = 100.0;
		uf::io::State* state;
		uf::stl::vector<std::unique_ptr<uf::Object>> made;
		uf::stl::vector<uf::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( uf::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", false );
			for ( const char* message : { "TurnOn", "TurnOff" } ) uf::io::declare( sink, uf::io::Input{ message, uf::io::Kind::NONE, "", [this, message]( uf::Entity&, const uf::io::Message& ) { log.emplace_back( message ); } } );
		}
		~Bench() { for ( auto& e : made ) { while ( !e->getChildren().empty() ) e->removeChild( *e->getChildren().front() ); uf::io::detach( *e ); } made.clear(); uf::io::forget( key ); }
		uf::Object& make( const char* name, const uf::stl::string& description, bool controls = true, float power = 5.0f ) {
			auto& e = *made.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			auto said = json( description );
			if ( power > 0.0f ) said["light"]["power"] = power; // (what it is said to be: a record keeps what is not)
			uf::description::describe( e, said );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://light" );
			uf::io::attach( e, key );
			if ( power > 0.0f ) e.getComponent<ext::LightBehavior::Metadata>().power = power;
			if ( controls ) { uf::instantiator::bind( "LightControlBehavior", e ); ext::LightControlBehavior::initialize( e ); }
			return e;
		}
		void send( uf::Object& e, const char* input, const uf::io::Parameter& parameter = {}, size_t activator = 0 ) {
			uf::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator;
			uf::io::input( e, m );
			uf::io::tick( *state );
		}
		// its clock goes to a time, its light set as it is then
		float at( uf::Object& e, double time ) { clock = time; uf::io::tick( *state ); ext::LightControlBehavior::advance( e, clock ); return level( e ); }
		static float level( uf::Object& e ) { return e.getComponent<ext::LightBehavior::Metadata>().level; }
	};
	constexpr float Z = 25.0f / 12.0f;
}

// a letter a tenth of a second ('a' dark, 'm' as it is, 'z' twice and a half), over and over; steady: asleep until told, else until its next letter
TEST(LightControl_APatternIsALetterATenthOfASecond, {
	EXPECT_NEAR( ext::LightControlBehavior::levelOf( "m", 3.0 ), 1.0f, 1.0e-6f );
	EXPECT_NEAR( ext::LightControlBehavior::levelOf( "az", 100.0 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( ext::LightControlBehavior::levelOf( "az", 100.15 ), Z, 1.0e-6f );
	EXPECT_NEAR( ext::LightControlBehavior::levelOf( "az", 100.2 ), 0.0f, 1.0e-6f );
	Bench b( 0x4C430001 );
	auto& l = b.make( "l", R"({ "lightControl": { "pattern": "AZ" } })" ); // (any case)
	EXPECT_NEAR( b.at( l, 100.0 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.1 ), Z, 1.0e-6f );
	double next = 0.0;
	ext::LightControlBehavior::level( l, 100.12, &next );
	EXPECT_NEAR( next, 100.2, 1.0e-6 );
	auto& steady = b.make( "steady", R"({ "lightControl": {} })" );
	EXPECT_NEAR( b.at( steady, 101.0 ), 1.0f, 1.0e-6f );
	ext::LightControlBehavior::level( steady, 101.0, &next );
	EXPECT_LT( next, 0.0 );
	EXPECT_NEAR( steady.getComponent<ext::LightBehavior::Metadata>().power, 5.0f, 0.0f ); // (its power is never written)
})

// off is dark, on is its pattern again; SetPattern lights it; one dark at first is
TEST(LightControl_OffIsDarkAndSetPatternLightsIt, {
	Bench b( 0x4C430002 );
	auto& l = b.make( "l", R"({ "lightControl": {} })" );
	b.at( l, 100.0 );
	b.send( l, "TurnOff" );
	EXPECT_NEAR( Bench::level( l ), 0.0f, 0.0f );
	b.send( l, "Toggle" );
	EXPECT_NEAR( Bench::level( l ), 1.0f, 1.0e-6f );
	b.send( l, "TurnOff" );
	b.send( l, "SetPattern", uf::io::Parameter( "z" ) );
	EXPECT_NEAR( Bench::level( l ), Z, 1.0e-6f );
	auto& dark = b.make( "dark", R"({ "lightControl": { "on": false } })" );
	EXPECT_NEAR( b.at( dark, 100.5 ), 0.0f, 0.0f );
	b.send( dark, "TurnOn" );
	EXPECT_NEAR( Bench::level( dark ), 1.0f, 1.0e-6f );
})

// a power edit while a pattern runs is kept: the pattern is its level, not its power
TEST(LightControl_APowerEditSurvivesAPattern, {
	Bench b( 0x4C430003 );
	auto& l = b.make( "l", R"({ "lightControl": { "pattern": "az" } })" );
	b.at( l, 100.0 );
	l.getComponent<ext::LightBehavior::Metadata>().power = 10.0f;
	EXPECT_NEAR( b.at( l, 100.1 ), Z, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.2 ), 0.0f, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.3 ), Z, 1.0e-6f );
	const auto& light = l.getComponent<ext::LightBehavior::Metadata>();
	EXPECT_NEAR( light.power, 10.0f, 0.0f );
	EXPECT_NEAR( light.power * light.level, 10.0f * Z, 1.0e-5f );
})

// FadeToPattern: from its pattern's first letter to the new one's, a letter each `fade` seconds (the first at once), then the new pattern
TEST(LightControl_AFadeGoesALetterAtATime, {
	Bench b( 0x4C430004 );
	auto& l = b.make( "l", R"({ "lightControl": { "pattern": "m" } })" );
	b.at( l, 100.0 );
	b.send( l, "FadeToPattern", uf::io::Parameter( "aaz" ) );
	EXPECT_NEAR( Bench::level( l ), 11.0f / 12.0f, 1.0e-6f ); // ('l')
	EXPECT_NEAR( b.at( l, 100.05 ), 11.0f / 12.0f, 1.0e-6f );
	EXPECT_NEAR( b.at( l, 100.35 ), 8.0f / 12.0f, 1.0e-6f ); // ('i')
	double next = 0.0;
	ext::LightControlBehavior::level( l, 100.35, &next );
	EXPECT_NEAR( next, 100.4, 1.0e-6 );
	EXPECT_NEAR( b.at( l, 101.25 ), ext::LightControlBehavior::levelOf( "aaz", 101.25 ), 1.0e-6f ); // (over: its pattern)
	EXPECT_EQ( l.getComponent<ext::LightControlBehavior::Metadata>().run.to, 0 );
})

// a Dark host's: its children's lights and its layer; a use switches it and tells its links which way
TEST(LightControl_AHostSwitchesItsChildrensLightsAndItsLayerByAUse, {
	Bench b( 0x4C430005 );
	auto& light = b.make( "host_light", R"({})", false );
	auto& host = b.make( "host", R"({ "io": { "signals": [ "SwitchLink" ], "links": [ { "relation": "SwitchLink", "target": "sink" } ] }, "lightControl": { "lights": "children", "layer": 1940, "use": true } })", true, 0.0f );
	host.addChild( light );
	b.clock = 100.0; ext::LightControlBehavior::advance( host, b.clock );
	EXPECT_FALSE( host.hasComponent<ext::LightBehavior::Metadata>() ); // (the host has none of its own)
	EXPECT_NEAR( Bench::level( light ), 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::io::takes( host, "Use" ) );
	b.send( host, "Use", {}, light.getUid() );
	EXPECT_NEAR( Bench::level( light ), 0.0f, 0.0f );
	EXPECT_NEAR( host.getComponent<ext::LightControlBehavior::Metadata>().run.layered, 0.0f, 0.0f );
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "TurnOff" } ) );
	b.send( host, "Use", {}, light.getUid() );
	EXPECT_NEAR( Bench::level( light ), 1.0f, 1.0e-6f );
	EXPECT_NEAR( host.getComponent<ext::LightControlBehavior::Metadata>().run.layered, 1.0f, 1.0e-6f );
	EXPECT_TRUE( b.log == uf::stl::vector<uf::stl::string>( { "TurnOff", "TurnOn" } ) );
	auto& source = b.make( "source", R"({ "lightControl": {} })" );
	EXPECT_FALSE( uf::io::takes( source, "Use" ) ); // (Source's lights are not used)
})

// a record keeps whether it is lit and its pattern, nothing while it is as it was made
TEST(LightControl_ARecordKeepsItsSwitchAndPattern, {
	Bench b( 0x4C430006 );
	const char* description = R"({ "lightControl": { "pattern": "m" } })";
	auto& l = b.make( "l", description );
	b.at( l, 100.0 );
	EXPECT_TRUE( uf::record::capture( l, l.getComponent<pod::Transform<>>() ).kind == uf::record::Kind::PRISTINE );
	b.send( l, "SetPattern", uf::io::Parameter( "az" ) );
	b.send( l, "TurnOff" );
	const auto kept = uf::record::capture( l, l.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( kept.kind == uf::record::Kind::DIRTY );
	auto& again = b.make( "again", description );
	EXPECT_TRUE( uf::record::apply( again, kept.bytes ) && uf::record::settle( again, kept.bytes ) );
	const auto& m = again.getComponent<ext::LightControlBehavior::Metadata>();
	EXPECT_FALSE( m.on );
	EXPECT_EQ( m.pattern, uf::stl::string( "az" ) );
	EXPECT_NEAR( b.at( again, 100.1 ), 0.0f, 0.0f );
	b.send( again, "TurnOn" );
	EXPECT_NEAR( b.at( again, 100.1 ), Z, 1.0e-6f );
})
