#include <uf/engine/graph/graph.h>
#include <uf/utils/renderer/backend.h>
#include <uf/engine/gi/static.h>
#include <uf/engine/graph/visibility.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/time/time.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/tests/tests.h>

#include "graph_internal.h"

#include <deque>
#include <cstring>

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
	graph.storage->shouldRebind = true;
	uf::ObjectBehavior::tick( o );
	EXPECT_FALSE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
	graph.storage->shouldRebind = false;
	uf::ObjectBehavior::tick( o );
	EXPECT_TRUE( o.sleeping( uf::scene::SLEEP_OBJECT ) );
})

// posed skins and animations beside the queue (`test GraphPose`, `GraphPlayers`)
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
	EXPECT_NEAR( point.x, 0.0f, 1.0e-4f ); EXPECT_NEAR( point.y, 2.0f, 1.0e-4f );
})

TEST(GraphPose_APosedSkinMakesItsJointsOnceAndAgainWhenToldItMoved, {
	Creature c;
	c.skin->posed = true;
	c.graph.nodes[2].transform.orientation = { 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) }; // a quarter turn about z
	uf::graph::updateAnimation( c.graph, 0.0f );
	auto point = c.through( 1, { 0, 2, 0 } );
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

TEST(GraphAnimation_GraphsThatPlayTheSameAnimationEachGoThroughItAtItsOwnTimeAndNotAsManyTimesAsFast, {
	Creature a, b;
	a.holder.storage.skins = b.holder.storage.skins;
	b.graph.storage = &a.holder.storage;
	auto& animation = a.holder.storage.animations["clip"];
	animation.name = "clip"; animation.end = 1.0f;
	auto& sampler = animation.samplers.emplace_back();
	sampler.interpolator = "LINEAR"; sampler.inputs = { 0.0f, 1.0f };
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } };
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	for ( auto* graph : { &a.graph, &b.graph } ) { graph->animations.emplace_back( "clip" ); graph->sequence.emplace( "clip" ); graph->settings.animations.loop = true; }
	for ( int i = 0; i < 15; ++i ) { uf::graph::updateAnimation( a.graph, 1.0f / 60.0f ); uf::graph::updateAnimation( b.graph, 1.0f / 60.0f ); }
	EXPECT_NEAR( a.graph.settings.animations.time, 0.25f, 1.0e-4f );
	EXPECT_NEAR( b.graph.settings.animations.time, 0.25f, 1.0e-4f );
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
	sampler.outputs = { pod::Vector4f{ 0, 0, 0, 1 }, pod::Vector4f{ 0, 0, std::sqrt( 0.5f ), std::sqrt( 0.5f ) } }; // a quarter turn about z in a second
	auto& channel = animation.channels.emplace_back();
	channel.path = "rotation"; channel.node = 2; channel.sampler = 0;
	c.graph.animations.emplace_back( "clip" );
	auto& player = c.graph.players.emplace_back();
	player.name = "clip"; player.skin = 0; player.loop = true;

	// half way: an eighth of a turn, and the joints follow it
	uf::graph::updateAnimation( c.graph, 0.5f );
	EXPECT_NEAR( c.graph.nodes[2].transform.orientation.z, std::sin( 0.125f * 3.14159265f ), 1.0e-3f ); // a turn of 45 degrees: sin of half of it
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
	graph.nodes[0].transform.position = { 1, 2, 3 };
	for ( int32_t i = 1; i < count; ++i ) graph.nodes[i].transform.orientation = uf::quaternion::axisAngle( pod::Vector3f{ std::sin( (float) i ), std::cos( (float) i ), 0.5f }, 0.04f * i );
	graph.sequence.emplace( "none" );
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
	// 80 bytes a material, caches from before transmission, ior and thickness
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
	for ( auto& material : materials ) {
		EXPECT_NEAR( material.factorTransmission, 0.0f, 1.0e-6f );
		EXPECT_NEAR( material.factorIor, 1.5f, 1.0e-6f );
		EXPECT_NEAR( material.factorThickness, 0.0f, 1.0e-6f );
		EXPECT_TRUE( material.indexTransmission == -1 );
	}
	a.factorTransmission = 0.75f; a.factorIor = 1.33f; a.factorThickness = 0.2f; a.indexTransmission = 5;
	uf::stl::vector<uint8_t> whole( sizeof(pod::Material) );
	std::memcpy( whole.data(), &a, sizeof(pod::Material) );
	materials = uf::graph::unpackMaterials( whole.data(), whole.size(), 1 );
	EXPECT_TRUE( materials.size() == 1 && materials[0].indexTransmission == 5 );
	if ( materials.size() == 1 ) EXPECT_NEAR( materials[0].factorIor, 1.33f, 1.0e-6f );
	EXPECT_TRUE( uf::graph::unpackMaterials( bytes.data(), legacy - 1, 1 ).empty() );
	EXPECT_TRUE( uf::graph::unpackMaterials( bytes.data(), 0, 0 ).empty() );
})

