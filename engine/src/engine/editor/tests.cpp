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

#if UF_USE_IMGUI
#include <uf/engine/scene/scene.h>
#include <uf/engine/object/object.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/spawn.h>
#include <uf/engine/property/property.h>
#include <uf/engine/description/description.h>
#include <uf/engine/record/entity.h>
#include <uf/utils/io/console.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/io/fmt.h>
#include <uf/engine/mapper/geom.h>
#include <uf/utils/image/image.h>
#include <filesystem>
#include <cmath>

namespace {
	// the editor open on a graph of one lamp (light.json's, a spot without shadows: a point light is not turned) under the scene, the graph's file in
	// user://tmp (what is saved of its node is written into it); the scene's file there too while it is (what a save writes is the scene's own files)
	struct Bench {
		const uf::stl::string folder = "user://tmp/editor_test/";
		uf::Object* owner = NULL;
		uf::stl::string sceneFile, sceneRoot;
		bool opened = false;
		Bench() {
			std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
			uf::vfs::mkdir( folder );
			write( "owner.json", "{\n\t\"name\": \"bench\"\n}\n" );
			auto& scene = uf::scene::getCurrentScene();
			auto& system = scene.getComponent<uf::ObjectBehavior::Metadata>().system;
			sceneFile = system.filename;
			sceneRoot = system.root;
			system.filename = folder + "scene.json";
			system.root = folder; // (what its entities' files are read from: what is made beside it is made there)

			owner = new uf::Object;
			scene.addChild( *owner );
			owner->setName( "zz editor bench" );
			owner->initialize();
			owner->getComponent<uf::ObjectBehavior::Metadata>().system.filename = folder + "owner.json";
			auto& graph = owner->getComponent<pod::Graph>();
			graph.name = folder + "bench";
			auto& storage = uf::graph::getStorage( graph );
			graph.home = &storage;
			graph.homeAlive = storage.mutex;
			uf::graph::tokenOf( graph ); // (what it gives back is its own)
			graph.root.entity = owner;
			graph.root.children = { 0 };
			auto& node = graph.nodes.emplace_back();
			node.name = "lamp";
			node.index = 0;
			node.metadata["imports"].emplace_back( "/light.json" );
			auto& light = graph.metadata["nodes"]["n0"]["metadata"]["light"];
			light["type"] = "spot";
			light["shadows"] = false;
			light["cascades"].emplace_back( 1 ); // (a list)
			light["cascades"].emplace_back( 2 );
			uf::graph::process( graph, 0, *owner );
			if ( lamp() ) lamp()->process( []( uf::Entity* e ) { if ( !e->isValid() ) e->initialize(); } );

			opened = !uf::editor::editing();
			if ( opened ) uf::console::execute( "editor on" );
		}
		~Bench() {
			if ( opened ) uf::console::execute( "editor off" );
			uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.filename = sceneFile;
			uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.root = sceneRoot;
			owner->queueDeletion();
			std::filesystem::remove_all( uf::vfs::resolveBase( folder ).c_str() );
		}
		void write( const uf::stl::string& name, const uf::stl::string& text ) {
			uf::vfs::write( folder + name, text.data(), text.size() );
			uf::description::forget( folder + name ); // (another test's of the name, read within the same second, is not this one)
		}
		ext::json::Value read( const uf::stl::string& name ) {
			uf::stl::vector<uint8_t> bytes;
			ext::json::Value json;
			if ( uf::vfs::read( folder + name, bytes ) ) ext::json::decode( json, uf::stl::string( bytes.begin(), bytes.end() ) );
			return json;
		}
		pod::Graph& graph() { return owner->getComponent<pod::Graph>(); }
		uf::Object* lamp() { return graph().nodes[0].entity; }
		ext::json::Value delta() { return uf::graph::deltaOf( graph(), "nodes", 0 ); }
		uf::stl::string run( const uf::stl::string& line ) { return uf::console::execute( "editor " + line ); }
		void select( uf::Object& entity ) { run( FMT_FORMAT( "select {}", entity.getUid() ) ); }
		// its region away (its node's entity taken out), and back (made again from its node and its delta)
		void away() { uf::graph::despawn( graph(), 0 ); }
		void back() { uf::graph::spawn( graph(), 0 ); }
		bool unsaved() { return run( "" ).find( "unsaved=0 " ) == uf::stl::string::npos; }
	};
	float powerOf( uf::Object& entity ) { return uf::property::get( entity, "light.power" ).as<float>( -1.0f ); }
	pod::Vector3f positionOf( uf::Object& entity ) { return entity.getComponent<pod::Transform<>>().position; }
}

