#include <uf/utils/mesh/polymesh.h>
#include <uf/utils/tests/tests.h>
#include <cmath>

namespace {
	typedef pod::Vector3f V3;

	uf::stl::string problems( const pod::PolyMesh& mesh ) {
		uf::stl::string said;
		for ( const auto& p : uf::polymesh::validate( mesh ) ) said += p + "; ";
		return said;
	}
	bool near( const V3& a, const V3& b, float eps = 1.0e-4f ) { return std::fabs( a.x - b.x ) <= eps && std::fabs( a.y - b.y ) <= eps && std::fabs( a.z - b.z ) <= eps; }
	V3 unit( const V3& v ) { return v * ( 1.0f / std::sqrt( uf::vector::dot( v, v ) ) ); }
	// every face facing away from `middle` (a convex mesh's)
	bool outward( const pod::PolyMesh& mesh, const V3& middle ) {
		for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
			if ( uf::vector::dot( uf::polymesh::normal( mesh, (int32_t) f ), uf::polymesh::center( mesh, (int32_t) f ) - middle ) <= 0 ) return false;
		}
		return true;
	}
	// what it is drawn as: each triangle turned as its face is, their area its faces'
	bool drawnAsItIs( const pod::PolyMesh& mesh, float& area ) {
		pod::PolyMesh::Triangles triangles;
		uf::polymesh::triangulate( mesh, triangles );
		area = 0;
		for ( size_t t = 0; t < triangles.faces.size(); ++t ) {
			const auto& a = triangles.vertices[triangles.indices[t * 3]].position;
			const auto& b = triangles.vertices[triangles.indices[t * 3 + 1]].position;
			const auto& c = triangles.vertices[triangles.indices[t * 3 + 2]].position;
			const V3 n = uf::vector::cross( b - a, c - a );
			if ( uf::vector::dot( n, uf::polymesh::normal( mesh, triangles.faces[t] ) ) <= 0 ) return false;
			area += 0.5f * std::sqrt( uf::vector::dot( n, n ) );
		}
		return true;
	}
}

// a box: eight corners, twelve edges, six faces of four, closed (no open side), each face out of it
TEST(PolyMesh_ABoxIsClosed, {
	pod::PolyMesh mesh;
	const auto faces = uf::polymesh::box( mesh, { -1, 0, -1 }, { 1, 2, 1 } );
	EXPECT_EQ( faces.size(), (size_t) 6 );
	int32_t v, e, f;
	EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
	EXPECT_EQ( problems( mesh ), uf::stl::string() );
	EXPECT_TRUE( outward( mesh, { 0, 1, 0 } ) );
	for ( const auto face : faces ) {
		EXPECT_EQ( uf::polymesh::verticesOf( mesh, face ).size(), (size_t) 4 );
		EXPECT_NEAR( uf::polymesh::area( mesh, face ), 4.0f, 1.0e-5f );
	}
	for ( int32_t i = 0; i < 8; ++i ) {
		EXPECT_EQ( uf::polymesh::outgoing( mesh, i ).size(), (size_t) 3 );
		EXPECT_FALSE( uf::polymesh::onEdge( mesh, i ) );
	}
})

