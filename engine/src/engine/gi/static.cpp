#include <uf/engine/gi/static.h>

#if !UF_ENV_DREAMCAST
#include <uf/utils/mesh/mesh.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/math/matrix.h>
#include <uf/utils/renderer/renderer.h>
#include <uf/engine/ext.h>
#include <uf/utils/serialize/serializer.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/physics.h>
#include <cstring>
#include <climits>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <atomic>
#include <uf/utils/time/time.h>

namespace {
	// where the node is in the world: its own transform and its parents' (a graph is a few levels deep: the count is to not go round a loop that is not meant to be one)
	pod::Matrix4f worldOf( const pod::Graph& graph, const pod::Node& node ) {
		pod::Matrix4f model = uf::matrix::identity();
		int32_t at = node.index;
		for ( size_t depth = 0; 0 <= at && at < (int32_t) graph.nodes.size() && depth < 64; ++depth, at = graph.nodes[at].parent ) model = uf::matrix::multiply( uf::transform::model( graph.nodes[at].transform ), model );
		return model;
	}

	// the triangles of a draw of a mesh, in the world, into `grid`: how many
	size_t addDraw( uf::gi::BrickGrid& grid, const uf::Mesh::View& view, const pod::Matrix4f& model, uint32_t material, int32_t lightmap ) {
		const auto& positions = view["position"]; const auto& indices = view["index"];
		const bool hasNormals = view.has( "normal" ) && view["normal"].valid();
		const bool hasSt = lightmap >= 0 && view.has( "st" ) && view["st"].valid(); // (where on its lightmap a point of the draw is)
		size_t added = 0;
		const size_t triangles = view.index.count / 3;
		for ( size_t t = 0; t < triangles; ++t ) {
			uf::gi::Triangle triangle;
			pod::Vector3f shading = {};
			for ( size_t i = 0; i < 3; ++i ) {
				const size_t index = uf::mesh::fetchIndex( view, indices, t * 3 + i );
				triangle.points[i] = uf::matrix::multiply<float>( model, uf::mesh::fetchVertex( view, positions, index ), 1.0f );
				if ( hasNormals ) shading += uf::mesh::fetchVertex( view, view["normal"], index );
				if ( hasSt ) triangle.st[i] = uf::mesh::fetchVertexAttribute<pod::Vector2f>( view, view["st"], index );
			}
			const pod::Vector3f geometric = uf::vector::cross( triangle.points[1] - triangle.points[0], triangle.points[2] - triangle.points[0] );
			if ( uf::vector::dot( geometric, geometric ) < 1.0e-12f ) continue; // (a sliver: it is no surface)
			shading = uf::matrix::multiply<float>( model, shading, 0.0f );
			triangle.normal = uf::vector::dot( shading, shading ) > 1.0e-8f ? uf::vector::normalize( shading ) : uf::vector::normalize( geometric );
			triangle.material = material;
			triangle.lightmap = hasSt ? lightmap : -1;
			grid.add( triangle );
			++added;
		}
		return added;
	}
}

