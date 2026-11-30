// What the glTF loader makes of a VRM model's spring bones (`test Vrm`): the rig's metadata, and a model that is run
#include <uf/config.h>
#if UF_USE_GLTF
#include <uf/ext/gltf/gltf.h>
#include <uf/utils/tests/tests.h>
#include <fstream>

namespace {
	// a model of three nodes, a head with two hairs hanging from it (a tenth of a metre each), and what a VRM says of them
	struct Vrm {
		uf::stl::string path;
		pod::Graph graph;
		Vrm( const char* extensions, int hairs = 2 ) {
			path = FMT_FORMAT( "/tmp/uf_vrm_test_{}.gltf", (int) ( (size_t) this & 0xFFFFFF ) );
			uf::stl::string nodes = R"({"name":"head","children":[1]})";
			for ( int i = 1; i <= hairs; ++i ) nodes += FMT_FORMAT( R"(,{{"name":"hair{}","translation":[0.0,-0.1,0.0]{}}})", i, i < hairs ? FMT_FORMAT( R"(,"children":[{}])", i + 1 ) : uf::stl::string( "" ) );
			std::ofstream( path.c_str() ) << FMT_FORMAT( R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{}],"extensionsUsed":["VRM"],"extensions":{}}})", nodes, extensions );
			uf::Serializer metadata;
			metadata["exporter"]["enabled"] = false;
			ext::gltf::load( graph, path, metadata );
		}
		~Vrm() { std::remove( path.c_str() ); if ( graph.storage ) delete graph.storage; }
	};
}

TEST(Vrm_ASpringBoneGroupOfVersionZeroIsAChainOfBonesWithTheCollidersOfItsGroups, {
	Vrm model( R"({"VRM":{"secondaryAnimation":{
		"boneGroups":[{"stiffiness":0.5,"gravityPower":0.3,"gravityDir":{"x":0,"y":-1,"z":0.5},"dragForce":0.35,"hitRadius":0.02,"bones":[1],"colliderGroups":[0]}],
		"colliderGroups":[{"node":0,"colliders":[{"offset":{"x":0.1,"y":0.2,"z":0.3},"radius":0.08}]}]}}})" );
	auto& chains = model.graph.metadata["springChains"];
	auto& colliders = model.graph.metadata["colliders"];
	EXPECT_TRUE( ext::json::isArray( chains ) && chains.size() == 1 );
	EXPECT_TRUE( ext::json::isArray( colliders ) && colliders.size() == 1 );
	if ( !ext::json::isArray( chains ) || chains.size() != 1 || !ext::json::isArray( colliders ) || colliders.size() != 1 ) return;
	// (every node below the root a group lists is a bone of it)
	EXPECT_TRUE( chains[0]["bones"].size() == 2 && chains[0]["bones"][0].as<int>( -1 ) == 1 && chains[0]["bones"][1].as<int>( -1 ) == 2 );
	EXPECT_NEAR( chains[0]["stiffness"].as<float>( 0 ), 0.5f, 1.0e-6f ); // (the extension spells it "stiffiness")
	EXPECT_NEAR( chains[0]["gravity"].as<float>( 0 ), 0.3f, 1.0e-6f );
	EXPECT_NEAR( chains[0]["drag"].as<float>( 0 ), 0.35f, 1.0e-6f );
	EXPECT_NEAR( chains[0]["radius"].as<float>( 0 ), 0.02f, 1.0e-6f );
	EXPECT_NEAR( chains[0]["gravityDir"][2].as<float>( 0 ), -0.5f, 1.0e-6f ); // (Unity's z is the other way)
	EXPECT_TRUE( chains[0]["colliders"].size() == 1 && chains[0]["colliders"][0].as<uf::stl::string>( "" ) == colliders[0]["name"].as<uf::stl::string>( "?" ) );
	EXPECT_TRUE( colliders[0]["node"].as<int>( -1 ) == 0 );
	// (in the node's space: z the other way, and x the way the graph's nodes are turned)
	EXPECT_NEAR( colliders[0]["offset"][0].as<float>( 0 ), -0.1f, 1.0e-6f );
	EXPECT_NEAR( colliders[0]["offset"][1].as<float>( 0 ), 0.2f, 1.0e-6f );
	EXPECT_NEAR( colliders[0]["offset"][2].as<float>( 0 ), -0.3f, 1.0e-6f );
	EXPECT_NEAR( colliders[0]["radius"].as<float>( 0 ), 0.08f, 1.0e-6f );
})

