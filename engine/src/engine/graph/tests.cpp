// The per-frame answers the graph keeps from its metadata (`test GraphFlags`), and which graphs ObjectBehavior::tick has to keep ticking (`test GraphIdle`)
#include <uf/engine/graph/graph.h>
#include <uf/engine/object/object.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>

TEST(GraphFlags_AreReadFromTheMetadataOnceAndAgainWhenItIsToldItChanged, {
	pod::Graph graph;
	graph.metadata["renderer"]["skinned"] = true;
	graph.metadata["debug"]["draw"]["armature"] = true;
	EXPECT_TRUE( uf::graph::skinned( graph ) );
	EXPECT_TRUE( uf::graph::flags( graph ).drawArmature );

	// what the frame asks does not look at the metadata again...
	graph.metadata["renderer"]["skinned"] = false;
	EXPECT_TRUE( uf::graph::skinned( graph ) );
	// ...until whoever changed it says so
	uf::graph::metadataChanged( graph );
	EXPECT_FALSE( uf::graph::skinned( graph ) );
	EXPECT_TRUE( uf::graph::flags( graph ).drawArmature );
})

TEST(GraphFlags_AGraphWithNoMetadataIsNeitherSkinnedNorDrawn, {
	pod::Graph graph;
	EXPECT_FALSE( uf::graph::skinned( graph ) );
	EXPECT_FALSE( uf::graph::flags( graph ).drawArmature );
})

namespace {
	// a graph with a storage of its own (update() asks for it)
	struct GraphHolder {
		pod::Graph::Storage storage;
		pod::Graph graph;
		GraphHolder() { graph.storage = &storage; }
	};
}

namespace {
	// (a first tick makes the entity's metadata, which is a change of its components: the tests start from one that has it, as an entity that has been ticked before does)
	void settle( uf::Object& o ) { o.getComponent<uf::ObjectBehavior::Metadata>(); o.getComponent<pod::Transform<>>(); }
}

