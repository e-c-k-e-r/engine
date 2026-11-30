// How a Source light falls off (`test Falloff`)
#if UF_USE_VALVE
#include <uf/ext/valve/falloff.h>
#include <uf/utils/tests/tests.h>
#include <cmath>

TEST(Falloff_TheEditorsDefaultIsTheEnginesOwn, {
	// (quadratic only, whether it is said or not: what the engine's falloff was made to be for those)
	EXPECT_FALSE( ext::valve::lightFalloff( 0, 0, 1, 0, 0 ).keyed );
	EXPECT_FALSE( ext::valve::lightFalloff( 0, 0, 0, 0, 0 ).keyed );
})

TEST(Falloff_TheBrightnessIsTheOneAtAHundredUnits, {
	// (a light that is linear only, 1 / (0.01 d): its brightness is the one it has at 100 units, so what it has at 0 is that times 1 + ... = the scale)
	const auto linear = ext::valve::lightFalloff( 0, 1, 0, 0, 0 );
	EXPECT_TRUE( linear.keyed );
	EXPECT_FLOAT_EQ( linear.scale, 100.0f );
	EXPECT_FLOAT_EQ( linear.scale / ( linear.constant + linear.linear * 100.0f + linear.quadratic * 10000.0f ), 1.0f ); // (1 at 100 units)
	const auto mixed = ext::valve::lightFalloff( 1, 0.5f, 0.001f, 0, 0 );
	EXPECT_FLOAT_EQ( mixed.scale / ( mixed.constant + mixed.linear * 100.0f + mixed.quadratic * 10000.0f ), 1.0f );
})

TEST(Falloff_TheDistancesGiveHalfAndNearlyNothing, {
	const auto falloff = ext::valve::lightFalloff( 0, 0, 0, 100, 400 );
	EXPECT_TRUE( falloff.keyed );
	auto at = [&]( const ext::valve::LightFalloff& f, float d ) { return 1.0f / ( f.constant + f.linear * d + f.quadratic * d * d ); };
	// (exactly half at the fifty percent distance, whatever the zero is; going down from there and from the start: the solution is kept from being one that does not)
	EXPECT_TRUE( std::abs( at( falloff, 100 ) - 0.5f ) < 0.001f );
	EXPECT_TRUE( at( falloff, 0 ) >= at( falloff, 50 ) && at( falloff, 50 ) > at( falloff, 100 ) && at( falloff, 100 ) > at( falloff, 400 ) && at( falloff, 400 ) > 0.0f );
	// (a zero that is not past the fifty is twice it: the same light)
	const auto fixed = ext::valve::lightFalloff( 0, 0, 0, 100, 50 );
	const auto twice = ext::valve::lightFalloff( 0, 0, 0, 100, 200 );
	EXPECT_FLOAT_EQ( fixed.quadratic, twice.quadratic ); EXPECT_FLOAT_EQ( fixed.constant, twice.constant );
})

TEST(Falloff_TheRangeIsWhereItIsUnderTheCutoff, {
	const auto falloff = ext::valve::lightFalloff( 0, 0, 0, 100, 400 );
	const float range = ext::valve::lightRange( falloff, 1.0f / 256.0f, 10000.0f );
	EXPECT_TRUE( range > 100.0f && range < 10000.0f );
	EXPECT_TRUE( std::abs( 1.0f / ( falloff.constant + falloff.linear * range + falloff.quadratic * range * range ) - 1.0f / 256.0f ) < 0.0005f );
	EXPECT_FLOAT_EQ( ext::valve::lightRange( ext::valve::lightFalloff( 1, 0, 0, 0, 0 ), 0.5f, 5000.0f ), 5000.0f ); // (constant only: no range)
})
#endif