size_t uf::gi::meshChanged( pod::Graph& graph, int32_t meshID ) {
#if UF_USE_VULKAN
	if ( !uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) ) return 0;
	auto& storage = uf::graph::getStorage( graph );
	const float voxelSize = uf::config["engine"]["scenes"]["gi"]["voxel"].as<float>( 0.25f );
	const uint32_t band = uf::config["engine"]["scenes"]["gi"]["band"].as<uint32_t>( 3 );
	if ( !storage.giWorld ) storage.giWorld = std::make_shared<StaticWorld>();
	auto& world = *storage.giWorld;
	std::lock_guard<std::mutex> lock( world.mutex );

	size_t rebuilt = 0;
	for ( auto& node : graph.nodes ) {
		if ( !( 0 <= node.mesh && node.mesh < (int32_t) graph.meshes.size() ) ) continue;
		if ( 0 <= meshID && node.mesh != meshID ) continue;
		if ( !( node.name == "worldspawn" || node.metadata["gi"]["static"].as<bool>( false ) ) ) continue;

		auto meshIt = storage.meshes.map.find( graph.meshes[node.mesh] );
		auto primitivesIt = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( meshIt == storage.meshes.map.end() ) continue;
		auto& mesh = meshIt->second;
		mesh.updateDescriptor(); // (the views of it are made from its draw commands: what was loaded since they were last made is not in them)
		const uf::stl::vector<pod::Primitive>* primitives = primitivesIt == storage.primitives.map.end() ? NULL : &primitivesIt->second;
		const pod::Matrix4f model = worldOf( graph, node );

		// the draws that are loaded, by the slice they are of
		uf::stl::unordered_map<uint32_t, uf::stl::vector<uint32_t>> draws;
		for ( size_t viewID = 0; viewID < mesh.buffer_views.size(); ++viewID ) {
			const auto& view = mesh.buffer_views[viewID];
			if ( !view.has( "position" ) || !view.has( "index" ) || !view["position"].valid() || !view["index"].valid() || view.index.count < 3 ) continue; // (what is not loaded: a graph that streams)
			draws[primitives && viewID < primitives->size() ? (*primitives)[viewID].instance.auxID : 0].emplace_back( (uint32_t) viewID );
		}

		const uf::stl::string prefix = FMT_FORMAT( "{}:", node.index );
		for ( auto& [slice, ids] : draws ) {
			const uf::stl::string key = FMT_FORMAT( "{}{}", prefix, slice );
			uint64_t signature = 1469598103934665603ull; // (FNV-1a over the draws: which, and what they are of the mesh at the moment)
			for ( uint32_t id : ids ) for ( uint32_t word : { id, (uint32_t) mesh.buffer_views[id].index.count, (uint32_t) mesh.buffer_views[id].index.first } ) signature = ( signature ^ word ) * 1099511628211ull;
			auto it = world.slices.find( key );
			if ( it != world.slices.end() && it->second.signature == signature ) continue;

			auto& made = world.slices[key];
			made.grid = BrickGrid( voxelSize, band );
			made.grid.owner = [slice]( const pod::Vector3f& ) { return (uint32_t) slice; };
			made.triangles = 0;
			for ( uint32_t id : ids ) made.triangles += addDraw( made.grid, mesh.buffer_views[id], model, primitives && id < primitives->size() && 0 <= (*primitives)[id].instance.materialID ? (uint32_t) (*primitives)[id].instance.materialID : 0, primitives && id < primitives->size() ? (*primitives)[id].instance.lightmapID : -1 );
			made.signature = signature;
			++rebuilt;
		}
		// (the slices of this node that have no draw loaded any more are gone with it)
		uf::stl::vector<uf::stl::string> gone;
		for ( auto& [key, slice] : world.slices ) {
			if ( !key.starts_with( prefix ) ) continue;
			if ( draws.find( (uint32_t) std::strtoul( key.c_str() + prefix.size(), NULL, 10 ) ) == draws.end() ) gone.emplace_back( key );
		}
		for ( auto& key : gone ) { world.slices.erase( key ); ++rebuilt; }
	}
	if ( rebuilt > 0 ) storage.giStaticDirty = true;
	return rebuilt;
#else
	return 0;
#endif
}

bool uf::gi::cascadesOn() {
#if UF_USE_VULKAN
	return uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) && uf::config["engine"]["scenes"]["gi"]["cascades"].as<bool>( false );
#else
	return false;
#endif
}

uint32_t uf::gi::screenFactor() {
#if UF_USE_VULKAN
	if ( !cascadesOn() || ext::vulkan::settings::msaa > 1 ) return 1; // (it is the light of the cascades that is made for fewer pixels: the cones' is made for every one, by the same pass)
	return std::clamp( uf::config["engine"]["scenes"]["gi"]["screen"].as<uint32_t>( 2u ), 1u, 8u );
#else
	return 1;
#endif
}
bool uf::gi::screenOn() {
#if UF_USE_VULKAN
	// (the light the grid gives a pixel is made by the pass and by it alone, for every pixel or for one in n: the shading shader had a copy of the gather in it for the pixels that were not given one, which a thousandth of them ran and
	// which was a tenth of the time of the shading, by being in it. A multisampled frame is shaded by a shader that still has it, and has no pass)
	return ext::vulkan::settings::msaa <= 1 && uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false );
#else
	return false;
#endif
}

uint32_t uf::gi::warmFrames = 0;

namespace {
	std::atomic<uint32_t> lightWordsAsked{ 1 }; // (how many words the masks of the lights are asked to have: what the scene's lights need, see uf::gi::wantLightWords)
	// what the buffer of the masks takes: the word that says how many they have, and a word for the epoch of the mask and the mask for each of the voxels
	uint64_t lightMaskBytes( uint64_t bricks, uint32_t words ) { return ( uf::gi::GI_LIGHT_MASK_HEADER + bricks * uf::gi::BRICK_VOXELS * ( uint64_t( words ) + 1 ) ) * sizeof(uint32_t); }
}