// a face shares an edge only the other way round, and is of three or more vertices, none twice
TEST(PolyMesh_FacesShareEdgesTheOtherWayRound, {
	pod::PolyMesh mesh;
	const int32_t a = uf::polymesh::addVertex( mesh, { 0, 0, 0 } ), b = uf::polymesh::addVertex( mesh, { 1, 0, 0 } ), c = uf::polymesh::addVertex( mesh, { 1, 0, -1 } ), d = uf::polymesh::addVertex( mesh, { 0, 0, -1 } ), x = uf::polymesh::addVertex( mesh, { 0.5f, 0, 1 } );
	EXPECT_GE( uf::polymesh::addFace( mesh, { a, b, c, d } ), 0 );
	int32_t v, e, f;
	EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 4 );
	EXPECT_TRUE( near( uf::polymesh::normal( mesh, 0 ), { 0, 1, 0 } ) );
	EXPECT_EQ( uf::polymesh::addFace( mesh, { b, c, d, a } ), -1 );
	EXPECT_EQ( uf::polymesh::addFace( mesh, { a, b, x } ), -1 );
	EXPECT_EQ( uf::polymesh::addFace( mesh, { a, x } ), -1 );
	EXPECT_EQ( uf::polymesh::addFace( mesh, { a, x, a } ), -1 );
	EXPECT_EQ( uf::polymesh::addFace( mesh, { x, a, b } ), -1 );
	EXPECT_EQ( problems( mesh ), uf::stl::string() );
	const int32_t t = uf::polymesh::addFace( mesh, { b, a, x } ); // (b to a: as the quad turns, up)
	EXPECT_GE( t, 0 );
	EXPECT_TRUE( near( uf::polymesh::normal( mesh, t ), { 0, 1, 0 } ) );
	EXPECT_EQ( uf::polymesh::addFace( mesh, { a, x, b } ), -1 ); // (the same, from another corner)
	EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 5 );
	EXPECT_EQ( e, 6 ); EXPECT_EQ( f, 2 );
	EXPECT_EQ( problems( mesh ), uf::stl::string() );
	EXPECT_EQ( uf::polymesh::find( mesh, a, b ) ^ 1, uf::polymesh::find( mesh, b, a ) );
})

// the triangles of a fan added out of order (its middle between apart fans till they join): every order is made the same, valid at every step
TEST(PolyMesh_AFanAddedOutOfOrder, {
	for ( const auto& order : { uf::stl::vector<int32_t>{ 0, 1, 2, 3, 4, 5 }, { 0, 3, 1, 4, 2, 5 }, { 0, 2, 4, 1, 3, 5 }, { 5, 3, 1, 0, 4, 2 } } ) {
		pod::PolyMesh mesh;
		const int32_t middle = uf::polymesh::addVertex( mesh, { 0, 0, 0 } );
		uf::stl::vector<int32_t> ring;
		for ( int32_t i = 0; i < 6; ++i ) ring.emplace_back( uf::polymesh::addVertex( mesh, { std::cos( -i * 1.0471976f ), 0, std::sin( -i * 1.0471976f ) } ) ); // (round +y counter-clockwise)
		for ( const auto i : order ) {
			EXPECT_GE( uf::polymesh::addFace( mesh, { middle, ring[i], ring[( i + 1 ) % 6] } ), 0 );
			EXPECT_EQ( problems( mesh ), uf::stl::string() );
		}
		int32_t v, e, f;
		EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 6 );
		EXPECT_EQ( v, 7 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 6 );
		EXPECT_FALSE( uf::polymesh::onEdge( mesh, middle ) );
		EXPECT_EQ( uf::polymesh::outgoing( mesh, middle ).size(), (size_t) 6 );
		for ( size_t face = 0; face < mesh.faces.size(); ++face ) EXPECT_TRUE( near( uf::polymesh::normal( mesh, (int32_t) face ), { 0, 1, 0 } ) );
	}
})

