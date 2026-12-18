#include <uf/utils/mesh/polymesh.h>
#include <uf/utils/io/fmt.h>

#include <algorithm>
#include <cmath>

// the topology's making and taking apart follows OpenMesh's (add_face, delete_face): a vertex's halves out of it are one ring (next of opposite), its open
// sides' halves linked round the gaps between its fans, its `edge` an open one where it has one
namespace {
	typedef pod::Vector3f V3;
	typedef pod::Vector2f V2;
	typedef pod::PolyMesh Mesh;
	using uf::polymesh::opposite;
	using uf::polymesh::edgeOf;

	float length( const V3& v ) { return std::sqrt( uf::vector::dot( v, v ) ); }
	V3 unit( const V3& v ) { const float l = length( v ); return l > 1.0e-20f ? v * ( 1.0f / l ) : V3{ 0, 0, 0 }; }
	float cross2( const V2& a, const V2& b ) { return a.x * b.y - a.y * b.x; }
	// twice the area of a loop of points, along its normal (Newell's)
	V3 newell( const uf::stl::vector<V3>& points ) {
		V3 sum = { 0, 0, 0 };
		for ( size_t i = 0, n = points.size(); i < n; ++i ) {
			const V3& a = points[i];
			const V3& b = points[( i + 1 ) % n];
			sum.x += ( a.y - b.y ) * ( a.z + b.z );
			sum.y += ( a.z - b.z ) * ( a.x + b.x );
			sum.z += ( a.x - b.x ) * ( a.y + b.y );
		}
		return sum;
	}
	uf::stl::vector<V3> positionsOf( const Mesh& mesh, int32_t face ) {
		uf::stl::vector<V3> points;
		for ( const auto v : uf::polymesh::verticesOf( mesh, face ) ) points.emplace_back( mesh.vertices[v].position );
		return points;
	}
	bool live( const Mesh& mesh, int32_t half ) { return half >= 0 && (size_t) half < mesh.halves.size() && !mesh.edges[edgeOf( half )].gone; }
	bool liveFace( const Mesh& mesh, int32_t face ) { return face >= 0 && (size_t) face < mesh.faces.size() && !mesh.faces[face].gone; }
	bool liveVertex( const Mesh& mesh, int32_t vertex ) { return vertex >= 0 && (size_t) vertex < mesh.vertices.size() && !mesh.vertices[vertex].gone; }

	void join( Mesh& mesh, int32_t a, int32_t b ) { mesh.halves[a].next = b; mesh.halves[b].prev = a; }
	// an edge from a to b: its half that way (the other is the next one)
	int32_t newEdge( Mesh& mesh, int32_t a, int32_t b ) {
		const int32_t half = (int32_t) mesh.halves.size();
		mesh.halves.emplace_back( pod::PolyMesh::HalfEdge{ b } );
		mesh.halves.emplace_back( pod::PolyMesh::HalfEdge{ a } );
		mesh.edges.emplace_back();
		return half;
	}
	// its `edge` an open one, where it has one
	void adjust( Mesh& mesh, int32_t vertex ) {
		auto& v = mesh.vertices[vertex];
		if ( v.edge < 0 ) return;
		int32_t half = v.edge;
		size_t guard = 0;
		do {
			if ( mesh.halves[half].face < 0 ) { v.edge = half; return; }
			half = mesh.halves[opposite( half )].next;
		} while ( half != v.edge && ++guard < mesh.halves.size() );
	}

