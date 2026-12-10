#if UF_USE_VALVE
#include <uf/ext/valve/nav.h>
#include <uf/ext/valve/common.h>

#include <algorithm>
#include <cstring>

namespace {
	// read from a file: nothing past the end, after that reads 0 and `bad` is set
	struct Reader {
		const uint8_t* data; size_t size, at = 0; bool bad = false;
		template<typename T> T get() {
			T value = {};
			if ( bad || at + sizeof( T ) > size ) { bad = true; return value; }
			std::memcpy( &value, data + at, sizeof( T ) ); at += sizeof( T );
			return value;
		}
		void skip( size_t bytes ) { if ( bad || at + bytes > size ) bad = true; else at += bytes; }
		pod::Vector3f vector() { pod::Vector3f v; v.x = get<float>(); v.y = get<float>(); v.z = get<float>(); return v; }
	};
	struct Ladder { uint32_t id = 0; pod::Vector3f top, bottom; uint32_t topForward = 0, topLeft = 0, topRight = 0, topBehind = 0, bottomArea = 0; };

	// HL2 node graph (`maps/graphs/<map>.ain`, version 37): per node origin, yaw, hull offset height for the 10 hulls, kind (1 byte, +4 more), and links with the move each hull takes
	// only ground nodes are kept, each a small area at its height, with the links between them, so the funnel keeps paths off corners
	bool loadAin( Reader& in, uf::nav::Mesh& mesh, uf::stl::string& error, float scale ) {
		auto fail = [&]( const char* why ) { error = why; return false; };
		const uint32_t version = in.get<uint32_t>();
		if ( version != 37 ) return fail( "not a navigation mesh, nor a node graph of a version that is read (37)" );
		in.get<uint32_t>(); // the map's version
		const uint32_t count = in.get<uint32_t>();
		if ( in.bad || count > 100000 ) return fail( "the count of nodes is not one" );
		constexpr uint8_t GROUND = 2;
		constexpr float half = 0.4f;
		mesh = uf::nav::Mesh();
		uf::stl::vector<int32_t> areas( count, -1 );
		for ( uint32_t i = 0; i < count && !in.bad; ++i ) {
			const pod::Vector3f at = impl::convertPos( in.vector(), scale );
			in.get<float>(); in.skip( 10 * sizeof( float ) );
			const uint8_t type = in.get<uint8_t>(); in.skip( 4 );
			if ( in.bad || type != GROUND ) continue;
			uf::nav::Area area;
			area.key = i;
			area.x0 = at.x - half; area.x1 = at.x + half; area.z0 = at.z - half; area.z1 = at.z + half;
			for ( float& y : area.y ) y = at.y;
			areas[i] = (int32_t) mesh.add( area );
		}
		if ( in.bad ) return fail( "the file ends in the middle of a node" );
		const uint32_t links = in.get<uint32_t>();
		if ( in.bad || links > 1000000 ) return fail( "the count of links is not one" );
		for ( uint32_t i = 0; i < links && !in.bad; ++i ) {
			const uint16_t from = in.get<uint16_t>(), to = in.get<uint16_t>();
			uint8_t moves = 0; for ( int hull = 0; hull < 10; ++hull ) moves |= in.get<uint8_t>();
			if ( in.bad ) break;
			if ( !moves || from >= count || to >= count || from == to || areas[from] < 0 || areas[to] < 0 ) continue;
			mesh.link( (uint32_t) areas[from], (uint32_t) areas[to], true );
		}
		if ( in.bad ) return fail( "the file ends in the middle of a link" );
		mesh.finish();
		return true;
	}
}