TEST(GraphIdle_AGraphThatIsNeitherAnimatedNorStreamedSleeps, {
	uf::Object o;
	GraphHolder holder;
	o.addComponent<pod::Graph>( holder.graph );
	settle( o );
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

TEST(GraphIdle_ASkinnedOrStreamedGraphKeepsTicking, {
	{
		uf::Object o;
		GraphHolder holder;
		holder.graph.metadata["renderer"]["skinned"] = true;
		o.addComponent<pod::Graph>( holder.graph );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
	{
		uf::Object o;
		GraphHolder holder;
		holder.graph.settings.stream.enabled = true;
		o.addComponent<pod::Graph>( holder.graph );
		settle( o );
		uf::ObjectBehavior::tick( o );
		EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	}
})

TEST(GraphIdle_ReallocatedBuffersKeepAGraphAwakeUntilTheyAreBound, {
	uf::Object o;
	GraphHolder holder;
	o.addComponent<pod::Graph>( holder.graph );
	settle( o );
	auto& graph = o.getComponent<pod::Graph>();
	graph.storage->shouldRebind = true; // (what the graph tick found after a buffer was reallocated)
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	graph.storage->shouldRebind = false;
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

// Posed skins and the animations that play beside the queue (`test GraphPose`, `test GraphPlayers`): a node with a skin of two joints, the second a unit above the first, which turn about their own places
namespace {
	struct Creature {
		GraphHolder holder;
		pod::Graph& graph = holder.graph;
		pod::Skin* skin = NULL;
		Creature() {
			graph.metadata["renderer"]["skinned"] = true;
			graph.nodes.resize( 3 );
			for ( int32_t i = 0; i < 3; ++i ) graph.nodes[i].index = i;
			graph.nodes[0].skin = 0; graph.nodes[0].object = 0;
			graph.nodes[1].parent = 0; graph.nodes[2].parent = 1;
			graph.nodes[2].transform.position = { 0, 1, 0 };
			graph.skins.emplace_back( "skin" );
			skin = &holder.storage.skins["skin"];
			skin->joints = { 1, 2 };
			pod::Transform<> rest;
			skin->inverseBindMatrices = { uf::matrix::identity(), {} };
			rest.position = { 0, 1, 0 };
			skin->inverseBindMatrices[1] = uf::matrix::inverse( uf::transform::model( rest ) );
		}
		// where a point goes through the joint
		pod::Vector3f through( size_t joint, const pod::Vector3f& point ) { return uf::matrix::multiply<float>( holder.storage.joints["0"][joint], point, 1.0f ); }
	};
}

TEST(GraphPose_ASkinThatIsNotPosedIsInItsBindPose, {
	Creature c;
	c.graph.nodes[2].transform.orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) };
	uf::graph::updateAnimation( c.graph, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f ); // (no animation is playing: the nodes are not looked at)
})

TEST(GraphPose_APosedSkinMakesItsJointsOnceAndAgainWhenToldItMoved, {
	Creature c;
	c.skin->posed = true;
	c.graph.nodes[2].transform.orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // (a quarter turn about z)
	uf::graph::updateAnimation( c.graph, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } ); // (a unit above the joint, turned about it: a unit to the left of it, level with it)
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 1.0f, 1.0e-4f );
	EXPECT_TRUE( c.skin->settled );

	// a pose does not move: the joints are not made again for a node that was turned back
	c.graph.nodes[2].transform.orientation = { 0, 0, 0, 1 };
	uf::graph::updateAnimation( c.graph, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -1.0f, 1.0e-4f );

	// until it is told
	c.skin->settled = false;
	uf::graph::updateAnimation( c.graph, 0.0f );
	point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphPlayers_AnAnimationPlaysOnTheNodesOfItsSkinAndLoops, {
	Creature c;
	c.skin->posed = true;
	auto& animation = c.holder.storage.animations["clip"];
	animation.name = "clip";
	animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR";
	sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } }; // (a quarter turn about z in a second)
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	c.graph.animations.emplace_back( "clip" );
	auto& player = c.graph.players.emplace_back();
	player.name = "clip"; player.skin = 0; player.loop = true;

	// half way: an eighth of a turn, and the joints follow it
	uf::graph::updateAnimation( c.graph, 0.5f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sin( 0.125f * 3.14159265f ), 1.0e-3f ); // (a turn of 45 degrees: sin of half of it)
	auto point = c.through( 1, { 0, 2, 0 } );
	EXPECT_NEAR( point.x, -std::sqrt( 0.5f ), 1.0e-3f ); EXPECT_NEAR( point.y, 1.0f + std::sqrt( 0.5f ), 1.0e-3f );

	// a second and a quarter in: it has started again, a quarter of the way along
	uf::graph::updateAnimation( c.graph, 0.75f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sin( 0.0625f * 3.14159265f ), 1.0e-3f );

	// one that does not loop stays at its end
	player.loop = false;
	uf::graph::updateAnimation( c.graph, 5.0f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sqrt( 0.5f ), 1.0e-3f );
})

// the joints of a skin are made from the world matrices of their nodes, each made once from its parent's: a chain of forty joints, each turned, gives what the transforms' own references give
TEST(GraphPose_AJointOfADeepChainIsWhereItsParentsPutIt, {
	GraphHolder holder;
	auto& graph = holder.graph;
	graph.metadata["renderer"]["skinned"] = true;
	const int32_t count = 41;
	graph.nodes.resize( count );
	for ( int32_t i = 0; i < count; ++i ) {
		graph.nodes[i].index = i;
		graph.nodes[i].parent = i - 1;
		graph.nodes[i].transform.scale = { 1, 1, 1 };
		if ( i > 0 ) { graph.nodes[i].transform.reference = &graph.nodes[i - 1].transform; graph.nodes[i].transform.position = { 0, 0.1f, 0.01f * i }; }
	}
	graph.nodes[0].skin = 0; graph.nodes[0].object = 0;
	graph.skins.emplace_back( "skin" );
	auto& skin = holder.storage.skins["skin"];
	for ( int32_t i = 1; i < count; ++i ) {
		skin.joints.emplace_back( i );
		skin.inverseBindMatrices.emplace_back( uf::matrix::inverse( uf::transform::model( graph.nodes[i].transform ) ) );
	}
	// (turned about a different axis each, and the model's node moved: the joints are relative to it)
	graph.nodes[0].transform.position = { 1, 2, 3 };
	for ( int32_t i = 1; i < count; ++i ) graph.nodes[i].transform.orientation = uf::quaternion::axisAngle( pod::Vector3f{ std::sin( (float) i ), std::cos( (float) i ), 0.5f }, 0.04f * i );
	graph.sequence.emplace( "none" ); // (a pose that is played: the joints are made from the nodes)
	holder.storage.animations["none"].end = 1.0f;
	uf::graph::updateAnimation( graph, 0.0f );
	const pod::Matrix4f inverseModel = uf::matrix::inverse( uf::transform::model( graph.nodes[0].transform ) );
	float worst = 0.0f;
	for ( int32_t i = 1; i < count; ++i ) {
		const pod::Matrix4f expected = inverseModel * uf::transform::model( graph.nodes[i].transform ) * skin.inverseBindMatrices[i - 1];
		const pod::Vector3f point = { 0.3f, -0.2f, 0.7f };
		const auto a = uf::matrix::multiply<float>( holder.storage.joints["0"][i - 1], point, 1.0f ), b = uf::matrix::multiply<float>( expected, point, 1.0f );
		worst = std::max( worst, uf::vector::norm( a - b ) );
	}
	EXPECT_LT( worst, 1.0e-3f );
	for ( auto& node : graph.nodes ) node.transform.reference = NULL;
})

