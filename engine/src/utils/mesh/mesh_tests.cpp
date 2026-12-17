#include <uf/utils/mesh/mesh.h>
#include <uf/utils/mesh/algorithms.h>
#include <uf/engine/graph/graph.h>
#include <uf/utils/tests/tests.h>
#include <cmath>

namespace {
	// a skinned mesh of `count` vertices: positions over tens of metres, UVs tiled past 1, STs in 0-1, four joints of 40 and weights summing to 1
	uf::Mesh skinnedOf( size_t count, uint32_t indexBase = 0 ) {
		uf::Mesh mesh;
		mesh.bind<uf::graph::mesh::Skinned, uint32_t>();
		uf::stl::vector<uf::graph::mesh::Skinned> vertices( count );
		for ( size_t i = 0; i < count; ++i ) {
			auto& v = vertices[i];
			const float t = (float) i / (float) count;
			v.position = { -50.0f + 120.0f * t, std::sin( t * 9.0f ) * 7.0f, 3.0f + std::cos( t * 5.0f ) * 20.0f };
			v.uv = { -3.0f + 15.0f * t, std::fmod( t * 37.0f, 9.0f ) };
			v.st = { t, 1.0f - t };
			v.normal = { 0, 1, 0 };
			v.joints = { (uint16_t) ( i % 40 ), (uint16_t) ( ( i * 7 ) % 40 ), (uint16_t) ( ( i * 13 ) % 40 ), 39 };
			const float a = 0.1f + 0.8f * t, b = ( 1.0f - a ) * 0.7f;
			v.weights = { a, b, ( 1.0f - a - b ) * 0.5f, ( 1.0f - a - b ) * 0.5f };
		}
		mesh.insertVertices<uf::graph::mesh::Skinned>( vertices );
		uf::stl::vector<uint32_t> indices;
		for ( size_t i = 0; i + 2 < count; ++i ) { indices.emplace_back( indexBase + (uint32_t) i ); indices.emplace_back( indexBase + (uint32_t) i + 1 ); indices.emplace_back( indexBase + (uint32_t) i + 2 ); }
		mesh.insertIndices<uint32_t>( indices );
		mesh.updateDescriptor();
		return mesh;
	}
}

// a minified mesh keeps what draws it (positions, UVs, STs as 16-bit integers over their range, a skin's joints and weights as bytes, 16-bit indices) and
// reads back as it was, to half a step of its range
TEST(Mesh_MinifiedReadsBackAsItWasToHalfAStep, {
	const uf::Mesh whole = skinnedOf( 500 );
	uf::Mesh minified = whole.copy();
	minified.minify();
	EXPECT_EQ( minified.buffer_views.size(), (size_t) 1 );
	if ( minified.buffer_views.size() != 1 || whole.buffer_views.size() != 1 ) return;
	const auto& from = whole.buffer_views.front();
	const auto& to = minified.buffer_views.front();
	EXPECT_FALSE( to.has( "normal" ) );
	EXPECT_FALSE( to.has( "tangent" ) );
	EXPECT_EQ( to["position"].type(), uf::renderer::enums::Type::SHORT );
	EXPECT_TRUE( to["position"].attribute.descriptor.quantized() );
	EXPECT_EQ( to["uv"].type(), uf::renderer::enums::Type::SHORT );
	EXPECT_EQ( to["joints"].type(), uf::renderer::enums::Type::UBYTE );
	EXPECT_EQ( to["weights"].type(), uf::renderer::enums::Type::UBYTE );
	EXPECT_EQ( to["index"].stride(), sizeof( uint16_t ) );
	// (positions over 120 m: a step of 120 / 65534 m)
	const float positionStep = 120.0f / 65534.0f, uvStep = 15.0f / 65534.0f;
	for ( size_t i = 0; i < whole.vertex.count; ++i ) {
		const auto p = uf::mesh::fetchVertexAttribute<pod::Vector3f>( from, from["position"], i ), q = uf::mesh::fetchVertexAttribute<pod::Vector3f>( to, to["position"], i );
		EXPECT_NEAR( p.x, q.x, positionStep * 0.51f );
		EXPECT_NEAR( p.y, q.y, positionStep * 0.51f );
		EXPECT_NEAR( p.z, q.z, positionStep * 0.51f );
		const auto u = uf::mesh::fetchVertexAttribute<pod::Vector2f>( from, from["uv"], i ), w = uf::mesh::fetchVertexAttribute<pod::Vector2f>( to, to["uv"], i );
		EXPECT_NEAR( u.x, w.x, uvStep * 0.51f );
		EXPECT_NEAR( u.y, w.y, uvStep * 0.51f );
		const auto s = uf::mesh::fetchVertexAttribute<pod::Vector2f>( from, from["st"], i ), t = uf::mesh::fetchVertexAttribute<pod::Vector2f>( to, to["st"], i );
		EXPECT_NEAR( s.x, t.x, 1.0f / 65534.0f );
		const auto j = uf::mesh::fetchVertexAttribute<pod::Vector4us>( from, from["joints"], i ), k = uf::mesh::fetchVertexAttribute<pod::Vector4us>( to, to["joints"], i );
		for ( int c = 0; c < 4; ++c ) EXPECT_EQ( j[c], k[c] );
		const auto a = uf::mesh::fetchVertexAttribute<pod::Vector4f>( from, from["weights"], i ), b = uf::mesh::fetchVertexAttribute<pod::Vector4f>( to, to["weights"], i );
		float sum = 0;
		for ( int c = 0; c < 4; ++c ) { EXPECT_NEAR( a[c], b[c], 1.0f / 255.0f ); sum += b[c]; }
		EXPECT_NEAR( sum, 1.0f, 1.0e-5f );
	}
	for ( size_t t = 0; t < whole.index.count; ++t ) EXPECT_EQ( uf::mesh::fetchIndex( from, from["index"], t ), uf::mesh::fetchIndex( to, to["index"], t ) );
})