// a face taken out leaves its edges another face has, open on its side; the last face round a vertex takes it with it (unless kept); a vertex takes its
// faces; compacted, it is the same mesh in fewer elements
TEST(PolyMesh_TakingOut, {
	pod::PolyMesh mesh;
	const auto faces = uf::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	uf::polymesh::removeFace( mesh, faces[1] ); // (its top)
	int32_t v, e, f;
	EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 4 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 12 ); EXPECT_EQ( f, 5 );
	EXPECT_EQ( problems( mesh ), uf::stl::string() );
	for ( size_t i = 0; i < faces.size(); ++i ) if ( i != 1 ) {
		uf::polymesh::removeFace( mesh, faces[i] );
		EXPECT_EQ( problems( mesh ), uf::stl::string() );
	}
	EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 0 ); EXPECT_EQ( e, 0 ); EXPECT_EQ( f, 0 );

	pod::PolyMesh kept;
	uf::polymesh::box( kept, { 0, 0, 0 }, { 1, 1, 1 } );
	for ( int32_t face = 0; face < 6; ++face ) uf::polymesh::removeFace( kept, face, true );
	EXPECT_EQ( uf::polymesh::count( kept, v, e, f ), (size_t) 0 );
	EXPECT_EQ( v, 8 ); EXPECT_EQ( e, 0 );
	EXPECT_EQ( problems( kept ), uf::stl::string() );
	EXPECT_GE( uf::polymesh::addFace( kept, { 0, 1, 3 } ), 0 ); // (alone, they are made again)

	pod::PolyMesh corner;
	uf::polymesh::box( corner, { 0, 0, 0 }, { 1, 1, 1 } );
	uf::polymesh::removeVertex( corner, 0 );
	EXPECT_EQ( uf::polymesh::count( corner, v, e, f ), (size_t) 6 );
	EXPECT_EQ( v, 7 ); EXPECT_EQ( e, 9 ); EXPECT_EQ( f, 3 );
	EXPECT_EQ( problems( corner ), uf::stl::string() );
	const auto said = uf::polymesh::encode( corner );
	uf::polymesh::compact( corner );
	EXPECT_EQ( corner.vertices.size(), (size_t) 7 ); EXPECT_EQ( corner.edges.size(), (size_t) 9 ); EXPECT_EQ( corner.faces.size(), (size_t) 3 );
	EXPECT_EQ( problems( corner ), uf::stl::string() );
	EXPECT_TRUE( said == uf::polymesh::encode( corner ) );
})

// a concave face is cut by its ears: n - 2 triangles turned as it is, its area theirs; its corners' uv its mapping's (a floor's: x and z)
TEST(PolyMesh_AConcaveFaceIsCutByItsEars, {
	pod::PolyMesh mesh;
	uf::stl::vector<int32_t> l;
	for ( const V3& p : { V3{ 0, 0, 0 }, V3{ 2, 0, 0 }, V3{ 2, 0, -1 }, V3{ 1, 0, -1 }, V3{ 1, 0, -2 }, V3{ 0, 0, -2 } } ) l.emplace_back( uf::polymesh::addVertex( mesh, p ) );
	const int32_t face = uf::polymesh::addFace( mesh, l, uf::polymesh::material( mesh, "floor" ) );
	EXPECT_GE( face, 0 );
	EXPECT_NEAR( uf::polymesh::area( mesh, face ), 3.0f, 1.0e-5f );
	pod::PolyMesh::Triangles triangles;
	uf::polymesh::triangulate( mesh, triangles );
	EXPECT_EQ( triangles.faces.size(), (size_t) 4 );
	EXPECT_EQ( triangles.parts.size(), (size_t) 1 );
	EXPECT_EQ( triangles.parts[0].material, 0 );
	EXPECT_EQ( triangles.parts[0].count, 12u );
	float area = 0;
	EXPECT_TRUE( drawnAsItIs( mesh, area ) );
	EXPECT_NEAR( area, 3.0f, 1.0e-5f );
	for ( const auto& corner : triangles.vertices ) {
		EXPECT_TRUE( near( corner.normal, { 0, 1, 0 } ) );
		EXPECT_NEAR( corner.uv.x, corner.position.x, 1.0e-6f );
		EXPECT_NEAR( corner.uv.y, corner.position.z, 1.0e-6f );
	}
	// (a corner on a side, between two in a line: no triangle of no area, none over it)
	pod::PolyMesh line;
	uf::stl::vector<int32_t> q;
	for ( const V3& p : { V3{ 0, 0, 0 }, V3{ 1, 0, 0 }, V3{ 2, 0, 0 }, V3{ 2, 0, -1 }, V3{ 0, 0, -1 } } ) q.emplace_back( uf::polymesh::addVertex( line, p ) );
	uf::polymesh::addFace( line, q );
	EXPECT_TRUE( drawnAsItIs( line, area ) );
	EXPECT_NEAR( area, 2.0f, 1.0e-5f );
	uf::polymesh::triangulate( line, triangles );
	EXPECT_EQ( triangles.faces.size(), (size_t) 3 );
})