// a graph's samplers are written to its cache as what they do, not as a backend's own struct, and read back the same (`test GraphCache`)
#if !UF_ENV_DREAMCAST
TEST(GraphCache_SamplersAreWrittenAsWhatTheyDoAndReadBackTheSame, {
	const uf::stl::string base = "user://cache/tests/graph-samplers"; // where caches go (absolute paths are given a scheme by what they hold); written over each run
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	auto& exporter = written.graph.metadata["exporter"]; // what entities/model.json gives every model
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	written.graph.samplers = { "pixels", "tiles" };
	auto& pixels = written.storage.samplers[ "pixels" ];
	pixels.min = pixels.mag = pod::TextureSampler::Filter::NEAREST;
	pixels.u = pixels.v = pixels.w = pod::TextureSampler::Address::CLAMP_TO_EDGE;
	auto& tiles = written.storage.samplers[ "tiles" ];
	tiles.u = pod::TextureSampler::Address::MIRRORED_REPEAT;
	tiles.v = pod::TextureSampler::Address::CLAMP_TO_EDGE;
	const auto path = uf::graph::save( written.graph, written.graph.name );

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true; // kept in the holder's storage, not handed to the scene's
	uf::graph::load( read.graph, path, metadata );
	EXPECT_EQ( read.graph.samplers.size(), size_t(2) );
	for ( size_t i = 0; i < read.graph.samplers.size() && i < 2; ++i ) {
		const auto& from = written.storage.samplers.map.at( written.graph.samplers[i] );
		const auto& to = read.storage.samplers.map.at( read.graph.samplers[i] );
		EXPECT_TRUE( to.min == from.min && to.mag == from.mag );
		EXPECT_TRUE( to.u == from.u && to.v == from.v && to.w == from.w );
	}
})
#endif
// a collision model is read back with its draws: its views are made of them once they are read, not of the zeros there before (a body's BVH is built
// from its views; one of none asserted)
#if !UF_ENV_DREAMCAST
TEST(GraphCache_ACollisionModelIsReadBackWithItsDraws, {
	const uf::stl::string base = "user://cache/tests/graph-colliders";
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	auto& exporter = written.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	const auto name = uf::graph::colliderNameOf( "crate" );
	auto& collider = written.storage.meshes[name];
	collider.bindIndirect<pod::DrawCommand>();
	collider.bind<pod::Vertex_3F, uint32_t>();
	collider.insertVertices<pod::Vertex_3F>( { { pod::Vector3f{ 0, 0, 0 } }, { pod::Vector3f{ 1, 0, 0 } }, { pod::Vector3f{ 1, 0, 1 } }, { pod::Vector3f{ 0, 0, 1 } } } );
	collider.insertIndices<uint32_t>( { 0, 1, 2, 2, 3, 0 } );
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	collider.insertIndirect( command );
	collider.updateDescriptor();
	written.graph.colliders = { name };
	const auto path = uf::graph::save( written.graph, written.graph.name );

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true;
	uf::graph::load( read.graph, path, metadata );
	EXPECT_EQ( read.graph.colliders.size(), size_t(1) );
	if ( read.graph.colliders.size() == 1 ) {
		const auto& mesh = read.storage.meshes.map.at( read.graph.colliders[0] );
		EXPECT_EQ( mesh.buffer_views.size(), size_t(1) );
		if ( mesh.buffer_views.size() == 1 ) {
			EXPECT_EQ( mesh.buffer_views[0].index.count, size_t(6) );
			EXPECT_EQ( mesh.buffer_views[0].vertex.count, size_t(4) );
		}
	}
})
#endif
// a graph written with its materials apart (exporter.materials "apart") refers to each by its path, where it is a pack of its own, and is read
// back from there: the material under its path, its albedo as an image of the graph under `<path>#albedo` (`test GraphCache`)
#if !UF_ENV_DREAMCAST
TEST(GraphCache_MaterialsWrittenApartAreReadFromWhereTheyAre, {
	const uf::stl::string base = "user://cache/tests/graph-materials";
	uf::io::mkdir( base );
	GraphHolder written;
	written.graph.name = base + "/model.gltf";
	auto& exporter = written.graph.metadata["exporter"];
	exporter["pretty"] = false; exporter["encoding"] = "json"; exporter["compression"] = "none"; exporter["quantize"] = false; exporter["precision"] = 4;
	exporter["combined"] = false; exporter["encode buffers"] = true; exporter["unwrap"] = false; exporter["conversion"] = "";
	exporter["materials"] = "apart"; exporter["materials root"] = base + "/materials";

	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 200 );
	written.graph.images = { "checker" };
	written.storage.images["checker"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
	written.graph.textures = { "checker" };
	written.storage.textures["checker"].index = 0;
	written.graph.materials = { "painted", "plain" };
	auto& painted = written.storage.materials["painted"];
	painted.colorBase = { 1, 0.5f, 0.25f, 1 }; painted.factorRoughness = 0.3f; painted.indexAlbedo = 0;
	auto& plain = written.storage.materials["plain"];
	plain.colorBase = { 0, 1, 0, 1 };
	const auto path = uf::graph::save( written.graph, written.graph.name );

	const uf::stl::string paintedPath = base + "/materials/model/painted.pack";
	EXPECT_TRUE( uf::io::exists( paintedPath + "/material.bin" ) );
	EXPECT_TRUE( uf::io::exists( paintedPath + "/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/materials/model/plain.pack/albedo.png" ) );
	EXPECT_FALSE( uf::io::exists( base + "/model/image.0.png" ) ); // (the image is the material's only: the graph's entry for it is where it is)

	GraphHolder read;
	uf::Serializer metadata;
	metadata["storage"]["own"] = true;
	uf::graph::load( read.graph, path, metadata );
	EXPECT_EQ( read.graph.materials.size(), size_t(2) );
	if ( read.graph.materials.size() == 2 ) {
		EXPECT_TRUE( read.graph.materials[0] == paintedPath );
		const auto& material = read.storage.materials.map.at( read.graph.materials[0] );
		EXPECT_NEAR( material.factorRoughness, 0.3f, 1.0e-6f );
		EXPECT_TRUE( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) read.graph.textures.size() );
		if ( 0 <= material.indexAlbedo && material.indexAlbedo < (int32_t) read.graph.textures.size() ) {
			EXPECT_TRUE( read.graph.textures[material.indexAlbedo] == paintedPath + "#albedo" );
			const auto& texture = read.storage.textures.map.at( read.graph.textures[material.indexAlbedo] );
			EXPECT_TRUE( 0 <= texture.index && texture.index < (int32_t) read.graph.images.size() && read.graph.images[texture.index] == paintedPath + "#albedo" );
		}
		const auto& other = read.storage.materials.map.at( read.graph.materials[1] );
		EXPECT_TRUE( other.indexAlbedo == -1 && other.colorBase.y == 1.0f );
		EXPECT_EQ( read.storage.materials.map.count( "painted" ), size_t(0) ); // (the copy the graph had is not kept beside it)
		EXPECT_EQ( (size_t) std::count( read.graph.images.begin(), read.graph.images.end(), paintedPath + "#albedo" ), size_t(1) ); // (read once)
		EXPECT_EQ( read.graph.images.size(), size_t(1) );
	}
})
#endif
// a skin that more than one node has is written once per node by the cache's writer so its name repeats
// it is read once, and what is queued to read into its matrices is read into the ones it has (`test GraphCache`)
TEST(GraphCache_ASkinWhoseNameRepeatsIsReadOnceAndWhatIsQueuedForItsMatricesIsReadIntoTheOnesItHas, {
	pod::Graph graph;
	graph.name = "scene://cache/graph.json";
	graph.storage = new pod::Graph::Storage();
	ext::json::Value skins;
	const char* names[] = { "corpse", "shotgun", "corpse", "corpse", "shotgun" };
	for ( size_t i = 0; i < 5; ++i ) {
		auto& entry = skins[i];
		entry["name"] = names[i];
		entry["joints"][0] = int( i ); entry["joints"][1] = int( i ) + 1;
		entry["inverseBindMatrices"]["buffer"] = "skins.bin";
		entry["inverseBindMatrices"]["count"] = 2;
		entry["inverseBindMatrices"]["offset"] = int( i * 128 );
		entry["inverseBindMatrices"]["length"] = 128;
	}
	graphdetail::decodeSkins( skins, graph, "k:" );

	auto& storage = uf::graph::getStorage( graph );
	EXPECT_EQ( graph.skins.size(), size_t(5) );
	EXPECT_EQ( storage.skins.live(), size_t(2) );
	for ( size_t i = 0; i < graph.skins.size(); ++i ) EXPECT_EQ( graph.skins[i], uf::stl::string( "k:" ) + names[i] );
	// what is queued is for the matrices that the skins have: nothing is read into what was freed
	size_t queued = 0, aimed = 0;
	for ( auto& pair : graph.streams.queue ) for ( auto& read : pair.second ) {
		++queued;
		for ( auto& name : { "k:corpse", "k:shotgun" } ) if ( read.dest == (uint8_t*) storage.skins.map.at( name ).inverseBindMatrices.data() ) ++aimed;
	}
	EXPECT_EQ( queued, size_t(2) );
	EXPECT_EQ( aimed, queued );
	EXPECT_EQ( storage.skins.map.at( "k:corpse" ).inverseBindMatrices.size(), size_t(2) );
	delete graph.storage; graph.storage = NULL;
})

// places in a storage are what shaders are told, giving one back leaves a hole
namespace {
	size_t addObject( pod::Graph::Storage& storage ) {
		const size_t id = graphdetail::allocateObjectID( storage );
		const auto key = graphdetail::keyedID( id );
		storage.entities.place( id, key ) = nullptr;
		storage.objects.place( id, key ).color = { float(id), 0, 0, 0 };
		return id;
	}
	void releaseObject( pod::Graph::Storage& storage, size_t id ) {
		storage.entities.erase( graphdetail::keyedID( id ) );
		storage.objects.erase( graphdetail::keyedID( id ) );
	}
}

TEST(GraphSlots_AnObjectIsPutWhereTheOneThatWasReleasedWas, {
	pod::Graph::Storage storage;
	for ( size_t i = 0; i < 4; ++i ) EXPECT_EQ( addObject( storage ), i );
	releaseObject( storage, 1 );
	EXPECT_EQ( storage.objects.keys.size(), size_t(4) );
	EXPECT_EQ( storage.objects.indices[graphdetail::keyedID( 2 )], size_t(2) );
	EXPECT_EQ( storage.objects.map[graphdetail::keyedID( 2 )].color.x, 2.0f );
	EXPECT_EQ( storage.entities.keys.size(), storage.objects.keys.size() );
	// the next is the number that was given back, and the one after that is the end
	EXPECT_EQ( addObject( storage ), size_t(1) );
	EXPECT_EQ( storage.objects.keys[1], graphdetail::keyedID( 1 ) );
	EXPECT_FALSE( storage.objects.isHole( 1 ) );
	EXPECT_EQ( storage.objects.map[graphdetail::keyedID( 1 )].color.x, 1.0f );
	EXPECT_EQ( addObject( storage ), size_t(4) );
	EXPECT_EQ( storage.objects.live(), size_t(5) );
})

TEST(GraphSlots_TheObjectsOfAHoleAreAnEmptyOneNothingDrawsFrom, {
	pod::Graph::Storage storage;
	for ( size_t i = 0; i < 3; ++i ) addObject( storage );
	releaseObject( storage, 1 );
	size_t entities = 0, objects = 0;
	for ( auto& key : storage.objects.keys ) {
		++objects;
		if ( storage.entities.map[key] ) ++entities;
	}
	EXPECT_EQ( objects, size_t(3) );
	EXPECT_EQ( entities, size_t(0) );
	EXPECT_EQ( storage.objects.flatten().size(), size_t(3) );
})

TEST(GraphSlots_TheJointsAfterAReleasedSkinStayWhereTheyWere, {
	pod::Graph::Storage storage;
	storage.joints["0"] = uf::stl::vector<pod::Matrix4f>( 3, uf::matrix::identity() );
	storage.joints["1"] = uf::stl::vector<pod::Matrix4f>( 2, uf::matrix::identity() );
	storage.joints["2"] = uf::stl::vector<pod::Matrix4f>( 4, uf::matrix::identity() );
	EXPECT_EQ( graphdetail::allocateJointID( storage, "2" ), size_t(5) );
	storage.joints.erase( "1", uf::stl::vector<pod::Matrix4f>( 2, uf::matrix::identity() ) );
	EXPECT_EQ( graphdetail::allocateJointID( storage, "2" ), size_t(5) );
	EXPECT_EQ( graphdetail::allocateJointID( storage, "3" ), size_t(9) );
	storage.joints["3"] = uf::stl::vector<pod::Matrix4f>( 1, uf::matrix::identity() );
	EXPECT_EQ( storage.joints.indices["3"], size_t(3) );
	EXPECT_TRUE( storage.joints.isHole( 1 ) );
})

TEST(GraphSlots_AMaterialIsPutInTheRoomOfOneThatWasErased, {
	pod::Graph::Storage storage;
	storage.materials["a"].factorMetallic = 0.1f;
	storage.materials["b"].factorMetallic = 0.2f;
	storage.materials["c"].factorMetallic = 0.3f;
	storage.materials.erase( "b" );
	EXPECT_EQ( storage.materials.indices["c"], size_t(2) );
	EXPECT_EQ( storage.materials.map[storage.materials.keys[2]].factorMetallic, 0.3f );
	EXPECT_EQ( storage.materials.id( "d" ), size_t(1) );
	EXPECT_EQ( storage.materials.keys.size(), size_t(3) );
})

