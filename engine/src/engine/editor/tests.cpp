#include <uf/engine/editor/editor.h>
#include <uf/utils/tests/tests.h>

// an orbit made from where a camera is and where it looks gives that camera back, unrolled (`test Editor`)
TEST(Editor_AnOrbitGivesBackTheCameraItWasMadeFrom, {
	const pod::Vector3f eye = { 1, 2, 3 };
	const pod::Vector3f forwards[] = { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 0, -1 }, { 0.3f, -0.8f, -0.5f }, { -1, 0.5f, 0.2f } };
	for ( auto forward : forwards ) {
		forward = uf::vector::normalize( forward );
		const auto orbit = uf::editor::orbitOf( eye, forward, 4.0f );
		const auto transform = uf::editor::transformOf( orbit );
		const auto axes = uf::transform::axes( transform );
		EXPECT_NEAR( axes.forward.x, forward.x, 1.0e-4f ); EXPECT_NEAR( axes.forward.y, forward.y, 1.0e-4f ); EXPECT_NEAR( axes.forward.z, forward.z, 1.0e-4f );
		EXPECT_NEAR( transform.position.x, eye.x, 1.0e-4f ); EXPECT_NEAR( transform.position.y, eye.y, 1.0e-4f ); EXPECT_NEAR( transform.position.z, eye.z, 1.0e-4f );
		EXPECT_NEAR( axes.right.y, 0.0f, 1.0e-4f ); // level
		EXPECT_GT( axes.up.y, 0.0f ); // and not upside down
	}
})

// a value is changed where the file says it, comments and all, and a missing key goes after its object's last member in the object's layout (`test Editor`)
TEST(Editor_APatchChangesOnlyWhatItSets, {
	auto patched = []( uf::stl::string text, const uf::stl::vector<uf::stl::string>& path, const uf::stl::string& value ) { EXPECT_TRUE( uf::editor::patch( text, path, value ) ); return text; };
	// in place, the comments kept
	EXPECT_EQ( patched( "{\n\t// a light\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 6, \"shadows\": false } // bright\n\t}\n}", { "metadata", "light", "power" }, "8" ),
		uf::stl::string( "{\n\t// a light\n\t\"metadata\": {\n\t\t\"light\": { \"power\": 8, \"shadows\": false } // bright\n\t}\n}" ) );
	// what is missing, nested, on a line of its own
	EXPECT_EQ( patched( "{\n\t\"name\": \"Dev Light\",\n\t\"transform\": { \"position\": [ 0, 12, 2 ] }\n}", { "metadata", "light", "power" }, "6" ),
		uf::stl::string( "{\n\t\"name\": \"Dev Light\",\n\t\"transform\": { \"position\": [ 0, 12, 2 ] },\n\t\"metadata\": { \"light\": { \"power\": 6 } }\n}" ) );
	// on one line, after a trailing comma, past a comment, into nothing, and with Windows' line ends
	EXPECT_EQ( patched( "{ \"position\": [ 0, 12, 2 ] }", { "scale" }, "[ 1, 1, 1 ]" ), uf::stl::string( "{ \"position\": [ 0, 12, 2 ], \"scale\": [ 1, 1, 1 ] }" ) );
	EXPECT_EQ( patched( "{\n\t\"a\": 1,\n}", { "b" }, "2" ), uf::stl::string( "{\n\t\"a\": 1,\n\t\"b\": 2,\n}" ) );
	EXPECT_EQ( patched( "{\n\t\"a\": 1 // one\n}", { "b" }, "2" ), uf::stl::string( "{\n\t\"a\": 1, // one\n\t\"b\": 2\n}" ) );
	EXPECT_EQ( patched( "{}", { "a" }, "1" ), uf::stl::string( "{ \"a\": 1 }" ) );
	EXPECT_EQ( patched( "{\r\n\t\"a\": 1\r\n}", { "b" }, "2" ), uf::stl::string( "{\r\n\t\"a\": 1,\r\n\t\"b\": 2\r\n}" ) );
	// a value in the way of the path is replaced by the object it needs
	EXPECT_EQ( patched( "{ \"light\": null }", { "light", "power" }, "3" ), uf::stl::string( "{ \"light\": { \"power\": 3 } }" ) );
	uf::stl::string text = "[ 1 ]";
	EXPECT_FALSE( uf::editor::patch( text, { "a" }, "1" ) );

	ext::json::Value value;
	ext::json::decode( value, uf::stl::string( "{ \"position\": [ 0, 12.5, 2 ] }" ) );
	EXPECT_EQ( uf::editor::dump( value ), uf::stl::string( "{ \"position\": [ 0, 12.5, 2 ] }" ) );
	ext::json::Value third; third = 0.3f;
	EXPECT_EQ( uf::editor::dump( third ), uf::stl::string( "0.3" ) );
})