	// a polygon's ears cut off, the best shaped first (a sliver last): corners into `points` (counter-clockwise), three a triangle
	void ears( const uf::stl::vector<V2>& points, uf::stl::vector<uint32_t>& out ) {
		const size_t n = points.size();
		if ( n < 3 ) return;
		V2 lo = points[0], hi = points[0];
		for ( const auto& p : points ) { lo = { std::min( lo.x, p.x ), std::min( lo.y, p.y ) }; hi = { std::max( hi.x, p.x ), std::max( hi.y, p.y ) }; }
		const float eps = 1.0e-9f * std::max( 1.0e-12f, ( hi.x - lo.x ) * ( hi.x - lo.x ) + ( hi.y - lo.y ) * ( hi.y - lo.y ) );
		const auto inside = [&]( const V2& p, const V2& a, const V2& b, const V2& c ) { // (on its sides too)
			return cross2( b - a, p - a ) >= -eps && cross2( c - b, p - b ) >= -eps && cross2( a - c, p - c ) >= -eps;
		};
		const auto emit = [&]( uint32_t a, uint32_t b, uint32_t c ) {
			if ( std::fabs( cross2( points[b] - points[a], points[c] - points[b] ) ) <= eps ) return; // (no area)
			out.insert( out.end(), { a, b, c } );
		};
		uf::stl::vector<uint32_t> left( n );
		for ( size_t i = 0; i < n; ++i ) left[i] = (uint32_t) i;
		while ( left.size() > 3 ) {
			const size_t m = left.size();
			int32_t best = -1;
			float quality = -INFINITY;
			for ( size_t k = 0; k < m; ++k ) {
				const uint32_t a = left[( k + m - 1 ) % m], b = left[k], c = left[( k + 1 ) % m];
				const V2 ab = points[b] - points[a], bc = points[c] - points[b], ca = points[a] - points[c];
				const float turn = cross2( ab, bc );
				if ( turn <= eps ) continue;
				bool blocked = false;
				for ( const auto j : left ) {
					if ( j == a || j == b || j == c ) continue;
					const V2& p = points[j];
					if ( ( p.x == points[a].x && p.y == points[a].y ) || ( p.x == points[b].x && p.y == points[b].y ) || ( p.x == points[c].x && p.y == points[c].y ) ) continue;
					if ( inside( p, points[a], points[b], points[c] ) ) { blocked = true; break; }
				}
				if ( blocked ) continue;
				const float q = turn / ( uf::vector::dot( ab, ab ) + uf::vector::dot( bc, bc ) + uf::vector::dot( ca, ca ) );
				if ( q > quality ) { quality = q; best = (int32_t) k; }
			}
			// (no clean ear: a face that is not simple, or flat to a line; the corner that turns most)
			if ( best < 0 ) {
				float most = -INFINITY;
				for ( size_t k = 0; k < m; ++k ) {
					const float turn = cross2( points[left[k]] - points[left[( k + m - 1 ) % m]], points[left[( k + 1 ) % m]] - points[left[k]] );
					if ( turn > most ) { most = turn; best = (int32_t) k; }
				}
			}
			emit( left[( best + m - 1 ) % m], left[best], left[( best + 1 ) % m] );
			left.erase( left.begin() + best );
		}
		emit( left[0], left[1], left[2] );
	}
	// a corner's angle: between the half into it and the next
	float angleAt( const Mesh& mesh, int32_t half ) {
		const V3& at = mesh.vertices[mesh.halves[half].vertex].position;
		const V3 a = unit( mesh.vertices[uf::polymesh::from( mesh, half )].position - at );
		const V3 b = unit( mesh.vertices[mesh.halves[mesh.halves[half].next].vertex].position - at );
		return std::acos( std::clamp( uf::vector::dot( a, b ), -1.0f, 1.0f ) );
	}
	// a corner's normal (the half into it): its face's, with those of the faces it meets smoothly round it (each by its corner's angle)
	V3 cornerNormal( const Mesh& mesh, int32_t half, const uf::stl::vector<V3>& normals ) {
		const int32_t face = mesh.halves[half].face;
		V3 sum = normals[face] * angleAt( mesh, half );
		uf::stl::vector<int32_t> seen = { face };
		bool round = false;
		int32_t at = half;
		for ( size_t guard = 0; guard < mesh.halves.size(); ++guard ) { // (one way: across the edge out of it)
			const int32_t out = mesh.halves[at].next;
			if ( !uf::polymesh::smooth( mesh, out ) ) break;
			const int32_t in = opposite( out );
			const int32_t f = mesh.halves[in].face;
			if ( f == face ) { round = true; break; }
			if ( std::find( seen.begin(), seen.end(), f ) != seen.end() ) break;
			seen.emplace_back( f );
			sum = sum + normals[f] * angleAt( mesh, in );
			at = in;
		}
		at = half;
		for ( size_t guard = 0; !round && guard < mesh.halves.size(); ++guard ) { // (the other: across the edge into it)
			if ( !uf::polymesh::smooth( mesh, at ) ) break;
			const int32_t out = opposite( at );
			const int32_t f = mesh.halves[out].face;
			if ( std::find( seen.begin(), seen.end(), f ) != seen.end() ) break;
			seen.emplace_back( f );
			const int32_t in = mesh.halves[out].prev;
			sum = sum + normals[f] * angleAt( mesh, in );
			at = in;
		}
		const V3 n = unit( sum );
		return uf::vector::dot( n, n ) > 0 ? n : normals[face];
	}
}

int32_t uf::polymesh::from( const pod::PolyMesh& mesh, int32_t half ) { return mesh.halves[opposite( half )].vertex; }
int32_t uf::polymesh::to( const pod::PolyMesh& mesh, int32_t half ) { return mesh.halves[half].vertex; }
bool uf::polymesh::open( const pod::PolyMesh& mesh, int32_t half ) { return mesh.halves[half].face < 0; }
bool uf::polymesh::onEdge( const pod::PolyMesh& mesh, int32_t vertex ) {
	const int32_t half = mesh.vertices[vertex].edge;
	return half < 0 || mesh.halves[half].face < 0;
}
int32_t uf::polymesh::find( const pod::PolyMesh& mesh, int32_t a, int32_t b ) {
	const int32_t first = mesh.vertices[a].edge;
	if ( first < 0 ) return -1;
	int32_t half = first;
	size_t guard = 0;
	do {
		if ( mesh.halves[half].vertex == b ) return half;
		half = mesh.halves[opposite( half )].next;
	} while ( half != first && ++guard < mesh.halves.size() );
	return -1;
}
uf::stl::vector<int32_t> uf::polymesh::halvesOf( const pod::PolyMesh& mesh, int32_t face ) {
	uf::stl::vector<int32_t> halves;
	if ( !::liveFace( mesh, face ) ) return halves;
	const int32_t first = mesh.faces[face].edge;
	int32_t half = first;
	do {
		halves.emplace_back( half );
		half = mesh.halves[half].next;
	} while ( half != first && half >= 0 && halves.size() <= mesh.halves.size() );
	return halves;
}
uf::stl::vector<int32_t> uf::polymesh::verticesOf( const pod::PolyMesh& mesh, int32_t face ) {
	auto halves = uf::polymesh::halvesOf( mesh, face );
	for ( auto& half : halves ) half = mesh.halves[half].vertex;
	return halves;
}
uf::stl::vector<int32_t> uf::polymesh::outgoing( const pod::PolyMesh& mesh, int32_t vertex ) {
	uf::stl::vector<int32_t> halves;
	const int32_t first = mesh.vertices[vertex].edge;
	if ( first < 0 ) return halves;
	int32_t half = first;
	do {
		halves.emplace_back( half );
		half = mesh.halves[opposite( half )].next;
	} while ( half != first && halves.size() <= mesh.halves.size() );
	return halves;
}
size_t uf::polymesh::count( const pod::PolyMesh& mesh, int32_t& vertices, int32_t& edges, int32_t& faces ) {
	vertices = edges = faces = 0;
	size_t open = 0;
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) ++vertices;
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) {
		++edges;
		for ( int32_t h = 0; h < 2; ++h ) if ( mesh.halves[e * 2 + h].face < 0 ) ++open;
	}
	for ( const auto& f : mesh.faces ) if ( !f.gone ) ++faces;
	return open;
}

