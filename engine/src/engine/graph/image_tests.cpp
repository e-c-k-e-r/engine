#include <uf/engine/graph/graph.h>
#include <uf/utils/tests/tests.h>

TEST(Image_HalvingAnImageTakesTheMeanOfEachTwoByTwo, {
	pod::Image image;
	image.size = { 4, 2 }; image.channels = 1; image.bpp = 8;
	image.pixels = { 0, 4, 100, 100,  8, 12, 100, 104 };
	const auto half = uf::image::halve( image );
	EXPECT_EQ( half.size.x, 2u ); EXPECT_EQ( half.size.y, 1u );
	EXPECT_EQ( (int) half.pixels[0], 6 ); // 0 4 8 12
	EXPECT_EQ( (int) half.pixels[1], 101 ); // 100 100 100 104: 101
	image.size = { 3, 3 }; image.pixels = { 0, 0, 90, 0, 0, 90, 30, 30, 90 };
	const auto odd = uf::image::halve( image );
	EXPECT_EQ( odd.size.x, 1u ); EXPECT_EQ( odd.size.y, 1u );
	image.size = { 1, 4 };
	EXPECT_EQ( uf::image::halve( image ).size.x, 1u );
})

TEST(Image_AnImageThatOneOfTheSameNameReplacesIsFreed, {
	if ( !uf::renderer::backend ) return; // no renderer to make a texture with

	pod::Graph::Storage target, incoming;
	uf::Image image;
	image.loadFromBuffer( pod::Image::container_t( 4 * 4 * 4, 0 ), { 4, 4 }, 8, 4 );
	for ( const char* name : { "replaced", "shared", "alone" } ) {
		target.images[name].texture = uf::renderer::createTexture( image, uf::renderer::TextureDesc{} );
		EXPECT_TRUE( target.images[name].texture != 0 );
	}
	incoming.images["replaced"];
	incoming.images["shared"].texture = target.images["shared"].texture; // the very same texture: nothing is replaced
	incoming.images["new"]; // not in the target

	EXPECT_EQ( uf::graph::releaseReplacedImages( target, incoming ), (size_t) 1 );
	EXPECT_TRUE( target.images["replaced"].texture == 0 );
	EXPECT_TRUE( target.images["shared"].texture != 0 );
	EXPECT_TRUE( target.images["alone"].texture != 0 );
	EXPECT_EQ( uf::graph::releaseReplacedImages( target, incoming ), (size_t) 0 ); // once

	uf::renderer::destroyTexture( target.images["shared"].texture ); // the incoming one is the same
	uf::renderer::destroyTexture( target.images["alone"].texture );
})

TEST(Image_AnImageOfTheSamePixelsIsTheOneThatIsThereForBoth, {
	if ( !uf::renderer::backend ) return;

	pod::Graph::Storage target, incoming;
	uf::stl::vector<uint8_t> pixels( 4 * 4 * 4, 7 ), other( 4 * 4 * 4, 9 );
	for ( const char* name : { "same", "different" } ) {
		target.images[name].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 );
		target.images[name].texture = uf::renderer::createTexture( target.images[name].data, uf::renderer::TextureDesc{} );
	}
	incoming.images["same"].data.loadFromBuffer( pixels, { 4, 4 }, 8, 4 ); // a model that is in the scene twice
	incoming.images["different"].data.loadFromBuffer( other, { 4, 4 }, 8, 4 ); // another picture of that name

	size_t shared = 0;
	EXPECT_EQ( uf::graph::releaseReplacedImages( target, incoming, &shared ), (size_t) 1 ); // the different one is freed...
	EXPECT_EQ( shared, (size_t) 1 ); // ...and the same one is not made again
	EXPECT_TRUE( incoming.images["same"].texture != 0 );
	EXPECT_TRUE( incoming.images["same"].texture == target.images["same"].texture );
	EXPECT_TRUE( incoming.images["different"].texture == 0 );
	EXPECT_TRUE( target.images["different"].texture == 0 );

	uf::renderer::destroyTexture( target.images["same"].texture ); // the incoming one is the same
})