// a node's light (a member of a list of it too) and where it was moved to are what it is made again with when its region comes back
// (`test Editor`)
TEST(Editor_ANodesEditSurvivesItsRegionsRespawn, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const float power = powerOf( *lamp );
	const auto was = bench.delta();
	EXPECT_NEAR( power, 100.0f, 1.0e-4f ); // (light.json's)
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "set transform/rotation [ 0, 90, 0 ]" );
	bench.run( "set metadata/light/cascades/1 5" );
	const auto turned = lamp->getComponent<pod::Transform<>>().orientation;
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 5 ]" ) );
	EXPECT_TRUE( bench.unsaved() );

	bench.away();
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.back();
	lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	const auto at = positionOf( *lamp );
	EXPECT_NEAR( at.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( at.y, 2.0f, 1.0e-4f ); EXPECT_NEAR( at.z, 3.0f, 1.0e-4f );
	const auto q = lamp->getComponent<pod::Transform<>>().orientation;
	EXPECT_NEAR( std::fabs( q.x * turned.x + q.y * turned.y + q.z * turned.z + q.w * turned.w ), 1.0f, 1.0e-4f );
	bench.select( *lamp );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 5 ]" ) ); // (the list whole)
	EXPECT_TRUE( bench.unsaved() ); // (still its edit, found again as its node's)

	// put back as it was loaded: its delta too
	bench.run( "revert" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_EQ( bench.run( "get metadata/light/cascades" ), uf::stl::string( "[ 1, 2 ]" ) );
	EXPECT_TRUE( bench.delta() == was );
	EXPECT_FALSE( bench.unsaved() );
})

// an undo and a redo find the node made again, and one while its region is away changes what it is made with as it comes back (`test Editor`)
TEST(Editor_ANodesUndoWorksAfterRespawn, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	const float power = powerOf( *lamp );
	const auto from = positionOf( *lamp );
	const auto was = bench.delta();
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.away();
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }

	bench.run( "undo" );
	bench.run( "undo" );
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).x, from.x, 1.0e-4f );
	EXPECT_TRUE( bench.delta() == was );
	EXPECT_FALSE( bench.unsaved() ); // (back to what was loaded)
	bench.away();
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( powerOf( *lamp ), power, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).y, from.y, 1.0e-4f );

	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( positionOf( *lamp ).z, 3.0f, 1.0e-4f );
	EXPECT_TRUE( bench.unsaved() );

	// the move undone while it is away: it comes back where it was, with its light as it was edited
	bench.away();
	bench.run( "undo" );
	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( positionOf( *lamp ).z, from.z, 1.0e-4f );
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );

	bench.select( *lamp );
	bench.run( "revert" );
	EXPECT_TRUE( bench.delta() == was );
	EXPECT_FALSE( bench.unsaved() );
})

// what was changed of a node whose region is away is saved from its delta into its graph's file, as `metadata.graph.nodes.<its ID>` (`test Editor`)
TEST(Editor_AnAwayNodesEditIsSaved, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "set metadata/light/power 3" );
	bench.run( "set transform/position [ 1, 2, 3 ]" );
	bench.run( "set metadata/light/cascades/1 5" );
	bench.away();
	const auto said = bench.run( "save" );
	EXPECT_TRUE( said.find( "wrote " + bench.folder + "owner.json" ) != uf::stl::string::npos );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "owner.json" );
	auto& node = file["metadata"]["graph"]["nodes"]["n0"];
	EXPECT_NEAR( node["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_NEAR( node["transform"]["position"][1].as<float>( -1.0f ), 2.0f, 1.0e-4f );
	EXPECT_FALSE( node["transform"].contains( "rotation" ) ); // (not turned)
	EXPECT_EQ( uf::editor::dump( node["metadata"]["light"]["cascades"] ), uf::stl::string( "[ 1, 5 ]" ) ); // (a member of a list: the list whole)
	EXPECT_EQ( file["name"].as<uf::stl::string>( "" ), uf::stl::string( "bench" ) ); // (the rest of it kept)

	bench.back();
	lamp = bench.lamp();
	if ( !lamp ) { EXPECT_TRUE( lamp != NULL ); return; }
	EXPECT_NEAR( powerOf( *lamp ), 3.0f, 1.0e-4f );
})

