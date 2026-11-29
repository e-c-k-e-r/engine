// A model of the game's own, as a graph (`test Mdl`). They need Half-Life 2's files, mounted from the config's VPKs, and do nothing without them
#if UF_USE_VALVE
#include <uf/ext/valve/mdl.h>
#include <uf/utils/io/vfs.h>
#include <cfloat>
#include <uf/utils/tests/tests.h>

namespace {
	const uf::stl::string citizen = "valve://models/humans/group01/male_02.mdl";
	bool available() { return uf::vfs::exists( citizen ) && uf::vfs::exists( "valve://models/humans/group01/male_02.phy" ); }

	struct Model {
		pod::Graph graph;
		Model( const char* animation = NULL ) {
			uf::Serializer metadata;
			if ( animation ) metadata["valve"]["animations"] = ext::json::array();
			if ( animation ) metadata["valve"]["animations"].emplace_back( animation );
			metadata["exporter"]["enabled"] = false;
			ext::valve::loadMdl( graph, citizen, metadata ); // (the loader makes the graph's storage, and hands it over to the shared one when there is one: the data is where getStorage says)
		}
		~Model() { if ( graph.storage ) delete graph.storage; }
		pod::Graph::Storage& storage() { return uf::graph::getStorage( graph ); }
	};
}

TEST(Mdl_ASkeletonIsNodesAndASkinWhoseInverseBindMatricesUndoTheirNodes, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	EXPECT_TRUE( graph.nodes.size() == 57 ); // 56 bones, and the model
	EXPECT_TRUE( graph.skins.size() == 1 );
	auto& skin = model.storage().skins[graph.skins[0]];
	EXPECT_TRUE( skin.joints.size() == 56 );
	EXPECT_TRUE( skin.inverseBindMatrices.size() == 56 );
	EXPECT_TRUE( graph.nodes[56].skin == 0 && graph.nodes[56].mesh == 0 );

	float worst = 0.0f;
	for ( size_t i = 0; i < 56; ++i ) {
		EXPECT_TRUE( skin.joints[i] == (int32_t) i );
		EXPECT_TRUE( graph.nodes[i].parent < (int32_t) i ); // (a bone comes after the one it hangs from)
		auto product = skin.inverseBindMatrices[i] * uf::transform::model( graph.nodes[i].transform );
		auto identity = uf::matrix::identity();
		for ( size_t k = 0; k < 16; ++k ) worst = std::max( worst, std::abs( product[k] - identity[k] ) );
	}
	EXPECT_TRUE( worst < 1.0e-4f );

	// the pelvis is where the file says: 38.57 inches up
	auto pelvis = uf::transform::flatten( graph.nodes[0].transform );
	EXPECT_NEAR( pelvis.position.y, 38.57f * 0.0254f, 0.01f );
})

TEST(Mdl_TheVerticesAreBoneRelativeAndNearTheirBones, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	auto& skin = model.storage().skins[graph.skins[0]];
	auto& mesh = model.storage().meshes[graph.meshes[0]];

	// every vertex, taken into the space of the bone that moves it the most, is within a body's width of that bone (a vertex put through the wrong matrix is metres off)
	size_t vertices = 0, distant = 0;
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			auto local = uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++vertices;
			if ( uf::vector::norm( local ) > 0.6f ) ++distant;
		}
	}
	EXPECT_TRUE( vertices > 1000 );
	EXPECT_TRUE( distant == 0 );
})

TEST(Mdl_ThePhysicsOfAModelIsTheDescriptionOfItsRagdoll, {
	if ( !available() ) return;
	Model model;
	auto& description = model.graph.metadata["ragdoll"];
	EXPECT_TRUE( description["bodies"].size() == 15 );
	EXPECT_TRUE( description["constraints"].size() == 14 );
	EXPECT_TRUE( description["collide"].size() == 13 ); // (the pairs of solids the file lets collide: a forearm against the chest, a thigh against the other)
	EXPECT_NEAR( description["mass"].as<float>(), 90.0f, 0.01f );
	EXPECT_TRUE( description["selfCollide"].as<uf::stl::string>() == "pairs" ); // (it has rules that name the pairs, which are the ones that collide)
	EXPECT_TRUE( description["bodies"][0]["surfaceprop"].as<uf::stl::string>() == "flesh" );

	float mass = 0.0f;
	bool pelvis = false;
	for ( size_t i = 0; i < description["bodies"].size(); ++i ) {
		auto& body = description["bodies"][i];
		mass += body["mass"].as<float>();
		pelvis = pelvis || body["name"].as<uf::stl::string>() == "ValveBiped.Bip01_Pelvis";
	}
	EXPECT_NEAR( mass, 90.0f, 0.5f ); // (the solids weigh what the model says it does)
	EXPECT_TRUE( pelvis );

	// a knee bends one way: the limits about its three axes, in degrees, are [0, 0], [0, 0] and [-12, 126] (the elbow's, [-149, 4])
	for ( size_t i = 0; i < description["constraints"].size(); ++i ) {
		auto& constraint = description["constraints"][i];
		if ( constraint["child"].as<uf::stl::string>() != "ValveBiped.Bip01_R_Calf" ) continue;
		auto& limits = constraint["limits"];
		EXPECT_TRUE( limits.size() == 6 );
		EXPECT_NEAR( limits[4].as<float>(), -12.0f, 0.01f );
		EXPECT_NEAR( limits[5].as<float>(), 126.0f, 0.01f );
	}
})

