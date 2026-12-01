// The static grid of a graph follows what of its mesh is loaded (`test GiStatic`)
#include <uf/engine/gi/static.h>
#include <uf/engine/graph/graph.h>
#include <uf/engine/ext.h>
#include <uf/utils/tests/tests.h>

#if UF_USE_VULKAN && !UF_ENV_DREAMCAST
namespace {
	using Meshlet = uf::Meshlet_T<uf::graph::mesh::Base, uint32_t>;
	// a floor square of 2 m a side with its corner at (x, 0, 0), facing up, as a draw of the slice `slice`
	Meshlet floorOf( float x, uint32_t slice ) {
		Meshlet meshlet;
		for ( auto corner : { pod::Vector2f{ 0, 0 }, pod::Vector2f{ 2, 0 }, pod::Vector2f{ 2, 2 }, pod::Vector2f{ 0, 2 } } ) {
			auto& vertex = meshlet.vertices.emplace_back();
			vertex.position = { x + corner.x, 0, corner.y };
			vertex.normal = { 0, 1, 0 };
		}
		meshlet.indices = { 0, 2, 1, 0, 3, 2 };
		meshlet.primitive.instance.auxID = slice;
		meshlet.primitive.instance.materialID = 3;
		return meshlet;
	}
	// a graph whose `worldspawn` is the draws of two slices of the partition far from each other, with the grid on
	struct World {
		pod::Graph::Storage storage;
		pod::Graph graph;
		bool was;
		World() {
			graph.storage = &storage;
			was = uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false );
			uf::config["engine"]["scenes"]["gi"]["static"] = true;
			graph.nodes.resize( 1 );
			graph.nodes[0].index = 0; graph.nodes[0].name = "worldspawn"; graph.nodes[0].mesh = 0;
			graph.meshes.emplace_back( "world" ); graph.primitives.emplace_back( "world" );
			storage.meshes["world"].compile( uf::stl::vector<Meshlet>{ floorOf( 0, 1 ), floorOf( 40, 2 ) }, storage.primitives["world"] );
		}
		~World() { uf::config["engine"]["scenes"]["gi"]["static"] = was; }
		pod::DrawCommand* draws() { auto& mesh = storage.meshes["world"]; return (pod::DrawCommand*) mesh.buffers[mesh.indirect.attributes.front().buffer].data(); }
		size_t slices() { return storage.giWorld ? storage.giWorld->slices.size() : 0; }
	};
}

TEST(GiStatic_ASliceIsAGridOfItsOwnDraws, {
	World world;
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 2 ) );
	EXPECT_EQ( world.slices(), size_t( 2 ) );
	for ( auto& [key, slice] : world.storage.giWorld->slices ) {
		EXPECT_EQ( slice.triangles, size_t( 2 ) );
		EXPECT_GT( slice.grid.bricks().size(), size_t( 0 ) );
		for ( const auto& brick : slice.grid.bricks() ) { EXPECT_TRUE( brick.owner == 1 || brick.owner == 2 ); } // (a brick is of the slice it came from)
	}
	EXPECT_TRUE( world.storage.giStaticDirty );
})

TEST(GiStatic_WhatHasNotChangedIsNotMadeAgain, {
	World world;
	uf::gi::meshChanged( world.graph );
	world.storage.giStaticDirty = false;
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 0 ) );
	EXPECT_FALSE( world.storage.giStaticDirty ); // (nothing to upload)
})

TEST(GiStatic_ASliceWhoseDrawsAreEvictedIsDroppedAndComesBack, {
	World world;
	uf::gi::meshChanged( world.graph );
	// (the draw is evicted as streaming does it: its counts are 0)
	const auto before = world.draws()[0];
	world.draws()[0].indices = 0;
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 1 ) );
	EXPECT_EQ( world.slices(), size_t( 1 ) );
	for ( auto& [key, slice] : world.storage.giWorld->slices ) { EXPECT_TRUE( key.ends_with( ":2" ) ); } // (the one that is far is the one that is left)
	world.draws()[0] = before;
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 1 ) );
	EXPECT_EQ( world.slices(), size_t( 2 ) );
})

TEST(GiStatic_NothingIsMadeUnlessItIsOn, {
	World world;
	uf::config["engine"]["scenes"]["gi"]["static"] = false;
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 0 ) );
	EXPECT_EQ( world.slices(), size_t( 0 ) );
})

TEST(GiStatic_OnlyTheWorldIsStatic, {
	World world;
	world.graph.nodes[0].name = "a prop"; // (not the world, and it does not say `gi.static`)
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 0 ) );
	world.graph.nodes[0].metadata["gi"]["static"] = true;
	EXPECT_EQ( uf::gi::meshChanged( world.graph ), size_t( 2 ) );
})
#endif
