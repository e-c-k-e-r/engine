// triggers, filters, health and the volume effects on a clock of their own (`test Volume`): who comes and goes, what they say, what is done to them
#include "behavior.h"
#include <uf/engine/description/description.h>
#include <uf/engine/io/io.h>
#include <uf/engine/damage/damage.h>
#include <uf/engine/object/object.h>
#include <uf/engine/instantiator/instantiator.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/physics.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <memory>

namespace {
	ext::json::Value json( const uf::stl::string& text ) { ext::json::Value v; ext::json::decode( v, text ); return v; }
	// its outputs each linked to the sink, which logs them by name
	uf::stl::string linked( std::initializer_list<const char*> outputs ) {
		uf::stl::string links;
		for ( const char* output : outputs ) links += FMT_FORMAT( "{}{{ \"relation\": \"{}\", \"target\": \"sink\", \"data\": {{ \"input\": \"Hit\", \"parameter\": \"{}\" }} }}", links.empty() ? "" : ", ", output, output );
		return links;
	}
	uf::stl::string trigger( const char* name, const char* said, const char* also = "" ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "links": [ {} ] }}, "trigger": {{ {} }}{} }})", name,
			linked( { "OnStartTouch", "OnStartTouchAll", "OnEndTouch", "OnEndTouchAll", "OnTrigger", "OnTouching", "OnNotTouching", "OnHurt", "OnHurtPlayer", "OnPass", "OnFail", "OnDamaged", "OnDeath" } ), said, also );
	}
	// a Dark one's: its signals along SwitchLink, one link to the sink
	uf::stl::string tripwire( const char* name, const char* said ) {
		return FMT_FORMAT( R"({{ "io": {{ "name": "{}", "signals": [ "SwitchLink" ], "links": [ {{ "relation": "SwitchLink", "target": "sink" }} ] }}, "trigger": {{ {} }} }})", name, said );
	}

	struct Bench {
		size_t key;
		double clock = 100.0;
		uf::io::State* state;
		uf::stl::vector<std::unique_ptr<uf::Object>> made;
		uf::stl::vector<uf::stl::string> log;

		explicit Bench( size_t key ) : key( key ), state( uf::io::stateOf( key ) ) {
			state->clock = &clock;
			auto& sink = make( "sink", R"({ "io": { "name": "sink" } })", {} );
			uf::io::declare( sink, uf::io::Input{ "Hit", uf::io::Kind::STRING, "", [this]( uf::Entity&, const uf::io::Message& m ) { log.emplace_back( m.parameter.text ); } } );
			for ( const char* message : { "TurnOn", "TurnOff" } ) uf::io::declare( sink, uf::io::Input{ message, uf::io::Kind::NONE, "", [this, message]( uf::Entity&, const uf::io::Message& ) { log.emplace_back( message ); } } );
		}
		~Bench() { for ( auto& e : made ) uf::io::detach( *e ); made.clear(); uf::io::forget( key ); }
		uf::Object& make( const char* name, const uf::stl::string& description, std::initializer_list<const char*> behaviors ) {
			auto& e = *made.emplace_back( std::make_unique<uf::Object>() );
			e.setUid();
			e.setName( name );
			uf::description::describe( e, json( description ) );
			e.getComponent<uf::io::Links>().scope = uf::io::scopeOf( "test://volume" );
			uf::io::attach( e, key );
			for ( const char* behavior : behaviors ) uf::instantiator::bind( behavior, e );
			static const std::pair<const char*, void (*)( uf::Object& )> classes[] = {
				{ "TriggerBehavior", &ext::TriggerBehavior::initialize }, { "FilterBehavior", &ext::FilterBehavior::initialize }, { "HealthBehavior", &ext::HealthBehavior::initialize },
				{ "HurtBehavior", &ext::HurtBehavior::initialize }, { "PushBehavior", &ext::PushBehavior::initialize }, { "GravityBehavior", &ext::GravityBehavior::initialize },
				{ "TeleportBehavior", &ext::TeleportBehavior::initialize }, { "RemoveBehavior", &ext::RemoveBehavior::initialize },
			};
			for ( const char* behavior : behaviors ) for ( const auto& [ named, initialize ] : classes ) if ( uf::stl::string( behavior ) == named ) initialize( e );
			return e;
		}
		// what may touch a trigger: a body of a kind (no world: not simulated)
		uf::Object& body( const char* name, uint32_t category, float mass, const char* also = "", std::initializer_list<const char*> behaviors = {} ) {
			auto& e = make( name, FMT_FORMAT( R"({{ "io": {{ "name": "{}" }}{} }})", name, also ), behaviors );
			auto& b = e.getComponent<pod::PhysicsBody>();
			b.collider.category = category;
			b.inverseMass = mass > 0.0f ? 1.0f / mass : 0.0f;
			return e;
		}
		void send( uf::Object& e, const char* input, const uf::io::Parameter& parameter = {}, size_t activator = 0 ) {
			uf::io::Message m; m.input = input; m.parameter = parameter; m.activator = activator;
			uf::io::input( e, m );
			uf::io::tick( *state );
		}
		// what is in it now, as its body would say, and what it says of it
		void touch( uf::Object& t, std::initializer_list<uf::Object*> inside, std::initializer_list<uf::Object*> through = {} ) {
			uf::stl::vector<size_t> in, by;
			for ( auto* e : inside ) in.emplace_back( e->getUid() );
			for ( auto* e : through ) by.emplace_back( e->getUid() );
			ext::TriggerBehavior::update( t, in, by );
			uf::io::tick( *state );
		}
		void run( double seconds ) { clock += seconds; uf::io::tick( *state ); }
		size_t count( const char* said ) const { return std::count( log.begin(), log.end(), uf::stl::string( said ) ); }
		bool said( std::initializer_list<const char*> expected ) { uf::stl::vector<uf::stl::string> want( expected.begin(), expected.end() ); const bool same = log == want; log.clear(); return same; }
	};
	constexpr uint32_t PLAYER = pod::Collider::CATEGORY_PLAYER, DYNAMIC = pod::Collider::CATEGORY_DYNAMIC, STATIC = pod::Collider::CATEGORY_STATIC;
}

