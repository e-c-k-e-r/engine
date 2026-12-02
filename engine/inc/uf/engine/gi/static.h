#pragma once

#include <uf/config.h>
#include <uf/engine/gi/brick.h>
#include <uf/engine/graph/graph.h>

#if !UF_ENV_DREAMCAST
namespace uf {
	namespace gi {
		constexpr uint32_t GI_HEADER_WORDS = 32;
		constexpr uint32_t GI_ENTRIES_PER_BRICK = 585;
		constexpr uint32_t GI_LATTICE_LEVELS = 4;
		constexpr uint32_t GI_PASSES = 15;
		// debug view indices: voxels 6, lattice 7-10, mover levels 11-14, mover faces 15
		constexpr uint32_t GI_CASCADE_PASSES = 5;
		constexpr uint32_t GI_CASCADE_PROBES = 32;
		constexpr uint32_t GI_PROXY_FACE = 25;
		constexpr uint32_t GI_PROXY_ENTRIES = 32 * 6 * GI_PROXY_FACE;
		constexpr uint32_t GI_CASCADE_PROBE_COUNT = 32768 + 4096 + 512 + 64; // the probes of all the cascades
		constexpr uint32_t GI_CASCADE_ENTRIES = 32768 * 16 + 4096 * 64 + 512 * 256 + 64 * 1024 + GI_CASCADE_PROBE_COUNT + GI_PROXY_ENTRIES;
		// how many passes there are: the cascades are an option
		bool UF_API cascadesOn();
		constexpr uint32_t GI_PASS_WIDTH = 4096;
		// movers voxelized each frame into a volume about the eye; `engine.scenes.gi.dynamic` turns it off
		constexpr uint32_t GI_DYNAMIC_N = 128;
		constexpr uint32_t GI_DYNAMIC_VOXELS = GI_DYNAMIC_N * GI_DYNAMIC_N * GI_DYNAMIC_N;
		constexpr uint32_t GI_DYNAMIC_TRIANGLES = 131072;
		constexpr uint32_t GI_DYNAMIC_INSTANCES = 1024;
		constexpr uint32_t GI_DYNAMIC_BRICKS = 16 * 16 * 16; // of 8 voxels a side, in the volume
		constexpr uint32_t GI_DYNAMIC_POOL = 512;
		constexpr uint32_t GI_DYNAMIC_FIELD_WORDS = GI_DYNAMIC_VOXELS * 3 + GI_DYNAMIC_BRICKS + 16 + GI_DYNAMIC_BRICKS;
		constexpr uint32_t GI_DYNAMIC_LEVELS = 7;
		constexpr uint32_t GI_DYNAMIC_RADIANCE = GI_DYNAMIC_VOXELS + ( GI_DYNAMIC_VOXELS >> 3 ) + ( GI_DYNAMIC_VOXELS >> 6 ) + ( GI_DYNAMIC_VOXELS >> 9 ) + ( GI_DYNAMIC_VOXELS >> 12 ) + ( GI_DYNAMIC_VOXELS >> 15 ) + ( GI_DYNAMIC_VOXELS >> 18 );
		bool UF_API dynamicOn();
		extern UF_API bool dynamicActive;
		// triangles of the moving world, shared out among threads
		extern UF_API uint32_t dynamicTriangles;
		constexpr uint32_t GI_DYNAMIC_LANES = 16;
		// dynamic instances as the voxelizing pass reads them (count, total triangles, then per instance)
		bool UF_API dynamics( pod::Graph::Storage& storage, const uf::stl::vector<uint32_t>& instances, const uf::stl::vector<uint32_t>& triangles );
		// The static surfaces of a graph (the nodes of its world, `worldspawn`, and any that say `gi.static` in their metadata) as they are loaded now: for each slice of the partition the mesh is cut by (the `auxID`
		// of its draws), the grid of the triangles of its draws that are loaded, in the world, with their shading normals and the indices of their materials in the scene's (the grids are of the size
		// `engine.scenes.gi.voxel` and band `engine.scenes.gi.band`). A slice is made again when its draws are not the ones it was made of, and dropped when it has none: so a graph that streams has what it has loaded.
		// Of the one mesh `meshID` is (what is called when a graph has loaded or changed one: they come after the graph is processed), or of every mesh of the graph when it is -1. Nothing is done unless
		// `engine.scenes.gi.static` is set. Returns how many slices were made again or dropped.
		size_t UF_API meshChanged( pod::Graph& graph, int32_t meshID = -1 );
		// uploads the grid to the shaders, true when a buffer was remade
		bool UF_API upload( pod::Graph::Storage& storage );
		// frames left after a grid is made in which all its surface radiance is made each frame, so the field fills
		extern UF_API uint32_t warmFrames;
		// dynamic bodies as shapes: up to `maxCount` nearest to `eye`
		constexpr uint32_t PROXIES = 32;
		uint32_t UF_API gatherProxies( pod::Vector4f* center, pod::Vector4f* extent, pod::Vector4f* rotation, pod::Vector4f* albedo, uint32_t maxCount, const pod::Vector3f& eye );
	}
}
#endif
