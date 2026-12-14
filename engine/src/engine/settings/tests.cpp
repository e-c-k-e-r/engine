#include <uf/engine/settings/settings.h>
#include <uf/engine/ext.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/io/file.h>
#include <uf/utils/renderer/backend.h>
#include <uf/utils/tests/tests.h>
#include <uf/utils/io/inputs.h>

namespace {
	template<typename T> ext::json::Value json( const T& x ) { ext::json::Value v; v = x; return v; }
}

// a line of user.cfg is `name value`: the name quoted if it has a space, the value JSON or else a word (`test Settings`)
TEST(Settings_ALineIsANameAndAValueAsJSONOrAWord, {
	uf::stl::string name; ext::json::Value value;
	EXPECT_TRUE( uf::settings::parse( "engine.audio.volumes.sfx 0.5", name, value ) );
	EXPECT_EQ( name, uf::stl::string( "engine.audio.volumes.sfx" ) ); EXPECT_FLOAT_EQ( value.as<float>(), 0.5f );
	EXPECT_TRUE( uf::settings::parse( "  window.size [ 1920, 1080 ]\r", name, value ) );
	EXPECT_EQ( ext::json::encode( value ), uf::stl::string( "[1920,1080]" ) );
	EXPECT_TRUE( uf::settings::parse( "window.mode fullscreen", name, value ) );
	EXPECT_EQ( value.as<uf::stl::string>(), uf::stl::string( "fullscreen" ) );
	EXPECT_TRUE( uf::settings::parse( "\"engine.memory pool.size\" \"512 MiB\"", name, value ) );
	EXPECT_EQ( name, uf::stl::string( "engine.memory pool.size" ) ); EXPECT_EQ( value.as<uf::stl::string>(), uf::stl::string( "512 MiB" ) );
	EXPECT_FALSE( uf::settings::parse( "// a comment", name, value ) ); EXPECT_TRUE( name.empty() );
	EXPECT_FALSE( uf::settings::parse( "   ", name, value ) );
	EXPECT_FALSE( uf::settings::parse( "window.mode", name, value ) ); EXPECT_EQ( name, uf::stl::string( "window.mode" ) );

	// what is written reads back
	ext::json::Value size; ext::json::decode( size, uf::stl::string( "[1280,720]" ) );
	EXPECT_TRUE( uf::settings::parse( uf::settings::line( "engine.memory pool.size", size ), name, value ) );
	EXPECT_EQ( name, uf::stl::string( "engine.memory pool.size" ) ); EXPECT_TRUE( value == size );
})