// A graph given back to its storage (`test GraphRelease`)
namespace {
	struct Fixture {
		pod::Graph::Storage storage;
		// an object is not made with new, a deque keeps them in place
		std::deque<uf::Object> entities;
		~Fixture() { graphdetail::forgetPending( storage ); }
	};
	// what a loader leaves of a graph (names, in a storage of its own, put into the scene's) and what process makes of it: objects and their instances in the draw of its mesh
	void make( Fixture& f, pod::Graph& graph, const uf::stl::string& model, size_t objects, size_t joints = 0 ) {
		pod::Graph::Storage loaded;
		loaded.meshes[model];
		loaded.primitives[model].resize( 2 );
		loaded.materials[model + ".mat"].factorMetallic = 0.5f;
		loaded.images[model + ".png"];
		uf::graph::import( f.storage, loaded );
		graph.name = model;
		graph.meshes = { model }; graph.primitives = { model }; graph.materials = { model + ".mat" }; graph.images = { model + ".png" };
		graph.home = &f.storage;
		graph.homeAlive = f.storage.mutex;
		auto& rows = f.storage.instances[model];
		for ( size_t i = 0; i < objects; ++i ) {
			auto& node = graph.nodes.emplace_back();
			node.mesh = 0;
			f.entities.emplace_back();
			node.entity = &f.entities.back();
			node.object = (int32_t) graphdetail::allocateObjectID( f.storage );
			const auto key = graphdetail::keyedID( node.object );
			f.storage.entities.place( node.object, key ) = node.entity;
			f.storage.objects.place( node.object, key );
			if ( joints > 0 ) f.storage.joints[key] = uf::stl::vector<pod::Matrix4f>( joints, uf::matrix::identity() );
			for ( size_t draw = 0; draw < 2; ++draw ) { pod::Instance row; row.objectID = node.object; rows.emplace_back( row ); }
		}
	}
}

// queued work for a node runs after its entity is gone (asan: segfault in reload)
TEST(GraphReload_ANodeWhoseEntityIsGoneOrWhoseObjectWasGivenBackIsLeftAlone, {
	Fixture f; pod::Graph graph;
	make( f, graph, "crate", 2 );
	graph.storage = &f.storage;
	uf::Entity* entity = graph.nodes[0].entity;
	graph.nodes[0].entity = NULL; // despawned
	uf::graph::reload( graph, graph.nodes[0] );
	EXPECT_TRUE( graph.nodes[0].entity == NULL );
	graph.nodes[1].object = uf::graph::OBJECT_GIVEN_BACK; // released, and its entity not freed yet
	uf::graph::reload( graph, graph.nodes[1] );
	EXPECT_TRUE( graph.nodes[1].entity != NULL );
	graph.nodes[0].entity = entity;
})

TEST(GraphMaterial_AnIdThatIsNotOneIsTheDefaultMaterialAndMakesNoEntryInTheMap, {
	Fixture f; pod::Graph graph;
	make( f, graph, "crate", 1 );
	graph.storage = &f.storage;
	const size_t places = f.storage.materials.keys.size(), entries = f.storage.materials.map.size();
	EXPECT_TRUE( places > 0 );
	f.storage.materials.map["crate.mat"].factorMetallic = 0.5f;
	EXPECT_NEAR( uf::graph::getMaterial( graph, 0 ).factorMetallic, 0.5f, 1.0e-6f );
	// one that is past the places, and the name of it that is none
	auto bad = uf::graph::getMaterial( graph, places + 40 );
	EXPECT_NEAR( bad.factorMetallic, pod::Material{}.factorMetallic, 1.0e-6f );
	EXPECT_EQ( f.storage.materials.map.size(), entries );
	EXPECT_EQ( f.storage.materials.keys.size(), places );
	EXPECT_TRUE( f.storage.materials.map.count( "" ) == 0 );
})

TEST(GraphRelease_AGraphGivesBackItsObjectsItsInstancesAndWhatItNamed, {
	Fixture f; pod::Graph graph;
	make( f, graph, "crate", 2 );
	EXPECT_EQ( f.storage.objects.live(), size_t(2) );
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(4) );
	EXPECT_TRUE( uf::graph::release( graph ) );
	EXPECT_TRUE( graph.released );
	EXPECT_EQ( f.storage.objects.live(), size_t(0) );
	EXPECT_EQ( f.storage.entities.live(), size_t(0) );
	EXPECT_EQ( f.storage.instances.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.primitives.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( f.storage.images.map.count( "crate.png" ), size_t(0) );
	EXPECT_EQ( f.storage.materials.keys.size(), size_t(1) );
	EXPECT_EQ( f.storage.images.keys.size(), size_t(1) );
	EXPECT_TRUE( f.storage.stale );
	// once is enough
	EXPECT_FALSE( uf::graph::release( graph ) );
})

TEST(GraphRelease_WhatTwoGraphsNameGoesWithTheLastOfThem, {
	Fixture f; pod::Graph a, b;
	make( f, a, "crate", 2 );
	make( f, b, "crate", 1 );
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(6) );
	EXPECT_TRUE( uf::graph::release( a ) );
	// the first's objects and instances are gone, and the model is still there for the second
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(2) );
	EXPECT_EQ( f.storage.instances.map["crate"].front().objectID, 2u );
	EXPECT_EQ( graphdetail::pendingHandOvers( f.storage ), size_t(1) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(1) );
	EXPECT_EQ( f.storage.images.map.count( "crate.png" ), size_t(1) );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
	EXPECT_TRUE( uf::graph::release( b ) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(0) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(0) );
	EXPECT_EQ( f.storage.instances.map.count( "crate" ), size_t(0) );
})

TEST(GraphRelease_WhatIsAfterAGraphStaysWhereItWasAndANewOneTakesItsPlaces, {
	Fixture f; pod::Graph a, b, c;
	make( f, a, "crate", 2 );
	make( f, b, "barrel", 2 );
	const size_t barrelMaterial = f.storage.materials.indices["barrel.mat"];
	EXPECT_TRUE( uf::graph::release( a ) );
	// the objects of the second are the numbers they were told, in the instances and in the buffers
	EXPECT_EQ( f.storage.objects.indices[graphdetail::keyedID( 2 )], size_t(2) );
	EXPECT_EQ( f.storage.instances.map["barrel"].front().objectID, 2u );
	EXPECT_EQ( f.storage.materials.indices["barrel.mat"], barrelMaterial );
	make( f, c, "chair", 2 );
	EXPECT_EQ( c.nodes[0].object, 1 );
	EXPECT_EQ( c.nodes[1].object, 0 );
	EXPECT_EQ( f.storage.objects.keys.size(), size_t(4) );
	EXPECT_EQ( f.storage.materials.indices["chair.mat"], size_t(0) );
	EXPECT_EQ( f.storage.materials.keys.size(), size_t(2) );
})

TEST(GraphRelease_TheJointsOfSkinsAfterAReleasedOneAreStillWhereTheirInstancesSayAndItsRoomIsKept, {
	Fixture f; pod::Graph a, b;
	make( f, a, "citizen", 1, 5 );
	make( f, b, "dog", 1, 3 );
	EXPECT_EQ( graphdetail::allocateJointID( f.storage, graphdetail::keyedID( b.nodes[0].object ) ), size_t(5) );
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( graphdetail::allocateJointID( f.storage, graphdetail::keyedID( b.nodes[0].object ) ), size_t(5) );
	EXPECT_EQ( f.storage.joints.keys.size(), size_t(2) );
	EXPECT_TRUE( f.storage.joints.isHole( 0 ) );
	EXPECT_EQ( f.storage.joints.map[f.storage.joints.keys[0]].size(), size_t(5) );
})

TEST(GraphRelease_AStorageThatIsGoneOrAGraphThatWasNeverMadeGivesBackNothing, {
	pod::Graph never;
	EXPECT_FALSE( uf::graph::release( never ) );
	pod::Graph graph;
	{
		Fixture f;
		make( f, graph, "crate", 1 );
	}
	EXPECT_FALSE( uf::graph::release( graph ) );
	EXPECT_FALSE( graph.released );
})

TEST(GraphRelease_AnObjectThatAnotherGraphHasTheNumberOfNowIsNotGivenBack, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 1 );
	f.storage.entities.erase( graphdetail::keyedID( 0 ) );
	f.storage.objects.erase( graphdetail::keyedID( 0 ) );
	uf::Object other;
	f.storage.entities.place( 0, graphdetail::keyedID( 0 ) ) = &other;
	f.storage.objects.place( 0, graphdetail::keyedID( 0 ) ).color = { 7, 0, 0, 0 };
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
	EXPECT_EQ( f.storage.objects.map[graphdetail::keyedID( 0 )].color.x, 7.0f );
})

TEST(GraphRelease_ANodeGivesBackItsObjectAndInstancesAndLeavesWhatTheGraphNamedToTheGraph, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 2 );
	EXPECT_TRUE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_FALSE( a.released );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
	EXPECT_TRUE( f.storage.objects.isHole( 0 ) );
	EXPECT_EQ( f.storage.instances.map["crate"].size(), size_t(2) ); // the other node's
	EXPECT_EQ( f.storage.instances.map["crate"].front().objectID, 1u );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(1) );
	EXPECT_EQ( f.storage.meshes.map.count( "crate" ), size_t(1) );
	// the first object was the one whose entity drew for both: the other's is to
	EXPECT_EQ( graphdetail::pendingHandOvers( f.storage ), size_t(1) );
	// once is enough, and what is left goes with the graph
	EXPECT_FALSE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( f.storage.objects.live(), size_t(0) );
	EXPECT_EQ( f.storage.materials.map.count( "crate.mat" ), size_t(0) );
})