bool uf::gi::upload( pod::Graph::Storage& storage ) {
#if UF_USE_VULKAN
	if ( !storage.giStaticDirty || !storage.giWorld ) return false;
	storage.giStaticDirty = false;
	// what the shaders read is the slices merged (one grid: a brick two share is one)
	const auto started = std::chrono::steady_clock::now();
	{
		std::lock_guard<std::mutex> lock( storage.giWorld->mutex );
		auto merged = std::make_shared<BrickGrid>( uf::config["engine"]["scenes"]["gi"]["voxel"].as<float>( 0.25f ), uf::config["engine"]["scenes"]["gi"]["band"].as<uint32_t>( 3 ) );
		for ( auto& [key, slice] : storage.giWorld->slices ) merged->merge( slice.grid );
		storage.giStatic = merged;
	}
	const double mergeMs = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
	const auto& grid = *storage.giStatic;
	const auto& bricks = grid.bricks();
	if ( bricks.empty() ) {
		// (nothing is loaded: the shaders are told there is no grid)
		static const uint32_t nothing[GI_HEADER_WORDS] = {};
		const bool changed = storage.giPass.surface != 0 || storage.giPass.bricks != 0;
		storage.giPass = {};
		storage.giLightWords = 0;
		return storage.buffers.giPages.update( (const void*) nothing, sizeof(nothing) ) || changed;
	}

	pod::Vector3i lo = { INT_MAX, INT_MAX, INT_MAX }, hi = { INT_MIN, INT_MIN, INT_MIN };
	for ( const auto& brick : bricks ) for ( size_t k = 0; k < 3; ++k ) { lo[k] = std::min( lo[k], brick.cell[k] ); hi[k] = std::max( hi[k], brick.cell[k] ); }
	const pod::Vector3ui dims = { uint32_t( hi.x - lo.x + 1 ), uint32_t( hi.y - lo.y + 1 ), uint32_t( hi.z - lo.z + 1 ) };
	const uint64_t cells = uint64_t( dims.x ) * dims.y * dims.z;
	const uint64_t voxelBytes = uint64_t( bricks.size() ) * BRICK_VOXELS * sizeof(Voxel);
	const uint64_t radianceBytes = uint64_t( bricks.size() ) * GI_ENTRIES_PER_BRICK * 8;
	const uint64_t limit = uf::renderer::device.properties.limits.maxStorageBufferRange;
	// (a table of a cell for every one of the lattice is what a map of a building is, not a country's: when it is not, the lattice is to be sparse as well)
	if ( cells > 0x4000000ull || ( cells + GI_HEADER_WORDS + bricks.size() * 3 ) * sizeof(uint32_t) > limit || voxelBytes > limit || radianceBytes > limit ) {
		UF_MSG_ERROR( "GI static: {} bricks in {} x {} x {} cells ({} MiB of voxels) do not fit the buffers (the largest a shader can read is {} MiB): not uploaded", bricks.size(), dims.x, dims.y, dims.z, voxelBytes >> 20, limit >> 20 );
		return false;
	}

	// the coarser levels of the lattice of bricks (cells of 2, 4, 8 and 16 bricks a side), each a level of the radiance that a cone too wide for the bricks reads
	uint32_t latticeOffset[GI_LATTICE_LEVELS] = {}; uint32_t latticeCells[GI_LATTICE_LEVELS] = {}; uint64_t latticeEntries = 0;
	for ( uint32_t k = 0; k < GI_LATTICE_LEVELS; ++k ) {
		const uint64_t n = uint64_t( ( dims.x + ( 1u << ( k + 1 ) ) - 1 ) >> ( k + 1 ) ) * uint64_t( ( dims.y + ( 1u << ( k + 1 ) ) - 1 ) >> ( k + 1 ) ) * uint64_t( ( dims.z + ( 1u << ( k + 1 ) ) - 1 ) >> ( k + 1 ) );
		latticeOffset[k] = uint32_t( latticeEntries ); latticeCells[k] = uint32_t( n ); latticeEntries += n;
	}

	// the voxels that are at the surface (the ones that bounce light: a radiance is made for them every frame)
	const int16_t surfaceLimit = int16_t( std::lround( 0.75f * grid.voxelSize() / grid.bandSize() * 32766.0f ) );
	uf::stl::vector<uint32_t> surface;
	uf::stl::vector<Voxel> voxels( bricks.size() * BRICK_VOXELS );
	for ( size_t b = 0; b < bricks.size(); ++b ) {
		std::memcpy( &voxels[b * BRICK_VOXELS], bricks[b].voxels, BRICK_VOXELS * sizeof(Voxel) );
		for ( uint32_t v = 0; v < BRICK_VOXELS; ++v ) {
			const int16_t d = bricks[b].voxels[v].distance;
			if ( d != VOXEL_UNKNOWN && std::abs( d ) <= surfaceLimit ) surface.emplace_back( uint32_t( b * BRICK_VOXELS + v ) );
		}
	}

	uf::gi::warmFrames = 300;
	uf::stl::vector<uint32_t> pages( GI_HEADER_WORDS + cells + bricks.size() * 3, 0xFFFFFFFFu );
	auto bits = []( auto value ) { uint32_t out; static_assert( sizeof(out) == sizeof(value) ); std::memcpy( &out, &value, sizeof(out) ); return out; };
	for ( uint32_t i = 0; i < GI_HEADER_WORDS; ++i ) pages[i] = 0;
	pages[0] = 1;
	pages[1] = bits( lo.x ); pages[2] = bits( lo.y ); pages[3] = bits( lo.z );
	pages[4] = dims.x; pages[5] = dims.y; pages[6] = dims.z;
	pages[7] = bits( grid.voxelSize() ); pages[8] = bits( grid.brickSize() ); pages[9] = bits( grid.bandSize() );
	pages[10] = uint32_t( bricks.size() );
	pages[11] = uint32_t( surface.size() );
	pages[18] = cascadesOn() ? 1u : 0u;
	pages[19] = bits( std::max( uf::config["engine"]["scenes"]["gi"]["cascade"]["spacing"].as<float>( 1.0f ), 0.05f ) ); // (the spacing of the probes of the finest cascade, in metres: 1.0 is four voxels of the field, and a finer one has probes whose first interval is within the band of the surfaces, which read black blobs)
	pages[20] = bits( std::clamp( uf::config["engine"]["scenes"]["gi"]["feedback"].as<float>( 0.0f ), 0.0f, 1.0f ) ); // (how much of what the cones gather of the field is put back in it, as a bounce, 1 for all: 0, none, is the default, as a wall that is about a voxel thick has one radiance for both its faces, which the bounce makes a leak of several times what it was: see the suite's hall)
	pages[23] = screenOn() ? screenFactor() : 0u; // (how many pixels apart the light the grid gives a pixel is made, and read from those: giScreenPass, 1 for every pixel; 0 where there is no pass, a multisampled frame)
	pages[24] = bits( std::max( uf::config["engine"]["scenes"]["gi"]["distance"].as<float>( 12.0f ), 0.0f ) ); // (the voxels farther than this from the eye are lit a quarter as often, 0 for none)
	pages[22] = dynamicOn() ? 1u : 0u; // (whether what moves is voxelized: the shaders read the volume only then)
	pages[21] = std::clamp( uf::config["engine"]["scenes"]["gi"]["spread"].as<uint32_t>( 4u ), 1u, 64u ); // (in how many frames the radiance of the voxels at the surface is all made again: a part of them a frame, as a surface that is lit by lights that do not move, and a bounce that settles, do not need all of them every frame, which is most of what the field costs in a building)
	pages[17] = bits( std::clamp( uf::config["engine"]["scenes"]["gi"]["lightmapped"].as<float>( 0.0f ), 0.0f, 1.0f ) ); // (how much of the static world's light a lightmapped surface is given as well)
	for ( uint32_t k = 0; k < GI_LATTICE_LEVELS; ++k ) pages[12 + k] = latticeOffset[k];
	pages[16] = uint32_t( GI_HEADER_WORDS + cells ); // (where the cells of the bricks are: 3 words each)
	for ( size_t b = 0; b < bricks.size(); ++b ) {
		const auto& brick = bricks[b];
		pages[GI_HEADER_WORDS + uint64_t( brick.cell.x - lo.x ) + uint64_t( dims.x ) * ( uint64_t( brick.cell.y - lo.y ) + uint64_t( dims.y ) * uint64_t( brick.cell.z - lo.z ) )] = uint32_t( b );
		pages[GI_HEADER_WORDS + cells + b * 3 + 0] = bits( brick.cell.x ); pages[GI_HEADER_WORDS + cells + b * 3 + 1] = bits( brick.cell.y ); pages[GI_HEADER_WORDS + cells + b * 3 + 2] = bits( brick.cell.z );
	}

	// (the radiance starts as none: what is not at the surface never has any, and what is is made every frame)
	uf::stl::vector<uint64_t> radiance( bricks.size() * GI_ENTRIES_PER_BRICK, 0 ), lattice( latticeEntries, 0 );
	if ( surface.empty() ) surface.emplace_back( 0 );

	bool rebuild = false;
	rebuild = storage.buffers.giPages.update( (const void*) pages.data(), pages.size() * sizeof(uint32_t) ) || rebuild;
	rebuild = storage.buffers.giVoxels.update( (const void*) voxels.data(), voxels.size() * sizeof(Voxel) ) || rebuild;
	rebuild = storage.buffers.giRadiance.update( (const void*) radiance.data(), radiance.size() * sizeof(uint64_t) ) || rebuild;
	rebuild = storage.buffers.giLattice.update( (const void*) lattice.data(), lattice.size() * sizeof(uint64_t) ) || rebuild;
	rebuild = storage.buffers.giSurface.update( (const void*) surface.data(), surface.size() * sizeof(uint32_t) ) || rebuild;
	{
		// (the masks: the words a mask has, and then for each voxel of each brick a word for the epoch the mask was made for (none yet) and the mask. What the bricks were is not what they are: all of it starts again. The words are as
		// many as the lights the scene has need now, and as many as a buffer holds: see `growLightMasks`)
		uint32_t words = lightMasksOn() ? lightWordsAsked.load( std::memory_order_relaxed ) : 0u;
		while ( words > 1 && lightMaskBytes( bricks.size(), words ) > limit ) words >>= 1;
		if ( words == 1 && lightMaskBytes( bricks.size(), words ) > limit ) words = 0;
		storage.giLightWords = words;
		uf::stl::vector<uint32_t> masks( words ? lightMaskBytes( bricks.size(), words ) / sizeof(uint32_t) : 4, 0u );
		masks[0] = words;
		rebuild = storage.buffers.giLightMask.update( (const void*) masks.data(), masks.size() * sizeof(uint32_t) ) || rebuild;
	}
	{
		// (made every frame: it starts as none. Without the cascades it is the light of the shapes of what moves alone)
		uf::stl::vector<uint64_t> cascades( cascadesOn() ? GI_CASCADE_ENTRIES : GI_PROXY_ENTRIES, 0 );
		rebuild = storage.buffers.giCascades.update( (const void*) cascades.data(), cascades.size() * sizeof(uint64_t) ) || rebuild;
	}

	// (the passes are recorded with how many threads they take: when that is not what it was, they are recorded again)
	pod::Graph::Storage::GIPass pass;
	pass.surface = pages[11]; pass.bricks = uint32_t( bricks.size() );
	for ( uint32_t k = 0; k < GI_LATTICE_LEVELS; ++k ) pass.lattice[k] = latticeCells[k];
	rebuild = std::memcmp( &pass, &storage.giPass, sizeof(pass) ) != 0 || rebuild;
	storage.giPass = pass;

	UF_MSG_INFO( "GI static: {} slices, {} bricks, {} known voxels ({} at the surface), a lattice of {} x {} x {} cells, {:.1f} MiB of voxels and {:.1f} MiB of radiance (merged in {:.0f} ms)", storage.giWorld->slices.size(), bricks.size(), grid.known(), pages[11], dims.x, dims.y, dims.z, voxelBytes / 1048576.0, radianceBytes / 1048576.0, mergeMs );
	return rebuild;
#else
	return false;
#endif
}
bool uf::gi::lightMasksOn() {
#if UF_USE_VULKAN
	return uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) && uf::config["engine"]["scenes"]["gi"]["lightmasks"].as<bool>( true );