int32_t uf::polymesh::addVertex( pod::PolyMesh& mesh, const pod::Vector3f& position ) {
	mesh.vertices.emplace_back( pod::PolyMesh::Vertex{ position } );
	return (int32_t) mesh.vertices.size() - 1;
}
int32_t uf::polymesh::addFace( pod::PolyMesh& mesh, const uf::stl::vector<int32_t>& vertices, int32_t material ) {
	const size_t n = vertices.size();
	if ( n < 3 ) return -1;
	for ( size_t i = 0; i < n; ++i ) {
		if ( !::liveVertex( mesh, vertices[i] ) ) return -1;
		for ( size_t j = 0; j < i; ++j ) if ( vertices[j] == vertices[i] ) return -1;
	}
	struct Side { int32_t half = -1; bool fresh = true, adjust = false; };
	uf::stl::vector<Side> sides( n );
	for ( size_t i = 0; i < n; ++i ) {
		if ( !uf::polymesh::onEdge( mesh, vertices[i] ) ) return -1; // (between faces all round: no gap for it)
		const int32_t half = uf::polymesh::find( mesh, vertices[i], vertices[( i + 1 ) % n] );
		if ( half >= 0 && mesh.halves[half].face >= 0 ) return -1; // (that way round is a face's already)
		sides[i].half = half;
		sides[i].fresh = half < 0;
	}
	// two of its edges there already that do not follow each other round their vertex: what is between them moved to another gap round it
	struct Was { int32_t half, next, prev; };
	uf::stl::vector<Was> was; // (what is relinked, put back if it cannot be)
	const auto relink = [&]( int32_t a, int32_t b ) {
		was.push_back( { a, mesh.halves[a].next, mesh.halves[a].prev } );
		was.push_back( { b, mesh.halves[b].next, mesh.halves[b].prev } );
		::join( mesh, a, b );
	};
	for ( size_t i = 0; i < n; ++i ) {
		const size_t ii = ( i + 1 ) % n;
		if ( sides[i].fresh || sides[ii].fresh ) continue;
		const int32_t innerPrev = sides[i].half, innerNext = sides[ii].half;
		if ( mesh.halves[innerPrev].next == innerNext ) continue;
		int32_t boundaryPrev = opposite( innerNext );
		size_t guard = 0;
		do boundaryPrev = opposite( mesh.halves[boundaryPrev].next );
		while ( mesh.halves[boundaryPrev].face >= 0 && ++guard <= mesh.halves.size() );
		if ( boundaryPrev == innerPrev || mesh.halves[boundaryPrev].face >= 0 ) {
			for ( auto it = was.rbegin(); it != was.rend(); ++it ) { mesh.halves[it->half].next = it->next; mesh.halves[it->half].prev = it->prev; }
			return -1;
		}
		const int32_t boundaryNext = mesh.halves[boundaryPrev].next;
		const int32_t patchStart = mesh.halves[innerPrev].next, patchEnd = mesh.halves[innerNext].prev;
		relink( boundaryPrev, patchStart );
		relink( patchEnd, boundaryNext );
		relink( innerPrev, innerNext );
	}
	for ( size_t i = 0; i < n; ++i ) if ( sides[i].fresh ) sides[i].half = ::newEdge( mesh, vertices[i], vertices[( i + 1 ) % n] );

	const int32_t face = (int32_t) mesh.faces.size();
	mesh.faces.emplace_back();
	mesh.faces[face].edge = sides[n - 1].half;
	mesh.faces[face].material = material;
	// (its halves' links, and the open sides' round them, set after: what is read here is as it was)
	uf::stl::vector<std::pair<int32_t, int32_t>> links;
	for ( size_t i = 0; i < n; ++i ) {
		const size_t ii = ( i + 1 ) % n;
		const int32_t vertex = vertices[ii];
		const int32_t innerPrev = sides[i].half, innerNext = sides[ii].half;
		const int id = ( sides[i].fresh ? 1 : 0 ) | ( sides[ii].fresh ? 2 : 0 );
		if ( id ) {
			const int32_t outerPrev = opposite( innerNext ), outerNext = opposite( innerPrev );
			if ( id == 1 ) { // (the edge into it is new, the one out was there)
				links.emplace_back( mesh.halves[innerNext].prev, outerNext );
				mesh.vertices[vertex].edge = outerNext;
			} else if ( id == 2 ) { // (the edge out of it is new)
				const int32_t boundaryNext = mesh.halves[innerPrev].next;
				links.emplace_back( outerPrev, boundaryNext );
				mesh.vertices[vertex].edge = boundaryNext;
			} else if ( mesh.vertices[vertex].edge < 0 ) { // (both: a vertex alone till now)
				mesh.vertices[vertex].edge = outerNext;
				links.emplace_back( outerPrev, outerNext );
			} else { // (both: into the gap at its open half)
				const int32_t boundaryNext = mesh.vertices[vertex].edge, boundaryPrev = mesh.halves[boundaryNext].prev;
				links.emplace_back( boundaryPrev, outerNext );
				links.emplace_back( outerPrev, boundaryNext );
			}
			links.emplace_back( innerPrev, innerNext );
		} else sides[ii].adjust = mesh.vertices[vertex].edge == innerNext;
		mesh.halves[sides[i].half].face = face;
	}
	for ( const auto& [ a, b ] : links ) ::join( mesh, a, b );
	for ( size_t i = 0; i < n; ++i ) if ( sides[i].adjust ) ::adjust( mesh, vertices[i] );
	mesh.faces[face].mapping = uf::polymesh::mappingOf( uf::polymesh::normal( mesh, face ) );
	return face;
}
void uf::polymesh::removeFace( pod::PolyMesh& mesh, int32_t face, bool keepVertices ) {
	if ( !::liveFace( mesh, face ) ) return;
	uf::stl::vector<int32_t> dead, around;
	for ( const auto half : uf::polymesh::halvesOf( mesh, face ) ) {
		mesh.halves[half].face = -1;
		if ( mesh.halves[opposite( half )].face < 0 ) dead.emplace_back( edgeOf( half ) );
		around.emplace_back( mesh.halves[half].vertex );
	}
	mesh.faces[face].gone = true;
	mesh.faces[face].edge = -1;
	// (an edge of no face now: its halves taken out of the rings round its ends, a vertex left alone with it)
	for ( const auto e : dead ) {
		const int32_t h0 = e * 2, h1 = e * 2 + 1;
		const int32_t v0 = mesh.halves[h0].vertex, next0 = mesh.halves[h0].next, prev0 = mesh.halves[h0].prev;
		const int32_t v1 = mesh.halves[h1].vertex, next1 = mesh.halves[h1].next, prev1 = mesh.halves[h1].prev;
		::join( mesh, prev0, next1 );
		::join( mesh, prev1, next0 );
		mesh.edges[e].gone = true;
		const auto alone = [&]( int32_t vertex, int32_t was, int32_t next, int32_t self ) {
			if ( mesh.vertices[vertex].edge != was ) return;
			if ( next == self ) { mesh.vertices[vertex].edge = -1; if ( !keepVertices ) mesh.vertices[vertex].gone = true; }
			else mesh.vertices[vertex].edge = next;
		};
		alone( v0, h1, next0, h1 );
		alone( v1, h0, next1, h0 );
	}
	for ( const auto vertex : around ) if ( !mesh.vertices[vertex].gone ) ::adjust( mesh, vertex );
}
void uf::polymesh::removeVertex( pod::PolyMesh& mesh, int32_t vertex ) {
	if ( !::liveVertex( mesh, vertex ) ) return;
	uf::stl::vector<int32_t> faces;
	for ( const auto half : uf::polymesh::outgoing( mesh, vertex ) ) {
		const int32_t face = mesh.halves[half].face;
		if ( face >= 0 && std::find( faces.begin(), faces.end(), face ) == faces.end() ) faces.emplace_back( face );
	}
	for ( const auto face : faces ) uf::polymesh::removeFace( mesh, face );
	mesh.vertices[vertex].gone = true;
	mesh.vertices[vertex].edge = -1;
}
void uf::polymesh::compact( pod::PolyMesh& mesh ) {
	uf::stl::vector<int32_t> vertices( mesh.vertices.size(), -1 ), edges( mesh.edges.size(), -1 ), faces( mesh.faces.size(), -1 );
	pod::PolyMesh out;
	out.materials = mesh.materials;
	out.smoothing = mesh.smoothing;
	for ( size_t i = 0; i < mesh.vertices.size(); ++i ) if ( !mesh.vertices[i].gone ) { vertices[i] = (int32_t) out.vertices.size(); out.vertices.emplace_back( mesh.vertices[i] ); }
	for ( size_t i = 0; i < mesh.edges.size(); ++i ) if ( !mesh.edges[i].gone ) {
		edges[i] = (int32_t) out.edges.size();
		out.edges.emplace_back( mesh.edges[i] );
		out.halves.emplace_back( mesh.halves[i * 2] );
		out.halves.emplace_back( mesh.halves[i * 2 + 1] );
	}
	for ( size_t i = 0; i < mesh.faces.size(); ++i ) if ( !mesh.faces[i].gone ) { faces[i] = (int32_t) out.faces.size(); out.faces.emplace_back( mesh.faces[i] ); }
	const auto half = [&]( int32_t h ) { return h < 0 || edges[edgeOf( h )] < 0 ? -1 : edges[edgeOf( h )] * 2 + ( h & 1 ); };
	for ( auto& v : out.vertices ) v.edge = half( v.edge );
	for ( auto& h : out.halves ) {
		h.vertex = h.vertex < 0 ? -1 : vertices[h.vertex];
		h.next = half( h.next );
		h.prev = half( h.prev );
		h.face = h.face < 0 ? -1 : faces[h.face];
	}
	for ( auto& f : out.faces ) f.edge = half( f.edge );
	mesh = std::move( out );
}
void uf::polymesh::flip( pod::PolyMesh& mesh ) {
	pod::PolyMesh out;
	out.materials = mesh.materials;
	out.smoothing = mesh.smoothing;
	uf::stl::vector<int32_t> index( mesh.vertices.size(), -1 );
	for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) index[v] = uf::polymesh::addVertex( out, mesh.vertices[v].position );
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		auto loop = uf::polymesh::verticesOf( mesh, (int32_t) f );
		std::reverse( loop.begin(), loop.end() );
		for ( auto& v : loop ) v = index[v];
		const int32_t face = uf::polymesh::addFace( out, loop, mesh.faces[f].material );
		if ( face >= 0 ) out.faces[face].mapping = mesh.faces[f].mapping;
	}
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone && mesh.edges[e].smooth != pod::PolyMesh::DEFAULT ) {
		const int32_t half = uf::polymesh::find( out, index[mesh.halves[e * 2].vertex], index[mesh.halves[e * 2 + 1].vertex] );
		if ( half >= 0 ) out.edges[edgeOf( half )].smooth = mesh.edges[e].smooth;
	}
	mesh = std::move( out );
}
int32_t uf::polymesh::material( pod::PolyMesh& mesh, const uf::stl::string& name ) {
	for ( size_t i = 0; i < mesh.materials.size(); ++i ) if ( mesh.materials[i] == name ) return (int32_t) i;
	mesh.materials.emplace_back( name );
	return (int32_t) mesh.materials.size() - 1;
}