// faces meet smoothly across an edge within the mesh's `smoothing` or said soft, never across a hard one: a cylinder's sides round, its caps flat
TEST(PolyMesh_Smoothing, {
	pod::PolyMesh mesh;
	uf::polymesh::cylinder( mesh, { -1, 0, -1 }, { 1, 2, 1 }, 16 );
	const auto sideCorners = [&]( bool radial ) {
		pod::PolyMesh::Triangles triangles;
		uf::polymesh::triangulate( mesh, triangles );
		bool all = true;
		for ( size_t t = 0; t < triangles.faces.size(); ++t ) for ( size_t k = 0; k < 3; ++k ) {
			const auto& corner = triangles.vertices[triangles.indices[t * 3 + k]];
			const V3 face = uf::polymesh::normal( mesh, triangles.faces[t] );
			const bool cap = std::fabs( face.y ) > 0.5f;
			const V3 want = cap || !radial ? face : unit( V3{ corner.position.x, 0, corner.position.z } );
			all &= near( corner.normal, want );
		}
		return all;
	};
	EXPECT_TRUE( sideCorners( false ) );
	mesh.smoothing = 30;
	EXPECT_TRUE( sideCorners( true ) );
	mesh.smoothing = 0;
	for ( auto& edge : mesh.edges ) edge.smooth = pod::PolyMesh::SOFT;
	for ( size_t f = 0; f < 2; ++f ) for ( const auto half : uf::polymesh::halvesOf( mesh, (int32_t) f ) ) mesh.edges[uf::polymesh::edgeOf( half )].smooth = pod::PolyMesh::HARD; // (the caps' rims)
	EXPECT_TRUE( sideCorners( true ) );
	// (one hard edge down a side: its two corners each of their own side)
	mesh.smoothing = 30;
	const int32_t seam = uf::polymesh::find( mesh, 0, 1 );
	EXPECT_GE( seam, 0 );
	mesh.edges[uf::polymesh::edgeOf( seam )].smooth = pod::PolyMesh::HARD;
	EXPECT_FALSE( sideCorners( true ) );
	// (a box all soft: its corners' normals out along their diagonals)
	pod::PolyMesh box;
	uf::polymesh::box( box, { -1, -1, -1 }, { 1, 1, 1 } );
	for ( auto& edge : box.edges ) edge.smooth = pod::PolyMesh::SOFT;
	pod::PolyMesh::Triangles triangles;
	uf::polymesh::triangulate( box, triangles );
	for ( const auto& corner : triangles.vertices ) EXPECT_TRUE( near( corner.normal, unit( corner.position ) ) );
})

// a face's texture is the world's by the axis it faces most (v down a wall), scaled in metres a repeat and offset
TEST(PolyMesh_Mapping, {
	auto m = uf::polymesh::mappingOf( { 0, 1, 0 } );
	EXPECT_TRUE( near( m.u, { 1, 0, 0 } ) && near( m.v, { 0, 0, 1 } ) );
	m = uf::polymesh::mappingOf( { -1, 0, 0 } );
	EXPECT_TRUE( near( m.u, { 0, 0, -1 } ) && near( m.v, { 0, -1, 0 } ) );
	m = uf::polymesh::mappingOf( { 0, 0.3f, -0.9f } );
	EXPECT_TRUE( near( m.u, { 1, 0, 0 } ) && near( m.v, { 0, -1, 0 } ) );
	m = uf::polymesh::mappingOf( { 0, 1, 0 } );
	m.scale = { 2, 2 };
	m.offset = { 0.5f, 0.25f };
	const auto uv = uf::polymesh::uvOf( m, { 4, 0, 2 } );
	EXPECT_NEAR( uv.x, 2.5f, 1.0e-6f );
	EXPECT_NEAR( uv.y, 1.25f, 1.0e-6f );
	// (a box's walls: their tops' v less than their bottoms')
	pod::PolyMesh mesh;
	uf::polymesh::box( mesh, { 0, 0, 0 }, { 1, 3, 1 } );
	pod::PolyMesh::Triangles triangles;
	uf::polymesh::triangulate( mesh, triangles );
	for ( const auto& corner : triangles.vertices ) if ( std::fabs( corner.normal.y ) < 0.5f ) EXPECT_NEAR( corner.uv.y, -corner.position.y, 1.0e-6f );
})