#else
	return false;
#endif
}
uint32_t uf::gi::lightWordsMax() {
	// (the buffer of the lights has no more than 256 entries, which is what a tile lists: `lights.max` is of the lights that are on, and the ones that are off keep their entry as well, so it is not what the masks have room for)
	return 256u / 32u;
}
uint32_t uf::gi::lightWordsFor( size_t lights ) {
	const uint32_t needed = uint32_t( std::min<size_t>( ( lights + 31u ) / 32u, 256u ) );
	uint32_t words = 1;
	while ( words < needed ) words <<= 1;
	return std::min( words, lightWordsMax() );
}
namespace {
	std::atomic<uint32_t> lightEpochNow{ 0 };
}
void uf::gi::wantLightWords( size_t lights ) { lightWordsAsked.store( lightWordsFor( lights ), std::memory_order_relaxed ); }
uint32_t uf::gi::lightWordsToGrow( uint32_t current, uint64_t bricks, uint32_t wanted, uint64_t limit ) {
	if ( wanted <= current ) return current;
	uint32_t words = wanted;
	while ( words > current && lightMaskBytes( bricks, words ) > limit ) words >>= 1; // (the room there is for: the lights past it are not left out)
	return std::max( words, current );
}
bool uf::gi::growLightMasks( pod::Graph::Storage& storage ) {
#if UF_USE_VULKAN
	// (no masks, or no grid to have them: `upload` makes them for the lights there are then)
	if ( storage.giLightWords == 0 || storage.giPass.bricks == 0 ) return false;
	const uint32_t words = lightWordsToGrow( storage.giLightWords, storage.giPass.bricks, lightWordsAsked.load( std::memory_order_relaxed ), uf::renderer::device.properties.limits.maxStorageBufferRange );
	if ( words == storage.giLightWords ) return false;
	// (zero: no voxel has a mask of an epoch yet, and what is read of one that has not is every light, as it was before the masks were made)
	uf::stl::vector<uint32_t> masks( lightMaskBytes( storage.giPass.bricks, words ) / sizeof(uint32_t), 0u );
	masks[0] = words;
	const bool another = storage.buffers.giLightMask.update( (const void*) masks.data(), masks.size() * sizeof(uint32_t) );
	UF_MSG_INFO( "GI static: the masks of the lights have room for {} lights where they had {} ({:.1f} MiB)", words * 32, storage.giLightWords * 32, double( masks.size() * sizeof(uint32_t) ) / ( 1024.0 * 1024.0 ) );
	storage.giLightWords = words;
	return another;
#else
	return false;
#endif
}
uint32_t uf::gi::lightEpoch( const pod::Light* lights, size_t count ) {
	uint64_t hash = 0xCBF29CE484222325ull;
	const auto feed = [&]( const void* data, size_t size ) {
		const uint8_t* bytes = (const uint8_t*) data;
		for ( size_t i = 0; i < size; ++i ) { hash ^= bytes[i]; hash *= 0x100000001B3ull; }
	};
	for ( size_t i = 0; i < count; ++i ) {
		const pod::Light& light = lights[i];
		// (a light that moves is a candidate for every voxel, a sun is one whatever it is, and the end of the buffer is none: what the masks are made of is where the others are)
		if ( light.type <= 0 || std::abs( light.type ) == 4 ) continue;
		feed( &i, sizeof(i) ); feed( &light.type, sizeof(light.type) ); feed( &light.position, sizeof(light.position) ); feed( &light.range, sizeof(light.range) );
		feed( &light.direction, sizeof(light.direction) ); feed( &light.cosOuter, sizeof(light.cosOuter) );
	}
	hash ^= hash >> 33; hash *= 0xFF51AFD7ED558CCDull; hash ^= hash >> 33;
	const uint32_t epoch = uint32_t( hash ) ^ uint32_t( hash >> 32 );
	return epoch ? epoch : 1u;
}
uint32_t uf::gi::LightEpochGuard::update( uint32_t raw ) {
	if ( raw != epoch ) {
		const bool first = epoch == 0; // (the lights as they are first seen are not a change)
		epoch = raw;
		changes = first ? 0 : ( since < 60 ? changes + 1 : 1 );
		since = 0;
	} else if ( since < 0xFFFFu ) ++since;
	if ( since >= 120 ) changes = 0;
	return changes >= 3 ? 0u : raw;
}
void uf::gi::setLightEpoch( uint32_t epoch ) { lightEpochNow.store( epoch, std::memory_order_relaxed ); }
uint32_t uf::gi::currentLightEpoch() {
	static LightEpochGuard guard;
	static size_t guardFrame = size_t( -1 );
	static uint32_t guarded = 0;
	if ( guardFrame != uf::time::frame ) { guardFrame = uf::time::frame; guarded = guard.update( lightEpochNow.load( std::memory_order_relaxed ) ); } // (the uniforms are made for each graphic that has them: one decision a frame)
	return guarded;
}
bool uf::gi::dynamicActive = false;
uint32_t uf::gi::dynamicTriangles = 0;