TEST(GraphRelease_ANodeThatDoesNotDrawForTheOthersLeavesNothingToHandOver, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 2 );
	EXPECT_TRUE( uf::graph::release( a, a.nodes[1] ) );
	EXPECT_EQ( graphdetail::pendingHandOvers( f.storage ), size_t(0) );
	EXPECT_EQ( f.storage.instances.map["crate"].front().objectID, 0u );
	EXPECT_EQ( f.storage.objects.live(), size_t(1) );
})

TEST(GraphRelease_TheTokenOfAGraphIsNotZeroNotAnothersAndTheSameEachTime, {
	pod::Graph a, b;
	EXPECT_EQ( a.token, 0u );
	const uint32_t ta = uf::graph::tokenOf( a ), tb = uf::graph::tokenOf( b );
	EXPECT_TRUE( ta != 0 );
	EXPECT_TRUE( tb != 0 );
	EXPECT_TRUE( ta != tb );
	EXPECT_EQ( uf::graph::tokenOf( a ), ta );
})

TEST(GraphRelease_AGraphGivesBackTheAmbientProbesItMadeAndNotTheOthers, {
	Fixture f; pod::Graph a, b;
	make( f, a, "crate", 1 ); make( f, b, "barrel", 1 );
	pod::Vector3f cube[6];
	for ( auto& c : cube ) c = { 1, 1, 1 };
	auto& probes = f.storage.ambientProbes;
	probes.add( { 100, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	probes.add( { 2, 0, 0 }, cube, uf::graph::tokenOf( b ) );
	probes.add( { 103, 0, 0 }, cube, uf::graph::tokenOf( a ) );
	probes.add( { 40, 0, 0 }, cube ); // nobody's
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( probes.probes.size(), size_t(2) );
	EXPECT_FALSE( probes.sample( { 100, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 2, 0, 0 }, cube ) );
	EXPECT_TRUE( probes.sample( { 40, 0, 0 }, cube ) );
	EXPECT_TRUE( uf::graph::release( b ) );
	EXPECT_EQ( probes.probes.size(), size_t(1) );
})

namespace {
	// a lightmap atlas with a tile that has a layer for each of `ids`
	uf::stl::vector<pod::LightmapTile> layered( std::initializer_list<int32_t> ids ) {
		pod::LightmapTile tile;
		for ( int32_t id : ids ) tile.layers.emplace_back().id = id;
		return { tile };
	}
}

TEST(GraphRelease_TheLevelsOfTheLightsOfAGraphsLightmapsGoWithItWhenNoOtherGraphHasLayersOfThem, {
	Fixture f; pod::Graph a, b;
	make( f, a, "map1", 1 ); make( f, b, "map2", 1 );
	auto& lights = f.storage.lightLayers;
	lights.atlases["map1.png"] = layered( { 3, 4 } );
	lights.atlases["map2.png"] = layered( { 4, 5 } );
	lights.levels[3] = 0.0f; lights.levels[4] = 0.5f; lights.levels[5] = 2.0f;
	lights.levels[99] = 0.1f; // a light that no layer has
	lights.changed.insert( 3 ); lights.changed.insert( 5 );
	lights.presetStyles = true;

	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( lights.atlases.size(), size_t(1) );
	EXPECT_EQ( lights.levels.size(), size_t(2) );
	EXPECT_EQ( lights.levels.count( 4 ), size_t(1) );
	EXPECT_EQ( lights.levels.count( 5 ), size_t(1) );
	EXPECT_FLOAT_EQ( lights.levels[4], 0.5f ); // as it was left
	EXPECT_EQ( lights.changed.size(), size_t(1) );
	EXPECT_TRUE( lights.presetStyles );

	// the last of them: nothing is lit by layers, and what the next map has comes with it
	EXPECT_TRUE( uf::graph::release( b ) );
	EXPECT_TRUE( lights.atlases.empty() );
	EXPECT_TRUE( lights.levels.empty() );
	EXPECT_TRUE( lights.changed.empty() );
	EXPECT_FALSE( lights.presetStyles );
})

TEST(GraphRelease_AGraphThatHadNoLightmapLayersLeavesTheLevelsAsTheyAre, {
	Fixture f; pod::Graph a;
	make( f, a, "crate", 1 );
	f.storage.lightLayers.levels[7] = 0.25f;
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( f.storage.lightLayers.levels.count( 7 ), size_t(1) );
})

#if !UF_ENV_DREAMCAST
TEST_WHEN(GraphRelease_AGraphGivesBackTheSlicesOfTheStaticGridThatAreItsOwnAndANodeThoseOfItsOwn, uf::renderer::caps().gi, {
	Fixture f; pod::Graph a, b;
	make( f, a, "world1", 1 ); make( f, b, "world2", 1 );
	a.nodes[0].index = 0;
	f.storage.giWorld = std::make_shared<uf::gi::StaticWorld>();
	auto& slices = f.storage.giWorld->slices;
	const auto name = []( uint32_t token, int node, int slice ) { return uf::stl::string( ( std::to_string( token ) + ":" + std::to_string( node ) + ":" + std::to_string( slice ) ).c_str() ); };
	const uint32_t ta = uf::graph::tokenOf( a ), tb = uf::graph::tokenOf( b );
	slices[name( ta, 0, 0 )]; slices[name( ta, 0, 1 )]; slices[name( ta, 2, 0 )];
	slices[name( tb, 0, 0 )];
	EXPECT_EQ( uf::gi::dropSlices( f.storage, ta, 7 ), size_t(0) ); // a node that has none
	EXPECT_FALSE( f.storage.giStaticDirty );

	EXPECT_TRUE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_EQ( slices.size(), size_t(2) );
	EXPECT_EQ( slices.count( name( ta, 2, 0 ) ), size_t(1) );
	EXPECT_TRUE( f.storage.giStaticDirty );

	f.storage.giStaticDirty = false;
	EXPECT_TRUE( uf::graph::release( a ) );
	EXPECT_EQ( slices.size(), size_t(1) );
	EXPECT_EQ( slices.count( name( tb, 0, 0 ) ), size_t(1) );
	EXPECT_TRUE( f.storage.giStaticDirty );
})
#endif

// What a texture's index is: its place among the images of its own kind (`test GraphPlace`)
TEST(GraphPlace_AnImageIsPlacedAmongTheImagesOfItsOwnKindThatAreBeforeIt, {
	pod::Graph::Storage storage;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	storage.images["a"].kind = flat;
	storage.images["b"].kind = cube;
	storage.images["c"].kind = flat;
	storage.images["d"].kind = cube;
	storage.images["e"].kind = flat;
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "a" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "c" ), 1 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "e" ), 2 ); // not 4, its place among all of them
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "b" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "d" ), 1 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "nothing" ), -1 );
	// an image that was given back is the empty texture of its kind, and keeps its place in it
	pod::ImageTexture hole;
	hole.kind = flat;
	storage.images.erase( "c", hole );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "e" ), 2 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "d" ), 1 );
})

TEST(GraphPlace_ANewImageTakesAPlaceThatWasGivenBackWhenItIsOfItsKindAndTheSlotsOfAKindAreCounted, {
	pod::Graph::Storage storage;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	storage.images["a"].kind = flat;
	storage.images["b"].kind = cube;
	storage.images["c"].kind = flat;
	pod::ImageTexture hole;
	hole.kind = flat;
	storage.images.erase( "a", hole );
	EXPECT_EQ( graphdetail::imageSlots( storage, flat ), size_t(2) );
	EXPECT_EQ( graphdetail::imageSlots( storage, cube ), size_t(1) );
	// a flat image goes where the flat one was, and what is after keeps its place among its kind
	EXPECT_TRUE( graphdetail::putImage( storage, "d", flat ).kind == flat );
	EXPECT_EQ( storage.images.indices["d"], size_t(0) );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "d" ), 0 );
	EXPECT_EQ( graphdetail::placeAmongKind( storage, "c" ), 1 );
	EXPECT_EQ( storage.images.keys.size(), size_t(3) );
	// a cube map is not put in the place of a flat one: after the last
	storage.images.erase( "d", hole );
	EXPECT_TRUE( graphdetail::putImage( storage, "e", cube ).kind == cube );
	EXPECT_EQ( storage.images.indices["e"], size_t(3) );
	EXPECT_TRUE( storage.images.isHole( 0 ) );
	EXPECT_EQ( graphdetail::imageSlots( storage, flat ), size_t(2) );
	EXPECT_EQ( graphdetail::imageSlots( storage, cube ), size_t(2) );
})