// shapes are closed meshes of faces out of them (V - E + F = 2), drawn as they are: a wedge, stairs of concave sides, a cylinder
TEST(PolyMesh_Shapes, {
	const auto check = [&]( pod::PolyMesh& mesh, int32_t vertices, int32_t faces, float volume ) {
		int32_t v, e, f;
		EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 0 );
		EXPECT_EQ( v, vertices ); EXPECT_EQ( f, faces ); EXPECT_EQ( v - e + f, 2 );
		EXPECT_EQ( problems( mesh ), uf::stl::string() );
		float area = 0;
		EXPECT_TRUE( drawnAsItIs( mesh, area ) );
		// (its volume, from its triangles: the divergence's)
		pod::PolyMesh::Triangles triangles;
		uf::polymesh::triangulate( mesh, triangles );
		float inside = 0;
		for ( size_t t = 0; t < triangles.faces.size(); ++t ) {
			const auto& a = triangles.vertices[triangles.indices[t * 3]].position;
			const auto& b = triangles.vertices[triangles.indices[t * 3 + 1]].position;
			const auto& c = triangles.vertices[triangles.indices[t * 3 + 2]].position;
			inside += uf::vector::dot( a, uf::vector::cross( b, c ) ) / 6.0f;
		}
		EXPECT_NEAR( inside, volume, 1.0e-3f );
	};
	pod::PolyMesh wedge;
	uf::polymesh::wedge( wedge, { 0, 0, 0 }, { 2, 1, 3 } );
	check( wedge, 6, 5, 3.0f );
	EXPECT_EQ( uf::polymesh::verticesOf( wedge, 0 ).size(), (size_t) 3 );
	pod::PolyMesh stairs;
	uf::polymesh::stairs( stairs, { 0, 0, 0 }, { 1, 2, 4 }, 4 );
	check( stairs, 20, 12, 5.0f ); // (steps of 1 x 0.5 x 1: 4 + 3 + 2 + 1 of them)
	pod::PolyMesh cylinder;
	uf::polymesh::cylinder( cylinder, { -1, 0, -1 }, { 1, 1, 1 }, 16 );
	check( cylinder, 32, 18, 16 * 0.5f * std::sin( 6.28318531f / 16 ) );
})