TEST(Mdl_TheHullOfASolidIsWhereTheSkinOfItsBoneIs, {
	if ( !available() ) return;
	Model model;
	auto& graph = model.graph;
	auto& skin = model.storage().skins[graph.skins[0]];
	auto& mesh = model.storage().meshes[graph.meshes[0]];
	auto& description = model.graph.metadata["ragdoll"];

	// the mean of the vertices a bone moves the most, in the space of that bone, for each bone
	uf::stl::vector<pod::Vector3f> sum( skin.joints.size(), pod::Vector3f{} );
	uf::stl::vector<size_t> count( skin.joints.size(), 0 );
	for ( const auto& view : mesh.buffer_views ) {
		auto posView = view["position"];
		auto jointsView = view["joints"];
		auto weightView = view["weights"];
		for ( auto i = 0; i < view.vertex.count; ++i ) {
			auto pos = uf::mesh::fetchVertex( view, posView, i );
			auto joints = uf::mesh::fetchVertexAttribute<pod::Vector4us>( view, jointsView, i );
			auto weights = uf::mesh::fetchVertexAttribute<pod::Vector4f>( view, weightView, i );
			int best = 0;
			for ( auto w = 1; w < 4; ++w ) if ( weights[w] > weights[best] ) best = w;
			sum[joints[best]] += uf::matrix::multiply( skin.inverseBindMatrices[joints[best]], pos );
			++count[joints[best]];
		}
	}

	// the solid's hull is a box of points in that same space: a solid whose axes were taken the wrong way is somewhere else, and the mean of its bone's skin is not in it
	size_t checked = 0;
	for ( size_t b = 0; b < description["bodies"].size(); ++b ) {
		auto& body = description["bodies"][b];
		if ( !ext::json::isObject( body["hull"] ) ) continue;
		size_t joint = skin.joints.size();
		for ( size_t j = 0; j < skin.joints.size(); ++j ) if ( graph.nodes[skin.joints[j]].name == body["name"].as<uf::stl::string>() ) joint = j;
		EXPECT_TRUE( joint < skin.joints.size() && count[joint] > 0 );
		if ( joint >= skin.joints.size() || count[joint] == 0 ) continue;

		pod::Vector3f mean = sum[joint] / (float) count[joint];
		pod::Vector3f lo = { FLT_MAX, FLT_MAX, FLT_MAX }, hi = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
		auto& points = body["hull"]["points"];
		for ( size_t i = 0; i + 2 < points.size(); i += 3 ) {
			pod::Vector3f p = { points[i].as<float>(), points[i + 1].as<float>(), points[i + 2].as<float>() };
			lo = uf::vector::min( lo, p ); hi = uf::vector::max( hi, p );
		}
		const float slack = 0.06f;
		EXPECT_TRUE( mean.x > lo.x - slack && mean.x < hi.x + slack && mean.y > lo.y - slack && mean.y < hi.y + slack && mean.z > lo.z - slack && mean.z < hi.z + slack );
		++checked;
	}
	EXPECT_TRUE( checked == 15 );
})

// the model's own sequence (male_02 is studio version 44: its frames are in the model, a quaternion for each bone and a position for some; the pelvis stands 38.57 inches up and its turn is a quarter turn about
// each of Source's three axes at once)
TEST(Mdl_ASequenceInTheModelItselfIsReadToo, {
	if ( !available() ) return;
	Model model( "ragdoll" );
	auto& graph = model.graph;
	EXPECT_TRUE( graph.animations.size() == 1 );
	if ( graph.animations.size() != 1 ) return;
	auto& animation = model.storage().animations[graph.animations[0]];
	EXPECT_NEAR( animation.end, 100.0f / 30.0f, 1.0e-3f ); // (101 frames)
	bool found = false;
	for ( auto& channel : animation.channels ) {
		if ( channel.node != 0 || channel.path != "translation" ) continue;
		found = true;
		EXPECT_NEAR( animation.samplers[channel.sampler].outputs[0].y, 38.5669f * 0.0254f, 0.005f );
	}
	EXPECT_TRUE( found );
})

// a sequence of the model (they are in the models it includes, and their frames in the .ani file next to those) is an animation of the graph: a track for the position and one for the rotation of each
// of its 56 bones, a frame each 1/30 s, with the pelvis (the first bone) standing where a person's does
TEST(Mdl_ASequenceOfTheModelIsAnAnimationOfItsGraph, {
	if ( !available() || !uf::vfs::exists( "valve://models/humans/male_shared.ani" ) ) return;
	Model model( "idle_subtle" );
	auto& graph = model.graph;
	EXPECT_TRUE( graph.animations.size() == 1 );
	if ( graph.animations.size() != 1 ) return;
	auto& animation = model.storage().animations[graph.animations[0]];
	EXPECT_TRUE( animation.name == "idle_subtle" );
	EXPECT_TRUE( animation.channels.size() == 112 ); // (a position and a rotation for each of the 56 bones)
	EXPECT_NEAR( animation.end, 279.0f / 30.0f, 1.0e-3f ); // (280 frames)

	// the first track is the pelvis' position: 38.14 inches up in the first frame (in the file: 38.57 where the skin is made, a person's weight is a little lower in a pose)
	for ( auto& channel : animation.channels ) {
		auto& sampler = animation.samplers[channel.sampler];
		EXPECT_TRUE( sampler.inputs.size() == 280 && sampler.outputs.size() == 280 );
		if ( channel.path == "rotation" ) {
			float worst = 0.0f;
			for ( auto& q : sampler.outputs ) worst = std::max( worst, std::abs( uf::vector::norm( q ) - 1.0f ) );
			EXPECT_TRUE( worst < 1.0e-3f ); // (turns: unit quaternions)
		}
		if ( channel.node == 0 && channel.path == "translation" ) EXPECT_NEAR( sampler.outputs[0].y, 38.14f * 0.0254f, 0.01f );
	}
})
#endif