// a `system` property is saved where its file is read for it (its root, or its `system` block), not under its metadata: it is what the file loads as
// again (`test Editor`)
TEST(Editor_ASystemPropertySavedComesBack, {
	Bench bench;
	auto& scene = uf::scene::getCurrentScene();
	bench.write( "lamp.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"shadows\": false } }\n}\n" );
	auto* lamp = scene.loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "set metadata/system/renderer/mode \"once\"" ); // (light.json's root says nothing of `renderer`: its `system` block)
	bench.run( "set metadata/system/transform/track true" ); // (light.json's root says its `transform`)
	EXPECT_EQ( uf::property::get( *lamp, "system.renderer.mode" ).as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
	bench.run( "save" );
	EXPECT_FALSE( bench.unsaved() );
	auto file = bench.read( "lamp.json" );
	EXPECT_EQ( file["system"]["renderer"]["mode"].as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
	EXPECT_TRUE( file["transform"]["track"].as<bool>( false ) );
	EXPECT_FALSE( file["metadata"].contains( "system" ) );

	auto* again = scene.loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( again != NULL );
	if ( again ) {
		EXPECT_EQ( uf::property::get( *again, "system.renderer.mode" ).as<uf::stl::string>( "" ), uf::stl::string( "once" ) );
		EXPECT_TRUE( uf::property::get( *again, "system.transform.track" ).as<bool>( false ) );
		again->queueDeletion();
	}
	lamp->queueDeletion();
})
namespace {
	// a scene file of the bench's of its own each run (what was added to the last is in the editor's history)
	uf::stl::string ownScene( Bench& bench, const char* text ) {
		static size_t runs = 0;
		const auto name = FMT_FORMAT( "scene{}.json", ++runs );
		bench.write( name, text );
		uf::scene::getCurrentScene().getComponent<uf::ObjectBehavior::Metadata>().system.filename = bench.folder + name;
		return name;
	}
	// the entity an editor line made ("added Light (1234)", "duplicated Light (1234)")
	uf::Object* madeBy( const uf::stl::string& said ) {
		const auto open = said.rfind( '(' ), close = said.rfind( ')' );
		if ( open == uf::stl::string::npos || close == uf::stl::string::npos || close < open ) return NULL;
		const size_t uid = (size_t) std::strtoull( said.substr( open + 1, close - open - 1 ).c_str(), NULL, 10 );
		return uid ? (uf::Object*) uf::scene::getCurrentScene().findByUid( uid ) : NULL;
	}
}

// what is added is one of the scene file's entities, by the file's next ID, written into it as it is saved (its next ID past it); an ID given is not given
// again, an undone one's neither (`test Editor`)
TEST(Editor_AddWritesAnInlineEntityWithTheNextIdAndAnIdIsNotGivenTwice, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\",\n\t\"next id\": 5,\n\t\"entities\": { \"3\": { \"name\": \"Three\" } }\n}\n" );
	auto* first = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( first != NULL );
	if ( !first ) return;
	EXPECT_EQ( uf::description::idOf( *first ), bench.folder + scene + "#5" );
	auto* second = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( second != NULL );
	if ( second ) EXPECT_EQ( uf::description::idOf( *second ), bench.folder + scene + "#6" );
	bench.run( "undo" );
	auto* third = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( third != NULL );
	if ( third ) EXPECT_EQ( uf::description::idOf( *third ), bench.folder + scene + "#7" ); // (6 was given: not again)
	bench.select( *first );
	bench.run( "set metadata/light/power 3" );
	bench.run( "save" );
	auto file = bench.read( scene );
	EXPECT_EQ( file["entities"]["5"]["import"].as<uf::stl::string>( "" ), uf::stl::string( "/light.json" ) );
	EXPECT_NEAR( file["entities"]["5"]["metadata"]["light"]["power"].as<float>( -1.0f ), 3.0f, 1.0e-4f );
	EXPECT_TRUE( file["entities"].contains( "7" ) );
	EXPECT_FALSE( file["entities"].contains( "6" ) );
	EXPECT_EQ( file["entities"]["3"]["name"].as<uf::stl::string>( "" ), uf::stl::string( "Three" ) ); // (the rest kept)
	EXPECT_EQ( file["next id"].as<int>( 0 ), 8 );
	for ( auto* made : { first, third } ) if ( made ) made->queueDeletion();
})

