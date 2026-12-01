#pragma once

#include <uf/config.h>
#include <uf/engine/gi/brick.h>
#include <uf/engine/graph/graph.h>

#if !UF_ENV_DREAMCAST
namespace uf {
	namespace gi {
		// (what the shaders and the passes that make the radiance share: see common/gistatic.slangh and common/giradiance.slangh)
		constexpr uint32_t GI_HEADER_WORDS = 32; // of the buffer of pages, before the table of the cells of the lattice
		constexpr uint32_t GI_ENTRIES_PER_BRICK = 585; // of the radiance of a brick: 8 x 8 x 8 voxels, then 4^3, 2^3 and 1 of the levels above them
		constexpr uint32_t GI_LATTICE_LEVELS = 4; // above the bricks: cells of 2, 4, 8 and 16 bricks a side
		constexpr uint32_t GI_PASSES = 6; // that make the radiance: the voxels at the surface (1), the levels above them in the bricks (2) and the four levels of the lattice (3 to 6)
		constexpr uint32_t GI_CASCADE_PASSES = 5; // after those, when `engine.scenes.gi.cascades` is set: which probes are in what is solid (7), and the radiance cascades, from the coarsest (8) to the finest (11)
		constexpr uint32_t GI_CASCADE_PROBES = 32; // of the finest, along a side (and half of that for each cascade after)
		constexpr uint32_t GI_CASCADE_PROBE_COUNT = 32768 + 4096 + 512 + 64; // the probes of all the cascades
		constexpr uint32_t GI_CASCADE_ENTRIES = 32768 * 16 + 4096 * 64 + 512 * 256 + 64 * 1024 + GI_CASCADE_PROBE_COUNT; // what the cascades hold: the probes of each times its directions (16, 64, 256, 1024), and a word for each probe, 1 when it is in the air
		// how many passes there are: the cascades are an option
		bool UF_API cascadesOn();
		constexpr uint32_t GI_PASS_WIDTH = 4096; // the passes are over a list: the thread of an index is x + y * this
		// The static surfaces of a graph (the nodes of its world, `worldspawn`, and any that say `gi.static` in their metadata) as they are loaded now: for each slice of the partition the mesh is cut by (the `auxID`
		// of its draws), the grid of the triangles of its draws that are loaded, in the world, with their shading normals and the indices of their materials in the scene's (the grids are of the size
		// `engine.scenes.gi.voxel` and band `engine.scenes.gi.band`). A slice is made again when its draws are not the ones it was made of, and dropped when it has none: so a graph that streams has what it has loaded.
		// Of the one mesh `meshID` is (what is called when a graph has loaded or changed one: they come after the graph is processed), or of every mesh of the graph when it is -1. Nothing is done unless
		// `engine.scenes.gi.static` is set. Returns how many slices were made again or dropped.
		size_t UF_API meshChanged( pod::Graph& graph, int32_t meshID = -1 );
		// What the shaders read of the grid (`storage.giStatic`) when it has changed: a buffer of pages (a header of 16 words: 1 when there is a grid, the lowest brick cell, how many cells there are of each axis, the
		// size of a voxel, of a brick and of the band, and how many bricks; then a word for each cell of the lattice about the bricks, the index of the brick that is there or 0xFFFFFFFF) and a buffer of the voxels
		// of the bricks one after another (Voxel, 12 bytes). True when a buffer had to be made again, which is when the shaders have to be given it again.
		// (the header, in words: 0 is whether there is a grid, 1-3 the lowest cell of the lattice, 4-6 how many cells of each axis, 7 8 9 the size of a voxel, a brick and the band, 10 how many bricks, 11 how many voxels
		// are at the surface, 12-15 where the levels of the lattice start in the buffer of them, 16 where the cells of the bricks are, 17 how much of the static world's light a lightmapped surface is given: `engine.scenes.gi.lightmapped`)
		bool UF_API upload( pod::Graph::Storage& storage );
	}
}
#endif
