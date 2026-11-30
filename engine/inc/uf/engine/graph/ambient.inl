// What is known of the ambient light about places (see common/ambient.slangh for what an object does with it): a set of probes, each a cube of colours (+x -x +y -y +z -z in world axes) at a place, that whatever knows the light of a map
// (an importer, a script) makes, and that an object that moves, or that was not made with its place's light, can be given the nearest of as it goes (see uf::graph::followAmbient)
#include <uf/utils/memory/unordered_map.h>
#include <uf/utils/memory/vector.h>

namespace pod {
	struct UF_API AmbientProbes {
		struct Probe {
			pod::Vector3f position = {};
			pod::Vector3f cube[6] = {};
		};
		uf::stl::vector<Probe> probes;
		float cell = 4.0f; // (metres: the grid they are found by; a query reaches a cell, so no further than that)
		uf::stl::unordered_map<uint64_t, uf::stl::vector<uint32_t>> grid;

		void add( const pod::Vector3f& position, const pod::Vector3f* cube ) {
			const uint32_t index = (uint32_t) probes.size();
			auto& probe = probes.emplace_back();
			probe.position = position;
			for ( size_t i = 0; i < 6; ++i ) probe.cube[i] = cube[i];
			grid[key( position )].push_back( index );
		}
		bool empty() const { return probes.empty(); }
		void clear() { probes.clear(); grid.clear(); }
		// the light about a place: the probes within `radius` of it (up to a cell), the nearer counting more. False when there are none
		bool sample( const pod::Vector3f& position, pod::Vector3f* cube, float radius = 4.0f ) const;

		uint64_t key( const pod::Vector3f& position ) const { return key( cellOf( position.x ), cellOf( position.y ), cellOf( position.z ) ); }
		int64_t cellOf( float v ) const { return (int64_t) std::floor( v / cell ); }
		static uint64_t key( int64_t x, int64_t y, int64_t z ) { return ( (uint64_t) ( x + 1048576 ) & 0x1FFFFF ) | ( ( (uint64_t) ( y + 1048576 ) & 0x1FFFFF ) << 21 ) | ( ( (uint64_t) ( z + 1048576 ) & 0x1FFFFF ) << 42 ); }
	};
}