uf::stl::vector<int32_t> uf::polymesh::prism( pod::PolyMesh& mesh, const uf::stl::vector<pod::Vector3f>& outline, const pod::Vector3f& extent, int32_t material ) {
	uf::stl::vector<int32_t> faces;
	const size_t n = outline.size();
	if ( n < 3 ) return faces;
	const bool reversed = uf::vector::dot( ::newell( outline ), extent ) < 0; // (counter-clockwise seen from where it is swept to)
	uf::stl::vector<int32_t> bottom( n ), top( n );
	for ( size_t i = 0; i < n; ++i ) {
		const auto& p = outline[reversed ? n - 1 - i : i];
		bottom[i] = uf::polymesh::addVertex( mesh, p );
		top[i] = uf::polymesh::addVertex( mesh, p + extent );
	}
	faces.emplace_back( uf::polymesh::addFace( mesh, uf::stl::vector<int32_t>( bottom.rbegin(), bottom.rend() ), material ) );
	faces.emplace_back( uf::polymesh::addFace( mesh, top, material ) );
	for ( size_t i = 0; i < n; ++i ) {
		const size_t j = ( i + 1 ) % n;
		faces.emplace_back( uf::polymesh::addFace( mesh, { bottom[i], bottom[j], top[j], top[i] }, material ) );
	}
	return faces;
}
uf::stl::vector<int32_t> uf::polymesh::box( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, int32_t material ) {
	return uf::polymesh::prism( mesh, { { min.x, min.y, max.z }, { max.x, min.y, max.z }, { max.x, min.y, min.z }, { min.x, min.y, min.z } }, { 0, max.y - min.y, 0 }, material );
}
uf::stl::vector<int32_t> uf::polymesh::cylinder( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, uint32_t sides, int32_t material ) {
	sides = std::max<uint32_t>( 3, sides );
	const float cx = ( min.x + max.x ) * 0.5f, cz = ( min.z + max.z ) * 0.5f, rx = ( max.x - min.x ) * 0.5f, rz = ( max.z - min.z ) * 0.5f;
	uf::stl::vector<pod::Vector3f> outline;
	for ( uint32_t i = 0; i < sides; ++i ) {
		const float a = 6.28318531f * i / sides;
		outline.push_back( { cx + rx * std::cos( a ), min.y, cz + rz * std::sin( a ) } );
	}
	return uf::polymesh::prism( mesh, outline, { 0, max.y - min.y, 0 }, material );
}
uf::stl::vector<int32_t> uf::polymesh::wedge( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, int32_t material ) {
	return uf::polymesh::prism( mesh, { { min.x, min.y, max.z }, { min.x, min.y, min.z }, { min.x, max.y, min.z } }, { max.x - min.x, 0, 0 }, material );
}
uf::stl::vector<int32_t> uf::polymesh::stairs( pod::PolyMesh& mesh, const pod::Vector3f& min, const pod::Vector3f& max, uint32_t steps, int32_t material ) {
	steps = std::max<uint32_t>( 1, steps );
	const float height = max.y - min.y, depth = max.z - min.z;
	const auto rise = [&]( uint32_t k ) { return min.y + height * ( k + 1 ) / steps; }; // (step k's top: k = 0 the lowest, at +z)
	const auto front = [&]( uint32_t k ) { return max.z - depth * k / steps; };
	// (its side: along the bottom, up the back, then each step's tread and riser down to the front)
	uf::stl::vector<pod::Vector3f> outline = { { min.x, min.y, max.z }, { min.x, min.y, min.z }, { min.x, max.y, min.z } };
	for ( uint32_t k = steps; k-- > 0; ) {
		outline.push_back( { min.x, rise( k ), front( k ) } );
		if ( k > 0 ) outline.push_back( { min.x, rise( k - 1 ), front( k ) } );
	}
	return uf::polymesh::prism( mesh, outline, { max.x - min.x, 0, 0 }, material );
}

