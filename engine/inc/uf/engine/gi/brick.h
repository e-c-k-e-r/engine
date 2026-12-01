#pragma once

#include <uf/config.h>
#include <uf/utils/math/vector.h>
#include <uf/utils/memory/vector.h>
#include <uf/utils/memory/unordered_map.h>
#include <functional>
#include <mutex>

#if !UF_ENV_DREAMCAST
namespace uf {
	namespace gi {
		// The static part of the world as the light sees it: a signed distance to the surfaces, in bricks of voxels on a lattice that is the same for the whole world (it starts at the origin of the world, a voxel is
		// `voxelSize` of a side), and only the bricks near a surface are made. What owns a brick (a cell of the grid the exporter slices a map by, a room) says when it is loaded and when it is not, and nothing else:
		// the lookup is by where a point is, never by owner, so what two owners hold is one volume. The distance is kept as far as a band of voxels from a surface; past it a voxel has no distance (it is not known). What colour a surface is is not here: a voxel has the index of the material of the surface nearest to it.
		constexpr uint32_t BRICK_SIZE = 8; // voxels along a side of a brick
		constexpr uint32_t BRICK_VOXELS = BRICK_SIZE * BRICK_SIZE * BRICK_SIZE;
		constexpr int16_t VOXEL_UNKNOWN = INT16_MAX;

		struct UF_API Voxel {
			int16_t distance = VOXEL_UNKNOWN; // signed, from -32766 to 32766 over the band (positive on the side the normal of the nearest surface faces: the air of a room)
			uint16_t material = 0; // of the nearest surface: its index in the scene's materials (what the shaders read the albedo of it from), the last one when there are more than 65535
			uint16_t normal = 0; // of the nearest surface, octahedral (8 bits each way): see packNormal
			uint16_t flags = 0;
		};
		static_assert( sizeof(Voxel) == 8, "a voxel is 8 bytes" );

		struct UF_API Brick {
			pod::Vector3i cell = {}; // on the lattice of bricks (the brick of the point p is floor(p / (voxelSize * BRICK_SIZE)))
			uint32_t owner = 0;
			Voxel voxels[BRICK_VOXELS]; // x, then y, then z
		};

		struct UF_API Triangle {
			pod::Vector3f points[3];
			pod::Vector3f normal = { 0, 1, 0 }; // which side is out of the surface (what is in front of it is positive): the normal the surface is shaded with, not the winding's
			uint32_t material = 0; // the index of its material in the scene's
		};

		// the point of the triangle nearest to `point`
		pod::Vector3f UF_API closestPoint( const pod::Vector3f& point, const pod::Vector3f& a, const pod::Vector3f& b, const pod::Vector3f& c );
		uint16_t UF_API packNormal( const pod::Vector3f& normal );
		pod::Vector3f UF_API unpackNormal( uint16_t packed );

		class UF_API BrickGrid {
		public:
			// what owns a brick, by the centre of it (0 for all when it is not set)
			std::function<uint32_t( const pod::Vector3f& )> owner;

			BrickGrid( float voxelSize = 0.25f, uint32_t band = 3 );
			// the band of the triangle (every voxel within it of the triangle) is written, where it is nearer than what is there
			void add( const Triangle& triangle );
			void clear();

			const Brick* find( const pod::Vector3i& cell ) const;
			pod::Vector3i cellOf( const pod::Vector3f& point ) const;
			// what `other` has, where it is nearer than what is here (what adding the triangles of both would have made, whatever the order: the grids are of one voxel size and band, or nothing is done)
			void merge( const BrickGrid& other );
			// the voxel the point is in: NULL when the brick is not there or nothing was near the voxel
			const Voxel* voxelAt( const pod::Vector3f& point ) const;
			// the distance (in metres, within the band) of the voxel the point is in: false when there is none
			bool distance( const pod::Vector3f& point, float& distance ) const;

			float voxelSize() const { return this->m_voxelSize; }
			float brickSize() const { return this->m_voxelSize * BRICK_SIZE; }
			float bandSize() const { return this->m_voxelSize * this->m_band; }
			const uf::stl::vector<Brick>& bricks() const { return this->m_bricks; }
			size_t known() const { return this->m_known; } // the voxels that have a distance
		private:
			Brick& obtain( const pod::Vector3i& cell );
			// whether a voxel of distance `q` is to take the place of one of `existing`: it is nearer, or it is as near and in front where the other is behind (so the order does not matter)
			static bool replaces( int16_t q, int16_t existing );
			float m_voxelSize;
			uint32_t m_band;
			size_t m_known = 0;
			uf::stl::vector<Brick> m_bricks;
			uf::stl::unordered_map<uint64_t, uint32_t> m_index;
		};

		// What comes and goes together as a map streams: a slice of the partition the map is cut by (what the draws of a mesh say they are of, `auxID`), as its own grid, made of the draws of it that are loaded. A slice
		// that is evicted takes only its own surfaces with it (a brick that two share is in both, and the grid the shaders read is the merge of them), and a slice that is loaded again is what it was.
		struct UF_API StaticSlice {
			BrickGrid grid;
			uint64_t signature = 0; // of the draws it was made of (which of them, and how many indices each has: a draw at another level of detail is another one)
			size_t triangles = 0;
		};
		struct UF_API StaticWorld {
			std::mutex mutex; // (a graph is processed and its meshes come in off the thread that uploads)
			uf::stl::unordered_map<uf::stl::string, StaticSlice> slices; // by the node, then the slice
		};
	}
}
#endif