namespace {
	// draws of a key that `objects` objects draw with, `tag` tells one fill from another
	void fill( pod::Graph::Storage& storage, const uf::stl::string& key, size_t draws, size_t objects, uint32_t tag = 0 ) {
		auto& primitives = storage.primitives[key];
		primitives.resize( draws );
		for ( size_t d = 0; d < draws; ++d ) { primitives[d].drawCommand.indices = uint32_t( 3 * ( d + 1 ) ); primitives[d].drawCommand.indexID = uint32_t( 100 * d ); primitives[d].addresses.drawID = uint32_t( d ); }
		auto& rows = storage.instances[key];
		rows.clear();
		for ( size_t o = 0; o < objects; ++o ) for ( size_t d = 0; d < draws; ++d ) { pod::Instance row; row.objectID = uint32_t( o ); row.primitiveID = uint32_t( d ); row.auxID = tag; rows.emplace_back( row ); }
	}
	void gone( pod::Graph::Storage& storage, const uf::stl::string& key ) {
		storage.primitives.erase( key );
		storage.instances.erase( key );
	}
	graphdetail::Layout& refreshed( pod::Graph::Storage& storage ) {
		auto& layout = graphdetail::layoutOf( storage );
		graphdetail::refreshLayout( storage, layout );
		return layout;
	}
	void forget( graphdetail::Layout& layout ) { // what was said to have changed was sent
		layout.instanceSpans.clear(); layout.addressSpans.clear(); layout.commandSpans.clear(); layout.lodSpans.clear(); layout.sendIndirect.clear();
	}
	// What is not as the storage says it is, in the arrays of the layout: "" when all is
	uf::stl::string problem( pod::Graph::Storage& storage, graphdetail::Layout& layout ) {
		const auto same = []( const auto& a, const auto& b ) { return std::memcmp( &a, &b, sizeof(a) ) == 0; };
		if ( layout.groups.size() != storage.primitives.keys.size() ) return "groups";
		uint32_t draw0 = 0, row0 = 0;
		for ( size_t place = 0; place < layout.groups.size(); ++place ) {
			const auto& group = layout.groups[place];
			const auto& key = storage.primitives.keys[place];
			static const uf::stl::vector<pod::Primitive> noPrimitives;
			static const uf::stl::vector<pod::Instance> noRows;
			const auto primitivesIt = storage.primitives.map.find( key );
			const auto rowsIt = storage.instances.map.find( key );
			const auto& primitives = primitivesIt != storage.primitives.map.end() ? primitivesIt->second : noPrimitives;
			const auto& rows = rowsIt != storage.instances.map.end() ? rowsIt->second : noRows;
			const uint32_t draws = primitives.size(), count = draws ? rows.size() / draws : 0;
			if ( group.key != key ) return uf::stl::string( "key at " ) + std::to_string( place );
			if ( group.draws != draws || group.count != count ) return uf::stl::string( "shape at " ) + std::to_string( place );
			if ( group.draw0 != draw0 || group.row0 != row0 ) return uf::stl::string( "room at " ) + std::to_string( place );
			if ( draws > group.drawCap || draws * count > group.rowCap ) return uf::stl::string( "too small at " ) + std::to_string( place );
			for ( uint32_t d = 0; d < draws; ++d ) {
				const auto& command = layout.drawCommands[group.draw0 + d];
				if ( command.instanceID != group.row0 + d * count || command.instances != count || command.total != count ) return uf::stl::string( "command of " ) + key;
				if ( primitives[d].drawCommand.instanceID != command.instanceID || command.indices != 3 * ( d + 1 ) ) return uf::stl::string( "primitive of " ) + key;
				for ( uint32_t i = 0; i < count; ++i ) {
					const size_t row = group.row0 + d * count + i;
					if ( !same( layout.instances[row], rows[i * draws + d] ) || !same( layout.addresses[row], primitives[d].addresses ) ) return uf::stl::string( "row of " ) + key;
					if ( !same( storage.flattenedPrimitives[row].instance, rows[i * draws + d] ) || layout.emitterTriangles[row] != command.indices / 3 ) return uf::stl::string( "flat row of " ) + key;
				}
			}
			for ( uint32_t d = draws; d < group.drawCap; ++d ) if ( !same( layout.drawCommands[group.draw0 + d], pod::DrawCommand{} ) ) return uf::stl::string( "dead draw of " ) + key;
			for ( uint32_t at = draws * count; at < group.rowCap; ++at ) if ( !same( layout.instances[group.row0 + at], pod::Instance{} ) || layout.emitterTriangles[group.row0 + at] != 0 ) return uf::stl::string( "dead row of " ) + key;
			draw0 += group.drawCap; row0 += group.rowCap;
		}
		if ( layout.instances.size() != row0 || layout.drawCommands.size() != draw0 || storage.flattenedPrimitives.size() != row0 ) return "sizes";
		return "";
	}
	// Whether every byte that changed is in the room of the place (its draws and its rows)
	bool changedOnlyIn( const graphdetail::Layout& layout, size_t place ) {
		const auto& group = layout.groups[place];
		const auto inside = []( const graphdetail::Spans& spans, size_t first, size_t count, size_t size ) {
			for ( auto& [ offset, length ] : spans.list ) if ( offset < first * size || offset + length > ( first + count ) * size ) return false;
			return true;
		};
		return inside( layout.instanceSpans, group.row0, group.rowCap, sizeof(pod::Instance) ) && inside( layout.addressSpans, group.row0, group.rowCap, sizeof(pod::Instance::Addresses) )
			&& inside( layout.commandSpans, group.draw0, group.drawCap, sizeof(pod::DrawCommand) ) && inside( layout.lodSpans, group.draw0, group.drawCap, sizeof(pod::LODMetadata) );
	}
}

TEST(GraphLayout_EveryKeyHasARoomOneAfterAnotherAndItsInstancesAreWhereItsDrawsSay, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 1 ); fill( storage, "c", 3, 2 );
	auto& layout = refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[0].row0, 0u );
	EXPECT_EQ( layout.groups[1].row0, 6u );
	EXPECT_EQ( layout.groups[2].row0, 7u );
	EXPECT_EQ( layout.groups[2].draw0, 3u );
	EXPECT_EQ( layout.instances.size(), size_t(13) );
	EXPECT_EQ( layout.drawCommands.size(), size_t(6) );
	EXPECT_EQ( layout.drawCommands[1].instanceID, 3u );
	EXPECT_EQ( layout.instances[4].primitiveID, 1u );
	EXPECT_EQ( layout.instances[4].objectID, 1u );
	// all of it is new to the buffers
	EXPECT_FALSE( layout.instanceSpans.empty() );
	EXPECT_EQ( layout.sendIndirect.size(), size_t(0) );
})

TEST(GraphLayout_WhatChangesInsideTheRoomOfAKeyMovesNothingAfterIt, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 );
	auto& layout = refreshed( storage );
	const auto roomOfB = layout.groups[1].row0;
	forget( layout );
	// an object less
	fill( storage, "a", 2, 2, 1 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( layout.groups[0].rowCap, 6u ); // it keeps the room it had
	EXPECT_EQ( layout.groups[0].count, 2u );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	EXPECT_FALSE( layout.instanceSpans.empty() );
	// and one more again, which is as many as it had room for
	forget( layout );
	fill( storage, "a", 2, 3, 2 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
})

TEST(GraphLayout_AKeyThatIsGivenBackLeavesItsRoomAndANewOneTakesItWithoutMovingAnything, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 ); fill( storage, "c", 1, 1 );
	auto& layout = refreshed( storage );
	const auto roomOfB = layout.groups[1].row0, roomOfC = layout.groups[2].row0;
	forget( layout );
	gone( storage, "a" );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[0].draws, 0u );
	EXPECT_EQ( layout.groups[0].rowCap, 6u );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( layout.groups[2].row0, roomOfC );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	// another that is no larger is put in that place: its room is the one that was given back
	forget( layout );
	fill( storage, "d", 2, 2 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( storage.primitives.indices["d"], size_t(0) );
	EXPECT_EQ( layout.groups[0].draws, 2u );
	EXPECT_EQ( layout.groups[0].row0, 0u );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( layout.groups[2].row0, roomOfC );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	EXPECT_EQ( layout.instances.size(), size_t(9) );
})

TEST(GraphLayout_AKeyThatGrowsPastItsRoomHasMoreAndMovesTheOnesAfterItWhichAreLaidOutAgain, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 );
	auto& layout = refreshed( storage );
	EXPECT_EQ( layout.groups[1].row0, 6u );
	forget( layout );
	fill( storage, "a", 2, 8, 1 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_GE( layout.groups[0].rowCap, 16u );
	EXPECT_EQ( layout.groups[1].row0, layout.groups[0].rowCap );
	EXPECT_EQ( storage.primitives.map["b"][0].drawCommand.instanceID, layout.groups[1].row0 );
	forget( layout );
	fill( storage, "a", 2, 9, 2 );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[0].rowCap, 24u );
	const auto after = layout.groups[1].row0;
	for ( uint32_t objects = 10; objects <= 12; ++objects ) {
		forget( layout );
		fill( storage, "a", 2, objects, objects );
		refreshed( storage );
		EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
		EXPECT_EQ( layout.groups[1].row0, after );
		EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	}
})

