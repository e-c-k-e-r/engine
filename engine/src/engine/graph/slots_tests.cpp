// What a material's texture is of (`test GraphPlace`)
#include <uf/engine/graph/graph.h>
#include <uf/engine/graph/residency.h>
#include <uf/utils/tests/tests.h>
#include "graph_internal.h"
#include <uf/engine/object/object.h>
#include <deque>

TEST(GraphPlace_ATexturePlaceIsOfTheImageAtTheSlotOfItsTexture, {
	pod::Graph::Storage storage;
	const auto flat = uf::renderer::enums::Image::VIEW_TYPE_2D, cube = uf::renderer::enums::Image::VIEW_TYPE_CUBE;
	storage.images["a"].handle.viewType = flat;
	storage.images["b"].handle.viewType = cube;
	storage.images["c"].handle.viewType = flat;
	storage.images["d"].handle.viewType = cube;
	storage.images["e"].handle.viewType = flat;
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
	hole.handle.viewType = flat;
	storage.images.erase( "c", hole );
	slots = uf::graph::textureSlots( storage );
	EXPECT_TRUE( uf::graph::imageOf( storage, slots, 4, false ).empty() );
	EXPECT_EQ( uf::graph::imageOf( storage, slots, 0, false ), uf::stl::string( "e" ) );
})

// rebound graphic gets its sets written again once per tick (`test GraphSets`)
TEST(GraphSets_AGraphicBoundAgainIsGivenToTheNextTickOnce, {
	pod::Graph graph;
	graph.name = "scene://sets/graph.json";
	graph.storage = new pod::Graph::Storage();
	auto& storage = uf::graph::getStorage( graph );
	auto& layout = graphdetail::layoutOf( storage );
	pod::Node a, b, gone;
	a.object = 3; b.object = 7; gone.object = uf::graph::OBJECT_GIVEN_BACK;
	graphdetail::rewriteSets( graph, a );
	graphdetail::rewriteSets( graph, a );
	graphdetail::rewriteSets( graph, b );
	graphdetail::rewriteSets( graph, gone );
	EXPECT_EQ( layout.rewrite.size(), size_t(2) );
	EXPECT_TRUE( layout.rewrite.count( 3 ) == 1 && layout.rewrite.count( 7 ) == 1 );
	// the tick takes them, and an entity that is not in the storage is none to write
	graphdetail::rewriteSets( storage );
	EXPECT_TRUE( layout.rewrite.empty() );
})

#if UF_USE_VULKAN
TEST(GraphSets_AGraphicWhoseShaderHoldsABufferThatWasMadeAgainIsGivenTheNewOne, {
	pod::Graph::Storage storage;
	std::deque<uf::Object> entities;
	auto& owner = entities.emplace_back();
	storage.entities["o"] = &owner;
	auto& graphic = owner.addComponent<uf::renderer::Graphic>();
	auto& shader = graphic.material.shaders.emplace_back();
	storage.buffers.instance.buffer = (VkBuffer) uintptr_t( 0x10 );
	shader.aliasBuffer( "instance", storage.buffers.instance );
	shader.aliasBuffer( "indirect", storage.buffers.drawCommands );
	// the first look is of every graphic: nothing changed for this one
	EXPECT_FALSE( graphdetail::rebindBuffers( storage ) );
	EXPECT_TRUE( shader.metadata.aliases.buffers.front().fallback.buffer == storage.buffers.instance.buffer );
	// nothing changed since: nothing is looked at
	EXPECT_FALSE( graphdetail::rebindBuffers( storage ) );
	storage.buffers.instance.buffer = (VkBuffer) uintptr_t( 0x20 );
	storage.buffers.drawCommands.buffer = (VkBuffer) uintptr_t( 0x30 );
	EXPECT_TRUE( graphdetail::rebindBuffers( storage ) );
	EXPECT_TRUE( shader.metadata.aliases.buffers.front().fallback.buffer == (VkBuffer) uintptr_t( 0x20 ) );
	EXPECT_TRUE( shader.metadata.aliases.buffers.back().fallback.buffer != (VkBuffer) uintptr_t( 0x30 ) );
	EXPECT_FALSE( graphdetail::rebindBuffers( storage ) );
	owner.deleteComponent<uf::renderer::Graphic>();
})
#endif
