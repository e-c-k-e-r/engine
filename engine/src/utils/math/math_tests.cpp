#include <uf/utils/math/matrix.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/quaternion.h>
#include <uf/utils/tests/tests.h>

// a matrix over a list of vertices, weighted into what is there, is what each vertex's own multiply gives (`test Math`)
TEST(Math_ATransformWeightedIsEachVertexsMultiplyWeighted, {
	const pod::Matrix4f matrix = uf::matrix::multiply( uf::matrix::translate( uf::matrix::identity(), pod::Vector3f{ 1, -2, 3 } ), uf::quaternion::matrix( uf::quaternion::axisAngle( pod::Vector3f{ 0, 1, 0 }, 0.7f ) ) );
	const pod::Vector3f positions[4] = { { 1, 2, 3 }, { -4, 0.5f, 2 }, { 0, 0, 0 }, { 10, -3, 7 } };
	const uint32_t vertices[3] = { 3, 0, 1 };
	const float weights[3] = { 0.25f, 1.0f, 0.5f };
	pod::Vector3f out[4] = { { 1, 1, 1 }, {}, {}, {} };
	uf::matrix::transformWeighted( matrix, positions, vertices, weights, 3, out );
	for ( size_t i = 0; i < 3; ++i ) {
		const auto v = vertices[i];
		const pod::Vector3f expected = ( v == 0 ? pod::Vector3f{ 1, 1, 1 } : pod::Vector3f{} ) + uf::matrix::multiply( matrix, positions[v], 1.0f ) * weights[i];
		EXPECT_NEAR( out[v].x, expected.x, 1.0e-4f ); EXPECT_NEAR( out[v].y, expected.y, 1.0e-4f ); EXPECT_NEAR( out[v].z, expected.z, 1.0e-4f );
	}
	EXPECT_NEAR( out[2].x, 0.0f, 1.0e-6f ); // (what is not listed is not touched)
})