TEST(GraphLayout_OnlyWhatIsTouchedIsLaidOutAgainWhenItsShapeIsTheSame, {
	pod::Graph::Storage storage;
	fill( storage, "a", 2, 2 ); fill( storage, "b", 1, 1 );
	auto& layout = refreshed( storage );
	forget( layout );
	// what the draws were bound to changed, and nothing said so
	storage.primitives.map["a"][1].addresses.vertex = 77;
	refreshed( storage );
	EXPECT_TRUE( layout.addresses[3].vertex != 77u );
	EXPECT_TRUE( layout.addressSpans.empty() );
	EXPECT_EQ( layout.sendIndirect.size(), size_t(0) );
	uf::graph::touch( storage, "a" );
	EXPECT_TRUE( storage.stale );
	refreshed( storage );
	EXPECT_EQ( layout.addresses[3].vertex, uint64_t(77) );
	EXPECT_EQ( layout.addresses[2].vertex, uint64_t(77) ); // the second draw's two instances
	EXPECT_EQ( layout.addresses[1].vertex, uint64_t(0) );
	EXPECT_FALSE( layout.addressSpans.empty() );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
	forget( layout );
	refreshed( storage );
	EXPECT_TRUE( layout.addressSpans.empty() );
	// everything
	forget( layout );
	storage.primitives.map["b"][0].addresses.vertex = 5;
	uf::graph::touch( storage );
	refreshed( storage );
	EXPECT_EQ( layout.addresses[layout.groups[1].row0].vertex, 5u );
})

TEST(GraphLayout_WhatIsLaidOutIsWhatTheStorageHasWhateverCameAndWent, {
	pod::Graph::Storage storage;
	const char* names[] = { "k0", "k1", "k2", "k3", "k4", "k5" };
	uint32_t seed = 20261207;
	const auto next = [&]() { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
	auto& layout = graphdetail::layoutOf( storage );
	uf::stl::unordered_map<uf::stl::string, uint32_t> tags;
	for ( int step = 0; step < 300; ++step ) {
		const uf::stl::string name = names[next() % 6];
		const size_t draws = 1 + ( name.back() - '0' ) % 3;
		const bool there = storage.primitives.map.count( name ) > 0;
		switch ( next() % 4 ) {
			case 0: fill( storage, name, draws, next() % 6, tags[name] ); break;
			case 1: tags[name] = step; fill( storage, name, draws, next() % 6, step ); uf::graph::touch( storage, name ); break;
			case 2: if ( there ) gone( storage, name ); break;
			case 3: uf::graph::touch( storage, name ); break;
		}
		graphdetail::refreshLayout( storage, layout );
		EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
		forget( layout );
	}
})

TEST(GraphLayout_ACopyOfAStorageStartsWithoutTheLayoutOfTheOneItWasMadeFrom, {
	pod::Graph::Storage::DrawLayout a;
	a.layout = std::make_shared<graphdetail::Layout>();
	pod::Graph::Storage::DrawLayout b = a;
	EXPECT_TRUE( a.layout != nullptr );
	EXPECT_TRUE( b.layout == nullptr );
})

TEST(GraphSpans_ThoseThatTouchAreOneAndThoseThatAreNearAreJoined, {
	graphdetail::Spans spans;
	spans.add( 0, 16 ); spans.add( 16, 16 ); spans.add( 100, 8 ); spans.add( 1000, 8 ); spans.add( 120, 8 );
	EXPECT_EQ( spans.list.size(), size_t(4) );
	EXPECT_EQ( spans.list[0].second, size_t(32) );
	spans.join( 32 );
	EXPECT_EQ( spans.list.size(), size_t(3) );
	EXPECT_EQ( spans.list[1].first, size_t(100) );
	EXPECT_EQ( spans.list[1].second, size_t(28) );
	spans.join( 100 );
	EXPECT_EQ( spans.list.size(), size_t(2) );
	EXPECT_EQ( spans.list[0].second, size_t(128) );
	spans.add( 5000, 0 );
	EXPECT_EQ( spans.list.size(), size_t(2) );
	spans.clear();
	EXPECT_TRUE( spans.empty() );
})

// the shaders read 32 bit indices, shorter meshes are widened on attach
namespace {
	template<typename Index>
	uf::Mesh quadOf() {
		uf::Mesh mesh;
		mesh.bindIndirect<pod::DrawCommand>();
		mesh.bind<uf::graph::mesh::Base, Index>();
		mesh.insertVertices<uf::graph::mesh::Base>({
			{ pod::Vector3f{ -1, 0, -1 }, {0.0f, 0.0f}, { 255, 255, 255, 255 }, {0.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{ -1, 0,  1 }, {0.0f, 1.0f}, { 255, 255, 255, 255 }, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{  1, 0,  1 }, {1.0f, 1.0f}, { 255, 255, 255, 255 }, {1.0f, 1.0f}, {0.0f, 1.0f, 0.0f} },
			{ pod::Vector3f{  1, 0, -1 }, {1.0f, 0.0f}, { 255, 255, 255, 255 }, {1.0f, 0.0f}, {0.0f, 1.0f, 0.0f} },
		});
		mesh.insertIndices<Index>({ 0, 1, 2, 2, 3, 0 });
		return mesh;
	}
	uf::stl::vector<uint32_t> indicesOf( const uf::Mesh& mesh ) {
		const auto& attribute = mesh.index.attributes.front();
		const auto* data = reinterpret_cast<const uint32_t*>( mesh.buffers[attribute.buffer].data() );
		return uf::stl::vector<uint32_t>( data, data + mesh.buffers[attribute.buffer].size() / sizeof(uint32_t) );
	}
}

TEST(GraphIndices_AMeshWith16BitIndicesIsGivenThe32BitOnesTheShadersRead, {
	auto mesh = quadOf<uint16_t>();
	EXPECT_EQ( mesh.index.size, size_t(2) );
	graphdetail::widenIndices( mesh );
	EXPECT_EQ( mesh.index.size, size_t(4) );
	EXPECT_EQ( mesh.index.count, size_t(6) );
	EXPECT_EQ( mesh.index.attributes.front().descriptor.size, size_t(4) );
	EXPECT_EQ( mesh.index.attributes.front().stride, size_t(4) );
	EXPECT_EQ( mesh.buffers[mesh.index.attributes.front().buffer].size(), size_t(24) );
	const auto indices = indicesOf( mesh );
	const uint32_t expected[] = { 0, 1, 2, 2, 3, 0 };
	EXPECT_EQ( indices.size(), size_t(6) );
	for ( size_t i = 0; i < indices.size() && i < 6; ++i ) EXPECT_EQ( indices[i], expected[i] );
	EXPECT_TRUE( mesh.index.attributes.front().pointer == mesh.buffers[mesh.index.attributes.front().buffer].data() );
	EXPECT_EQ( mesh.vertex.count, size_t(4) );
})

TEST(GraphIndices_AMeshWith8BitIndicesIsWidenedToo, {
	auto mesh = quadOf<uint8_t>();
	graphdetail::widenIndices( mesh );
	EXPECT_EQ( mesh.index.size, size_t(4) );
	const auto indices = indicesOf( mesh );
	EXPECT_EQ( indices.size(), size_t(6) );
	EXPECT_EQ( indices[4], 3u );
})

TEST(GraphIndices_AMeshWith32BitIndicesIsLeftAlone, {
	auto mesh = quadOf<uint32_t>();
	const auto* before = mesh.buffers[mesh.index.attributes.front().buffer].data();
	graphdetail::widenIndices( mesh );
	EXPECT_EQ( mesh.index.size, size_t(4) );
	EXPECT_TRUE( mesh.buffers[mesh.index.attributes.front().buffer].data() == before );
	uf::Mesh none;
	graphdetail::widenIndices( none );
	EXPECT_TRUE( none.index.attributes.empty() );
})

namespace {
	// `objects` nodes each with the object of its number, drawing key "a" `draws` times
	void apart( pod::Graph::Storage& storage, const uf::stl::string& key, uint32_t first = 10 ) { for ( auto& row : storage.instances[key] ) row.objectID += first; }
	void nodesOf( pod::Graph& graph, pod::Graph::Storage& storage, size_t objects ) {
		graph.storage = &storage;
		graph.primitives = { "a", "b" };
		graph.nodes.resize( objects );
		for ( size_t i = 0; i < objects; ++i ) { graph.nodes[i].mesh = 0; graph.nodes[i].object = (int32_t) i; }
	}
}

TEST(GraphHidden_WhatANodeDrawsIsLeftOutOfItsDrawsAndPutBackWhereItWasWithNothingAfterItMoved, {
	pod::Graph::Storage storage; pod::Graph graph;
	fill( storage, "a", 2, 3 ); fill( storage, "b", 1, 2 ); apart( storage, "b" );
	nodesOf( graph, storage, 3 );
	auto& layout = refreshed( storage );
	const auto roomOfB = layout.groups[1].row0;
	const auto commandOfB = layout.drawCommands[layout.groups[1].draw0];
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	forget( layout );

	EXPECT_TRUE( uf::graph::setHidden( graph, graph.nodes[1] ) );
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[1] ) ); // it is
	EXPECT_TRUE( uf::graph::isHidden( graph, graph.nodes[1] ) );
	EXPECT_FALSE( uf::graph::isHidden( graph, graph.nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( storage ), size_t(1) );
	refreshed( storage );
	const auto& group = layout.groups[0];
	EXPECT_EQ( group.count, 2u ); // objects 0 and 2 draw it
	for ( uint32_t d = 0; d < 2; ++d ) {
		const auto& command = layout.drawCommands[group.draw0 + d];
		EXPECT_EQ( command.instances, 2u ); EXPECT_EQ( command.total, 2u ); EXPECT_EQ( command.instanceID, group.row0 + d * 2 );
		EXPECT_EQ( layout.instances[group.row0 + d * 2].objectID, 0u ); EXPECT_EQ( layout.instances[group.row0 + d * 2 + 1].objectID, 2u );
		EXPECT_EQ( layout.instances[group.row0 + d * 2].primitiveID, d ); // of its own draw
	}
	// what is of the room that is not filled any more is dead, and the room is what it was
	EXPECT_EQ( group.rowCap, 6u );
	EXPECT_EQ( layout.emitterTriangles[group.row0 + 4], 0u ); EXPECT_EQ( layout.emitterTriangles[group.row0 + 5], 0u );
	// the storage still has all of it, and what is after does not move or change
	EXPECT_EQ( storage.instances.map["a"].size(), size_t(6) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_EQ( std::memcmp( &layout.drawCommands[layout.groups[1].draw0], &commandOfB, sizeof(commandOfB) ), 0 );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );

	// shown again, it is all as it was
	forget( layout );
	EXPECT_TRUE( uf::graph::setHidden( graph, graph.nodes[1], false ) );
	EXPECT_EQ( uf::graph::hiddenCount( storage ), size_t(0) );
	refreshed( storage );
	EXPECT_EQ( problem( storage, layout ), uf::stl::string( "" ) );
	EXPECT_EQ( layout.groups[1].row0, roomOfB );
	EXPECT_TRUE( changedOnlyIn( layout, 0 ) );
})

TEST(GraphHidden_ADrawThatEveryObjectIsHiddenInHasNothingAndIsDrawnAgainWhenOneIsShown, {
	pod::Graph::Storage storage; pod::Graph graph;
	fill( storage, "a", 2, 2 ); fill( storage, "b", 1, 1 ); apart( storage, "b" );
	nodesOf( graph, storage, 2 );
	auto& layout = refreshed( storage );
	uf::graph::setHidden( graph, graph.nodes[0] ); uf::graph::setHidden( graph, graph.nodes[1] );
	refreshed( storage );
	EXPECT_EQ( layout.groups[0].count, 0u );
	for ( uint32_t d = 0; d < 2; ++d ) { EXPECT_EQ( layout.drawCommands[layout.groups[0].draw0 + d].instances, 0u ); EXPECT_EQ( layout.drawCommands[layout.groups[0].draw0 + d].total, 0u ); }
	for ( uint32_t at = 0; at < layout.groups[0].rowCap; ++at ) EXPECT_EQ( layout.emitterTriangles[layout.groups[0].row0 + at], 0u );
	EXPECT_EQ( layout.groups[1].count, 1u );
	uf::graph::setHidden( graph, graph.nodes[1], false );
	refreshed( storage );
	EXPECT_EQ( layout.groups[0].count, 1u );
	EXPECT_EQ( layout.instances[layout.groups[0].row0].objectID, 1u );
	EXPECT_EQ( layout.drawCommands[layout.groups[0].draw0].instances, 1u );
})

TEST(GraphHidden_ANodeWithNoObjectOrNoDrawsIsNotHiddenAndAnObjectThatIsGivenBackIsNotHiddenAfter, {
	pod::Graph::Storage storage; pod::Graph graph;
	fill( storage, "a", 1, 2 );
	nodesOf( graph, storage, 2 );
	pod::Node none;
	EXPECT_FALSE( uf::graph::setHidden( graph, none ) ); // no object, no mesh
	graph.nodes[0].object = -1;
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[0] ) );
	graph.nodes[0].object = 0; graph.nodes[0].mesh = 7;
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[0] ) ); // a mesh the graph does not have
	EXPECT_EQ( uf::graph::hiddenCount( storage ), size_t(0) );

	Fixture f; pod::Graph a;
	make( f, a, "crate", 2 );
	a.storage = &f.storage;
	EXPECT_TRUE( uf::graph::setHidden( a, a.nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.storage ), size_t(1) );
	EXPECT_TRUE( uf::graph::release( a, a.nodes[0] ) );
	EXPECT_EQ( uf::graph::hiddenCount( f.storage ), size_t(0) );
	EXPECT_FALSE( uf::graph::setHidden( a, a.nodes[0] ) ); // its object was given back
})