// who comes in (OnStartTouch, the first's All), OnTrigger then again each wait while anyone is in it, who leaves (the last's All); TouchTest
TEST(Volume_ATriggerSaysWhoComesAndGoesAndTriggersAgainEachWait, {
	Bench b( 0x50A00001 );
	auto& t = b.make( "t", trigger( "t", R"("who": 1, "wait": 1)" ), { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& q = b.body( "q", PLAYER, 80.0f );
	b.touch( t, { &p } );
	EXPECT_TRUE( b.said( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	b.run( 0.5 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.said( {} ) ); // (waiting)
	b.run( 0.6 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.said( { "OnTrigger" } ) ); // (a wait on, still in it)
	b.touch( t, { &p, &q } );
	EXPECT_TRUE( b.said( { "OnStartTouch" } ) );
	b.send( t, "TouchTest" );
	EXPECT_TRUE( b.said( { "OnTouching" } ) );
	b.touch( t, { &q } );
	EXPECT_TRUE( b.said( { "OnEndTouch" } ) );
	b.touch( t, {} );
	EXPECT_TRUE( b.said( { "OnEndTouch", "OnEndTouchAll" } ) );
	b.send( t, "TouchTest" );
	EXPECT_TRUE( b.said( { "OnNotTouching" } ) );
	b.run( 2.0 ); b.touch( t, {} );
	EXPECT_TRUE( b.said( {} ) ); // (no one in it: no OnTrigger)
	// what came in and left at once (between two looks) comes and goes
	b.touch( t, {}, { &p } );
	EXPECT_TRUE( b.said( { "OnStartTouch", "OnStartTouchAll", "OnTrigger", "OnEndTouch", "OnEndTouchAll" } ) );
	EXPECT_TRUE( ext::TriggerBehavior::touching( t ).empty() );
})

// once: nothing more after its first OnTrigger, kept in its record
TEST(Volume_ATriggerOnceSaysNothingAfterItsFirst, {
	Bench b( 0x50A00002 );
	const auto description = trigger( "t", R"("once": true)" );
	auto& t = b.make( "t", description, { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	b.touch( t, { &p } );
	EXPECT_TRUE( b.said( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	b.touch( t, {} );
	b.run( 5.0 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.said( {} ) );
	EXPECT_TRUE( t.getComponent<ext::TriggerBehavior::Metadata>().run.spent );
	EXPECT_EQ( ext::TriggerBehavior::maskOf( 1 ), (uint32_t) pod::Collider::CATEGORY_PLAYER );
	const auto kept = uf::record::capture( t, t.getComponent<pod::Transform<>>() );
	EXPECT_TRUE( kept.kind == uf::record::Kind::DIRTY );
	auto& again = b.make( "again", description, { "TriggerBehavior" } );
	EXPECT_TRUE( uf::record::apply( again, kept.bytes ) && uf::record::settle( again, kept.bytes ) );
	b.touch( again, { &p } );
	EXPECT_TRUE( b.said( {} ) );
	// a wait that is not over is kept too
	auto& w = b.make( "w", trigger( "w", R"("wait": 4)" ), { "TriggerBehavior" } );
	b.touch( w, { &p } ); b.touch( w, {} ); b.log.clear();
	const auto waiting = uf::record::capture( w, w.getComponent<pod::Transform<>>() );
	auto& later = b.make( "later", trigger( "later", R"("wait": 4)" ), { "TriggerBehavior" } );
	EXPECT_TRUE( uf::record::apply( later, waiting.bytes ) && uf::record::settle( later, waiting.bytes ) );
	b.run( 1.0 ); b.touch( later, { &p } );
	EXPECT_TRUE( b.said( { "OnStartTouch", "OnStartTouchAll" } ) ); // (3 s still to wait)
	b.run( 3.5 ); b.touch( later, { &p } );
	EXPECT_TRUE( b.said( { "OnTrigger" } ) );
})

// what touches it is what its flags say (its body's kind), and what its filter passes; its body's mask is what its flags say
TEST(Volume_ATriggerTakesWhatItsFlagsAndFilterSay, {
	Bench b( 0x50A00003 );
	auto& players = b.make( "players", trigger( "players", R"("who": 1)" ), { "TriggerBehavior" } );
	auto& props = b.make( "props", trigger( "props", R"("who": 8)" ), { "TriggerBehavior" } );
	auto& all = b.make( "all", trigger( "all", R"("who": 64)" ), { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	auto& wall = b.body( "wall", STATIC, 0.0f );
	EXPECT_TRUE( ext::TriggerBehavior::takes( players, p ) && !ext::TriggerBehavior::takes( players, box ) );
	EXPECT_TRUE( ext::TriggerBehavior::takes( props, box ) && !ext::TriggerBehavior::takes( props, p ) && !ext::TriggerBehavior::takes( props, wall ) );
	EXPECT_TRUE( ext::TriggerBehavior::takes( all, p ) && ext::TriggerBehavior::takes( all, box ) && !ext::TriggerBehavior::takes( all, wall ) );
	EXPECT_EQ( ext::TriggerBehavior::maskOf( 8 ), (uint32_t) ( pod::Collider::CATEGORY_DYNAMIC | pod::Collider::CATEGORY_RAGDOLL ) );
	EXPECT_EQ( ext::TriggerBehavior::maskOf( 3 ), (uint32_t) ( pod::Collider::CATEGORY_PLAYER | pod::Collider::CATEGORY_NPC ) );
	b.touch( props, { &p, &box } );
	EXPECT_TRUE( ext::TriggerBehavior::touching( props ) == uf::stl::vector<size_t>( { box.getUid() } ) );
	// a filter by name: only `p*`
	b.make( "f", R"({ "io": { "name": "f" }, "filter": { "names": [ "P*" ] } })", { "FilterBehavior" } );
	auto& filtered = b.make( "filtered", trigger( "filtered", R"("who": 1, "filter": "f")" ), { "TriggerBehavior" } );
	auto& x = b.body( "x", PLAYER, 80.0f );
	b.log.clear();
	b.touch( filtered, { &x, &p } );
	EXPECT_TRUE( ext::TriggerBehavior::touching( filtered ) == uf::stl::vector<size_t>( { p.getUid() } ) );
	EXPECT_TRUE( b.said( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	// a filter that is not there passes everything (Source's)
	auto& nowhere = b.make( "nowhere", trigger( "nowhere", R"("who": 1, "filter": "missing")" ), { "TriggerBehavior" } );
	EXPECT_TRUE( ext::TriggerBehavior::takes( nowhere, x ) );
})

// Dark's: on as one comes in, as one leaves on (exit) or off (enter only); mono only for the first and the last; inverted; once spent by its first signal
TEST(Volume_ATriggersSignalsAreItsTripFlags, {
	Bench b( 0x50A00004 );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& q = b.body( "q", PLAYER, 80.0f );
	auto& enter = b.make( "enter", tripwire( "enter", R"("enter": "on", "exit": "off")" ), { "TriggerBehavior" } );
	b.touch( enter, { &p } ); b.touch( enter, { &p, &q } );
	EXPECT_TRUE( b.said( { "TurnOn", "TurnOn" } ) );
	b.touch( enter, {} );
	EXPECT_TRUE( b.said( { "TurnOff", "TurnOff" } ) );
	auto& mono = b.make( "mono", tripwire( "mono", R"("enter": "on", "exit": "on", "mono": true)" ), { "TriggerBehavior" } );
	b.touch( mono, { &p } ); b.touch( mono, { &p, &q } ); b.touch( mono, { &q } );
	EXPECT_TRUE( b.said( { "TurnOn" } ) );
	b.touch( mono, {} );
	EXPECT_TRUE( b.said( { "TurnOn" } ) ); // (exit: on, the last out)
	auto& inverted = b.make( "inverted", tripwire( "inverted", R"("enter": "on", "exit": "off", "invert": true)" ), { "TriggerBehavior" } );
	b.touch( inverted, { &p } ); b.touch( inverted, {} );
	EXPECT_TRUE( b.said( { "TurnOff", "TurnOn" } ) );
	auto& once = b.make( "once", tripwire( "once", R"("enter": "on", "exit": "off", "once": true)" ), { "TriggerBehavior" } );
	b.touch( once, { &p } ); b.touch( once, {} ); b.run( 1.0 ); b.touch( once, { &q } );
	EXPECT_TRUE( b.said( { "TurnOn" } ) );
	auto& leaving = b.make( "leaving", tripwire( "leaving", R"("enter": "none", "exit": "on", "once": true)" ), { "TriggerBehavior" } );
	b.touch( leaving, { &p } );
	EXPECT_TRUE( b.said( {} ) );
	b.touch( leaving, {} ); b.touch( leaving, { &p } ); b.touch( leaving, {} );
	EXPECT_TRUE( b.said( { "TurnOn" } ) ); // (spent by its first signal, as it left)
})

// disabled, what is in it leaves and nothing comes in until it is enabled
TEST(Volume_ADisabledTriggerLetsWhatIsInItLeave, {
	Bench b( 0x50A00005 );
	auto& t = b.make( "t", trigger( "t", R"("wait": 0.2)" ), { "TriggerBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	b.touch( t, { &p } ); b.log.clear();
	b.send( t, "Disable" );
	EXPECT_TRUE( b.said( { "OnEndTouch", "OnEndTouchAll" } ) );
	b.run( 1.0 ); b.touch( t, { &p } );
	EXPECT_TRUE( b.said( {} ) );
	b.send( t, "Toggle" ); b.touch( t, { &p } );
	EXPECT_TRUE( b.said( { "OnStartTouch", "OnStartTouchAll", "OnTrigger" } ) );
	auto& off = b.make( "off", trigger( "off", R"("enabled": false)" ), { "TriggerBehavior" } );
	b.touch( off, { &p } );
	EXPECT_TRUE( b.said( {} ) );
})

// a filter by name, by class, by its members (all, or any), negated; TestActivator
TEST(Volume_AFilterPassesByNameClassAndMembers, {
	Bench b( 0x50A00006 );
	auto& named = b.make( "named", R"({ "io": { "name": "named" }, "filter": { "names": [ "barney" ] } })", { "FilterBehavior" } );
	auto& classed = b.make( "classed", R"({ "io": { "name": "classed" }, "filter": { "classes": [ "npc_*" ] } })", { "FilterBehavior" } );
	auto& both = b.make( "both", R"({ "io": { "name": "both" }, "filter": { "members": [ "named", "classed" ] } })", { "FilterBehavior" } );
	auto& either = b.make( "either", R"({ "io": { "name": "either" }, "filter": { "members": [ "named", "classed" ], "any": true } })", { "FilterBehavior" } );
	auto& not_ = b.make( "not", FMT_FORMAT( R"({{ "io": {{ "name": "not", "links": [ {} ] }}, "filter": {{ "names": [ "barney" ], "negate": true }} }})", linked( { "OnPass", "OnFail" } ) ), { "FilterBehavior" } );
	auto& barney = b.make( "barney", R"({ "io": { "name": "Barney", "kind": "npc_barney" } })", {} );
	auto& alyx = b.make( "alyx", R"({ "io": { "name": "alyx", "kind": "npc_alyx" } })", {} );
	auto& crate = b.make( "crate", R"({ "io": { "name": "crate", "kind": "prop_physics" } })", {} );
	EXPECT_TRUE( ext::FilterBehavior::passes( named, barney ) && !ext::FilterBehavior::passes( named, alyx ) );
	EXPECT_TRUE( ext::FilterBehavior::passes( classed, alyx ) && !ext::FilterBehavior::passes( classed, crate ) );
	EXPECT_TRUE( ext::FilterBehavior::passes( both, barney ) && !ext::FilterBehavior::passes( both, alyx ) );
	EXPECT_TRUE( ext::FilterBehavior::passes( either, alyx ) && !ext::FilterBehavior::passes( either, crate ) );
	EXPECT_TRUE( !ext::FilterBehavior::passes( not_, barney ) && ext::FilterBehavior::passes( not_, crate ) );
	b.send( not_, "TestActivator", {}, crate.getUid() ); b.send( not_, "TestActivator", {}, barney.getUid() );
	EXPECT_TRUE( b.said( { "OnPass", "OnFail" } ) );
})

// health taken and given (up to its most), its outputs; dead once, after which nothing is taken; none to begin with: it cannot be hurt; kept in its record
TEST(Volume_HealthIsTakenAndGivenAndDiesOnce, {
	Bench b( 0x50A00007 );
	const auto description = FMT_FORMAT( R"({{ "io": {{ "name": "h", "links": [ {} ] }}, "health": {{ "health": 10 }} }})", linked( { "OnDamaged", "OnHealthChanged", "OnDeath" } ) );
	auto& h = b.make( "h", description, { "HealthBehavior" } );
	auto& m = h.getComponent<ext::HealthBehavior::Metadata>();
	EXPECT_FLOAT_EQ( m.max, 10.0f );
	EXPECT_TRUE( uf::damage::apply( h, 4.0f ) );
	uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( m.health, 6.0f );
	EXPECT_TRUE( b.said( { "OnDamaged", "OnHealthChanged" } ) );
	EXPECT_TRUE( uf::damage::apply( h, -10.0f ) );
	EXPECT_FLOAT_EQ( m.health, 10.0f ); // (up to its most)
	b.send( h, "RemoveHealth", uf::io::Parameter::of( 3.0f ) );
	EXPECT_FLOAT_EQ( m.health, 7.0f );
	b.send( h, "AddHealth", uf::io::Parameter::of( 1.0f ) );
	EXPECT_FLOAT_EQ( m.health, 8.0f );
	b.log.clear();
	EXPECT_TRUE( uf::damage::apply( h, 20.0f ) );
	uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( m.health, 0.0f );
	EXPECT_TRUE( b.said( { "OnDamaged", "OnHealthChanged", "OnDeath" } ) );
	EXPECT_FALSE( uf::damage::apply( h, 1.0f ) ); // (dead)
	EXPECT_FALSE( uf::damage::apply( h, -5.0f ) );
	b.send( h, "SetHealth", uf::io::Parameter::of( 5.0f ) );
	EXPECT_FLOAT_EQ( m.health, 0.0f );
	auto& none = b.make( "none", R"({ "health": {} })", { "HealthBehavior" } );
	EXPECT_FALSE( uf::damage::apply( none, 1.0f ) );
	auto& bare = b.make( "bare", R"({})", {} );
	EXPECT_FALSE( uf::damage::apply( bare, 1.0f ) );
	auto& again = b.make( "again", description, { "HealthBehavior" } );
	b.send( again, "SetHealth", uf::io::Parameter::of( 2.0f ) );
	const auto hurtOne = uf::record::capture( again, again.getComponent<pod::Transform<>>() );
	auto& later = b.make( "later", description, { "HealthBehavior" } );
	EXPECT_TRUE( uf::record::apply( later, hurtOne.bytes ) && uf::record::settle( later, hurtOne.bytes ) );
	EXPECT_FLOAT_EQ( later.getComponent<ext::HealthBehavior::Metadata>().health, 2.0f );
})

// a hurt trigger takes half a second of its damage as one comes in and each half second after; one that leaves before it was hurt is hurt as it goes
TEST(Volume_AHurtTriggerTakesHalfItsDamageEachHalfSecond, {
	Bench b( 0x50A00008 );
	auto& t = b.make( "t", trigger( "t", R"("who": 9)", R"(, "hurt": { "damage": 10 })" ), { "TriggerBehavior", "HurtBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f, R"(, "health": { "health": 100 })", { "HealthBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 10.0f, R"(, "health": { "health": 20 })", { "HealthBehavior" } );
	const auto& health = p.getComponent<ext::HealthBehavior::Metadata>().health;
	b.touch( t, { &p } ); ext::HurtBehavior::during( t ); uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( health, 95.0f );
	EXPECT_EQ( b.count( "OnHurtPlayer" ), (size_t) 1 );
	b.run( 0.25 ); b.touch( t, { &p } ); ext::HurtBehavior::during( t );
	EXPECT_FLOAT_EQ( health, 95.0f );
	b.run( 0.3 ); b.touch( t, { &p } ); ext::HurtBehavior::during( t ); uf::io::tick( *b.state );
	EXPECT_FLOAT_EQ( health, 90.0f );
	b.touch( t, {} );
	EXPECT_FLOAT_EQ( health, 90.0f ); // (it was hurt the last time: not as it goes)
	b.touch( t, {}, { &box } ); // (in and out between two looks)
	EXPECT_FLOAT_EQ( box.getComponent<ext::HealthBehavior::Metadata>().health, 15.0f );
	EXPECT_EQ( b.count( "OnHurt" ), (size_t) 1 );
	b.send( t, "SetDamage", uf::io::Parameter::of( -4.0f ) ); // (it heals)
	b.run( 1.0 ); b.touch( t, { &p } ); ext::HurtBehavior::during( t );
	EXPECT_FLOAT_EQ( health, 92.0f );
})

// a push raises what is in it to its speed along its way; gravity times its scale as one comes in, back as it leaves (kept: the world's times it, still)
TEST(Volume_PushAndGravity, {
	const auto close = []( const pod::Vector3f& a, const pod::Vector3f& b ) { return uf::vector::norm( a - b ) < 1.0e-5f; };
	EXPECT_TRUE( close( ext::PushBehavior::pushed( { 0, 0, 0 }, { 1, 0, 0 }, 2.0f ), { 2, 0, 0 } ) );
	EXPECT_TRUE( close( ext::PushBehavior::pushed( { 3, 0, 0 }, { 1, 0, 0 }, 2.0f ), { 3, 0, 0 } ) ); // (faster already)
	EXPECT_TRUE( close( ext::PushBehavior::pushed( { -1, 1, 0 }, { 1, 0, 0 }, 2.0f ), { 2, 1, 0 } ) );
	Bench b( 0x50A00009 );
	auto world = std::make_unique<pod::World>();
	world->gravity = { 0, -10, 0 };
	auto& weightless = b.make( "weightless", trigger( "weightless", R"("who": 9)", R"(, "gravity": { "scale": 0 })" ), { "TriggerBehavior", "GravityBehavior" } );
	auto& kept = b.make( "kept", trigger( "kept", R"("who": 9)", R"(, "gravity": { "scale": 0.5, "keep": true })" ), { "TriggerBehavior", "GravityBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	auto& body = box.getComponent<pod::PhysicsBody>();
	body.world = world.get();
	body.gravity = { 0, -4, 0 }; // (its own)
	b.touch( weightless, { &box } );
	EXPECT_TRUE( close( uf::physics::getGravity( body ), { 0, 0, 0 } ) );
	b.touch( weightless, {} );
	EXPECT_TRUE( close( uf::physics::getGravity( body ), { 0, -4, 0 } ) );
	b.touch( kept, { &box } ); b.touch( kept, {} );
	EXPECT_TRUE( close( uf::physics::getGravity( body ), { 0, -5, 0 } ) ); // (the world's times a half, kept)
	body.world = nullptr;
})

// a teleport moves what comes in to its destination, facing as it does; with a landmark, kept where it was from it; Dark's moves what its links point at to itself
TEST(Volume_ATeleportMovesToItsDestination, {
	Bench b( 0x50A0000A );
	auto& dest = b.make( "dest", R"({ "io": { "name": "dest" } })", {} );
	dest.getComponent<pod::Transform<>>().position = { 5, 0, 0 };
	dest.getComponent<pod::Transform<>>().orientation = uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 1.0f );
	auto& mark = b.make( "mark", R"({ "io": { "name": "mark" } })", {} );
	mark.getComponent<pod::Transform<>>().position = { 1, 0, 0 };
	auto& t = b.make( "t", trigger( "t", R"("who": 9)", R"(, "teleport": { "destination": "dest" })" ), { "TriggerBehavior", "TeleportBehavior" } );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	b.touch( t, { &box } );
	const auto& at = box.getComponent<pod::Transform<>>();
	EXPECT_NEAR( uf::vector::norm( at.position - pod::Vector3f{ 5, 0, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( std::abs( uf::vector::dot( at.orientation, dest.getComponent<pod::Transform<>>().orientation ) ), 1.0f, 1.0e-5f );
	auto& landed = b.make( "landed", trigger( "landed", R"("who": 9)", R"(, "teleport": { "destination": "dest", "landmark": "mark" })" ), { "TriggerBehavior", "TeleportBehavior" } );
	auto& crate = b.body( "crate", DYNAMIC, 10.0f );
	crate.getComponent<pod::Transform<>>().position = { 2, 3, 0 };
	b.touch( landed, { &crate } );
	EXPECT_NEAR( uf::vector::norm( crate.getComponent<pod::Transform<>>().position - pod::Vector3f{ 6, 3, 0 } ), 0.0f, 1.0e-5f );
	EXPECT_NEAR( crate.getComponent<pod::Transform<>>().orientation.w, 1.0f, 1.0e-6f ); // (its own facing)
	auto& trap = b.make( "trap", R"({ "io": { "name": "trap", "signals": [ "SwitchLink" ], "links": [ { "relation": "SwitchLink", "target": "monster" } ] }, "teleport": { "who": "linked" } })", { "TeleportBehavior" } );
	trap.getComponent<pod::Transform<>>().position = { -3, 1, 2 };
	auto& monster = b.make( "monster", R"({ "io": { "name": "monster" } })", {} );
	b.send( trap, "TurnOn" );
	EXPECT_NEAR( uf::vector::norm( monster.getComponent<pod::Transform<>>().position - pod::Vector3f{ -3, 1, 2 } ), 0.0f, 1.0e-5f );
})

// what a remove takes out: only what has mass where it says so, never the player unless it says so
TEST(Volume_ARemoveTakesOutWhatMovesNotThePlayer, {
	Bench b( 0x50A0000B );
	auto& moving = b.make( "moving", R"({ "remove": {} })", { "RemoveBehavior" } );
	auto& any = b.make( "any", R"({ "remove": { "dynamic": false } })", { "RemoveBehavior" } );
	auto& everyone = b.make( "everyone", R"({ "remove": { "dynamic": false, "player": true } })", { "RemoveBehavior" } );
	auto& p = b.body( "p", PLAYER, 80.0f );
	auto& box = b.body( "box", DYNAMIC, 10.0f );
	auto& window = b.body( "window", STATIC, 0.0f );
	EXPECT_TRUE( ext::RemoveBehavior::removes( moving, box ) && !ext::RemoveBehavior::removes( moving, window ) && !ext::RemoveBehavior::removes( moving, p ) );
	EXPECT_TRUE( ext::RemoveBehavior::removes( any, window ) && !ext::RemoveBehavior::removes( any, p ) );
	EXPECT_TRUE( ext::RemoveBehavior::removes( everyone, p ) );
})
