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
TEST(GiStatic_TheVolumeOfWhatMovesIsKeptOnceNothingHasChangedForAWhile, {
	uf::gi::DynamicStill still;
	const pod::Vector3f eye = { 1, 1, 1 };
	// (the first frame has nothing before it; the volume is made again for the frames that follow it until two of them have changed nothing)
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
	// something moved, came or went: made again for as long as it takes to be still again, not for a frame less
	EXPECT_FALSE( still.update( true, eye, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
	// a field that is being made whole is not one to keep
	EXPECT_FALSE( still.update( false, eye, 0.25f, true ) );
	EXPECT_FALSE( still.update( false, eye, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, eye, 0.25f, false ) );
})

TEST(GiStatic_TheVolumeOfWhatMovesIsMadeAgainWhereTheEyeHasMovedItTo, {
	uf::gi::DynamicStill still;
	// (a cell is 16 voxels: 4 m at the voxel of 0.25 m)
	for ( int i = 0; i < 4; ++i ) still.update( false, { 1, 1, 1 }, 0.25f, false );
	EXPECT_TRUE( still.update( false, { 3.9f, 1, 1 }, 0.25f, false ) );  // (the same cell)
	EXPECT_FALSE( still.update( false, { 4.1f, 1, 1 }, 0.25f, false ) ); // (the next one)
	EXPECT_FALSE( still.update( false, { 4.1f, 1, 1 }, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, { 4.1f, 1, 1 }, 0.25f, false ) );
	EXPECT_FALSE( still.update( false, { 4.1f, -0.1f, 1 }, 0.25f, false ) ); // (below the origin is a cell of its own: floor, not truncation)
	EXPECT_FALSE( still.update( false, { 4.1f, -0.1f, 1 }, 0.25f, false ) );
	EXPECT_TRUE( still.update( false, { 4.1f, -0.1f, 1 }, 0.25f, false ) );
	// a bigger voxel is a bigger cell
	EXPECT_FALSE( still.update( false, { 4.1f, -0.1f, 1 }, 0.5f, false ) );
})

TEST(GiStatic_TheVolumeIsOnlyKeptWhereThereIsOneToKeep, {
	// (there is nothing of what moves in a scene that has none, nor with the grid off)
	EXPECT_FALSE( uf::gi::dynamicFrozen( { 0, 0, 0 }, false ) );
})
TEST(GiStatic_TheFieldSettlesWhenNothingThatLightsItHasChangedForAWhile, {
	uf::gi::FieldIdle idle;
	for ( uint32_t i = 1; i < 5; ++i ) EXPECT_FALSE( idle.update( false, false, 5 ) );
	EXPECT_TRUE( idle.update( false, false, 5 ) );
	EXPECT_TRUE( idle.update( false, false, 5 ) );
	// a change, whatever it is, makes it all again for as long as it was
	EXPECT_FALSE( idle.update( true, false, 5 ) );
	for ( uint32_t i = 1; i < 5; ++i ) EXPECT_FALSE( idle.update( false, false, 5 ) );
	EXPECT_TRUE( idle.update( false, false, 5 ) );
	// a field that is being made whole is not settled
	EXPECT_FALSE( idle.update( false, true, 5 ) );
	EXPECT_EQ( idle.frames, uint32_t( 0 ) );
	// none is the config's way of saying never
	for ( uint32_t i = 0; i < 20; ++i ) EXPECT_FALSE( idle.update( false, false, 0 ) );
})

namespace {
	pod::Light someLight( float x ) {
		pod::Light light;
		light.position = { x, 2, 3 }; light.color = { 1, 0.5f, 0.25f }; light.intensity = 4; light.range = 32; light.type = 1; light.indexMap = -1;
		return light;
	}
}
TEST(GiStatic_TheLightsAreTheSameWhateverOrderTheyComeIn, {
	pod::Light a = someLight( 1 ), b = someLight( 2 ), c = someLight( 3 );
	const pod::Light one[] = { a, b, c }, other[] = { c, a, b };
	EXPECT_EQ( uf::gi::lightsHash( one, 3 ), uf::gi::lightsHash( other, 3 ) );
	// and not the same when one of them is not
	pod::Light moved = b; moved.position.x += 0.01f;
	const pod::Light changed[] = { a, moved, c };
	EXPECT_TRUE( uf::gi::lightsHash( one, 3 ) != uf::gi::lightsHash( changed, 3 ) );
	pod::Light dimmer = b; dimmer.intensity = 3;
	const pod::Light dimmed[] = { a, dimmer, c };
	EXPECT_TRUE( uf::gi::lightsHash( one, 3 ) != uf::gi::lightsHash( dimmed, 3 ) );
	// fewer of them is not the same, nor is the same one twice
	EXPECT_TRUE( uf::gi::lightsHash( one, 3 ) != uf::gi::lightsHash( one, 2 ) );
	const pod::Light twice[] = { a, b, b };
	EXPECT_TRUE( uf::gi::lightsHash( one, 3 ) != uf::gi::lightsHash( twice, 3 ) );
})

TEST(GiStatic_TheLightsDoNotSayWhereTheirShadowMapsAreButThatTheyHaveOne, {
	pod::Light a = someLight( 1 ), b = someLight( 2 );
	a.indexMap = 7; b.indexMap = 9;
	const pod::Light shadowed[] = { a, b };
	// (where a shadow map is in the shader's arrays follows the order of the lights, which follows the eye)
	a.indexMap = 12; b.indexMap = 3;
	const pod::Light elsewhere[] = { a, b };
	EXPECT_EQ( uf::gi::lightsHash( shadowed, 2 ), uf::gi::lightsHash( elsewhere, 2 ) );
	// (nor are the matrices of the maps: a sun's cascades follow the eye by texels)
	a.view(0,3) += 0.5f; b.projection(1,1) *= 2.0f;
	const pod::Light followed[] = { a, b };
	EXPECT_EQ( uf::gi::lightsHash( shadowed, 2 ), uf::gi::lightsHash( followed, 2 ) );
	// (that a light has a map or has not is what lights)
	a.indexMap = -1;
	const pod::Light unshadowed[] = { a, b };
	EXPECT_TRUE( uf::gi::lightsHash( shadowed, 2 ) != uf::gi::lightsHash( unshadowed, 2 ) );
})

TEST(GiStatic_TheShapesOfTheBodiesAreTheSameWhateverOrderTheyComeIn, {
	pod::Vector4f center[3], extent[3], rotation[3], albedo[3];
	for ( int i = 0; i < 3; ++i ) { center[i] = { float( i ), 1, 2, 2 }; extent[i] = { 0.5f, 0.5f, 0.5f, 1 }; rotation[i] = { 0, 0, 0, 1 }; albedo[i] = { 0.5f, 0.5f, 0.5f, 1 }; }
	pod::Vector4f center2[3] = { center[2], center[0], center[1] }, extent2[3] = { extent[2], extent[0], extent[1] }, rotation2[3] = { rotation[2], rotation[0], rotation[1] }, albedo2[3] = { albedo[2], albedo[0], albedo[1] };
	EXPECT_EQ( uf::gi::proxiesHash( center, extent, rotation, albedo, 3 ), uf::gi::proxiesHash( center2, extent2, rotation2, albedo2, 3 ) );
	center[1].x += 0.01f;
	EXPECT_TRUE( uf::gi::proxiesHash( center, extent, rotation, albedo, 3 ) != uf::gi::proxiesHash( center2, extent2, rotation2, albedo2, 3 ) );
	EXPECT_TRUE( uf::gi::proxiesHash( center, extent, rotation, albedo, 3 ) != uf::gi::proxiesHash( center, extent, rotation, albedo, 2 ) );
})

TEST(GiStatic_TheMasksAreForTheLightsThatDoNotMove, {
	pod::Light a = someLight( 1 ), b = someLight( 2 ), c = someLight( 3 );
	a.type = 1; b.type = 2; c.type = 1;
	const pod::Light one[] = { a, b, c };
	const uint32_t epoch = uf::gi::lightEpoch( one, 3 );
	EXPECT_TRUE( epoch != 0 );
	EXPECT_EQ( uf::gi::lightEpoch( one, 3 ), epoch );
	// a light that is not where it was is another epoch, so is one that is in another place of the buffer, and one that went
	pod::Light moved = b; moved.position.x += 0.01f;
	const pod::Light movedAll[] = { a, moved, c };
	EXPECT_TRUE( uf::gi::lightEpoch( movedAll, 3 ) != epoch );
	const pod::Light swapped[] = { b, a, c };
	EXPECT_TRUE( uf::gi::lightEpoch( swapped, 3 ) != epoch );
	EXPECT_TRUE( uf::gi::lightEpoch( one, 2 ) != epoch );
	// what does not change what can be seen does not: how bright it is, the maps it has
	pod::Light dimmer = b; dimmer.intensity = 0; dimmer.indexMap = 7;
	const pod::Light dimmed[] = { a, dimmer, c };
	EXPECT_EQ( uf::gi::lightEpoch( dimmed, 3 ), epoch );
	// a light that moves (a negative type) is a candidate wherever it is, and a sun is one whichever way it turns
	pod::Light dynamic = b; dynamic.type = -2;
	pod::Light sun = c; sun.type = 4;
	const pod::Light withDynamic[] = { a, dynamic, sun }, withDynamicMoved[] = { a, [&]{ pod::Light d = dynamic; d.position.y += 5; return d; }(), sun };
	EXPECT_EQ( uf::gi::lightEpoch( withDynamic, 3 ), uf::gi::lightEpoch( withDynamicMoved, 3 ) );
	pod::Light turned = sun; turned.direction.x += 0.3f;
	const pod::Light withSunTurned[] = { a, dynamic, turned };
	EXPECT_EQ( uf::gi::lightEpoch( withDynamic, 3 ), uf::gi::lightEpoch( withSunTurned, 3 ) );
	EXPECT_TRUE( uf::gi::lightEpoch( nullptr, 0 ) != 0 );
})

TEST(GiStatic_TheMasksHaveRoomForTheLightsTheSceneHasAndMoreWhenItGetsThem, {
	const uint32_t most = uf::gi::lightWordsMax();
	uint32_t before = 0;
	for ( size_t lights = 0; lights <= 300; ++lights ) {
		const uint32_t words = uf::gi::lightWordsFor( lights );
		EXPECT_TRUE( words >= 1 && words <= most );
		EXPECT_TRUE( size_t( words ) * 32 >= std::min<size_t>( lights, size_t( most ) * 32 ) ); // (room for every light that the cap lets in)
		EXPECT_TRUE( words == most || ( words & ( words - 1 ) ) == 0 ); // (a power of two, so that a scene that gets lights one at a time makes the buffer again a few times and not for each)
		EXPECT_TRUE( words >= before ); // (more lights are never fewer words)
		before = words;
	}
	EXPECT_EQ( uf::gi::lightWordsFor( 1 ), uint32_t( 1 ) );
	EXPECT_EQ( uf::gi::lightWordsFor( 32 ), uint32_t( 1 ) );
	if ( most >= 2 ) { EXPECT_EQ( uf::gi::lightWordsFor( 33 ), uint32_t( 2 ) ); EXPECT_EQ( uf::gi::lightWordsFor( 64 ), uint32_t( 2 ) ); }
	if ( most >= 4 ) EXPECT_EQ( uf::gi::lightWordsFor( 65 ), uint32_t( 4 ) );
	EXPECT_EQ( uf::gi::lightWordsFor( 100000 ), most );
	// the masks of 1000 bricks are 6.1 MB with 2 words, 10.2 with 4 and 18.4 with 8: they grow to the lights, never shrink, and stop at what a buffer holds
	const uint64_t big = 1ull << 30;
	EXPECT_EQ( uf::gi::lightWordsToGrow( 2, 1000, 1, big ), uint32_t( 2 ) );
	EXPECT_EQ( uf::gi::lightWordsToGrow( 2, 1000, 2, big ), uint32_t( 2 ) );
	EXPECT_EQ( uf::gi::lightWordsToGrow( 2, 1000, 4, big ), uint32_t( 4 ) );
	EXPECT_EQ( uf::gi::lightWordsToGrow( 2, 1000, 8, 12000000 ), uint32_t( 4 ) );
	EXPECT_EQ( uf::gi::lightWordsToGrow( 2, 1000, 8, 7000000 ), uint32_t( 2 ) );
	EXPECT_EQ( uf::gi::lightWordsToGrow( 2, 1000, 8, 1000 ), uint32_t( 2 ) );
})

TEST(GiStatic_TheMasksAreNotMadeForLightsThatKeepChanging, {
	uf::gi::LightEpochGuard guard;
	// the lights are what they are: the masks are for them
	for ( int i = 0; i < 5; ++i ) EXPECT_EQ( guard.update( 11 ), 11u );
	// one change is made for (a light that was turned on or moved once)
	EXPECT_EQ( guard.update( 12 ), 12u );
	for ( int i = 0; i < 10; ++i ) EXPECT_EQ( guard.update( 12 ), 12u );
	// a light that keeps moving: after the third change in a short while there are none, whatever the epoch is
	EXPECT_EQ( guard.update( 13 ), 13u );
	EXPECT_EQ( guard.update( 14 ), 0u );
	for ( uint32_t e = 15; e < 40; ++e ) EXPECT_EQ( guard.update( e ), 0u );
	// and when it stops, for a while, they are made again
	for ( int i = 0; i < 120; ++i ) EXPECT_EQ( guard.update( 40 ), 0u );
	EXPECT_EQ( guard.update( 40 ), 40u );
})
#endif