bool uf::gi::DynamicStill::update( bool changed, const pod::Vector3f& eye, float voxelSize, bool warm ) {
	// (the volume is about the eye, from a corner that is a multiple of 16 voxels: it is made for another place when the eye comes into another cell of that many)
	const float step = std::max( voxelSize, 1.0e-3f ) * 16.0f;
	const pod::Vector3i now = { int32_t( std::floor( eye.x / step ) ), int32_t( std::floor( eye.y / step ) ), int32_t( std::floor( eye.z / step ) ) };
	if ( changed || warm || !valid || now.x != cell.x || now.y != cell.y || now.z != cell.z ) frames = 0;
	else if ( frames < STILL_FRAMES ) ++frames;
	cell = now; valid = true;
	return frames >= STILL_FRAMES;
}

namespace {
	// (what was drawn and what was lit: a change of either is a number more, and each of the two that ask makes of it what it needs)
	std::atomic<uint64_t> drawnVersion{ 1 }, litVersion{ 1 };
	uint64_t stillSeen = 0;
	uf::gi::DynamicStill still;
	size_t stillFrame = size_t( -1 );
	bool stillNow = false;
	uint64_t idleDrawnSeen = 0, idleLitSeen = 0, idleInputs = 0;
	uf::gi::FieldIdle idle;
	size_t idleFrame = size_t( -1 );
	bool idleNow = false;
	constexpr uint64_t FNV_BASIS = 0xCBF29CE484222325ull;
	uint64_t fnv( uint64_t hash, const void* data, size_t size ) {
		const uint8_t* bytes = (const uint8_t*) data;
		for ( size_t i = 0; i < size; ++i ) { hash ^= bytes[i]; hash *= 0x100000001B3ull; }
		return hash;
	}
	uint64_t mix( uint64_t hash ) { hash ^= hash >> 33; hash *= 0xFF51AFD7ED558CCDull; hash ^= hash >> 33; hash *= 0xC4CEB9FE1A85EC53ull; hash ^= hash >> 33; return hash; }
}
void uf::gi::dynamicTouched() { drawnVersion.fetch_add( 1, std::memory_order_relaxed ); }
uint64_t uf::gi::dynamicVersion() { return drawnVersion.load( std::memory_order_relaxed ); }
void uf::gi::fieldTouched() { litVersion.fetch_add( 1, std::memory_order_relaxed ); }
bool uf::gi::dynamicFrozen( const pod::Vector3f& eye, bool warm ) {
#if UF_USE_VULKAN
	if ( !dynamicOn() || !dynamicActive || !uf::config["engine"]["scenes"]["gi"]["freeze"].as<bool>( true ) ) { still.frames = 0; return false; }
	if ( stillFrame == uf::time::frame ) return stillNow; // (the uniforms are made for each graphic that has them: it is one decision a frame)
	stillFrame = uf::time::frame;
	const uint64_t version = drawnVersion.load( std::memory_order_relaxed );
	stillNow = still.update( version != stillSeen, eye, uf::config["engine"]["scenes"]["gi"]["voxel"].as<float>( 0.25f ), warm );
	stillSeen = version;
	return stillNow;
#else
	return false;
#endif
}