// The data of a mesh given up and asked for again (`test GraphResidency`)
namespace {
	void evictable( Fixture& f, pod::Graph& graph, size_t objects, bool sourced = true ) {
		make( f, graph, "crate", objects );
		graph.storage = &f.storage;
		f.storage.meshes["crate"] = quadOf<uint32_t>();
		auto& mesh = f.storage.meshes["crate"];
		if ( sourced ) for ( size_t b = 0; b < mesh.buffers.size(); ++b ) graph.streams.meshes["crate"].buffers.push_back( pod::StreamRegion{ "crate.bin", b * 1000, mesh.buffers[b].size() } );
	}
	void hideAll( pod::Graph& graph ) { for ( auto& node : graph.nodes ) uf::graph::setHidden( graph, node ); }
	size_t dataBytes( uf::Mesh& mesh ) {
		uf::stl::unordered_set<int32_t> seen;
		size_t total = 0;
		for ( auto& a : mesh.vertex.attributes ) if ( seen.insert( a.buffer ).second ) total += mesh.buffers[a.buffer].size();
		for ( auto& a : mesh.index.attributes ) if ( seen.insert( a.buffer ).second ) total += mesh.buffers[a.buffer].size();
		return total;
	}
}

TEST(GraphResidency_AMeshWithAPlaceToLoadItFromIsGivenUpWhenEveryInstanceOfItIsHiddenAndNotBefore, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 2 );
	auto& mesh = f.storage.meshes["crate"];
	const size_t indirect = mesh.buffers[mesh.indirect.attributes.front().buffer].size();
	EXPECT_GT( dataBytes( mesh ), size_t(0) );
	uf::stl::string why;
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	uf::graph::setHidden( graph, graph.nodes[0] );
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) ); // the other object is shown still
	EXPECT_FALSE( uf::graph::evictMesh( graph, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(24 + 4 * sizeof(uf::graph::mesh::Base)) ); // nothing was taken

	uf::graph::setHidden( graph, graph.nodes[1] );
	EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0 ) );
	EXPECT_TRUE( uf::graph::evictMesh( graph, 0 ) );
	EXPECT_EQ( dataBytes( mesh ), size_t(0) );
	EXPECT_EQ( mesh.buffers[mesh.indirect.attributes.front().buffer].size(), indirect ); // what describes its draws stays
	EXPECT_TRUE( uf::graph::meshState( graph, 0 ) == uf::graph::MESH_EVICTED );
	EXPECT_EQ( uf::graph::evictedMeshes( f.storage ), size_t(1) );
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "not resident" ) );
	EXPECT_FALSE( uf::graph::evictMesh( graph, 0 ) );
})

TEST(GraphResidency_AMeshThatHasNoPlaceToLoadItFromOrThatTheWorldOrAMeshBodyIsMadeOfIsNotEvicted, {
	uf::stl::string why;
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1, false );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "no source" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		f.entities.back().setName( "worldspawn" );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		f.entities.back().getComponent<uf::Serializer>()["physics"]["type"] = "hull";
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		f.entities.back().getComponent<uf::Serializer>()["gi"]["static"] = true;
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		graph.nodes[0].metadata["gi"]["static"] = true;
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "static" ) );
		graph.nodes[0].metadata["gi"]["static"] = false; graph.nodes[0].name = "worldspawn";
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "world" ) );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		hideAll( graph );
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why ) );
		for ( const char* type : { "mesh", "hull" } ) {
			graph.nodes[0].metadata["tag"]["physics"]["type"] = type;
			EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		}
		graph.nodes[0].metadata["tag"]["physics"]["type"] = "obb";
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why ) );
		// a mesh with a collision model: what its body is made of is that, the mesh goes
		graph.colliders.emplace_back( uf::graph::colliderNameOf( graph.meshes[0] ) );
		EXPECT_EQ( uf::graph::colliderOf( graph, graph.meshes[0] ), uf::graph::colliderNameOf( graph.meshes[0] ) );
		for ( const char* type : { "mesh", "hull" } ) {
			graph.nodes[0].metadata["tag"]["physics"]["type"] = type;
			EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why ) );
		}
		EXPECT_TRUE( uf::graph::colliderOf( graph, "another" ).empty() );
	}
	{
		Fixture f; pod::Graph graph;
		evictable( f, graph, 1 );
		hideAll( graph );
		graph.nodes[0].skin = 0;
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "skinned" ) );
	}
	// an instance of the mesh in another graph that is shown keeps it too (the key is the storage's)
	{
		Fixture f; pod::Graph graph, other;
		make( f, other, "crate", 1 );
		evictable( f, graph, 1 );
		hideAll( graph );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why ) ); EXPECT_EQ( why, uf::stl::string( "shown" ) );
	}
})

// a mesh used as a body's collider is kept whatever made the body
TEST(GraphResidency_AMeshThatABodyOfThePhysicsWorldHasForItsColliderIsNotEvictedWhateverMadeTheBody, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	hideAll( graph );
	pod::World world;
	uf::stl::string why;
	EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why, &world ) ); // a world with nothing of it

	auto& mesh = f.storage.meshes["crate"];
	mesh.updateDescriptor();
	for ( bool convex : { false, true } ) {
		f.entities.emplace_back();
		auto& other = f.entities.back();
		auto& body = uf::physics::create( world, other, 0.0f );
		uf::physics::initialize( body, mesh, convex );
		EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0, &why, &world ) ); EXPECT_EQ( why, uf::stl::string( "mesh body" ) );
		pod::World elsewhere;
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why, &elsewhere ) );
		// and with the body gone, nothing reads it
		uf::physics::destroy( other );
		EXPECT_TRUE( uf::graph::canEvictMesh( graph, 0, &why, &world ) );
	}
})

