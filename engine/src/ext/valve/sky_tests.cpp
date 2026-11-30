// How a Source map's skybox becomes the sky (`test Sky`)
#if UF_USE_VALVE
#include <uf/ext/valve/sky.h>
#include <uf/utils/tests/tests.h>

TEST(Sky_TheAxesAreTheFacesAsSourceNamesThem, {
	float s = 9, t = 9;
	// (where the cube map loader puts the faces of a map's cube maps, see skyFaceOf: the faces are `ft bk lf rt up dn`, 0 to 5; the engine's z is the Source map's x)
	EXPECT_EQ( ext::valve::skyFaceOf( { 0, 0, 1 }, s, t ), (size_t) 3 ); EXPECT_FLOAT_EQ( s, 0.0f ); EXPECT_FLOAT_EQ( t, 0.0f );
	EXPECT_EQ( ext::valve::skyFaceOf( { 0, 0, -1 }, s, t ), (size_t) 2 );
	EXPECT_EQ( ext::valve::skyFaceOf( { -1, 0, 0 }, s, t ), (size_t) 0 );
	EXPECT_EQ( ext::valve::skyFaceOf( { 1, 0, 0 }, s, t ), (size_t) 1 );
	EXPECT_EQ( ext::valve::skyFaceOf( { 0, 1, 0 }, s, t ), (size_t) 4 );
	EXPECT_EQ( ext::valve::skyFaceOf( { 0, -1, 0 }, s, t ), (size_t) 5 );
	// (a ray above the horizon is in the top half of the picture)
	EXPECT_EQ( ext::valve::skyFaceOf( { 0.5f, 0.5f, 1 }, s, t ), (size_t) 3 );
	EXPECT_FLOAT_EQ( t, -0.5f );
})

TEST(Sky_AMarkOnAFaceIsWhereTheCubeMapHasIt, {
	constexpr uint32_t W = 8;
	uf::stl::vector<uint8_t> grey[6];
	for ( auto& g : grey ) g.assign( W * W * 4, 40 );
	// a red texel on the `ft` picture (Source's +y, the engine's -x), right of the middle (s 0.75) and on the horizon: the ray (-1, 0, -0.75), which is on the -x layer (1) of the cube map, left of the middle
	// of it (u 0.125) and on the middle line
	grey[0][( 4 * W + 7 ) * 4 + 0] = 255; grey[0][( 4 * W + 7 ) * 4 + 1] = 0; grey[0][( 4 * W + 7 ) * 4 + 2] = 0;
	ext::valve::SkyFace faces[6];
	for ( size_t i = 0; i < 6; ++i ) faces[i] = { grey[i].data(), W, W };
	uf::stl::vector<uint8_t> cube;
	EXPECT_TRUE( ext::valve::skyToCube( faces, W, cube ) );
	EXPECT_EQ( cube.size(), (size_t) ( W * W * 6 * 4 ) );
	// the redder texel of the -x layer (1), where it is
	size_t bestX = 0, bestY = 0; int best = -1;
	for ( uint32_t j = 0; j < W; ++j ) for ( uint32_t i = 0; i < W; ++i ) {
		const uint8_t* p = &cube[( ( 1 * W + j ) * W + i ) * 4];
		if ( (int) p[0] - (int) p[1] > best ) { best = (int) p[0] - (int) p[1]; bestX = i; bestY = j; }
	}
	EXPECT_TRUE( best > 20 );
	EXPECT_TRUE( bestX <= 1 ); // (the left side)
	EXPECT_TRUE( bestY == 3 || bestY == 4 ); // (the middle)
	// and no other layer has it
	for ( size_t layer = 0; layer < 6; ++layer ) {
		if ( layer == 1 ) continue;
		for ( uint32_t k = 0; k < W * W; ++k ) EXPECT_TRUE( (int) cube[( layer * W * W + k ) * 4 + 0] - (int) cube[( layer * W * W + k ) * 4 + 1] < 10 );
	}
	// no pictures, no cube
	faces[2].pixels = NULL;
	EXPECT_FALSE( ext::valve::skyToCube( faces, W, cube ) );
})

TEST(Sky_AnHdrPictureIsHeldBetweenBlackAndWhite, {
	// (16 bit floats: 0, 0.5, 1, 4 and -1)
	const uint16_t texel[8] = { 0x0000, 0x3800, 0x3C00, 0x3C00, 0x4400, 0xBC00, 0x3800, 0x3C00 };
	uf::stl::vector<uint8_t> out;
	ext::valve::skyNarrow( texel, 2, out );
	EXPECT_EQ( out.size(), (size_t) 8 );
	EXPECT_EQ( (int) out[0], 0 ); EXPECT_EQ( (int) out[1], 128 ); EXPECT_EQ( (int) out[2], 255 ); EXPECT_EQ( (int) out[3], 255 );
	EXPECT_EQ( (int) out[4], 255 ); EXPECT_EQ( (int) out[5], 0 ); EXPECT_EQ( (int) out[6], 128 );
})

TEST(Sky_APaintedSkyIsAGradientFromTheHorizonWithASunWhereItIs, {
	constexpr uint32_t W = 16;
	uf::stl::vector<uint8_t> cube;
	// (top blue, bottom white; the sun a red disc of 30 degrees toward Source's +x: the engine's +z)
	ext::valve::skyPaint( W, { 0, 0, 1 }, { 1, 1, 1 }, 1.0f, { 1, 0, 0 }, 30.0f, { 1, 0, 0 }, cube );
	EXPECT_EQ( cube.size(), (size_t) ( W * W * 6 * 4 ) );
	auto at = [&]( size_t layer, uint32_t i, uint32_t j ) { return &cube[( ( layer * W + j ) * W + i ) * 4]; };
	// overhead (the +y layer, the middle): the top colour; below (the -y layer): the bottom one
	EXPECT_TRUE( at( 2, 8, 8 )[0] < 40 && at( 2, 8, 8 )[2] > 200 );
	EXPECT_TRUE( at( 3, 8, 8 )[0] > 200 && at( 3, 8, 8 )[1] > 200 );
	// the horizon of a side layer (the -x one, which is Source's +y, away from the sun): the bottom colour at its middle line, going to blue above
	EXPECT_TRUE( at( 1, 8, 8 )[0] > 150 );
	EXPECT_TRUE( at( 1, 8, 0 )[0] < at( 1, 8, 8 )[0] );
	// the sun: the middle of the +z layer is red, the middle of the -z one is not
	EXPECT_TRUE( at( 4, 8, 8 )[0] > 200 && at( 4, 8, 8 )[1] < 40 );
	EXPECT_TRUE( at( 5, 8, 8 )[1] > 150 );
})
#endif