bool uf::gi::FieldIdle::update( bool changed, bool warm, uint32_t needed ) {
	if ( changed || warm || needed == 0 ) { frames = 0; return false; }
	if ( frames < needed ) ++frames;
	return frames >= needed;
}
uint64_t uf::gi::lightsHash( const pod::Light* lights, size_t count ) {
	uint64_t sum = 0;
	for ( size_t i = 0; i < count; ++i ) {
		pod::Light light = lights[i];
		const bool shadowed = 0 <= light.indexMap;
		// (where its shadow map is in the arrays follows the order the lights came in, which follows the eye: that it has one is what lights. Nor are the matrices of the maps: a spot's or a point's come of where it is and the
		// way it points, which are here, and a sun's cascades follow the eye by texels, which changes what the voxels near the edge of a cascade have of the sun's shadow by the resolution of its map and not by where it falls)
		light.indexMap = shadowed ? 1 : -1;
		light.view = {}; light.projection = {};
		sum += mix( fnv( FNV_BASIS, &light, sizeof(light) ) ); // (a sum: the same lights in another order are the same)
	}
	return sum ^ mix( count );
}
uint64_t uf::gi::proxiesHash( const pod::Vector4f* center, const pod::Vector4f* extent, const pod::Vector4f* rotation, const pod::Vector4f* albedo, uint32_t count ) {
	uint64_t sum = 0;
	for ( uint32_t i = 0; i < count; ++i ) {
		uint64_t hash = fnv( FNV_BASIS, &center[i], sizeof(center[i]) );
		hash = fnv( hash, &extent[i], sizeof(extent[i]) ); hash = fnv( hash, &rotation[i], sizeof(rotation[i]) ); hash = fnv( hash, &albedo[i], sizeof(albedo[i]) );
		sum += mix( hash );
	}
	return sum ^ mix( count );
}
bool uf::gi::fieldIdle( uint64_t inputs, bool warm ) {
#if UF_USE_VULKAN
	const uint32_t needed = uf::config["engine"]["scenes"]["gi"]["idle"].as<uint32_t>( IDLE_FRAMES );
	if ( !uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) || needed == 0 ) { idle.frames = 0; return false; }
	if ( idleFrame == uf::time::frame ) return idleNow;
	idleFrame = uf::time::frame;
	const uint64_t drawn = drawnVersion.load( std::memory_order_relaxed ), lit = litVersion.load( std::memory_order_relaxed );
	idleNow = idle.update( drawn != idleDrawnSeen || lit != idleLitSeen || inputs != idleInputs, warm, needed );
	idleDrawnSeen = drawn; idleLitSeen = lit; idleInputs = inputs;
	return idleNow;