// on disk and back: the same vertices and faces in the same order, their materials, mappings and edges; what is gone left out
TEST(PolyMesh_OnDiskAndBack, {
	pod::PolyMesh mesh;
	const int32_t brick = uf::polymesh::material( mesh, "materials/brick" ), floor = uf::polymesh::material( mesh, "materials/floor" );
	const auto faces = uf::polymesh::box( mesh, { 0, 0, 0 }, { 4, 3, 4 }, brick );
	uf::polymesh::stairs( mesh, { 0.5f, 0, 0.5f }, { 1.5f, 1, 2.5f }, 3, floor );
	mesh.faces[faces[1]].mapping.scale = { 2, 0.5f };
	mesh.faces[faces[1]].mapping.offset = { 0.25f, -0.125f };
	mesh.smoothing = 15;
	mesh.edges[3].smooth = pod::PolyMesh::HARD;
	mesh.edges[5].smooth = pod::PolyMesh::SOFT;
	uf::polymesh::removeFace( mesh, faces[0] );
	for ( auto& v : mesh.vertices ) v.position.y += 0.1f; // (numbers JSON does not write short)
	mesh.faces[faces[1]].mapping.offset.x = 1.0f / 3.0f;
	uf::stl::writer written;
	uf::polymesh::toStream( mesh, written );
	const auto bytes = written.data();
	pod::PolyMesh back;
	uf::stl::reader reader( bytes.data(), bytes.size() );
	EXPECT_TRUE( uf::polymesh::fromStream( reader, back ) );
	EXPECT_EQ( problems( back ), uf::stl::string() );
	// (as JSON, the same: its bytes the same)
	const auto json = uf::polymesh::encode( mesh );
	pod::PolyMesh edited;
	EXPECT_TRUE( uf::polymesh::decode( json, edited ) );
	uf::stl::writer again;
	uf::polymesh::toStream( edited, again );
	EXPECT_TRUE( again.data() == bytes );
	uf::polymesh::compact( mesh );
	EXPECT_EQ( back.vertices.size(), mesh.vertices.size() );
	EXPECT_EQ( back.faces.size(), mesh.faces.size() );
	EXPECT_EQ( back.edges.size(), mesh.edges.size() );
	EXPECT_TRUE( back.materials == mesh.materials );
	EXPECT_EQ( back.smoothing, mesh.smoothing );
	for ( size_t v = 0; v < mesh.vertices.size(); ++v ) EXPECT_TRUE( near( back.vertices[v].position, mesh.vertices[v].position, 0 ) );
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) {
		EXPECT_TRUE( uf::polymesh::verticesOf( back, (int32_t) f ) == uf::polymesh::verticesOf( mesh, (int32_t) f ) );
		EXPECT_EQ( back.faces[f].material, mesh.faces[f].material );
		const auto& a = back.faces[f].mapping;
		const auto& b = mesh.faces[f].mapping;
		EXPECT_TRUE( near( a.u, b.u, 0 ) && near( a.v, b.v, 0 ) && a.offset.x == b.offset.x && a.offset.y == b.offset.y && a.scale.x == b.scale.x && a.scale.y == b.scale.y );
	}
	size_t hard = 0, soft = 0;
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) {
		const int32_t half = uf::polymesh::find( back, mesh.halves[e * 2 + 1].vertex, mesh.halves[e * 2].vertex );
		EXPECT_GE( half, 0 );
		if ( half < 0 ) continue;
		EXPECT_EQ( (int) back.edges[uf::polymesh::edgeOf( half )].smooth, (int) mesh.edges[e].smooth );
		hard += mesh.edges[e].smooth == pod::PolyMesh::HARD;
		soft += mesh.edges[e].smooth == pod::PolyMesh::SOFT;
	}
	EXPECT_EQ( hard, (size_t) 1 ); EXPECT_EQ( soft, (size_t) 1 );
	EXPECT_TRUE( uf::polymesh::encode( back ) == json );
	// (cut short, or a face that cannot be: it is not read)
	for ( size_t cut : { (size_t) 3, (size_t) 20, bytes.size() / 2, bytes.size() - 1 } ) {
		uf::stl::reader shorter( bytes.data(), cut );
		EXPECT_FALSE( uf::polymesh::fromStream( shorter, back ) );
	}
	auto broken = json;
	broken["faces"].emplace_back( json["faces"][0] );
	EXPECT_FALSE( uf::polymesh::decode( broken, back ) );
})

