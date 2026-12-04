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
		constexpr uint32_t GI_PASSES = 15; // that make the radiance, in order: what moves is voxelized (1 makes its volume ready, 2 puts the triangles in it, 3 makes the voxels of them), the voxels of the static world at the surface (4), what moves is lit (5), the levels above the
		// voxels in the bricks (6), the four levels of the lattice (7 to 10), the levels above the voxels of what moves (11 in its bricks, 12 to 14 above them) and the light of the faces of the shapes of what moves (15: a debug view)
		constexpr uint32_t GI_CASCADE_PASSES = 5; // after those, when `engine.scenes.gi.cascades` is set: which probes are in what is solid (16), and the radiance cascades, from the coarsest (17) to the finest (20)
		constexpr uint32_t GI_CASCADE_PROBES = 32; // of the finest, along a side (and half of that for each cascade after)
		constexpr uint32_t GI_PROXY_FACE = 25; // the samples of a face of a shape of what moves, 5 x 5
		constexpr uint32_t GI_PROXY_ENTRIES = 32 * 6 * GI_PROXY_FACE; // the light of the faces of each of the shapes of what moves: at the start of the buffer of the cascades
		constexpr uint32_t GI_CASCADE_PROBE_COUNT = 32768 + 4096 + 512 + 64; // the probes of all the cascades
		constexpr uint32_t GI_CASCADE_ENTRIES = 32768 * 16 + 4096 * 64 + 512 * 256 + 64 * 1024 + GI_CASCADE_PROBE_COUNT + GI_PROXY_ENTRIES; // what the cascades hold: the light of the faces of the shapes of what moves first (GI_PROXY_ENTRIES: 6 faces of 25 samples for each of 32, which are there when the cascades are not), the probes of each times its directions (16, 64, 256, 1024), and a word for each probe, 1 when it is in the air
		// how many passes there are: the cascades are an option
		bool UF_API cascadesOn();
		// Which of the lights can be seen from each voxel of the grid (`engine.scenes.gi.lightmasks`, default on; common/giradiance.slangh `giLightMaskPass`): made once for the lights that do not move, a part of the voxels a frame, before the
		// voxels are lit. A voxel has a word for the epoch of the lights its mask was made for and then the mask, a bit for each light of the buffer (`lightWords` words of them: `lights.max` of the config, 32 a word); a mask that is not of
		// this frame's epoch is not read, and every light is one that can reach the voxel, as it was.
		constexpr uint32_t GI_LIGHT_PASS = 22; // the bits of the masks, a thread for 4 lights of a voxel
		constexpr uint32_t GI_LIGHT_DONE_PASS = 23; // and then, when every light of a voxel has had its turn, the epoch the masks are good for
		constexpr uint32_t GI_LIGHT_SPREAD = 256; // in how many frames the masks of all the voxels are made: a voxel of each brick every frame for each 512 / this
		bool UF_API lightMasksOn();
		// How many words a mask has, so how many lights it can say anything of (32 a word: a light past them is never left out). The buffer starts with a word that says (GI_LIGHT_MASK_HEADER) and then has the voxels' masks, each after
		// its epoch. The words are as many as the entries of the lights' buffer need, a power of two of them, up to the 8 of the 256 entries a buffer has (`lightWordsMax`): a scene of 47 lights has 2, whatever `lights.max` is. The scene says how
		// many lights it has every frame (`wantLightWords`: the lights of the buffer, which a light that is spawned is one of), and when the masks have no room for them the buffer is made again, bigger (`growLightMasks`, by the graph's
		// tick: it is never smaller until the grid is uploaded again, so a scene whose lights come and go does not make it again every time). A frame that was recorded with the buffer it had is read with the words it has: they are in it
		constexpr uint32_t GI_LIGHT_MASK_HEADER = 1;
		uint32_t UF_API lightWordsMax();
		uint32_t UF_API lightWordsFor( size_t lights );
		void UF_API wantLightWords( size_t lights );
		// the words the masks of `bricks` bricks are to have when they have `current` and the lights need `wanted`: the most that a buffer of `limit` bytes holds (`current` when it cannot grow)
		uint32_t UF_API lightWordsToGrow( uint32_t current, uint64_t bricks, uint32_t wanted, uint64_t limit );
		bool UF_API growLightMasks( pod::Graph::Storage& storage ); // whether the buffer is another one (the renderer is to be told: it is bound again)
		// What the masks depend on: the places, ranges and cones of the lights that do not move (a light with a sun's direction is always a candidate, and so is one that moves), where they are in the buffer. Never 0, which is no epoch
		uint32_t UF_API lightEpoch( const pod::Light* lights, size_t count );
		// A light that is not where it was every frame (a lamp that swings, one that a script moves) would have the masks made again for ever: while the epoch keeps changing (3 times, each within 60 frames of the one before) there is
		// none (0: the masks are not made and not used) until it has stayed as it is for 120 frames
		struct UF_API LightEpochGuard {
			uint32_t epoch = 0, changes = 0, since = 0;
			uint32_t update( uint32_t raw ); // once a frame: the epoch the masks are to be made for
		};
		void UF_API setLightEpoch( uint32_t epoch ); // (what the uniforms give the shaders: the last the lights of the frame made)
		uint32_t UF_API currentLightEpoch(); // (through the guard, once a frame)
		constexpr uint32_t GI_SCREEN_PASS = 21; // after the cascades: the light the grid gives a pixel, for one pixel in four (`engine.scenes.gi.screen`: 2 is every second pixel across and down, 1 every pixel)
		uint32_t UF_API screenFactor();
		bool UF_API screenOn();
		constexpr uint32_t GI_PASS_WIDTH = 4096; // the passes are over a list: the thread of an index is x + y * this
		// What moves is voxelized every frame into a volume about the eye (the same voxels, band and distance as the static world's, not bricks: GI_DYNAMIC_N along a side, from a corner that is a multiple of 16 voxels): every instance
		// that is not of the static world, up to GI_DYNAMIC_INSTANCES of them and GI_DYNAMIC_TRIANGLES triangles in all. `engine.scenes.gi.dynamic` (default on) turns it off
		constexpr uint32_t GI_DYNAMIC_N = 128;
		constexpr uint32_t GI_DYNAMIC_VOXELS = GI_DYNAMIC_N * GI_DYNAMIC_N * GI_DYNAMIC_N;
		constexpr uint32_t GI_DYNAMIC_TRIANGLES = 131072; // (a triangle is named by 17 bits in the key of a voxel)
		constexpr uint32_t GI_DYNAMIC_INSTANCES = 1024;
		constexpr uint32_t GI_DYNAMIC_BRICKS = 16 * 16 * 16; // of 8 voxels a side, in the volume
		constexpr uint32_t GI_DYNAMIC_POOL = 512; // how many of them the passes that go over the bricks that have any have threads for (they step on for the rest)
		constexpr uint32_t GI_DYNAMIC_FIELD_WORDS = GI_DYNAMIC_VOXELS * 3 + GI_DYNAMIC_BRICKS + 16 + GI_DYNAMIC_BRICKS; // a key for each voxel (all ones: none), then the voxel's first and second word, then a word for each brick (bit 0 when any voxel of it was reached, bit 1 when what moved this tick is in it, bit 2 when it is in the list), the boxes about the bricks that have any and about those of what moved (6 words each), how many are in the list and the frame (16 words with those), and the list
		constexpr uint32_t GI_DYNAMIC_LEVELS = 7; // of the radiance: the voxels, then 2, 4, 8, 16, 32 and 64 of them across
		constexpr uint32_t GI_DYNAMIC_RADIANCE = GI_DYNAMIC_VOXELS + ( GI_DYNAMIC_VOXELS >> 3 ) + ( GI_DYNAMIC_VOXELS >> 6 ) + ( GI_DYNAMIC_VOXELS >> 9 ) + ( GI_DYNAMIC_VOXELS >> 12 ) + ( GI_DYNAMIC_VOXELS >> 15 ) + ( GI_DYNAMIC_VOXELS >> 18 );
		bool UF_API dynamicOn();
		// whether there is anything that moves to voxelize: the passes that do it take no threads when there is not (and are recorded again when this changes)
		extern UF_API bool dynamicActive;
		// how many triangles there are of it, and the threads each has in the pass that puts them in the volume (a triangle that reaches many voxels is shared out among them: one thread went through all of them one after another)
		extern UF_API uint32_t dynamicTriangles;
		constexpr uint32_t GI_DYNAMIC_LANES = 16;
		// Whether the volume of what moves is what the frame before made of it, so that the passes that make it (1 to 3: clear, put the triangles in, make the voxels) have nothing to do and the ones that light it and make its levels
		// go on: nothing that is drawn has moved, come or gone, and the volume is about the same cell of the eye, for `STILL_FRAMES` of the frames the uniforms were made for. `changed` is what the graph's tick said since the last
		// frame (it comes after the uniforms are made, so what starts to move shows a frame late: the volume is a frame behind it once, and made again the frame after), `warm` that the field is being made whole (see warmFrames)
		constexpr uint32_t STILL_FRAMES = 2;
		struct UF_API DynamicStill {
			uint32_t frames = 0;
			bool valid = false;
			pod::Vector3i cell = {};
			bool update( bool changed, const pod::Vector3f& eye, float voxelSize, bool warm );
		};
		// the graph's tick says something that is drawn moved, came or went (or its buffers were made again): the volume is made again until it has been still for a while
		void UF_API dynamicTouched();
		// how many times it was said: a number that is not the same as it was when what is drawn moved (a skinned pose, a body, what came or went), for what is kept of a view that stands still, see `rt.accumulate`
		uint64_t UF_API dynamicVersion();
		// Whether the field has what it is going to have: nothing that lights it has changed for `IDLE_FRAMES` (120) of the frames the uniforms were made for (what moves, the lights, the lightmaps, the shapes of the bodies, the ambient light and
		// the grid itself), so the passes that make it again (the lighting of the voxels, the levels above them, the probes of the cascades) are done for one part in `IDLE_SPREAD` of what they are done for in a frame, as a safety net: a
		// change that nothing here saw is found in about a second, and what it is is a field that has settled being looked at again, not one that is made again as it is. `engine.scenes.gi.idle` is how many frames that is, 0 for never
		constexpr uint32_t IDLE_FRAMES = 120; // (`engine.scenes.gi.idle` is how many: 0 is none)
		constexpr uint32_t IDLE_SPREAD = 16;
		struct UF_API FieldIdle {
			uint32_t frames = 0;
			bool update( bool changed, bool warm, uint32_t needed );
		};
		// the lights, the lightmaps or the like changed what the voxels are lit by (what moves and the grid say it by dynamicTouched)
		void UF_API fieldTouched();
		// a hash of the lights that does not depend on their order, on where their shadow maps are in the shader's arrays or on the matrices of the maps (a sun's cascades follow the eye by texels: what they change is the resolution of a shadow): when it differs the field has to be looked at again
		uint64_t UF_API lightsHash( const pod::Light* lights, size_t count );
		// a hash of the shapes of the bodies, in any order
		uint64_t UF_API proxiesHash( const pod::Vector4f* center, const pod::Vector4f* extent, const pod::Vector4f* rotation, const pod::Vector4f* albedo, uint32_t count );
		// whether this frame's field is one that has settled: the decision is made once a frame, by the first to ask. `inputs` is a hash of the shapes and the ambient light, `warm` that the field is being made whole
		bool UF_API fieldIdle( uint64_t inputs, bool warm );
		// whether this frame's volume is as the last: the decision is made once a frame (by the first to ask), for every uniform that is made
		bool UF_API dynamicFrozen( const pod::Vector3f& eye, bool warm );
		// The instances that are not of the static world (their index among all the instances, and how many triangles each has), as the pass that voxelizes them reads them (`storage.buffers.giDynDraws`: the count, the triangles in all, then
		// for each the instance and the triangles before it), and the buffers of the volume: made when the instances change. True when a buffer had to be made again
		bool UF_API dynamics( pod::Graph::Storage& storage, const uf::stl::vector<uint32_t>& instances, const uf::stl::vector<uint32_t>& triangles );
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
		// How many frames are left of the ones after a grid is made in which the radiance of its voxels at the surface is all made each frame (see `engine.scenes.gi.spread`): the field has to fill, and a part of the voxels a frame would make that take that many
		// times longer. The scene counts it down, and gives the shaders a frame number of all ones for as long
		extern UF_API uint32_t warmFrames;
		// What moves, as the shapes of the bodies that are not the world (see SettingsProxies in common/structs.slangh): up to `maxCount` of the physics' dynamic bodies, the nearest to `eye` first, as the centre and the
		// shape (1 a sphere, 2 a box, 3 a capsule along its y), the half extents with the radius of a sphere about the shape in w, the orientation and the albedo (`gi.albedo` of the entity's metadata, else a grey). Returns
		// how many there are. The main thread's: the poses are the ones presented to the entities
		constexpr uint32_t PROXIES = 32;
		uint32_t UF_API gatherProxies( pod::Vector4f* center, pod::Vector4f* extent, pod::Vector4f* rotation, pod::Vector4f* albedo, uint32_t maxCount, const pod::Vector3f& eye );
	}
}
#endif