#else
	return false;
#endif
}

bool uf::gi::dynamicOn() {
	return uf::config["engine"]["scenes"]["gi"]["static"].as<bool>( false ) && uf::config["engine"]["scenes"]["gi"]["dynamic"].as<bool>( true );
}

bool uf::gi::dynamics( pod::Graph::Storage& storage, const uf::stl::vector<uint32_t>& instances, const uf::stl::vector<uint32_t>& triangles ) {
#if UF_USE_VULKAN
	bool rebuild = false;
	if ( !dynamicOn() ) return false;
	uf::stl::vector<uint32_t> list( 4, 0 );
	uint32_t total = 0, count = 0;
	for ( size_t i = 0; i < instances.size() && count < GI_DYNAMIC_INSTANCES; ++i ) {
		if ( GI_DYNAMIC_TRIANGLES < total + triangles[i] ) continue; // (what does not fit is not voxelized)
		list.emplace_back( instances[i] ); list.emplace_back( total );
		total += triangles[i]; ++count;
	}
	list[0] = count; list[1] = total;
	if ( ( 0 < count ) != dynamicActive ) UF_MSG_DEBUG( "gi: what moves: {} instances, {} triangles", count, total );
	rebuild = ( 0 < count ) != dynamicActive || rebuild;
	rebuild = total != dynamicTriangles || rebuild; // (the pass that puts the triangles in is recorded with a thread for each of its lanes)
	if ( total != dynamicTriangles ) warmFrames = std::max<uint32_t>( warmFrames, 120 ); // (what came into the volume is lit all at once, not a part of it a frame: see engine.scenes.gi.spread)
	dynamicActive = 0 < count;
	dynamicTriangles = total;
	rebuild = storage.buffers.giDynDraws.update( (const void*) list.data(), list.size() * sizeof(uint32_t) ) || rebuild;
	// (the volume and what it sends are made whole every frame: they start as none, once)
	static uf::stl::vector<uint32_t> field;
	if ( storage.buffers.giDynamic.allocationInfo.size < GI_DYNAMIC_FIELD_WORDS * sizeof(uint32_t) ) {
		field.assign( GI_DYNAMIC_FIELD_WORDS, 0u );
		std::fill( field.begin(), field.begin() + GI_DYNAMIC_VOXELS, 0xFFFFFFFFu ); // (the keys are none but while the volume is made, and the passes leave them so)
		rebuild = storage.buffers.giDynamic.update( (const void*) field.data(), field.size() * sizeof(uint32_t) ) || rebuild;
		field.assign( GI_DYNAMIC_RADIANCE * 2u, 0u );
		rebuild = storage.buffers.giDynRadiance.update( (const void*) field.data(), field.size() * sizeof(uint32_t) ) || rebuild;
		field.clear(); field.shrink_to_fit();
	}
	return rebuild;
#else
	return false;
#endif
}