// a duplicate is one of the scene file's entities of its own, what it is said as with what was changed of it (`test Editor`)
TEST(Editor_DuplicateCopiesItsDeltas, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	auto* original = madeBy( bench.run( "add /light.json" ) );
	EXPECT_TRUE( original != NULL );
	if ( !original ) return;
	bench.select( *original );
	bench.run( "set metadata/light/power 4" );
	auto* copy = madeBy( bench.run( "duplicate" ) );
	EXPECT_TRUE( copy != NULL );
	if ( !copy ) return;
	EXPECT_NEAR( powerOf( *copy ), 4.0f, 1.0e-4f );
	EXPECT_EQ( uf::description::idOf( *copy ), bench.folder + scene + "#2" );
	bench.run( "save" );
	auto file = bench.read( scene );
	EXPECT_EQ( file["entities"]["2"]["import"].as<uf::stl::string>( "" ), uf::stl::string( "/light.json" ) );
	EXPECT_NEAR( file["entities"]["2"]["metadata"]["light"]["power"].as<float>( -1.0f ), 4.0f, 1.0e-4f );
	{
		// (a block made where there was none: each of its entities on a line of its own)
		uf::stl::vector<uint8_t> bytes;
		uf::vfs::read( bench.folder + scene, bytes );
		const uf::stl::string text( bytes.begin(), bytes.end() );
		size_t lines = 0;
		for ( const char* id : { "\"1\":", "\"2\":" } ) { const auto at = text.find( id ); lines += at != uf::stl::string::npos && text.rfind( '\n', at ) != uf::stl::string::npos && text.substr( text.rfind( '\n', at ) + 1, at - text.rfind( '\n', at ) - 1 ).find_first_not_of( "\t " ) == uf::stl::string::npos; }
		EXPECT_EQ( lines, (size_t) 2 );
	}
	original->queueDeletion();
	copy->queueDeletion();
})

// a property reset is what is under it again (what its file imports says), and its key is taken out of its file as it is saved, not set to that
// (`test Editor`)
TEST(Editor_AResetToThePrefabErasesTheKey, {
	Bench bench;
	auto& scene = uf::scene::getCurrentScene();
	bench.write( "bulb.json", "{\n\t\"import\": \"/light.json\",\n\t\"metadata\": { \"light\": { \"power\": 50 } }\n}\n" );
	bench.write( "lamp.json", "{\n\t\"import\": \"./bulb.json\",\n\t\"metadata\": { \"light\": { \"power\": 70, \"shadows\": false } }\n}\n" );
	auto* lamp = scene.loadChildPointer( bench.folder + "lamp.json", true );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	EXPECT_NEAR( powerOf( *lamp ), 70.0f, 1.0e-4f );
	bench.select( *lamp );
	bench.run( "reset metadata/light/power" );
	EXPECT_NEAR( powerOf( *lamp ), 50.0f, 1.0e-4f );
	bench.run( "save" );
	auto file = bench.read( "lamp.json" );
	EXPECT_FALSE( file["metadata"]["light"].contains( "power" ) );
	EXPECT_FALSE( file["metadata"]["light"]["shadows"].as<bool>( true ) ); // (the rest kept)
	lamp->queueDeletion();
})

// a node taken out stays out as its region comes back (its delta leaves it out), and an undo puts it back (`test Editor`)
TEST(Editor_ATakenOutNodeStaysOutAsItsRegionComesBack, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	bench.select( *lamp );
	bench.run( "delete" );
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.away();
	bench.back();
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.run( "undo" );
	EXPECT_TRUE( bench.lamp() != NULL );
})