pod::Vector3f uf::polymesh::normal( const pod::PolyMesh& mesh, int32_t face ) { return ::unit( ::newell( ::positionsOf( mesh, face ) ) ); }
pod::Vector3f uf::polymesh::center( const pod::PolyMesh& mesh, int32_t face ) {
	const auto points = ::positionsOf( mesh, face );
	V3 sum = { 0, 0, 0 };
	for ( const auto& p : points ) sum = sum + p;
	return points.empty() ? sum : sum * ( 1.0f / points.size() );
}
float uf::polymesh::area( const pod::PolyMesh& mesh, int32_t face ) { return 0.5f * ::length( ::newell( ::positionsOf( mesh, face ) ) ); }
bool uf::polymesh::smooth( const pod::PolyMesh& mesh, int32_t half ) {
	const auto& edge = mesh.edges[edgeOf( half )];
	const int32_t a = mesh.halves[half].face, b = mesh.halves[opposite( half )].face;
	if ( a < 0 || b < 0 || a == b || edge.smooth == pod::PolyMesh::HARD ) return false;
	if ( edge.smooth == pod::PolyMesh::SOFT ) return true;
	if ( mesh.smoothing <= 0 ) return false;
	return uf::vector::dot( uf::polymesh::normal( mesh, a ), uf::polymesh::normal( mesh, b ) ) > std::cos( mesh.smoothing * 3.14159265f / 180.0f );
}
pod::PolyMesh::Mapping uf::polymesh::mappingOf( const pod::Vector3f& n ) {
	pod::PolyMesh::Mapping mapping;
	const float x = std::fabs( n.x ), y = std::fabs( n.y ), z = std::fabs( n.z );
	if ( y >= x && y >= z ) { mapping.u = { 1, 0, 0 }; mapping.v = { 0, 0, 1 }; } // (a floor or a ceiling: v to +z, its top to -z)
	else if ( x >= z ) { mapping.u = { 0, 0, -1 }; mapping.v = { 0, -1, 0 }; }
	else { mapping.u = { 1, 0, 0 }; mapping.v = { 0, -1, 0 }; }
	return mapping;
}
pod::Vector2f uf::polymesh::uvOf( const pod::PolyMesh::Mapping& mapping, const pod::Vector3f& p ) {
	return {
		uf::vector::dot( p, mapping.u ) / ( mapping.scale.x != 0 ? mapping.scale.x : 1.0f ) + mapping.offset.x,
		uf::vector::dot( p, mapping.v ) / ( mapping.scale.y != 0 ? mapping.scale.y : 1.0f ) + mapping.offset.y,
	};
}