uint32_t uf::gi::gatherProxies( pod::Vector4f* center, pod::Vector4f* extent, pod::Vector4f* rotation, pod::Vector4f* albedo, uint32_t maxCount, const pod::Vector3f& eye ) {
	struct Proxy { pod::Vector4f center, extent, rotation, albedo; float distance; };
	STATIC_THREAD_LOCAL(uf::stl::vector<Proxy>, list);
	if ( !uf::config["engine"]["scenes"]["gi"]["debug"]["proxies"].as<bool>( false ) ) return 0; // (a debug view of what moves, as shapes: `engine.scenes.gi.debug.proxies`, off)
	const auto& world = uf::physics::getWorld();
	for ( const pod::PhysicsBody* body : world.bodies ) {
		if ( !body || !body->entityTransform ) continue;
		// (what moves: the bodies that are simulated, or are driven, and not the world, a trigger or the player, whose own body is the eye)
		const auto category = body->collider.category;
		if ( ( category & ( pod::Collider::CATEGORY_STATIC | pod::Collider::CATEGORY_TRIGGER | pod::Collider::CATEGORY_PLAYER ) ) && !( category & pod::Collider::CATEGORY_RAGDOLL ) ) continue;
		if ( body->inverseMass <= 0.0f && !body->activity.kinematic ) continue;
		// (where the shape is: the body's offset in the entity's transform, which is what is drawn, not the simulation's own that a step may be writing)
		pod::Transform<> t = { .position = body->offsetPosition, .orientation = body->offsetOrientation, .scale = { 1, 1, 1 }, .reference = body->entityTransform };
		t = uf::transform::flatten( t );
		Proxy p;
		switch ( body->collider.type ) {
			case pod::ShapeType::SPHERE: {
				const float r = body->collider.sphere.radius;
				p.center = { t.position.x, t.position.y, t.position.z, 1.0f };
				p.extent = { r, r, r, r };
				p.rotation = { t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w };
			} break;
			case pod::ShapeType::CAPSULE: {
				const auto& capsule = body->collider.capsule;
				// (its axis is `up`, as long as half of it: the shape is along its y, turned from there to where `up` points)
				const pod::Vector3f up = uf::quaternion::rotate( t.orientation, capsule.up );
				const float half = std::sqrt( uf::vector::magnitude( up ) );
				if ( half < 1.0e-5f ) continue;
				const pod::Vector3f axis = up / half;
				// the shortest turn from y to the axis: the quaternion (cross( y, axis ), 1 + dot( y, axis ))
				pod::Quaternion<> q = { axis.z, 0.0f, -axis.x, 1.0f + axis.y };
				const float n = std::sqrt( q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w );
				if ( n < 1.0e-5f ) q = { 1.0f, 0.0f, 0.0f, 0.0f }; else q = { q.x / n, q.y / n, q.z / n, q.w / n };
				p.center = { t.position.x, t.position.y, t.position.z, 3.0f };
				p.extent = { capsule.radius, half, capsule.radius, half + capsule.radius };
				p.rotation = { q.x, q.y, q.z, q.w };
			} break;
			case pod::ShapeType::OBB: {
				const auto& obb = body->collider.obb;
				const pod::Vector3f c = uf::transform::apply( t, obb.center );
				p.center = { c.x, c.y, c.z, 2.0f };
				p.extent = { obb.extent.x, obb.extent.y, obb.extent.z, std::sqrt( uf::vector::magnitude( obb.extent ) ) };
				p.rotation = { t.orientation.x, t.orientation.y, t.orientation.z, t.orientation.w };
			} break;
			default: {
				// (a hull or a mesh is as much as its bounds: a box about it, not turned)
				const pod::Vector3f c = ( body->bounds.min + body->bounds.max ) * 0.5f, e = ( body->bounds.max - body->bounds.min ) * 0.5f;
				p.center = { c.x, c.y, c.z, 2.0f };
				p.extent = { e.x, e.y, e.z, std::sqrt( uf::vector::magnitude( e ) ) };
				p.rotation = { 0.0f, 0.0f, 0.0f, 1.0f };
			} break;
		}
		p.albedo = { 0.5f, 0.5f, 0.5f, 1.0f };
		if ( body->object ) {
			auto& json = body->object->getComponent<uf::Serializer>();
			if ( ext::json::isArray( json["gi"]["albedo"] ) ) p.albedo = { json["gi"]["albedo"][0].as<float>( 0.5f ), json["gi"]["albedo"][1].as<float>( 0.5f ), json["gi"]["albedo"][2].as<float>( 0.5f ), 1.0f };
		}
		const pod::Vector3f d = { p.center.x - eye.x, p.center.y - eye.y, p.center.z - eye.z };
		p.distance = d.x * d.x + d.y * d.y + d.z * d.z;
		list.emplace_back( p );
	}
	std::stable_sort( list.begin(), list.end(), []( const Proxy& a, const Proxy& b ) { return a.distance < b.distance; } );
	const uint32_t count = (uint32_t) std::min<size_t>( list.size(), maxCount );
	for ( uint32_t i = 0; i < count; ++i ) { center[i] = list[i].center; extent[i] = list[i].extent; rotation[i] = list[i].rotation; albedo[i] = list[i].albedo; }
	return count;
}
#endif