// turned inside out (a room): every face the other way, its materials, mappings and edges kept, closed as it was
TEST(PolyMesh_Flip, {
	pod::PolyMesh mesh;
	const auto faces = uf::polymesh::box( mesh, { -2, 0, -2 }, { 2, 3, 2 }, uf::polymesh::material( mesh, "wall" ) );
	mesh.faces[faces[2]].mapping.offset = { 0.5f, 0.25f };
	mesh.edges[4].smooth = pod::PolyMesh::HARD;
	const auto hard = std::make_pair( mesh.halves[8].vertex, mesh.halves[9].vertex );
	uf::polymesh::flip( mesh );
	EXPECT_EQ( problems( mesh ), uf::stl::string() );
	int32_t v, e, f;
	EXPECT_EQ( uf::polymesh::count( mesh, v, e, f ), (size_t) 0 );
	EXPECT_EQ( f, 6 );
	for ( int32_t face = 0; face < f; ++face ) {
		EXPECT_LT( uf::vector::dot( uf::polymesh::normal( mesh, face ), uf::polymesh::center( mesh, face ) - V3{ 0, 1.5f, 0 } ), 0.0f );
		EXPECT_EQ( mesh.faces[face].material, 0 );
	}
	EXPECT_EQ( mesh.faces[faces[2]].mapping.offset.x, 0.5f );
	EXPECT_EQ( (int) mesh.edges[uf::polymesh::edgeOf( uf::polymesh::find( mesh, hard.first, hard.second ) )].smooth, (int) pod::PolyMesh::HARD );
})

// a ray meets the first face in front of it (a room's far wall from inside, not its near one from behind), in its outline (a concave one's notch is none)
TEST(PolyMesh_Pick, {
	pod::PolyMesh mesh;
	const auto faces = uf::polymesh::box( mesh, { -2, 0, -2 }, { 2, 3, 2 } );
	float t = 0;
	EXPECT_EQ( uf::polymesh::pick( mesh, { 0, 1, 10 }, { 0, 0, -1 }, &t ), faces[2] ); // (+z's side, from outside)
	EXPECT_NEAR( t, 8.0f, 1.0e-5f );
	EXPECT_EQ( uf::polymesh::pick( mesh, { 0, 1, 10 }, { 0, 0, 1 } ), -1 );
	uf::polymesh::flip( mesh );
	EXPECT_EQ( uf::polymesh::pick( mesh, { 0, 1, 0 }, { 0, 0, -2 }, &t ), faces[4] ); // (from inside: the far wall, -z's: a box's sides are +z, +x, -z, -x)
	EXPECT_NEAR( t, 1.0f, 1.0e-5f );
	pod::PolyMesh l;
	uf::stl::vector<int32_t> loop;
	for ( const V3& p : { V3{ 0, 0, 0 }, V3{ 2, 0, 0 }, V3{ 2, 0, -1 }, V3{ 1, 0, -1 }, V3{ 1, 0, -2 }, V3{ 0, 0, -2 } } ) loop.emplace_back( uf::polymesh::addVertex( l, p ) );
	uf::polymesh::addFace( l, loop );
	EXPECT_EQ( uf::polymesh::pick( l, { 0.5f, 1, -1.5f }, { 0, -1, 0 } ), 0 );
	EXPECT_EQ( uf::polymesh::pick( l, { 1.5f, 1, -1.5f }, { 0, -1, 0 } ), -1 ); // (its notch)
})

// what is wrong is said: a broken link, a face not flat
TEST(PolyMesh_Validation, {
	pod::PolyMesh mesh;
	uf::polymesh::box( mesh, { 0, 0, 0 }, { 1, 1, 1 } );
	auto broken = mesh;
	broken.halves[0].next = broken.halves[2].next;
	EXPECT_FALSE( uf::polymesh::validate( broken ).empty() );
	auto bent = mesh;
	bent.vertices[uf::polymesh::verticesOf( bent, 1 )[0]].position.y += 0.1f;
	const auto said = uf::polymesh::validate( bent );
	EXPECT_FALSE( said.empty() );
	bool flat = false;
	for ( const auto& p : said ) flat |= p.find( "not flat" ) != uf::stl::string::npos;
	EXPECT_TRUE( flat );
})