TEST(GraphCache_AMaterialOfACacheFromBeforeTheTransmissionIsReadAsFarAsItWentAndTheRestAreTheDefaults, {
	// (80 bytes a material, as every cache that was written before the transmission, the index of refraction and the thickness: they are what the fields up to `modeAlpha` are)
	constexpr size_t legacy = 80;
	pod::Material a, b;
	a.colorBase = { 0.5f, 0.25f, 0.125f, 1.0f }; a.factorMetallic = 0.3f; a.factorRoughness = 0.6f; a.indexAlbedo = 7; a.modeAlpha = 2; a.factorAlphaCutoff = 0.4f;
	b.colorEmissive = { 4.0f, 3.0f, 2.0f, 0.0f }; b.indexMetallicRoughness = 11; b.modeCull = 0; b.modeAlpha = 3;
	uf::stl::vector<uint8_t> bytes( 2 * legacy );
	std::memcpy( bytes.data(), &a, legacy );
	std::memcpy( bytes.data() + legacy, &b, legacy );
	auto materials = uf::graph::unpackMaterials( bytes.data(), bytes.size(), 2 );
	EXPECT_TRUE( materials.size() == 2 );
	if ( materials.size() != 2 ) return;
	EXPECT_NEAR( materials[0].colorBase.y, 0.25f, 1.0e-6f );
	EXPECT_NEAR( materials[0].factorMetallic, 0.3f, 1.0e-6f );
	EXPECT_NEAR( materials[0].factorAlphaCutoff, 0.4f, 1.0e-6f );
	EXPECT_TRUE( materials[0].indexAlbedo == 7 && materials[0].modeAlpha == 2 );
	EXPECT_NEAR( materials[1].colorEmissive.x, 4.0f, 1.0e-6f );
	EXPECT_TRUE( materials[1].indexMetallicRoughness == 11 && materials[1].modeCull == 0 && materials[1].modeAlpha == 3 );
	// (what the cache had no room for is a surface that nothing goes through, of the index that glTF has by default)
	for ( auto& material : materials ) {
		EXPECT_NEAR( material.factorTransmission, 0.0f, 1.0e-6f );
		EXPECT_NEAR( material.factorIor, 1.5f, 1.0e-6f );
		EXPECT_NEAR( material.factorThickness, 0.0f, 1.0e-6f );
		EXPECT_TRUE( material.indexTransmission == -1 );
	}
	// (a cache that has them is read whole)
	a.factorTransmission = 0.75f; a.factorIor = 1.33f; a.factorThickness = 0.2f; a.indexTransmission = 5;
	uf::stl::vector<uint8_t> whole( sizeof(pod::Material) );
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = uf::graph::unpackMaterials( whole.data(), whole.size(), 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].factorIor, 1.33f, 1.0e-6f );
	// (and what is smaller than a material of the first kind is not a cache of them)
	EXPECT_TRUE( uf::graph::unpackMaterials( bytes.data(), legacy - 1, 1 ).empty() );
	EXPECT_TRUE( uf::graph::unpackMaterials( bytes.data(), 0, 0 ).empty() );
})