// a setting set is in uf::config, kept as the user's (saved) and its hook is called; reset takes it back out (`test Settings`)
TEST(Settings_ASetIsKeptAndHookedAndAResetTakesItOut, {
	const uf::stl::string name = "tests.settings.value";
	const auto user = uf::settings::user;
	uf::settings::user = uf::io::root + "tmp/settings_test.cfg";

	ext::json::Value heard;
	size_t hook = uf::hooks.addHook( "settings:" + name, [&]( ext::json::Value& payload ){ heard = payload; } );
	EXPECT_EQ( uf::settings::set( name, ::json( 3 ) ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::settings::get( name ).as<int>(), 3 );
	EXPECT_TRUE( ext::json::isNull( uf::settings::fallback( name ) ) );
	EXPECT_TRUE( uf::settings::changed( name ) );
	EXPECT_EQ( heard["value"].as<int>(), 3 ); EXPECT_TRUE( ext::json::isNull( heard["previous"] ) );
	uf::stl::string saved; uf::io::readAsString( saved, uf::settings::user );
	EXPECT_TRUE( saved.find( name + " 3\n" ) != uf::stl::string::npos );

	// not kept: in uf::config only
	EXPECT_EQ( uf::settings::set( name, ::json( 4 ), false ), uf::stl::string( "" ) );
	EXPECT_EQ( uf::settings::get( name ).as<int>(), 4 ); EXPECT_EQ( heard["previous"].as<int>(), 3 );

	uf::settings::reset( name );
	EXPECT_TRUE( ext::json::isNull( uf::settings::get( name ) ) );
	EXPECT_FALSE( uf::settings::changed( name ) );
	EXPECT_FALSE( uf::config["tests"]["settings"].contains( "value" ) );
	uf::io::readAsString( saved, uf::settings::user );
	EXPECT_TRUE( saved.find( name ) == uf::stl::string::npos );

	uf::hooks.removeHook( "settings:" + name, hook );
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// a declared setting takes only what it may be, and one that makes the view again asks for it (`test Settings`)
TEST(Settings_ADeclaredSettingTakesWhatItMayBe, {
	const uf::stl::string name = "tests.settings.declared";
	const auto user = uf::settings::user;
	uf::settings::user = "";
	ext::json::Value range; range["min"] = 0; range["max"] = 1;
	uf::settings::declare( { name, "a test's", uf::settings::Apply::VIEW, range } );

	EXPECT_FALSE( uf::settings::set( name, ::json( 2 ) ).empty() );
	EXPECT_FALSE( uf::settings::set( name, ::json( "loud" ) ).empty() );
	EXPECT_TRUE( ext::json::isNull( uf::settings::get( name ) ) );
	const bool resized = uf::renderer::states::resized;
	uf::renderer::states::resized = false;
	EXPECT_EQ( uf::settings::set( name, ::json( 0.5 ) ), uf::stl::string( "" ) );
	EXPECT_TRUE( uf::renderer::states::resized );
	uf::renderer::states::resized = resized;

	// what it is bound to is called once a change, and let go when it is declared again or undeclared
	int calls = 0;
	ext::json::Value modes; ext::json::decode( modes, uf::stl::string( "[\"windowed\",\"fullscreen\"]" ) );
	uf::settings::declare( { name, "a test's", uf::settings::Apply::LIVE, modes }, [&]( ext::json::Value& ){ calls += 100; } );
	uf::settings::declare( { name, "a test's", uf::settings::Apply::LIVE, modes }, [&]( ext::json::Value& json ){ ++calls; EXPECT_EQ( json["value"].as<uf::stl::string>(), uf::stl::string( "fullscreen" ) ); } );
	EXPECT_FALSE( uf::settings::set( name, ::json( "sideways" ) ).empty() );
	EXPECT_EQ( uf::settings::set( name, ::json( "fullscreen" ) ), uf::stl::string( "" ) );
	EXPECT_EQ( calls, 1 );

	uf::settings::undeclare( name );
	EXPECT_TRUE( uf::settings::find( name ) == NULL );
	uf::settings::reset( name );
	EXPECT_EQ( calls, 1 );
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// every change is told once more under settings:Changed (a family of them: input.binds.*), a reset that takes one out too (`test Settings`)
TEST(Settings_EveryChangeIsToldUnderChanged, {
	const auto user = uf::settings::user;
	uf::settings::user = "";
	uf::stl::vector<uf::stl::string> heard;
	size_t hook = uf::hooks.addHook( "settings:Changed", [&]( ext::json::Value& payload ){ heard.emplace_back( payload["name"].as<uf::stl::string>( "" ) + "=" + ext::json::encode( payload["value"] ) ); } );
	uf::settings::set( "tests.settings.family.a", ::json( 1 ) );
	uf::settings::set( "tests.settings.family.a", ::json( 1 ) ); // (the same: nothing)
	uf::settings::reset( "tests.settings.family.a" );
	uf::hooks.removeHook( "settings:Changed", hook );
	EXPECT_EQ( (int) heard.size(), 2 );
	if ( heard.size() == 2 ) { EXPECT_EQ( heard[0], uf::stl::string( "tests.settings.family.a=1" ) ); EXPECT_EQ( heard[1], uf::stl::string( "tests.settings.family.a=null" ) ); }
	uf::config.erase( "tests" );
	uf::settings::user = user;
})

// a bind's key is a key's or a pad button's name, any case (`test Settings`)
TEST(Settings_ABindsKeyIsAKeysOrAPadButtonsName, {
	uf::stl::string name;
	EXPECT_TRUE( uf::inputs::bindable( "w", &name ) ); EXPECT_EQ( name, uf::stl::string( "W" ) );
	EXPECT_TRUE( uf::inputs::bindable( "lshift", &name ) ); EXPECT_EQ( name, uf::stl::string( "LShift" ) );
	EXPECT_TRUE( uf::inputs::bindable( "r_trigger", &name ) ); EXPECT_EQ( name, uf::stl::string( "R_TRIGGER" ) );
	EXPECT_TRUE( uf::inputs::bindable( "Mouse2" ) );
	EXPECT_FALSE( uf::inputs::bindable( "Nope" ) );
})