// a node the game takes out (an I/O Kill, broken) is gone: not made again as its region comes back, and a save of it says so (`test Record`)
TEST(Record_ANodeTheGameTookOutStaysOutAsItsRegionComesBack, {
	Bench bench;
	auto* lamp = bench.lamp();
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) return;
	lamp->queueDeletion();
	EXPECT_TRUE( bench.graph().nodes[0].gone );
	EXPECT_TRUE( bench.lamp() == NULL );
	bench.away();
	EXPECT_FALSE( bench.graph().nodes[0].despawned && bench.graph().nodes[0].entity );
	bench.back();
	EXPECT_TRUE( bench.lamp() == NULL );
	EXPECT_TRUE( uf::record::isGone( uf::record::gone() ) );
})

// what is exported as a prefab (one of a file's entities with what was changed of it, and what is under it) is what adding the prefab makes
// (`test Editor`)
TEST(Editor_AnExportedPrefabMakesTheSameEntity, {
	Bench bench;
	auto& scene = uf::scene::getCurrentScene();
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.write( "room.json", "{\n\t\"name\": \"room\",\n\t\"entities\": {\n\t\t\"1\": { \"name\": \"Lamp\", \"import\": \"/light.json\", \"metadata\": { \"light\": { \"power\": 9 } } },\n\t\t\"2\": { \"name\": \"Shade\", \"parent\": 1 }\n\t}\n}\n" );
	auto* room = scene.loadChildPointer( bench.folder + "room.json", true );
	EXPECT_TRUE( room != NULL );
	if ( !room ) return;
	uf::Object* lamp = NULL;
	room->process( [&]( uf::Entity* e ) { if ( !lamp && e->getName() == "Lamp" ) lamp = &e->as<uf::Object>(); } );
	EXPECT_TRUE( lamp != NULL );
	if ( !lamp ) { room->queueDeletion(); return; }
	bench.select( *lamp );
	bench.run( "set metadata/light/power 11" );
	const auto said = bench.run( "export prefab " + bench.folder + "prefabs" );
	EXPECT_TRUE( said.find( bench.folder + "prefabs/lamp.pack" ) != uf::stl::string::npos );
	auto* made = madeBy( bench.run( "add " + bench.folder + "prefabs/lamp.pack" ) );
	EXPECT_TRUE( made != NULL );
	if ( made ) {
		EXPECT_NEAR( powerOf( *made ), 11.0f, 1.0e-4f );
		EXPECT_EQ( made->getName(), uf::stl::string( "Lamp" ) );
		bool shaded = false;
		made->process( [&]( uf::Entity* e ) { shaded = shaded || e->getName() == "Shade"; } );
		EXPECT_TRUE( shaded ); // (what is under it, its own)
		bench.run( "undo" ); // (not to be saved)
	}
	bench.select( *lamp );
	bench.run( "revert" );
	room->queueDeletion();
})

#endif