// indices past 16 bits stay 32-bit (all ones of 16 bits ends a strip)
TEST(Mesh_IndicesPastSixteenBitsStayWide, {
	uf::Mesh mesh = skinnedOf( 8, 0xFFFF - 4 );
	mesh.narrowIndices();
	EXPECT_EQ( mesh.index.attributes.front().descriptor.size, sizeof( uint32_t ) );
	uf::Mesh narrow = skinnedOf( 8, 0xFFFF - 10 );
	narrow.narrowIndices();
	EXPECT_EQ( narrow.index.attributes.front().descriptor.size, sizeof( uint16_t ) );
})

// a minified mesh that keeps its normals keeps them octahedral, in two bytes, within a couple of degrees
TEST(Mesh_MinifiedNormalsAreOctahedralToACoupleOfDegrees, {
	uf::Mesh whole = skinnedOf( 200 );
	auto& view = whole.buffer_views.front();
	auto* normals = (pod::Vector3f*) const_cast<void*>( view["normal"].data() );
	for ( size_t i = 0; i < whole.vertex.count; ++i ) {
		const float a = i * 0.731f, b = i * 0.377f;
		normals[i] = { std::cos( a ) * std::sin( b ), std::cos( b ), std::sin( a ) * std::sin( b ) };
	}
	uf::Mesh minified = whole.copy();
	minified.minify( { .normals = true } );
	const auto& from = whole.buffer_views.front();
	const auto& to = minified.buffer_views.front();
	EXPECT_TRUE( to.has( "normal" ) );
	if ( !to.has( "normal" ) ) return;
	EXPECT_EQ( to["normal"].attribute.descriptor.size, (size_t) 2 );
	for ( size_t i = 0; i < whole.vertex.count; ++i ) {
		const auto n = uf::mesh::fetchVertexAttribute<pod::Vector3f>( from, from["normal"], i ), m = uf::mesh::fetchVertexAttribute<pod::Vector3f>( to, to["normal"], i );
		EXPECT_NEAR( uf::vector::norm( m ), 1.0f, 1.0e-4f );
		EXPECT_GT( uf::vector::dot( n, m ), std::cos( 2.0f * 3.14159265f / 180.0f ) );
	}
})

// a draw command or index given by its address is what is there, not the address's own bytes (the value templates take no pointers)
TEST(Mesh_AnInsertGivenAnAddressTakesWhatIsThere, {
	uf::Mesh mesh;
	mesh.bindIndirect<pod::DrawCommand>();
	mesh.bind<pod::Vertex_3F, uint32_t>();
	pod::DrawCommand command = {};
	command.indices = 6; command.instances = 1; command.vertices = 4;
	mesh.insertIndirect( &command );
	const uint32_t index = 3;
	mesh.insertIndex( &index );
	mesh.updateDescriptor();
	EXPECT_EQ( mesh.indirect.count, size_t(1) );
	EXPECT_EQ( mesh.index.count, size_t(1) );
	const auto& stored = ( (const pod::DrawCommand*) mesh.indirect.attributes.front().pointer )[0];
	EXPECT_EQ( stored.indices, 6u );
	EXPECT_EQ( stored.instances, 1u );
	EXPECT_EQ( stored.vertices, 4u );
	EXPECT_EQ( ( (const uint32_t*) mesh.index.attributes.front().pointer )[0], 3u );
})
