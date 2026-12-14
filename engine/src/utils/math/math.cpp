#include <uf/utils/math/math.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/math/matrix.h>

uint16_t uf::math::quantizeShort( float v ) {
	union { float f; uint32_t ui; } u = {v};
	uint32_t ui = u.ui;
	int s = (ui >> 16) & 0x8000;
	int em = ui & 0x7fffffff;
	int h = (em - (112 << 23) + (1 << 12)) >> 13;
	h = (em < (113 << 23)) ? 0 : h;
	h = (em >= (143 << 23)) ? 0x7c00 : h;
	h = (em > (255 << 23)) ? 0x7e00 : h;
	return (uint16_t)(s | h);
}
float uf::math::unquantize( uint16_t v ) {
	return v;
}

uf::stl::vector<pod::Vector3f> uf::math::fibonacciSphere( int num ) {
	uf::stl::vector<pod::Vector3f> points;
	points.reserve( num );

	const float goldenAngle = M_PI * ( 3.0f - std::sqrt( 5.0f ) );
	for ( auto i = 0; i < num; ++i ) {
		float y = 1.0f - ( i / float( num - 1 ) ) * 2.0f;
		float radius = std::sqrt( 1.0f - y * y );
		float theta = goldenAngle * i;

		points.emplace_back( pod::Vector3f{
			.x = std::cos( theta ) * radius,
			.y = y,
			.z = std::sin( theta ) * radius,
		});
	}

	return points;
}

void uf::matrix::transformWeighted( const pod::Matrix4t<float>& matrix, const pod::Vector3t<float>* positions, const uint32_t* vertices, const float* weights, size_t count, pod::Vector3t<float>* out, float w ) {
#if UF_ENV_DREAMCAST
	MATH_Load_XMTRX( (ALL_FLOATS_STRUCT*) &matrix[0] );
	for ( size_t i = 0; i < count; ++i ) {
		const auto& p = positions[vertices[i]];
		const RETURN_VECTOR_STRUCT r = MATH_Matrix_Transform( p.x, p.y, p.z, w );
		auto& o = out[vertices[i]];
		const float k = weights[i];
		o.x += r.z1 * k; o.y += r.z2 * k; o.z += r.z3 * k;
	}
#elif UF_USE_SIMD
	const uf::simd::matrix_value<float> m = matrix;
	for ( size_t i = 0; i < count; ++i ) {
		const auto& p = positions[vertices[i]];
		const pod::Vector4t<float> r = uf::simd::matMult( m, uf::simd::vector<float>( p.x, p.y, p.z, w ) );
		auto& o = out[vertices[i]];
		const float k = weights[i];
		o.x += r.x * k; o.y += r.y * k; o.z += r.z * k;
	}
#else
	for ( size_t i = 0; i < count; ++i ) {
		const auto& p = positions[vertices[i]];
		auto& o = out[vertices[i]];
		const float k = weights[i];
		o.x += ( p.x * matrix(0,0) + p.y * matrix(0,1) + p.z * matrix(0,2) + matrix(0,3) * w ) * k;
		o.y += ( p.x * matrix(1,0) + p.y * matrix(1,1) + p.z * matrix(1,2) + matrix(1,3) * w ) * k;
		o.z += ( p.x * matrix(2,0) + p.y * matrix(2,1) + p.z * matrix(2,2) + matrix(2,3) * w ) * k;
	}
#endif
}
