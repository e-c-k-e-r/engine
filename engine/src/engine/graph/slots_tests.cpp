// What a material's texture is of (`test GraphPlace`)
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/tests/tests.h>
#include "graph_internal.h"
#include <uf/engine/object/object.h>
#include <deque>

TEST(GraphPlace_ATexturePlaceIsOfTheImageAtTheSlotOfItsTexture, {
	pod::Graph::Storage storage;
	const auto flat = uf::renderer::TextureKind::FLAT, cube = uf::renderer::TextureKind::CUBE;
	storage.images["a"].kind = flat;
	storage.images["b"].kind = cube;
	storage.images["c"].kind = flat;
	storage.images["d"].kind = cube;
	storage.images["e"].kind = flat;
	// textures in an order that is neither the images' nor the graph's
	storage.textures["te"].index = 2; // e is the third of the flat images
	storage.textures["tb"].index = 0; // b is the first of the cube maps
	storage.textures["td"].index = 1;
	storage.textures["ta"].index = 0;
	storage.textures["tc"].index = 1;
	auto slots = uf::graph::textureSlots( storage );
	EXPECT_EQ( slots.flat.size(), size_t(3) );
	EXPECT_EQ( slots.cube.size(), size_t(2) );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 0, false ), uf::stl::string( "e" ) );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 1, true ), uf::stl::string( "b" ) );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 2, true ), uf::stl::string( "d" ) );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 3, false ), uf::stl::string( "a" ) );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 4, false ), uf::stl::string( "c" ) );
	// what says none: no place, a place past the textures, a slot past the images
	storage.textures["tx"].index = 9;
	storage.textures["ty"].index = -1;
	slots = uf::graph::textureSlots( storage );
	EXPECT_TRUE( uf::graph::imageOf( storage, slots, -1, false ).empty() );
	EXPECT_TRUE( uf::graph::imageOf( storage, slots, 40, false ).empty() );
	EXPECT_TRUE( uf::graph::imageOf( storage, slots, 5, false ).empty() );
	EXPECT_TRUE( uf::graph::imageOf( storage, slots, 6, false ).empty() );
	// an image that was given back is a hole that keeps its slot: no image
	pod::ImageTexture hole;
	hole.kind = flat;
	storage.images.erase( "c", hole );
	slots = uf::graph::textureSlots( storage );
	EXPECT_TRUE( uf::graph::imageOf( storage, slots, 4, false ).empty() );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 0, false ), uf::stl::string( "e" ) );
})

