// What a Source material's environment map makes of a PBR one (`test Envmap`)
#if UF_USE_VALVE
#include <uf/ext/valve/envmap.h>
#include <uf/utils/tests/tests.h>

TEST(Envmap_TheTintIsTheMeanOfTheNumbers, {
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "[.25 .25 .25]" ), 0.25f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "[0.5 0.25 0]" ), 0.25f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "0.4" ), 0.4f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "{51 51 51}" ), 0.2f ); // (of 255)
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "[4 4 4]" ), 1.0f ); // (over 1 is held there)
})

TEST(Envmap_NothingToReadIsSourcesDefault, {
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "" ), 1.0f );
	EXPECT_FLOAT_EQ( ext::valve::envmapTint( "env_cubemap" ), 1.0f );
})

TEST(Envmap_AMaterialIsGlossierAndMoreMetallicAndNeverLess, {
	// (car paint: a tint of 0.25 and a metallic of 2 for each of it is half metal, and a roughness of 0.35)
	auto car = ext::valve::envmapMaterial( 0.25f, 0.35f, 2.0f, 1.0f, 0.0f );
	EXPECT_FLOAT_EQ( car.roughness, 0.35f ); EXPECT_FLOAT_EQ( car.metallic, 0.5f );
	// (what was glossier, or more metallic, is kept: a material that says so in its own words is not made less of it)
	auto mirror = ext::valve::envmapMaterial( 0.25f, 0.35f, 2.0f, 0.05f, 0.9f );
	EXPECT_FLOAT_EQ( mirror.roughness, 0.05f ); EXPECT_FLOAT_EQ( mirror.metallic, 0.9f );
	// (a tint that is all of it is metal, and no more than that)
	EXPECT_FLOAT_EQ( ext::valve::envmapMaterial( 1.0f, 0.35f, 2.0f, 1.0f, 0.0f ).metallic, 1.0f );
	EXPECT_FLOAT_EQ( ext::valve::envmapMaterial( 0.0f, 0.35f, 2.0f, 1.0f, 0.0f ).metallic, 0.0f );
})
#endif