// the mapper: the first block makes the scene's map (map.geom beside its file, and one of its entities that loads it); what is mapped is undone and done
// again as the map was, a face painted, an object moved and taken out; a save writes the map as it is, read from its file again (`test Editor`)
TEST(Editor_TheMapperMapsIntoTheScenesMap, {
	Bench bench;
	const auto scene = ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	const auto map = bench.folder + "map.geom";
	const auto has = [&]( const uf::stl::string& said, const char* what ) { const bool found = said.find( what ) != uf::stl::string::npos; if ( !found ) UF_MSG_ERROR( "{} has no {}", said, what ); return found; };
	bench.run( "mesh material" ); // (none: what the mapper paints with is kept between scenes, another test's too)
	EXPECT_TRUE( has( bench.run( "mesh box -2 0 -2 2 3 2" ), "block 1 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 unsaved=true" ) );
	EXPECT_TRUE( uf::vfs::exists( map ) );
	EXPECT_TRUE( uf::geom::held( map ) );
	EXPECT_TRUE( has( bench.run( "mesh room -8 0 -8 8 4 8" ), "room 2 mapped" ) );
	EXPECT_TRUE( has( bench.run( "mesh paint 2 all tex://missing.png" ), "6 faces of 2 painted" ) );
	EXPECT_TRUE( has( bench.run( "mesh paint 2 9" ), "has no face 9" ) );
	bench.run( "undo" ); // (the paint)
	bench.run( "undo" ); // (the room)
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 " ) );
	bench.run( "redo" );
	bench.run( "redo" );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=2 " ) );
	bench.run( "mesh move 1 1 0 0" );
	bench.run( "mesh delete 2" );
	EXPECT_TRUE( has( bench.run( "mesh" ), "objects=1 " ) );
	bench.run( "undo" );
	EXPECT_TRUE( has( bench.run( "save" ), "map.geom" ) );
	EXPECT_FALSE( bench.unsaved() );
	EXPECT_FALSE( uf::geom::held( map ) );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( map, saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 2 );
	if ( saved.objects.size() == 2 ) {
		EXPECT_EQ( saved.objects[0].transform.position.x, 1.0f );
		const auto& room = saved.objects[1].mesh;
		EXPECT_EQ( room.materials.size(), (size_t) 1 );
		for ( const auto& face : room.faces ) EXPECT_EQ( face.material, 0 );
		EXPECT_GT( uf::vector::dot( uf::polymesh::normal( room, 0 ), pod::Vector3f{ 0, 1, 0 } ), 0.0f ); // (a room's floor faces up, into it)
	}
	auto file = bench.read( scene );
	EXPECT_TRUE( file["entities"].contains( "1" ) );
	EXPECT_EQ( file["entities"]["1"]["assets"][0].as<uf::stl::string>( "" ), uf::stl::string( "./map.geom" ) );
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" && uf::description::idOf( e->as<uf::Object>() ) == bench.folder + scene + "#1" ) e->queueDeletion(); } );
})

// a block's textures are the world's where it is mapped, wherever its origin is (blocks side by side line up), as big as its material says it is; one painted
// another is as big as that one (`test Editor`)
TEST(Editor_ABlocksTexturesAreTheWorlds, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	pod::Material material;
	EXPECT_TRUE( uf::graph::writeMaterial( bench.folder + "two.pack", material, {}, { 2, 2 } ) );
	EXPECT_TRUE( uf::graph::writeMaterial( bench.folder + "half.pack", material, {}, { 0.5f, 0.5f } ) );
	bench.run( "mesh material ./two.pack" );
	bench.run( "mesh box 0.5 0 0.5 1.5 1.25 2.5" ); // (its origin, its base's middle: 1, 0, 1.5)
	bench.run( "mesh box 1.5 0 0.5 2 1 1" );
	bench.run( "mesh paint 2 all ./half.pack" );
	bench.run( "save" );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( bench.folder + "map.geom", saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 2 );
	if ( saved.objects.size() == 2 ) for ( size_t o = 0; o < 2; ++o ) {
		const auto& object = saved.objects[o];
		const auto& mesh = object.mesh;
		const float size = o == 0 ? 2.0f : 0.5f;
		if ( o == 0 ) EXPECT_EQ( object.transform.position.x, 1.0f );
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) {
			EXPECT_EQ( mesh.faces[f].mapping.scale.x, size );
			auto world = uf::polymesh::mappingOf( uf::polymesh::normal( mesh, (int32_t) f ) );
			world.scale = { size, size };
			for ( const auto v : uf::polymesh::verticesOf( mesh, (int32_t) f ) ) {
				const auto& local = mesh.vertices[v].position;
				const auto uv = uf::polymesh::uvOf( mesh.faces[f].mapping, local ), expected = uf::polymesh::uvOf( world, local + object.transform.position );
				EXPECT_NEAR( uv.x, expected.x, 1.0e-5f ); EXPECT_NEAR( uv.y, expected.y, 1.0e-5f );
			}
		}
	}
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" ) e->queueDeletion(); } );
})