TEST(Vrm_ASpringBoneOfVersionOneHasItsJointsOwnNumbersAndItsColliderGroups, {
	Vrm model( R"({"VRMC_springBone":{"specVersion":"1.0",
		"colliders":[{"node":0,"shape":{"sphere":{"offset":[0.0,0.1,0.0],"radius":0.09}}},{"node":0,"shape":{"capsule":{"offset":[0,0,0],"radius":0.05,"tail":[0,-0.2,0]}}}],
		"colliderGroups":[{"name":"body","colliders":[1]}],
		"springs":[{"name":"hair","joints":[{"node":1,"hitRadius":0.01,"stiffness":0.8,"gravityPower":0.2,"gravityDir":[0,-1,0],"dragForce":0.3},{"node":2,"hitRadius":0.02,"stiffness":0.4,"dragForce":0.6},{"node":3}],"colliderGroups":[0]}]}})", 3 );
	auto& chains = model.graph.metadata["springChains"];
	auto& colliders = model.graph.metadata["colliders"];
	EXPECT_TRUE( ext::json::isArray( chains ) && chains.size() == 1 && colliders.size() == 2 );
	if ( !ext::json::isArray( chains ) || chains.size() != 1 || colliders.size() != 2 ) return;
	EXPECT_TRUE( chains[0]["name"].as<uf::stl::string>( "" ) == "hair" );
	// (a bone for each joint but the last, which is only where the one before ends, each with its own numbers)
	EXPECT_TRUE( chains[0]["bones"].size() == 2 );
	EXPECT_TRUE( chains[0]["bones"][0]["node"].as<int>( -1 ) == 1 && chains[0]["bones"][1]["node"].as<int>( -1 ) == 2 );
	EXPECT_NEAR( chains[0]["bones"][0]["stiffness"].as<float>( 0 ), 0.8f, 1.0e-6f );
	EXPECT_NEAR( chains[0]["bones"][1]["stiffness"].as<float>( 0 ), 0.4f, 1.0e-6f );
	EXPECT_NEAR( chains[0]["bones"][0]["gravity"].as<float>( 0 ), 0.2f, 1.0e-6f );
	EXPECT_NEAR( chains[0]["bones"][1]["drag"].as<float>( 0 ), 0.6f, 1.0e-6f );
	EXPECT_TRUE( colliders[1]["shape"].as<uf::stl::string>( "" ) == "capsule" && colliders[0]["shape"].as<uf::stl::string>( "" ) == "sphere" );
	EXPECT_NEAR( colliders[1]["tail"][1].as<float>( 0 ), -0.2f, 1.0e-6f );
	// (the spring uses the colliders of its collider group: the capsule, the group's second... its one)
	EXPECT_TRUE( chains[0]["colliders"].size() == 1 && chains[0]["colliders"][0].as<uf::stl::string>( "" ) == colliders[1]["name"].as<uf::stl::string>( "?" ) );
})

TEST(Vrm_AModelsSpringBonesRunOnItsNodesAndHangFromTheirHead, {
	Vrm model( R"({"VRM":{"secondaryAnimation":{"boneGroups":[{"stiffiness":0.2,"gravityPower":1.0,"gravityDir":{"x":0,"y":-1,"z":0},"dragForce":0.4,"hitRadius":0.0,"bones":[1],"colliderGroups":[]}],"colliderGroups":[]}}})" );
	auto& graph = model.graph;
	graph.metadata["renderer"]["skinned"] = true;
	uf::graph::metadataChanged( graph );
	// (the hair hangs down from the head already: gravity pulls it along where it points, and the stiffness holds it: it does not move)
	for ( int i = 0; i < 120; ++i ) uf::graph::updateAnimation( graph, 1.0f / 60.0f );
	EXPECT_NEAR( uf::vector::norm( graph.nodes[1].transform.orientation - pod::Quaternion<>{ 0, 0, 0, 1 } ), 0.0f, 1.0e-3f );
	// the head is turned about forward, and the hair has to be where it was pointing at: it swings, gravity brings it back toward down
	graph.nodes[0].transform.orientation = uf::quaternion::axisAngle( pod::Vector3f{ 0, 0, 1 }, 1.0f );
	for ( int i = 0; i < 6; ++i ) uf::graph::updateAnimation( graph, 1.0f / 60.0f );
	auto after = graph.nodes[1].transform.orientation;
	EXPECT_GT( uf::vector::norm( after - pod::Quaternion<>{ 0, 0, 0, 1 } ), 0.01f ); // (the bone is turned against its head: it lagged)
	EXPECT_TRUE( graph.rig.groups.size() == 1 && graph.rig.groups[0].bones.size() == 2 );
})
#endif
