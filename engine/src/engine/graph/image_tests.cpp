// What happens to an image of the scene's storage when a graph brings one of the same name (`test Image`)
#include <uf/engine/graph/graph.h>
#include <uf/utils/tests/tests.h>

#if UF_USE_VULKAN
TEST(Image_AnImageThatOneOfTheSameNameReplacesIsFreed, {
	if ( !uf::renderer::device.logicalDevice ) return; // (no GPU to make an image on)

	pod::Graph::Storage target, incoming;
	uint8_t pixels[4 * 4 * 4] = {};
	for ( const char* name : { "replaced", "shared", "alone" } ) {
		target.images[name].handle.fromBuffers( pixels, sizeof(pixels), uf::renderer::enums::Format::R8G8B8A8_UNORM, 4, 4, 1, 1 );
		EXPECT_TRUE( target.images[name].handle.generated() );
	}
	incoming.images["replaced"];                                      // (what a graph that is loaded has of it: no image yet)
	incoming.images["shared"].handle = target.images["shared"].handle; // (the very same image: nothing is replaced)
	incoming.images["new"];                                           // (not in the target)

	EXPECT_EQ( uf::graph::releaseReplacedImages( target, incoming ), (size_t) 1 );
	EXPECT_FALSE( target.images["replaced"].handle.generated() ); // (the slot is empty for the one that comes in)
	EXPECT_TRUE( target.images["shared"].handle.generated() );
	EXPECT_TRUE( target.images["alone"].handle.generated() );
	EXPECT_EQ( uf::graph::releaseReplacedImages( target, incoming ), (size_t) 0 ); // (once)

	target.images["shared"].handle.destroy( true ); // (the incoming one is a copy of it)
	target.images["alone"].handle.destroy( true );
})

TEST(Image_AnImageOfTheSamePixelsIsTheOneThatIsThereForBoth, {
	if ( !uf::renderer::device.logicalDevice ) return;

	pod::Graph::Storage target, incoming;
	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 7 ), other( 4 * 4 * 4, 9 );
	for ( const char* name : { "same", "different" } ) {
		target.images[name].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
		target.images[name].handle.fromBuffers( pixels.data(), pixels.size(), uf::renderer::enums::Format::R8G8B8A8_UNORM, 4, 4, 1, 1 );
	}
	incoming.images["same"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );      // (a model that is in the scene twice)
	incoming.images["different"].data.loadFromBuffer( other, { 4, 4 }, 8, 4 ); // (another picture of that name)

	size_t shared = 0;
	EXPECT_EQ( uf::graph::releaseReplacedImages( target, incoming, &shared ), (size_t) 1 ); // the different one is freed...
	EXPECT_EQ( shared, (size_t) 1 );                                                         // ...and the same one is not made again
	EXPECT_TRUE( incoming.images["same"].handle.generated() );
	EXPECT_TRUE( incoming.images["same"].handle.image == target.images["same"].handle.image );
	EXPECT_FALSE( incoming.images["different"].handle.generated() );
	EXPECT_FALSE( target.images["different"].handle.generated() );

	target.images["same"].handle.destroy( true ); // (the incoming one is a copy of it)
})
#endif