// a block is made in the mapper's tint, an object coloured another, and what draws it is that colour (its node's object's) (`test Editor`)
TEST(Editor_AMappedObjectIsItsColour, {
	Bench bench;
	ownScene( bench, "{\n\t\"name\": \"bench scene\"\n}\n" );
	bench.run( "mesh material" );
	bench.run( "mesh tint 0.9 0.45 0.1" );
	bench.run( "mesh box 0 0 0 1 1 1" );
	bench.run( "mesh box 2 0 0 3 1 1" );
	bench.run( "mesh color 2 0.2 0.4 0.8 1" );
	bench.run( "mesh tint 1 1 1" ); // (white again: another test's blocks are not this one's colour)
	bench.run( "save" );
	pod::Geom saved;
	EXPECT_TRUE( uf::geom::read( bench.folder + "map.geom", saved ) );
	EXPECT_EQ( saved.objects.size(), (size_t) 2 );
	if ( saved.objects.size() == 2 ) {
		EXPECT_NEAR( saved.objects[0].color.y, 0.45f, 1.0e-6f );
		EXPECT_NEAR( saved.objects[1].color.z, 0.8f, 1.0e-6f );
	}
	uf::Object* map = NULL;
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( !map && e->getName() == "map" ) map = &e->as<uf::Object>(); } );
	EXPECT_TRUE( map && map->hasComponent<pod::Graph>() );
	if ( map && map->hasComponent<pod::Graph>() ) {
		auto& graph = map->getComponent<pod::Graph>();
		auto& storage = uf::graph::getStorage( graph );
		const int32_t index = uf::graph::nodeOf( graph, "2" );
		EXPECT_GE( index, 0 );
		const int32_t object = index >= 0 ? graph.nodes[index].object : -1;
		EXPECT_TRUE( object >= 0 && (size_t) object < storage.objects.keys.size() );
		if ( object >= 0 && (size_t) object < storage.objects.keys.size() ) EXPECT_NEAR( storage.objects.map[storage.objects.keys[object]].color.z, 0.8f, 1.0e-6f );
	}
	uf::scene::getCurrentScene().process( [&]( uf::Entity* e ) { if ( e->getName() == "map" ) e->queueDeletion(); } );
})

// the material editor makes a material asset of images (its slots), what it says of its fields and how big it is; one opened is changed and written again; an
// image is made a material beside it (`test Editor`)
TEST(Editor_TheMaterialEditorMakesMaterials, {
	Bench bench;
	{
		uf::Image image;
		pod::Image::container_t pixels( 4 * 4 * 4, 180 );
		image.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
		EXPECT_TRUE( uf::image::save( image, bench.folder + "grid.png" ) );
	}
	const auto made = bench.folder + "made.pack", image = bench.folder + "grid.png";
	const auto said = bench.run( FMT_FORMAT( "material new {} map.albedo={} size=2 base=1,0.5,0.25,1 fRoughness=0.4 modeAlpha=mask", made, image ) );
	EXPECT_TRUE( said.starts_with( "wrote" ) );
	pod::Material material;
	uf::stl::vector<uf::graph::MaterialSlot> slots;
	EXPECT_TRUE( uf::graph::readMaterial( made, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
	EXPECT_NEAR( material.colorBase.y, 0.5f, 1.0e-6f );
	EXPECT_NEAR( material.factorRoughness, 0.4f, 1.0e-6f );
	EXPECT_EQ( material.modeAlpha, (int32_t) pod::Material::AlphaMode::MASK );
	EXPECT_EQ( uf::graph::materialSize( made ).x, 2.0f );
	// (opened, changed, written again: its image kept)
	EXPECT_FALSE( bench.run( "material open " + made ).starts_with( "error" ) );
	EXPECT_FALSE( bench.run( "material set size=3,1.5" ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material write" ).starts_with( "wrote" ) );
	EXPECT_TRUE( uf::graph::readMaterial( made, material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
	EXPECT_EQ( uf::graph::materialSize( made ).y, 1.5f );
	// (what it is not told)
	EXPECT_TRUE( bench.run( "material set map.nothing=" + image ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material set size=0" ).starts_with( "error" ) );
	// (an image made a material beside it)
	EXPECT_FALSE( bench.run( "material open " + image ).starts_with( "error" ) );
	EXPECT_TRUE( bench.run( "material write" ).starts_with( "wrote" ) );
	EXPECT_TRUE( uf::graph::readMaterial( bench.folder + "grid.pack", material, slots ) );
	EXPECT_EQ( slots.size(), (size_t) 1 );
})