// a rotation shown as pitch, yaw and roll is the rotation it was (`test Editor`)
TEST(Editor_EulerAnglesGiveBackTheRotation, {
	const float D = 3.14159265f / 180.0f;
	const pod::Vector3f angles[] = { { 0, 0, 0 }, { 30 * D, 0, 0 }, { 0, 45 * D, 0 }, { 0, 0, 20 * D }, { -60 * D, 135 * D, 10 * D }, { 80 * D, -170 * D, -45 * D } };
	for ( const auto& angle : angles ) {
		const auto back = uf::editor::eulerOf( uf::editor::orientationOf( angle ) );
		EXPECT_NEAR( back.x, angle.x, 1.0e-4f ); EXPECT_NEAR( back.y, angle.y, 1.0e-4f ); EXPECT_NEAR( back.z, angle.z, 1.0e-4f );
	}
	// and turned as the camera is
	const uf::editor::Orbit orbit = { {}, 40 * D, -25 * D, 3 };
	const auto camera = uf::editor::transformOf( orbit ).orientation;
	const auto made = uf::editor::orientationOf( { -25 * D, 40 * D, 0 } );
	EXPECT_NEAR( std::fabs( uf::vector::dot( pod::Vector4f{ camera.x, camera.y, camera.z, camera.w }, pod::Vector4f{ made.x, made.y, made.z, made.w } ) ), 1.0f, 1.0e-4f );
})

// an array's value is added after its last, in its layout (one made where there is none), and one taken out goes with its comma and its line
TEST(Editor_AnArrayIsAddedToAndTakenFrom, {
	uf::stl::string text = "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 }, // the first\n\t\t{ \"filename\": \"./b.json\" }\n\t],\n\t\"metadata\": {}\n}";
	EXPECT_TRUE( uf::editor::append( text, { "assets" }, "{ \"filename\": \"./c.json\" }" ) );
	EXPECT_EQ( text, uf::stl::string( "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 }, // the first\n\t\t{ \"filename\": \"./b.json\" },\n\t\t{ \"filename\": \"./c.json\" }\n\t],\n\t\"metadata\": {}\n}" ) );
	const auto named = []( const char* file ) { return [file]( const ext::json::Value& v ) { return ext::json::isObject( v ) && v["filename"].as<uf::stl::string>( "" ) == file; }; };
	EXPECT_TRUE( uf::editor::erase( text, { "assets" }, named( "./b.json" ) ) );
	EXPECT_EQ( text, uf::stl::string( "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 }, // the first\n\t\t{ \"filename\": \"./c.json\" }\n\t],\n\t\"metadata\": {}\n}" ) );
	EXPECT_TRUE( uf::editor::erase( text, { "assets" }, named( "./c.json" ) ) ); // (the last: the comma before it goes)
	EXPECT_EQ( text, uf::stl::string( "{\n\t\"assets\": [\n\t\t{ \"filename\": \"./a.json\", \"delay\": 2 } // the first\n\t],\n\t\"metadata\": {}\n}" ) );
	EXPECT_FALSE( uf::editor::erase( text, { "assets" }, named( "./z.json" ) ) );
	uf::stl::string flat = "{ \"a\": 1 }";
	EXPECT_TRUE( uf::editor::append( flat, { "assets" }, "\"./x.json\"" ) );
	EXPECT_EQ( flat, uf::stl::string( "{ \"a\": 1, \"assets\": [ \"./x.json\" ] }" ) );
	EXPECT_TRUE( uf::editor::append( flat, { "assets" }, "\"./y.json\"" ) );
	EXPECT_EQ( flat, uf::stl::string( "{ \"a\": 1, \"assets\": [ \"./x.json\", \"./y.json\" ] }" ) );
})