// draws of the world mesh follow what is near (`test GraphWorldDraws`)
TEST(GraphWorldDraws_ThereAreDrawsToSayALevelOfWhenTheWorldIsAMeshThatHasAPlaceToBeReadFrom, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1, false );
	graph.settings.stream.world = 0;
	EXPECT_EQ( uf::graph::worldDrawCount( graph ), size_t(0) );
	EXPECT_FALSE( uf::graph::setWorldDraws( graph, { 0, 0 } ) );
	EXPECT_TRUE( graph.settings.stream.draws.empty() );
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_FALSE( uf::graph::worldDrawBoxes( graph, lo, hi ) );

	Fixture g; pod::Graph cached;
	evictable( g, cached, 1 ); // from a cache
	EXPECT_EQ( uf::graph::worldDrawCount( cached ), size_t(0) );
	cached.settings.stream.world = 0;
	EXPECT_EQ( uf::graph::worldDrawCount( cached ), size_t(2) );
})

TEST(GraphWorldDraws_TheBoxOfADrawIsWhereTheWorldNodeMakesIt, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	graph.settings.stream.world = 0;
	auto& primitives = f.storage.primitives["crate"];
	primitives[0].instance.bounds.min = { -1, 0, -1 }; primitives[0].instance.bounds.max = { 1, 2, 1 };
	primitives[1].instance.bounds.min = { 5, 5, 5 }; primitives[1].instance.bounds.max = { 4, 4, 4 };
	primitives[1].instance.bounds.center = { 7, 8, 9 };
	graph.nodes[0].transform.position = { 10, 0, 0 };
	uf::stl::vector<pod::Vector3f> lo, hi;
	EXPECT_TRUE( uf::graph::worldDrawBoxes( graph, lo, hi ) );
	EXPECT_EQ( lo.size(), size_t(2) ); EXPECT_EQ( hi.size(), size_t(2) );
	if ( lo.size() != 2 ) return;
	EXPECT_NEAR( lo[0].x, 9.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].x, 11.0f, 1.0e-5f ); EXPECT_NEAR( hi[0].y, 2.0f, 1.0e-5f );
	EXPECT_NEAR( lo[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( hi[1].x, 17.0f, 1.0e-5f ); EXPECT_NEAR( lo[1].z, 9.0f, 1.0e-5f );
})

TEST(GraphWorldDraws_ALevelThatADrawHasNotIsTheLastItHasAndWhatWasSaidIsAppliedWhenTheHashOfItIsWhatWasLoaded, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	graph.settings.stream.world = 0;
	auto& primitives = f.storage.primitives["crate"];
	primitives[0].lod.levels[1].indices = 3; primitives[0].lod.levels[2].indices = 0;
	EXPECT_TRUE( uf::graph::worldDrawsApplied( graph ) ); // nothing was said

	EXPECT_TRUE( uf::graph::setWorldDraws( graph, { 3, 2 } ) );
	EXPECT_EQ( graph.settings.stream.draws.size(), size_t(2) );
	EXPECT_EQ( int( graph.settings.stream.draws[0] ), 1 ); EXPECT_EQ( int( graph.settings.stream.draws[1] ), 0 );
	EXPECT_FALSE( uf::graph::setWorldDraws( graph, { 1, 0 } ) ); // the same, said another way: not a change
	EXPECT_FALSE( uf::graph::worldDrawsApplied( graph ) );
	graph.settings.stream.hash = uf::algo::fnv1a( graph.settings.stream.draws );
	EXPECT_TRUE( uf::graph::worldDrawsApplied( graph ) );

	EXPECT_TRUE( uf::graph::setWorldDraws( graph, { -1, 0, 3 } ) );
	EXPECT_EQ( graph.settings.stream.draws.size(), size_t(2) );
	EXPECT_EQ( int( graph.settings.stream.draws[0] ), -1 );
	EXPECT_FALSE( uf::graph::worldDrawsApplied( graph ) );
})

TEST(GraphWorldDraws_TheDrawsThatAreInMemoryAreThoseWhoseCommandIsNotEmpty, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 1 );
	graph.settings.stream.world = 0;
	auto& primitives = f.storage.primitives["crate"];
	EXPECT_EQ( uf::graph::worldDrawsResident( graph ), size_t(0) );
	primitives[0].drawCommand.indices = 6; primitives[0].drawCommand.vertices = 4;
	EXPECT_EQ( uf::graph::worldDrawsResident( graph ), size_t(1) );
	primitives[1].drawCommand.indices = 3;
	EXPECT_EQ( uf::graph::worldDrawsResident( graph ), size_t(2) );
})

TEST(GraphResidency_ShowingTheDrawsOfAnEvictedMeshAsksForItAndTheyAreShownWhenItHasCome, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 2 );
	hideAll( graph );
	EXPECT_TRUE( uf::graph::evictMesh( graph, 0 ) );
	auto& layout = graphdetail::layoutOf( f.storage );

	// asked to be shown, it is not: the mesh is asked for, and what asked is remembered
	EXPECT_FALSE( uf::graph::setHidden( graph, graph.nodes[0], false ) );
	EXPECT_TRUE( uf::graph::isHidden( graph, graph.nodes[0] ) );
	EXPECT_TRUE( uf::graph::meshState( graph, 0 ) == uf::graph::MESH_LOADING );
	EXPECT_EQ( uf::graph::loadingMeshes( f.storage ), size_t(1) );
	EXPECT_EQ( layout.wanted.size(), size_t(1) );
	// and what is asked to be hidden is not wanted any more
	uf::graph::setHidden( graph, graph.nodes[1], false ); EXPECT_EQ( layout.wanted.size(), size_t(2) );
	uf::graph::setHidden( graph, graph.nodes[1], true ); EXPECT_EQ( layout.wanted.size(), size_t(1) );
	// requesting what is evicted or loading is true, what is here is false
	EXPECT_TRUE( uf::graph::requestMesh( graph, 0 ) );

	f.storage.meshes["crate"] = quadOf<uint32_t>();
	graphdetail::meshArrived( graph, 0 );
	EXPECT_TRUE( uf::graph::meshState( graph, 0 ) == uf::graph::MESH_RESIDENT );
	EXPECT_EQ( uf::graph::evictedMeshes( f.storage ), size_t(0) );
	EXPECT_FALSE( uf::graph::isHidden( graph, graph.nodes[0] ) );
	EXPECT_TRUE( uf::graph::isHidden( graph, graph.nodes[1] ) );
	EXPECT_TRUE( layout.wanted.empty() );
	EXPECT_FALSE( uf::graph::requestMesh( graph, 0 ) ); // it is here
	// shown, it is not given up
	EXPECT_FALSE( uf::graph::canEvictMesh( graph, 0 ) );
})

TEST(GraphResidency_AGivenUpMeshLetsGoOfItsDrawables, {
	Fixture f; pod::Graph graph;
	evictable( f, graph, 2 );
	auto& owner = f.entities.front();
	owner.getComponent<pod::Drawable>() = { 0x7FFFFFFFu, 0 }; // (none the renderer has: it keeps a given up one until the frames that may draw it are done)
	hideAll( graph );
	EXPECT_TRUE( uf::graph::evictMesh( graph, 0 ) );
	EXPECT_TRUE( owner.getComponent<pod::Drawable>().id == 0 );
})

// a material's sound for an event: its surface's (what its importer said), else the default's, else the engine's own (sounds/surfaces.json); a wave
// not twice in a row; none for an event no one says
TEST(GraphSounds_AMaterialSoundsAsItsSurfaceThenTheDefaults, {
	GraphHolder held;
	held.storage.materials["floor"] = pod::Material{};
	held.storage.materials["unsaid"] = pod::Material{};
	held.storage.surfaces["floor"] = "metal";
	auto& step = held.storage.sounds["metal"]["stepleft"];
	step["waves"] = ext::json::array();
	step["waves"].emplace_back( "a.wav" ); step["waves"].emplace_back( "b.wav" );
	step["volume"] = ext::json::array(); step["volume"].emplace_back( 0.5f ); step["volume"].emplace_back( 0.5f );
	EXPECT_TRUE( uf::graph::surfaceOf( held.graph, 0 ) == "metal" );
	EXPECT_TRUE( uf::graph::surfaceOf( held.graph, 1 ) == "default" );
	const auto first = uf::graph::soundOf( held.graph, 0, "stepleft" ), second = uf::graph::soundOf( held.graph, 0, "stepleft" );
	EXPECT_TRUE( ( first.filename == "a.wav" || first.filename == "b.wav" ) && second.filename != first.filename );
	EXPECT_NEAR( first.volume, 0.5f, 1.0e-6f );
	EXPECT_NEAR( first.pitch, 1.0f, 1.0e-6f );
	EXPECT_TRUE( uf::graph::soundOf( held.graph, 1, "stepleft" ).filename.starts_with( "snd://footstep/" ) ); // (the engine's own default)
	EXPECT_TRUE( uf::graph::soundOf( held.graph, 0, "strain" ).filename.empty() );
})