int32_t uf::polymesh::pick( const pod::PolyMesh& mesh, const pod::Vector3f& origin, const pod::Vector3f& direction, float* distance ) {
	int32_t best = -1;
	float nearest = INFINITY;
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const V3 n = uf::polymesh::normal( mesh, (int32_t) f );
		const float facing = uf::vector::dot( direction, n );
		if ( !( facing < 0 ) ) continue; // (from behind, or along it)
		const auto points = ::positionsOf( mesh, (int32_t) f );
		const float t = uf::vector::dot( points[0] - origin, n ) / facing;
		if ( !( t > 0 ) || t >= nearest ) continue;
		// (where it meets its plane, inside its outline there: a crossing count, flat on the plane)
		const V3 at = origin + direction * t;
		const V3 u = ::unit( uf::vector::cross( n, std::fabs( n.x ) < 0.9f ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 } ) ), v = uf::vector::cross( n, u );
		const V2 p = { uf::vector::dot( at, u ), uf::vector::dot( at, v ) };
		bool inside = false;
		for ( size_t i = 0, j = points.size() - 1; i < points.size(); j = i++ ) {
			const V2 a = { uf::vector::dot( points[i], u ), uf::vector::dot( points[i], v ) }, b = { uf::vector::dot( points[j], u ), uf::vector::dot( points[j], v ) };
			if ( ( a.y > p.y ) != ( b.y > p.y ) && p.x < ( b.x - a.x ) * ( p.y - a.y ) / ( b.y - a.y ) + a.x ) inside = !inside;
		}
		if ( !inside ) continue;
		nearest = t;
		best = (int32_t) f;
	}
	if ( distance ) *distance = nearest;
	return best;
}
void uf::polymesh::triangulate( const pod::PolyMesh& mesh, pod::PolyMesh::Triangles& out ) {
	out = {};
	uf::stl::vector<V3> normals( mesh.faces.size(), V3{ 0, 0, 0 } );
	uf::stl::vector<int32_t> order;
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		normals[f] = uf::polymesh::normal( mesh, (int32_t) f );
		order.emplace_back( (int32_t) f );
	}
	std::stable_sort( order.begin(), order.end(), [&]( int32_t a, int32_t b ) { return mesh.faces[a].material < mesh.faces[b].material; } );
	uf::stl::vector<V2> flat;
	uf::stl::vector<uint32_t> corners;
	for ( const auto face : order ) {
		const V3& n = normals[face];
		if ( uf::vector::dot( n, n ) <= 0 ) continue; // (no area: nothing to draw)
		const int32_t material = mesh.faces[face].material;
		if ( out.parts.empty() || out.parts.back().material != material ) out.parts.push_back( { material, (uint32_t) out.indices.size(), 0 } );
		// (flat on its plane: t, b and its normal turn as x, y and z do, so it is counter-clockwise there as it is round its normal)
		const V3 t = ::unit( uf::vector::cross( n, std::fabs( n.x ) < 0.9f ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 } ) );
		const V3 b = uf::vector::cross( n, t );
		const auto halves = uf::polymesh::halvesOf( mesh, face );
		const uint32_t base = (uint32_t) out.vertices.size();
		flat.clear();
		for ( const auto half : halves ) {
			const V3& p = mesh.vertices[mesh.halves[half].vertex].position;
			flat.push_back( { uf::vector::dot( p, t ), uf::vector::dot( p, b ) } );
			out.vertices.push_back( { p, ::cornerNormal( mesh, half, normals ), uf::polymesh::uvOf( mesh.faces[face].mapping, p ) } );
		}
		corners.clear();
		::ears( flat, corners );
		for ( size_t i = 0; i < corners.size(); i += 3 ) {
			for ( size_t k = 0; k < 3; ++k ) out.indices.emplace_back( base + corners[i + k] );
			out.faces.emplace_back( face );
		}
		out.parts.back().count = (uint32_t) out.indices.size() - out.parts.back().first;
	}
}

uf::stl::vector<uf::stl::string> uf::polymesh::validate( const pod::PolyMesh& mesh, float flatness ) {
	uf::stl::vector<uf::stl::string> problems;
	if ( mesh.halves.size() != mesh.edges.size() * 2 ) { problems.emplace_back( FMT_FORMAT( "{} halves for {} edges", mesh.halves.size(), mesh.edges.size() ) ); return problems; }
	uf::stl::vector<size_t> out( mesh.vertices.size(), 0 );
	for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone ) for ( int32_t k = 0; k < 2; ++k ) {
		const int32_t half = (int32_t) e * 2 + k;
		const auto& h = mesh.halves[half];
		if ( !::liveVertex( mesh, h.vertex ) ) { problems.emplace_back( FMT_FORMAT( "half {} goes to no vertex", half ) ); continue; }
		const int32_t from = uf::polymesh::from( mesh, half );
		if ( ::liveVertex( mesh, from ) ) ++out[from];
		if ( from == h.vertex ) problems.emplace_back( FMT_FORMAT( "half {} goes from its vertex to itself", half ) );
		if ( !::live( mesh, h.next ) || !::live( mesh, h.prev ) ) { problems.emplace_back( FMT_FORMAT( "half {}'s next or prev is gone", half ) ); continue; }
		if ( mesh.halves[h.next].prev != half ) problems.emplace_back( FMT_FORMAT( "half {}'s next does not lead back to it", half ) );
		if ( uf::polymesh::from( mesh, h.next ) != h.vertex ) problems.emplace_back( FMT_FORMAT( "half {} and its next do not meet", half ) );
		if ( h.face >= 0 && !::liveFace( mesh, h.face ) ) problems.emplace_back( FMT_FORMAT( "half {}'s face is gone", half ) );
		if ( mesh.halves[h.next].face != h.face ) problems.emplace_back( FMT_FORMAT( "half {} and its next are of other faces", half ) );
	}
	if ( !problems.empty() ) return problems; // (walking it would go astray)
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const int32_t first = mesh.faces[f].edge;
		if ( !::live( mesh, first ) || mesh.halves[first].face != (int32_t) f ) { problems.emplace_back( FMT_FORMAT( "face {}'s edge is not its own", f ) ); continue; }
		size_t sides = 0;
		int32_t half = first;
		do { ++sides; half = mesh.halves[half].next; } while ( half != first && sides <= mesh.halves.size() );
		if ( half != first ) problems.emplace_back( FMT_FORMAT( "face {} does not close", f ) );
		else if ( sides < 3 ) problems.emplace_back( FMT_FORMAT( "face {} has {} sides", f, sides ) );
	}
	for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) {
		const int32_t first = mesh.vertices[v].edge;
		if ( first < 0 ) { if ( out[v] ) problems.emplace_back( FMT_FORMAT( "vertex {} is said to be alone but has {} edges", v, out[v] ) ); continue; }
		if ( !::live( mesh, first ) || uf::polymesh::from( mesh, first ) != (int32_t) v ) { problems.emplace_back( FMT_FORMAT( "vertex {}'s edge is not out of it", v ) ); continue; }
		bool opens = false;
		size_t round = 0;
		int32_t half = first;
		do {
			if ( uf::polymesh::from( mesh, half ) != (int32_t) v ) break;
			opens |= mesh.halves[half].face < 0;
			++round;
			half = mesh.halves[opposite( half )].next;
		} while ( half != first && round <= mesh.halves.size() );
		if ( half != first || round != out[v] ) problems.emplace_back( FMT_FORMAT( "vertex {}'s ring has {} of its {} edges", v, round, out[v] ) );
		else if ( opens && mesh.halves[first].face >= 0 ) problems.emplace_back( FMT_FORMAT( "vertex {}'s edge is not its open one", v ) );
	}
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const auto points = ::positionsOf( mesh, (int32_t) f );
		const V3 n = ::newell( points );
		if ( ::length( n ) * 0.5f <= 1.0e-8f ) { problems.emplace_back( FMT_FORMAT( "face {} has no area", f ) ); continue; }
		const V3 c = uf::polymesh::center( mesh, (int32_t) f ), u = ::unit( n );
		float most = 0;
		for ( const auto& p : points ) most = std::max( most, std::fabs( uf::vector::dot( p - c, u ) ) );
		if ( most > flatness ) problems.emplace_back( FMT_FORMAT( "face {} is not flat: a corner {} m off it", f, most ) );
	}
	return problems;
}

