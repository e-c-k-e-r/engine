// what a Dark Engine file is read as (`test Lgs`), model ones need the game's files mounted from the config and do nothing without
#if UF_USE_LGS
#include "mis_internal.h"
#include <uf/ext/lgs/bin.h>
#include <uf/ext/lgs/common.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/ext/zlib/zlib.h>
#include <uf/utils/io/vfs.h>
#include <uf/utils/tests/tests.h>

// the game's hue and saturation conversion: 24 hue steps red to blue, blended with white
TEST(Lgs_ALightsColourIsTheGamesHueAndSaturation, {
	auto red = impl::hsbToRgb( 0.0f, 1.0f );
	EXPECT_NEAR( red.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( red.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( red.z, 0.0f, 1.0e-4f );

	auto cyan = impl::hsbToRgb( 0.5f, 1.0f );
	EXPECT_NEAR( cyan.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( cyan.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( cyan.z, 1.0f, 1.0e-4f );

	auto blue = impl::hsbToRgb( 2.0f / 3.0f, 1.0f );
	EXPECT_NEAR( blue.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( blue.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( blue.z, 1.0f, 1.0e-4f );
	auto round = impl::hsbToRgb( 1.0f, 1.0f );
	EXPECT_NEAR( round.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( round.y, 0.0f, 1.0e-4f ); EXPECT_NEAR( round.z, 0.0f, 1.0e-4f );

	auto white = impl::hsbToRgb( 0.37f, 0.0f );
	EXPECT_NEAR( white.x, 1.0f, 1.0e-4f ); EXPECT_NEAR( white.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( white.z, 1.0f, 1.0e-4f );

	auto pale = impl::hsbToRgb( 0.5f, 0.5f ); // half of the way to white
	EXPECT_NEAR( pale.x, 0.5f, 1.0e-4f ); EXPECT_NEAR( pale.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( pale.z, 1.0f, 1.0e-4f );

	auto stepped = impl::hsbToRgb( 0.25f, 1.0f );
	EXPECT_NEAR( stepped.x, 1.0f / 3.0f, 1.0e-4f ); EXPECT_NEAR( stepped.y, 1.0f, 1.0e-4f ); EXPECT_NEAR( stepped.z, 0.0f, 1.0e-4f );
})

TEST(Lgs_ARoomsSizeDoesNotDependOnTheOrderOfItsPlanes, {
	impl::DarkRoom room;
	room.center = { 10.0f, 20.0f, 30.0f };
	// plane is n . p + d = 0, inside is less: half size 3 along y, 2 along x, 4 along z
	room.planes[0] = { { 0, 1, 0 }, -23.0f }; room.planes[1] = { { 0, -1, 0 }, 17.0f };
	room.planes[2] = { { 1, 0, 0 }, -12.0f }; room.planes[3] = { { -1, 0, 0 }, 8.0f };
	room.planes[4] = { { 0, 0, 1 }, -34.0f }; room.planes[5] = { { 0, 0, -1 }, 26.0f };
	auto size = room.getSize();
	EXPECT_NEAR( size.x, 2.0f, 1.0e-5f ); EXPECT_NEAR( size.y, 3.0f, 1.0e-5f ); EXPECT_NEAR( size.z, 4.0f, 1.0e-5f );
})

// inventory length is that of a chunk's data, after a header that is not in it
TEST(Lgs_AChunksLengthIsThatOfItsData, {
	impl::DarkDBInvItem item = {};
	item.offset = 1000; item.length = 98; // seven links of 14 bytes
	EXPECT_TRUE( item.start() == 1000 + sizeof(impl::DarkDBChunkHeader) );
	EXPECT_TRUE( item.len() == 98 );
})

TEST(Lgs_ACreatureModelIsAPersonInItsRestPose, {
	if ( !uf::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = uf::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	const uf::stl::string filename = "OBJ://corpmal1.bin";
	if ( !uf::io::exists( filename ) ) return;

	pod::Graph graph;
	uf::graph::preprocess( graph, uf::Serializer{}, filename );
	EXPECT_TRUE( ext::lgs::loadBin( graph, filename ) );
	if ( graph.meshes.size() != 1 ) { if ( graph.storage ) delete graph.storage; return; }
	auto& storage = uf::graph::getStorage( graph );
	auto& mesh = storage.meshes[graph.meshes[0]];

	// height and width, a Dark unit is 0.3048 m, its z is up (our y)
	pod::Vector3f lo = { 1.0e9f, 1.0e9f, 1.0e9f }, hi = { -1.0e9f, -1.0e9f, -1.0e9f };
	size_t triangles = 0, outward = 0, inward = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"], normalView = view["normal"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto p = uf::mesh::fetchVertex( view, posView, i );
			lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
		}
		// triangles wind counter clockwise from outside in ours, as the shaders and culling expect, facing where the file's vertex normals point
		for ( auto i = 0; i + 2 < view.index.count; i += 3 ) {
			size_t a = uf::mesh::fetchIndex( view, i ), b = uf::mesh::fetchIndex( view, i + 1 ), c = uf::mesh::fetchIndex( view, i + 2 );
			auto pa = uf::mesh::fetchVertex( view, posView, a ), pb = uf::mesh::fetchVertex( view, posView, b ), pc = uf::mesh::fetchVertex( view, posView, c );
			auto na = uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, a ) + uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, b ) + uf::mesh::fetchVertexAttribute<pod::Vector3f>( view, normalView, c );
			float facing = uf::vector::dot( uf::vector::cross( pb - pa, pc - pa ), na );
			if ( facing > 0.0f ) ++outward; else if ( facing < 0.0f ) ++inward;
			++triangles;
		}
	}
	EXPECT_TRUE( triangles == 364 ); // a triangle to a polygon of the file
	EXPECT_NEAR( hi.y - lo.y, 7.13f * 0.3048f, 0.1f ); // tall
	EXPECT_TRUE( hi.z - lo.z > 0.8f * ( hi.y - lo.y ) ); // the arms are out, as wide as it is tall
	EXPECT_TRUE( outward > 20 * inward );

	// skin is a texture by its whole name (CORPSE.gif and CORPSE.pcx are two)
	bool corpse = false;
	for ( auto& material : graph.materials ) corpse = corpse || material == "corpse.gif";
	EXPECT_TRUE( corpse );

	if ( graph.storage ) delete graph.storage;
})

TEST(Lgs_ACreatureInAPoseHasItsJointsWhereTheGameHasThem, {
	if ( !uf::vfs::exists( "game://Data/res/MESH.CRF" ) || !uf::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto mesh = uf::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	auto motion = uf::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	if ( !uf::io::exists( "OBJ://corpmal1.bin" ) || !uf::io::exists( "OBJ://corpmal1.cal" ) || !uf::io::exists( "OBJ://aracboss.bin" ) || !uf::io::exists( "OBJ://aracboss.cal" ) ) return;

	struct Expected { int32_t joint; pod::Vector3f position; };
	struct Case { const char* model; size_t joints; const char* motion; float fraction; uf::stl::vector<Expected> expected; };
	const Case cases[] = {
		{ "corpmal1", 20, "dead2", 0.0f, { { 8, { 0, 0, 0 } }, { 18, { 0.1151f, -0.0395f, -0.1295f } }, { 19, { 0.6939f, -0.1002f, -0.6079f } }, { 14, { 0.7833f, -0.1044f, 0.0906f } }, { 15, { 0.1256f, -0.3079f, -0.7426f } }, { 2, { -0.8490f, -0.1761f, 0.7598f } }, { 5, { -0.6529f, -0.1397f, -0.0247f } }, { 12, { 0.5937f, -0.3409f, 0.0812f } } } },
		{ "corpmal1", 20, "humdie3a", 0.0f, { { 18, { -0.0032f, -0.0171f, 0.1768f } }, { 19, { -0.1243f, 0.0363f, 0.9215f } }, { 14, { 0.7685f, -0.0121f, 0.4848f } }, { 15, { -0.7376f, 0.2452f, 0.0956f } }, { 2, { 0.3224f, 0.0504f, -0.9648f } }, { 5, { 0.0894f, 0.2379f, -0.5885f } }, { 12, { 0.5062f, 0.0134f, 0.3346f } } } },
		{ "corpmal1", 20, "humstand", 0.0f, { { 19, { 0.1095f, 0.9399f, -0.0871f } }, { 2, { 0.0690f, -1.1446f, 0.1353f } }, { 12, { 0.1659f, 0.1645f, 0.3378f } } } },
		// the arachnid's skeleton: four torsos and ten limbs, forty joints
		{ "aracboss", 40, "bsstand", 0.0f, { { 13, { -0.0362f, 0.0355f, -0.6725f } }, { 20, { 0.0356f, 0.0013f, 0.1363f } }, { 26, { -0.0655f, 0.0013f, 0.1383f } }, { 39, { 0.0012f, 0.1773f, 0.0015f } } } },
		{ "aracboss", 40, "aracdyng", 100.0f / 230.0f, { { 13, { -0.2439f, -0.1012f, -0.5916f } }, { 20, { 0.0268f, 0.0268f, 0.1357f } }, { 26, { -0.0650f, -0.0157f, 0.1377f } }, { 39, { -0.0735f, 0.1607f, -0.0137f } } } },
	};

	for ( const auto& testCase : cases ) {
		const uf::stl::string filename = uf::stl::string( "OBJ://" ) + testCase.model + ".bin";
		pod::Graph graph;
		uf::graph::preprocess( graph, uf::Serializer{}, filename );
		ext::lgs::Skeleton skeleton;
		EXPECT_TRUE( ext::lgs::loadBin( graph, filename, &skeleton ) );
		size_t joints = 0, knots = 0;
		for ( float fraction : skeleton.fractions ) ( fraction >= 1.0f ? joints : knots )++;
		EXPECT_TRUE( joints == testCase.joints ); // a person has twenty joints
		EXPECT_TRUE( knots > 0 && knots % 2 == 0 );
		uf::stl::unordered_map<int32_t, pod::Vector4f> rotations;
		EXPECT_TRUE( impl::readPose( testCase.motion, testCase.fraction, rotations ) );
		if ( skeleton.empty() || rotations.empty() ) { if ( graph.storage ) delete graph.storage; continue; }

		graph.nodes.emplace_back().name = "creature";
		impl::buildCreature( graph, 0, skeleton, rotations );
		EXPECT_TRUE( graph.nodes.size() == 1 + skeleton.ids.size() );
		EXPECT_TRUE( graph.nodes[0].skin == 0 && graph.skins.size() == 1 );

		// each joint in the creature's space: local transforms up to the creature
		auto world = [&]( auto&& self, int32_t index ) -> pod::Matrix4f {
			pod::Matrix4f matrix = uf::transform::model( graph.nodes[index].transform );
			return graph.nodes[index].parent > 0 ? self( self, graph.nodes[index].parent ) * matrix : matrix;
		};
		for ( const auto& expected : testCase.expected ) {
			size_t k = 0;
			while ( k < skeleton.ids.size() && ( skeleton.ids[k] != expected.joint || skeleton.fractions[k] < 1.0f ) ) ++k;
			EXPECT_TRUE( k < skeleton.ids.size() );
			if ( k >= skeleton.ids.size() ) continue;
			auto position = uf::matrix::multiply<float>( world( world, 1 + (int32_t) k ), pod::Vector3f{ 0, 0, 0 }, 1.0f );
			EXPECT_NEAR( position.x, expected.position.x, 0.003f );
			EXPECT_NEAR( position.y, expected.position.y, 0.003f );
			EXPECT_NEAR( position.z, expected.position.z, 0.003f );
		}

		auto angle = []( const pod::Vector4f& q ) { return 2.0f * std::acos( std::min( 1.0f, std::abs( q.w ) ) ); };
		for ( size_t k = 0; k < skeleton.ids.size(); ++k ) {
			if ( skeleton.fractions[k] >= 1.0f ) continue;
			size_t real = 0;
			while ( real < skeleton.ids.size() && ( skeleton.ids[real] != skeleton.ids[k] || skeleton.fractions[real] < 1.0f ) ) ++real;
			EXPECT_TRUE( real < skeleton.ids.size() );
			if ( real >= skeleton.ids.size() ) continue;
			EXPECT_TRUE( graph.nodes[1 + k].parent == graph.nodes[1 + real].parent );
			EXPECT_NEAR( angle( graph.nodes[1 + k].transform.orientation ), skeleton.fractions[k] * angle( graph.nodes[1 + real].transform.orientation ), 2.0e-3f );
		}
		if ( graph.storage ) delete graph.storage;
	}
})

// database results for tags, run by hand: a cutscene corpse and a creature standing
TEST(Lgs_TheMotionDatabaseGivesTheMotionForTags, {
	if ( !uf::vfs::exists( "game://Data/motiondb.bin" ) ) return;
	impl::MotionDatabase database;
	uf::stl::string motion;
	EXPECT_TRUE( database.find( 0, "cs 96", motion ) && motion == "humwlkwy" );
	EXPECT_TRUE( database.find( 0, "cs 131", motion ) && motion == "rmbplace" );
	EXPECT_TRUE( database.find( 0, "human, unarmed, stand", motion ) && motion == "humstand" );
	EXPECT_TRUE( database.find( 0, "Grunt, Shotgun, Stand", motion ) && motion == "humstand" ); // names are not case sensitive
	EXPECT_TRUE( database.find( 4, "arachnid, stand", motion ) && motion == "bsstand" );
	EXPECT_TRUE( database.find( 2, "droid, maintenance, stand", motion ) && motion == "mbtstd" );
})

// a creature a mission saved, and a corpse left in a motion is saved in that motion's frame (rotations ours, by joint)
TEST(Lgs_ACreatureThatAMissionSavedIsInThePoseOfItsMotion, {
	if ( !uf::vfs::exists( "game://Data/MEDSCI1.MIS" ) || !uf::vfs::exists( "game://Data/res/MOTIONS.CRF" ) ) return;
	auto motion = uf::vfs::mount( ext::zlib::createZipMount( "MOT://", "game://Data/res/MOTIONS.CRF", 1000 ), true );
	impl::DarkContext ctx;
	if ( !uf::io::readAsBuffer( ctx.buffer, "game://Data/MEDSCI1.MIS" ) || ctx.buffer.size() < sizeof(impl::DarkDBHeader) ) return;
	impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
	EXPECT_TRUE( ctx.creatures.size() == 43 );
	if ( ctx.creatures.count( 867 ) == 0 ) return;

	uf::stl::unordered_map<int32_t, pod::Vector4f> pose;
	EXPECT_TRUE( impl::readPose( "Dead2", 0.0f, pose ) );
	const auto& saved = ctx.creatures.at( 867 );
	EXPECT_TRUE( saved.rotations.size() == 20 );
	size_t compared = 0;
	for ( const auto& [joint, rotation] : pose ) {
		if ( joint < 0 || joint >= (int32_t) saved.rotations.size() ) continue;
		const auto& other = saved.rotations[joint];
		const float dot = std::abs( rotation.x * other.x + rotation.y * other.y + rotation.z * other.z + rotation.w * other.w ); // q and -q are one rotation
		EXPECT_NEAR( dot, 1.0f, 1.0e-4f );
		++compared;
	}
	EXPECT_TRUE( compared >= 15 );
})

TEST(Lgs_ACreatureModelsMaterialsKeepTheirAlphaAndSelfIllumination, {
	if ( !uf::vfs::exists( "game://Data/res/MESH.CRF" ) ) return;
	auto mount = uf::vfs::mount( ext::zlib::createZipMount( "OBJ://", "game://Data/res/MESH.CRF", 1000 ), true );
	if ( !uf::io::exists( "OBJ://assassin.bin" ) || !uf::io::exists( "OBJ://rapier_h.bin" ) ) return;

	auto load = []( const uf::stl::string& filename, pod::Graph& graph ) {
		uf::graph::preprocess( graph, uf::Serializer{}, filename );
		bool loaded = ext::lgs::loadBin( graph, filename );
		impl::DarkContext ctx;
		impl::loadMaterials( graph, ctx );
		return loaded;
	};
	auto has = []( pod::Graph& graph, const uf::stl::string& name ) { for ( auto& material : graph.materials ) if ( material == name ) return true; return false; };

	pod::Graph assassin;
	EXPECT_TRUE( load( "OBJ://assassin.bin", assassin ) );
	EXPECT_TRUE( has( assassin, "visor2_.gif@a1.00e1.00" ) );
	if ( has( assassin, "visor2_.gif@a1.00e1.00" ) ) {
		auto& material = uf::graph::getStorage( assassin ).materials["visor2_.gif@a1.00e1.00"];
		EXPECT_TRUE( material.modeAlpha == pod::Material::AlphaMode::EMISSIVE );
		EXPECT_NEAR( material.colorEmissive.x, 1.0f, 1.0e-4f );
		EXPECT_NEAR( material.colorBase.w, 1.0f, 1.0e-4f );
	}
	if ( assassin.storage ) delete assassin.storage;

	pod::Graph rapier;
	EXPECT_TRUE( load( "OBJ://rapier_h.bin", rapier ) );
	EXPECT_TRUE( has( rapier, "rapier_h.gif@a1.00e1.00" ) && has( rapier, "rapier_h.gif@a0.39e1.00" ) ); // two materials of one name
	if ( has( rapier, "rapier_h.gif@a0.39e1.00" ) ) EXPECT_NEAR( uf::graph::getStorage( rapier ).materials["rapier_h.gif@a0.39e1.00"].colorBase.w, 0.39f, 1.0e-3f );
	if ( rapier.storage ) delete rapier.storage;
})

// player begins at the mission's starting point: the marker with a `PlayerFactory` link
TEST(Lgs_ThePlayerStartsAtTheMarkerThatHasAPlayerFactoryLink, {
	pod::Graph graph;
	impl::DarkContext ctx;
	ctx.linkFlavorNames[5] = "Contains";
	ctx.linkFlavorNames[9] = "PlayerFactory";
	for ( int32_t objectID : { 11, 12, 13 } ) {
		auto& node = graph.nodes.emplace_back();
		node.name = FMT_FORMAT( "object #{}", objectID );
		node.metadata["dark"]["id"] = objectID;
	}
	graph.nodes[1].name = "Starting Point";
	graph.nodes[2].name = "Second Start";
	ctx.links.push_back( { 12, -30, 9 } );
	ctx.links.push_back( { 13, -30, 9 } ); // another: the first is the one
	ctx.links.push_back( { 11, 12, 5 } ); // not a start
	impl::processLinks( graph, ctx );
	EXPECT_TRUE( graph.nodes[1].name == "info_player_start" );
	EXPECT_TRUE( graph.nodes[1].metadata["dark"]["startingPoint"].as<uf::stl::string>("") == "Starting Point" ); // what it was called is kept
	EXPECT_TRUE( graph.nodes[0].name == "object #11" && graph.nodes[2].name == "Second Start" );
	EXPECT_TRUE( graph.nodes[0].metadata["dark"]["connections"].size() == 1 );
})

TEST(Lgs_EveryMissionHasAStartingPointWithAPosition, {
	if ( !uf::vfs::exists( "game://Data/MEDSCI1.MIS" ) ) return;
	size_t missions = 0;
	auto paths = uf::vfs::list( "game://Data", ".MIS", false ); // the files are upper case
	for ( const auto& path : uf::vfs::list( "game://Data", ".mis", false ) ) if ( std::find( paths.begin(), paths.end(), path ) == paths.end() ) paths.emplace_back( path );
	for ( const auto& path : paths ) {
		impl::DarkContext ctx;
		if ( !uf::io::readAsBuffer( ctx.buffer, path ) || ctx.buffer.size() < sizeof(impl::DarkDBHeader) ) continue;
		impl::readInventory( ctx, *reinterpret_cast<const impl::DarkDBHeader*>( ctx.buffer.data() ) );
		++missions;
		size_t starts = 0;
		for ( const auto& link : ctx.links ) {
			if ( !ctx.linkFlavorNames.count( link.flavor ) || ctx.linkFlavorNames.at( link.flavor ) != "PlayerFactory" ) continue;
			++starts;
			EXPECT_TRUE( ctx.properties.position.count( link.sourceId ) == 1 ); // so it is an object with a node
			EXPECT_TRUE( link.destId < 0 ); // to an archetype
		}
		EXPECT_GE( starts, (size_t) 1 );
	}
	EXPECT_GE( missions, (size_t) 1 );
})
#endif