bool ext::valve::loadNav( const uf::stl::vector<uint8_t>& data, uf::nav::Mesh& mesh, uf::stl::string& error, float scale ) {
	Reader in{ data.data(), data.size() };
	auto fail = [&]( const char* why ) { error = why; return false; };
	const uint32_t magic = in.get<uint32_t>();
	if ( magic != 0xFEEDFACE ) {
		Reader again{ data.data(), data.size() };
		return loadAin( again, mesh, error, scale );
	}
	const uint32_t version = in.get<uint32_t>();
	if ( version < 5 || version > 16 ) return fail( "a version of navigation mesh that is not read (5 to 16)" );
	if ( version >= 10 ) in.get<uint32_t>();
	in.get<uint32_t>();
	if ( version >= 14 ) in.get<uint8_t>(); // analyzed
	mesh = uf::nav::Mesh();
	const uint16_t places = in.get<uint16_t>();
	for ( uint16_t i = 0; i < places && !in.bad; ++i ) {
		const uint16_t length = in.get<uint16_t>();
		if ( in.bad || in.at + length > in.size ) return fail( "a place that is past the end of the file" );
		mesh.places.emplace_back( (const char*) in.data + in.at, length > 0 ? length - 1 : 0 ); // the length has its 0
		in.skip( length );
	}
	if ( version >= 12 ) in.get<uint8_t>(); // has unnamed areas
	const uint32_t count = in.get<uint32_t>();
	if ( in.bad || count > 1000000 ) return fail( "the count of areas is not one" );

	struct Connections { uf::stl::vector<uint32_t> to; };
	uf::stl::vector<Connections> connections( count );
	for ( uint32_t i = 0; i < count && !in.bad; ++i ) {
		uf::nav::Area area;
		area.key = in.get<uint32_t>();
		area.flags = version <= 8 ? in.get<uint8_t>() : ( version < 13 ? in.get<uint16_t>() : in.get<uint32_t>() );
		const pod::Vector3f nw = in.vector(), se = in.vector();
		const float neZ = in.get<float>(), swZ = in.get<float>();
		const pod::Vector3f corners[4] = {
			impl::convertPos( nw, scale ),
			impl::convertPos( pod::Vector3f{ se.x, nw.y, neZ }, scale ),
			impl::convertPos( se, scale ),
			impl::convertPos( pod::Vector3f{ nw.x, se.y, swZ }, scale ),
		};
		area.x0 = std::min( std::min( corners[0].x, corners[1].x ), std::min( corners[2].x, corners[3].x ) ); area.x1 = std::max( std::max( corners[0].x, corners[1].x ), std::max( corners[2].x, corners[3].x ) );
		area.z0 = std::min( std::min( corners[0].z, corners[1].z ), std::min( corners[2].z, corners[3].z ) ); area.z1 = std::max( std::max( corners[0].z, corners[1].z ), std::max( corners[2].z, corners[3].z ) );
		const float xm = ( area.x0 + area.x1 ) * 0.5f, zm = ( area.z0 + area.z1 ) * 0.5f;
		for ( auto& corner : corners ) area.y[( corner.z > zm ? 2 : 0 ) + ( corner.x > xm ? 1 : 0 )] = corner.y;
		for ( int d = 0; d < 4 && !in.bad; ++d ) {
			const uint32_t n = in.get<uint32_t>();
			if ( in.bad || n > 4096 ) return fail( "a count of connections that is not one" );
			for ( uint32_t k = 0; k < n; ++k ) connections[i].to.emplace_back( in.get<uint32_t>() );
		}
		const uint8_t spots = in.get<uint8_t>(); // hiding spots: an id, a place and flags
		for ( uint8_t k = 0; k < spots; ++k ) { in.get<uint32_t>(); in.vector(); in.get<uint8_t>(); }
		if ( version < 15 ) { const uint8_t approach = in.get<uint8_t>(); for ( uint8_t k = 0; k < approach; ++k ) { in.get<uint32_t>(); in.get<uint32_t>(); in.get<uint8_t>(); in.get<uint32_t>(); in.get<uint8_t>(); } }
		if ( version >= 3 ) {
			const uint32_t encounters = in.get<uint32_t>();
			if ( in.bad || encounters > 65536 ) return fail( "a count of encounter paths that is not one" );
			for ( uint32_t k = 0; k < encounters && !in.bad; ++k ) { in.get<uint32_t>(); in.get<uint8_t>(); in.get<uint32_t>(); in.get<uint8_t>(); const uint8_t n = in.get<uint8_t>(); for ( uint8_t s = 0; s < n; ++s ) { in.get<uint32_t>(); in.get<uint8_t>(); } }
		}
		const uint16_t place = in.get<uint16_t>(); // 1 based: 0 is none
		area.place = place > 0 && place <= mesh.places.size() ? (int32_t) place - 1 : -1;
		for ( int d = 0; d < 2 && version >= 7 && !in.bad; ++d ) { const uint32_t n = in.get<uint32_t>(); if ( n > 4096 ) return fail( "a count of ladders that is not one" ); in.skip( 4 * size_t( n ) ); }
		if ( version >= 8 ) { in.get<float>(); in.get<float>(); }
		if ( version >= 11 ) for ( int k = 0; k < 4; ++k ) in.get<float>();
		if ( version >= 16 ) { const uint32_t n = in.get<uint32_t>(); if ( n > 1000000 ) return fail( "a count of visible areas that is not one" ); in.skip( 5 * size_t( n ) ); in.get<uint32_t>(); }
		mesh.add( area );
	}
	if ( in.bad ) return fail( "the file ends in the middle of an area" );
	for ( uint32_t i = 0; i < count; ++i ) for ( uint32_t id : connections[i].to ) { const int32_t to = mesh.index( id ); if ( 0 <= to ) mesh.link( i, (uint32_t) to, false ); }

	// the ladders: a way between the area at its foot and each that it comes out at the top
	if ( version >= 6 ) {
		const uint32_t n = in.get<uint32_t>();
		if ( in.bad || n > 65536 ) return fail( "a count of ladders that is not one" );
		for ( uint32_t i = 0; i < n && !in.bad; ++i ) {
			Ladder ladder;
			ladder.id = in.get<uint32_t>(); in.get<float>(); ladder.top = in.vector(); ladder.bottom = in.vector(); in.get<float>(); in.get<uint32_t>();
			ladder.topForward = in.get<uint32_t>(); ladder.topLeft = in.get<uint32_t>(); ladder.topRight = in.get<uint32_t>(); ladder.topBehind = in.get<uint32_t>(); ladder.bottomArea = in.get<uint32_t>();
			if ( in.bad ) break;
			const int32_t bottom = mesh.index( ladder.bottomArea );
			const pod::Vector3f on = impl::convertPos( ladder.bottom, scale ), off = impl::convertPos( ladder.top, scale );
			if ( bottom < 0 ) continue;
			for ( uint32_t id : { ladder.topForward, ladder.topLeft, ladder.topRight, ladder.topBehind } ) {
				const int32_t top = id ? mesh.index( id ) : -1;
				if ( 0 <= top ) mesh.ladder( (uint32_t) bottom, (uint32_t) top, on, off );
			}
		}
	}
	if ( in.bad ) return fail( "the file ends in the middle of a ladder" );
	mesh.finish();
	return true;
}
#endif