namespace {
	constexpr uint32_t MAGIC = 0x4D504655; // "UFPM"
	constexpr uint16_t VERSION = 1;
	// what its edges say (none DEFAULT), each its vertices (as written) lower first, in their order: the same whatever order its edges were made in
	struct Said { int32_t a, b; uint8_t smooth; };
	uf::stl::vector<Said> edgesSaid( const pod::PolyMesh& mesh, const uf::stl::vector<int32_t>& index ) {
		uf::stl::vector<Said> said;
		for ( size_t e = 0; e < mesh.edges.size(); ++e ) if ( !mesh.edges[e].gone && mesh.edges[e].smooth != pod::PolyMesh::DEFAULT ) {
			const int32_t a = index[mesh.halves[e * 2].vertex], b = index[mesh.halves[e * 2 + 1].vertex];
			said.push_back( { std::min( a, b ), std::max( a, b ), (uint8_t) mesh.edges[e].smooth } );
		}
		std::sort( said.begin(), said.end(), []( const Said& x, const Said& y ) { return x.a != y.a ? x.a < y.a : x.b < y.b; } );
		return said;
	}
	uf::stl::vector<int32_t> written( const pod::PolyMesh& mesh ) { // (each vertex's index as written: gone ones left out)
		uf::stl::vector<int32_t> index( mesh.vertices.size(), -1 );
		int32_t count = 0;
		for ( size_t v = 0; v < mesh.vertices.size(); ++v ) if ( !mesh.vertices[v].gone ) index[v] = count++;
		return index;
	}
}
// header, vertices, materials, smoothing, faces (their vertices, material, mapping), edges not DEFAULT (their vertices, how)
void uf::polymesh::toStream( const pod::PolyMesh& mesh, uf::stl::writer& w ) {
	w.u32( ::MAGIC );
	w.u16( ::VERSION );
	w.u16( 0 );
	const auto index = ::written( mesh );
	uint32_t count = 0;
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) ++count;
	w.varint( count );
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) { w.f32( v.position.x ); w.f32( v.position.y ); w.f32( v.position.z ); }
	w.varint( mesh.materials.size() );
	for ( const auto& name : mesh.materials ) w.string( name );
	w.f32( mesh.smoothing );
	count = 0;
	for ( const auto& f : mesh.faces ) if ( !f.gone ) ++count;
	w.varint( count );
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const auto vertices = uf::polymesh::verticesOf( mesh, (int32_t) f );
		w.varint( vertices.size() );
		for ( const auto v : vertices ) w.varint( index[v] );
		const auto& face = mesh.faces[f];
		w.zigzag( face.material );
		const auto& m = face.mapping;
		for ( const float value : { m.u.x, m.u.y, m.u.z, m.offset.x, m.v.x, m.v.y, m.v.z, m.offset.y, m.scale.x, m.scale.y } ) w.f32( value );
	}
	const auto edges = ::edgesSaid( mesh, index );
	w.varint( edges.size() );
	for ( const auto& e : edges ) { w.varint( e.a ); w.varint( e.b ); w.u8( e.smooth ); }
}
bool uf::polymesh::fromStream( uf::stl::reader& r, pod::PolyMesh& mesh ) {
	mesh = {};
	if ( r.u32() != ::MAGIC || !r.ok() ) return false;
	if ( r.u16() > ::VERSION ) return false; // (a newer build's)
	r.u16();
	// (a count no more than what is left could hold: a broken file asks for no more than it is)
	const auto counted = [&]( size_t least ) -> int64_t { const uint64_t n = r.varint(); return r.ok() && n * least <= r.remaining() ? (int64_t) n : -1; };
	const int64_t vertices = counted( 12 );
	if ( vertices < 0 ) return false;
	mesh.vertices.reserve( vertices );
	for ( int64_t i = 0; i < vertices; ++i ) {
		const float x = r.f32(), y = r.f32(), z = r.f32();
		uf::polymesh::addVertex( mesh, { x, y, z } );
	}
	const int64_t materials = counted( 1 );
	if ( materials < 0 ) return false;
	for ( int64_t i = 0; i < materials; ++i ) mesh.materials.emplace_back( r.string() );
	mesh.smoothing = r.f32();
	const int64_t faces = counted( 44 );
	if ( faces < 0 ) return false;
	uf::stl::vector<int32_t> loop;
	for ( int64_t i = 0; i < faces; ++i ) {
		const int64_t n = counted( 1 );
		if ( n < 0 ) return false;
		loop.clear();
		for ( int64_t k = 0; k < n; ++k ) loop.emplace_back( (int32_t) r.varint() );
		const int32_t material = (int32_t) r.zigzag();
		float said[10];
		for ( auto& value : said ) value = r.f32();
		if ( !r.ok() ) return false;
		const int32_t face = uf::polymesh::addFace( mesh, loop, material );
		if ( face < 0 ) return false;
		auto& m = mesh.faces[face].mapping;
		m.u = { said[0], said[1], said[2] };
		m.offset.x = said[3];
		m.v = { said[4], said[5], said[6] };
		m.offset.y = said[7];
		m.scale = { said[8], said[9] };
	}
	const int64_t edges = counted( 3 );
	if ( edges < 0 ) return false;
	for ( int64_t i = 0; i < edges; ++i ) {
		const int32_t a = (int32_t) r.varint(), b = (int32_t) r.varint();
		const uint8_t smooth = r.u8();
		if ( !r.ok() || !::liveVertex( mesh, a ) || !::liveVertex( mesh, b ) || smooth > pod::PolyMesh::SOFT ) return false;
		const int32_t half = uf::polymesh::find( mesh, a, b );
		if ( half >= 0 ) mesh.edges[edgeOf( half )].smooth = (pod::PolyMesh::Smooth) smooth;
	}
	return r.ok();
}

ext::json::Value uf::polymesh::encode( const pod::PolyMesh& mesh ) {
	ext::json::Value json;
	const auto index = ::written( mesh );
	const auto numbers = []( std::initializer_list<float> values ) { ext::json::Value array = ext::json::array(); for ( const auto v : values ) array.emplace_back( v ); return array; };
	for ( const auto& v : mesh.vertices ) if ( !v.gone ) json["vertices"].emplace_back( numbers( { v.position.x, v.position.y, v.position.z } ) );
	for ( size_t f = 0; f < mesh.faces.size(); ++f ) if ( !mesh.faces[f].gone ) {
		const auto& face = mesh.faces[f];
		ext::json::Value said;
		for ( const auto v : uf::polymesh::verticesOf( mesh, (int32_t) f ) ) said["vertices"].emplace_back( index[v] );
		if ( face.material >= 0 ) said["material"] = face.material;
		const auto& m = face.mapping;
		said["u"] = numbers( { m.u.x, m.u.y, m.u.z, m.offset.x } );
		said["v"] = numbers( { m.v.x, m.v.y, m.v.z, m.offset.y } );
		if ( m.scale.x != 1 || m.scale.y != 1 ) said["scale"] = numbers( { m.scale.x, m.scale.y } );
		json["faces"].emplace_back( said );
	}
	for ( const auto& e : ::edgesSaid( mesh, index ) ) {
		ext::json::Value pair = ext::json::array();
		pair.emplace_back( e.a );
		pair.emplace_back( e.b );
		json[e.smooth == pod::PolyMesh::HARD ? "hard" : "soft"].emplace_back( pair );
	}
	for ( const auto& name : mesh.materials ) json["materials"].emplace_back( name );
	if ( mesh.smoothing != 0 ) json["smoothing"] = mesh.smoothing;
	return json;
}
bool uf::polymesh::decode( const ext::json::Value& json, pod::PolyMesh& mesh ) {
	mesh = {};
	if ( !json.is_object() ) return false;
	const auto vector = []( const ext::json::Value& array, size_t at, float fallback ) { return array.is_array() && at < array.size() ? array[at].as<float>( fallback ) : fallback; };
	if ( json.contains( "vertices" ) && json["vertices"].is_array() ) for ( size_t i = 0; i < json["vertices"].size(); ++i ) {
		const auto& p = json["vertices"][i];
		uf::polymesh::addVertex( mesh, { vector( p, 0, 0 ), vector( p, 1, 0 ), vector( p, 2, 0 ) } );
	}
	if ( json.contains( "materials" ) && json["materials"].is_array() ) for ( size_t i = 0; i < json["materials"].size(); ++i ) mesh.materials.emplace_back( json["materials"][i].as<uf::stl::string>( "" ) );
	if ( json.contains( "smoothing" ) ) mesh.smoothing = json["smoothing"].as<float>( 0.0f );
	if ( json.contains( "faces" ) && json["faces"].is_array() ) for ( size_t i = 0; i < json["faces"].size(); ++i ) {
		const auto& said = json["faces"][i];
		if ( !said.is_object() || !said.contains( "vertices" ) || !said["vertices"].is_array() ) return false;
		uf::stl::vector<int32_t> loop;
		for ( size_t k = 0; k < said["vertices"].size(); ++k ) loop.emplace_back( said["vertices"][k].as<int32_t>( -1 ) );
		const int32_t face = uf::polymesh::addFace( mesh, loop, said.contains( "material" ) ? said["material"].as<int32_t>( -1 ) : -1 );
		if ( face < 0 ) return false;
		auto& m = mesh.faces[face].mapping;
		if ( said.contains( "u" ) ) { const auto& u = said["u"]; m.u = { vector( u, 0, m.u.x ), vector( u, 1, m.u.y ), vector( u, 2, m.u.z ) }; m.offset.x = vector( u, 3, 0 ); }
		if ( said.contains( "v" ) ) { const auto& v = said["v"]; m.v = { vector( v, 0, m.v.x ), vector( v, 1, m.v.y ), vector( v, 2, m.v.z ) }; m.offset.y = vector( v, 3, 0 ); }
		if ( said.contains( "scale" ) ) m.scale = { vector( said["scale"], 0, 1 ), vector( said["scale"], 1, 1 ) };
	}
	for ( const auto& [ key, smooth ] : { std::pair<const char*, pod::PolyMesh::Smooth>{ "hard", pod::PolyMesh::HARD }, { "soft", pod::PolyMesh::SOFT } } ) {
		if ( !json.contains( key ) || !json[key].is_array() ) continue;
		for ( size_t i = 0; i < json[key].size(); ++i ) {
			const int32_t a = (int32_t) vector( json[key][i], 0, -1 ), b = (int32_t) vector( json[key][i], 1, -1 );
			if ( !::liveVertex( mesh, a ) || !::liveVertex( mesh, b ) ) continue;
			const int32_t half = uf::polymesh::find( mesh, a, b );
			if ( half >= 0 ) mesh.edges[edgeOf( half )].smooth = smooth;
		}
	}
	return true;
}
