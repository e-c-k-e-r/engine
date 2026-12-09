// The data of a mesh given up and loaded again (see uf/engine/graph/residency.h)

#include <uf/engine/graph/residency.h>
#include <uf/engine/graph/visibility.h>
#include <uf/utils/graphic/graphic.h>
#include <uf/engine/scene/scene.h>
#include <uf/utils/math/physics/impl.h>
#include <uf/utils/time/time.h>
#include <uf/utils/math/hash.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/userdata/userdata.h>

#include <mutex>

#include "graph_internal.h"

using namespace graphdetail;

graphdetail::Layout::~Layout() {
	for ( auto& buried : graveyard ) uf::pointeredUserdata::destroy( uf::component::memoryPool, buried.graphic );
	graveyard.clear();
}

namespace {
	template<typename F>
	void dataBuffers( uf::Mesh& mesh, F&& each ) {
		uf::stl::unordered_set<int32_t> seen;
		for ( auto& attribute : mesh.index.attributes ) if ( attribute.buffer >= 0 && seen.insert( attribute.buffer ).second ) each( (size_t) attribute.buffer );
		for ( auto& attribute : mesh.vertex.attributes ) if ( attribute.buffer >= 0 && seen.insert( attribute.buffer ).second ) each( (size_t) attribute.buffer );
	}

	bool say( uf::stl::string* why, const char* text ) {
		if ( why ) *why = text;
		return false;
	}

	// whether a `physics` entry says a body is made of the mesh it's on
	bool meshBodyType( ext::json::Value& json ) {
		if ( !ext::json::isObject( json ) ) return false;
		const auto type = json["type"].as<uf::stl::string>( "" );
		return type == "mesh" || type == "hull";
	}
}

bool uf::graph::isStaticWorld( pod::Node& node ) {
	return node.name == "worldspawn" || node.metadata["gi"]["static"].as<bool>( false );
}

uf::graph::MeshState uf::graph::meshState( pod::Graph& graph, int32_t meshID ) {
	if ( meshID < 0 || meshID >= (int32_t) graph.meshes.size() ) return MESH_RESIDENT;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	auto found = layout.meshes.find( graph.meshes[meshID] );
	return found == layout.meshes.end() ? MESH_RESIDENT : MeshState( found->second );
}

bool uf::graph::canEvictMesh( pod::Graph& graph, int32_t meshID, uf::stl::string* why, const pod::World* world ) {
	if ( meshID < 0 || meshID >= (int32_t) graph.meshes.size() || meshID >= (int32_t) graph.primitives.size() ) return say( why, "no such mesh" );
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	const auto& key = graph.meshes[meshID];
	if ( layout.meshes.count( key ) > 0 ) return say( why, "not resident" );

	auto meshIt = storage.meshes.map.find( key );
	if ( meshIt == storage.meshes.map.end() ) return say( why, "no mesh" );
	auto& mesh = meshIt->second;
	auto streamIt = graph.streams.meshes.find( key );
	if ( streamIt == graph.streams.meshes.end() || streamIt->second.buffers.empty() ) return say( why, "no source" );
	bool any = false, sourced = true;
	dataBuffers( mesh, [&]( size_t buffer ) {
		if ( buffer >= mesh.buffers.size() ) { sourced = false; return; }
		if ( buffer >= streamIt->second.buffers.size() || streamIt->second.buffers[buffer].length == 0 ) sourced = false;
		if ( !mesh.buffers[buffer].empty() ) any = true;
	});
	if ( !sourced ) return say( why, "no source for a buffer" );
	if ( !any ) return say( why, "no data" );

	if ( 0 <= graph.settings.stream.world && graph.settings.stream.world < (int32_t) graph.nodes.size() && graph.nodes[graph.settings.stream.world].mesh == meshID ) return say( why, "world" );
	// what the nodes of this graph that have it are for: what reads its data while nothing draws it
	for ( auto& node : graph.nodes ) {
		if ( node.mesh != meshID || node.object == uf::graph::OBJECT_GIVEN_BACK ) continue;
		if ( uf::graph::isStaticWorld( node ) ) return say( why, node.name == "worldspawn" ? "world" : "static" );
		if ( 0 <= node.skin ) return say( why, "skinned" );
		if ( meshBodyType( node.metadata["tag"]["physics"] ) ) return say( why, "mesh body" );
	}
	// hide every instance of it in any graph, not of the world or of what the grid and physics read
	auto rows = storage.instances.map.find( graph.primitives[meshID] );
	uint32_t last = (uint32_t) -1;
	if ( rows != storage.instances.map.end() ) for ( auto& row : rows->second ) {
		if ( row.objectID == last ) continue;
		last = row.objectID;
		if ( layout.hidden.count( row.objectID ) == 0 ) return say( why, "shown" );
		auto entityIt = storage.entities.map.find( keyedID( row.objectID ) );
		if ( entityIt == storage.entities.map.end() || !entityIt->second ) continue;
		auto& entity = *entityIt->second;
		if ( entity.getName() == "worldspawn" || entity.getName() == "skybox" ) return say( why, "world" );
		if ( entity.hasComponent<uf::Serializer>() ) {
			auto& json = entity.getComponent<uf::Serializer>();
			if ( json["gi"]["static"].as<bool>( false ) ) return say( why, "static" );
			if ( meshBodyType( json["physics"] ) ) return say( why, "mesh body" );
		}
	}
	// a body that has it for a collider, whatever made it: what the step reads triangles from
	const pod::World* asked = world;
	if ( !asked && !uf::scene::scenes.empty() && uf::scene::getCurrentScene().hasComponent<pod::World>() ) asked = &uf::scene::getCurrentScene().getComponent<pod::World>();
	bool unknown = false;
	if ( asked && uf::physics::references( *asked, mesh, &unknown ) ) return say( why, unknown ? "physics busy" : "mesh body" );
	return true;
}

bool uf::graph::evictMesh( pod::Graph& graph, int32_t meshID ) {
	if ( !uf::graph::canEvictMesh( graph, meshID ) ) return false;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	const auto& key = graph.meshes[meshID];
	auto& mesh = storage.meshes.map[key];

	// frames in flight may use the graphics, so they aren't destroyed yet; a detached one is in no new command buffer
	size_t graphics = 0;
	auto rows = storage.instances.map.find( graph.primitives[meshID] );
	if ( rows != storage.instances.map.end() ) for ( auto& row : rows->second ) {
		auto entityIt = storage.entities.map.find( keyedID( row.objectID ) );
		if ( entityIt == storage.entities.map.end() || !entityIt->second || !entityIt->second->hasComponent<uf::renderer::Graphic>() ) continue;
		layout.graveyard.push_back( Layout::Buried{ (uint64_t) uf::time::frame, entityIt->second->detachComponent<uf::renderer::Graphic>() } );
		++graphics;
	}
	dataBuffers( mesh, [&]( size_t buffer ) { mesh.buffers[buffer].clear(); mesh.buffers[buffer].shrink_to_fit(); } );
	mesh.updateDescriptor();

	layout.meshes[key] = MESH_EVICTED;
	uf::graph::touch( storage, graph.primitives[meshID] );
	if ( graphics > 0 ) uf::renderer::states::rebuild = true;
	return true;
}

bool uf::graph::requestMesh( pod::Graph& graph, int32_t meshID ) {
	if ( meshID < 0 || meshID >= (int32_t) graph.meshes.size() ) return false;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	auto found = layout.meshes.find( graph.meshes[meshID] );
	if ( found == layout.meshes.end() ) return false;
	if ( found->second == MESH_EVICTED ) found->second = MESH_LOADING;
	storage.stale = true;
	return true;
}

size_t uf::graph::evictedBytes( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	size_t bytes = 0;
	for ( auto& pair : layout.meshes ) {
		auto meshIt = storage.meshes.map.find( pair.first );
		auto streamIt = graph.streams.meshes.find( pair.first );
		if ( meshIt == storage.meshes.map.end() || streamIt == graph.streams.meshes.end() ) continue;
		dataBuffers( meshIt->second, [&]( size_t buffer ) { if ( buffer < streamIt->second.buffers.size() ) bytes += streamIt->second.buffers[buffer].length; } );
	}
	return bytes;
}

size_t uf::graph::evictedMeshes( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	return graphdetail::layoutOf( storage ).meshes.size();
}
uf::graph::TextureSlots uf::graph::textureSlots( pod::Graph::Storage& storage ) {
	TextureSlots slots;
	for ( auto& key : storage.images.keys ) {
		auto found = storage.images.map.find( key );
		if ( found == storage.images.map.end() ) continue;
		const auto type = found->second.handle.viewType;
		if ( type == uf::renderer::enums::Image::VIEW_TYPE_CUBE ) slots.cube.emplace_back( key );
		else if ( type == uf::renderer::enums::Image::VIEW_TYPE_2D ) slots.flat.emplace_back( key );
	}
	return slots;
}

uf::stl::string uf::graph::imageOf( pod::Graph::Storage& storage, const TextureSlots& slots, int32_t texture, bool cube ) {
	if ( texture < 0 || texture >= (int32_t) storage.textures.keys.size() ) return {};
	auto found = storage.textures.map.find( storage.textures.keys[texture] );
	if ( found == storage.textures.map.end() ) return {};
	const auto& list = cube ? slots.cube : slots.flat;
	const int32_t slot = found->second.index;
	if ( slot < 0 || slot >= (int32_t) list.size() ) return {};
	if ( !list[slot].empty() && list[slot][0] == '\x01' ) return {};
	return list[slot];
}

size_t uf::graph::loadingMeshes( pod::Graph::Storage& storage ) {
	std::lock_guard<std::mutex> lock( *storage.mutex );
	size_t n = 0;
	for ( auto& pair : graphdetail::layoutOf( storage ).meshes ) n += pair.second == MESH_LOADING;
	return n;
}

void graphdetail::meshArrived( pod::Graph& graph, int32_t meshID ) {
	if ( meshID < 0 || meshID >= (int32_t) graph.meshes.size() || meshID >= (int32_t) graph.primitives.size() ) return;
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto& layout = graphdetail::layoutOf( storage );
	layout.meshes.erase( graph.meshes[meshID] );
	auto rows = storage.instances.map.find( graph.primitives[meshID] );
	if ( rows != storage.instances.map.end() && !layout.wanted.empty() ) for ( auto& row : rows->second ) {
		if ( layout.wanted.erase( row.objectID ) > 0 ) layout.hidden.erase( row.objectID );
	}
	uf::graph::touch( storage, graph.primitives[meshID] );
}

void graphdetail::sweepGraveyard( pod::Graph::Storage& storage, bool all ) {
	if ( !storage.drawLayout.layout ) return;
	auto& layout = *storage.drawLayout.layout;
	if ( layout.graveyard.empty() ) return;
	const uint64_t now = uf::time::frame;
	size_t kept = 0;
	for ( auto& buried : layout.graveyard ) {
		if ( !all && now < buried.frame + uf::graph::graveyardFrames ) { layout.graveyard[kept++] = buried; continue; }
		uf::pointeredUserdata::destroy( uf::component::memoryPool, buried.graphic );
	}
	layout.graveyard.resize( kept );
}

namespace {
	struct WorldMesh {
		pod::Node* node = NULL;
		uf::stl::vector<pod::Primitive>* primitives = NULL;
	};
	WorldMesh worldMeshOf( pod::Graph& graph, pod::Graph::Storage& storage ) {
		WorldMesh world;
		const int32_t index = graph.settings.stream.world;
		if ( index < 0 || index >= (int32_t) graph.nodes.size() ) return world;
		auto& node = graph.nodes[index];
		if ( node.mesh < 0 || node.mesh >= (int32_t) graph.meshes.size() || node.mesh >= (int32_t) graph.primitives.size() ) return world;
		auto stream = graph.streams.meshes.find( graph.meshes[node.mesh] );
		if ( stream == graph.streams.meshes.end() || stream->second.buffers.empty() ) return world;
		auto primitives = storage.primitives.map.find( graph.primitives[node.mesh] );
		if ( primitives == storage.primitives.map.end() || primitives->second.empty() ) return world;
		world.node = &node;
		world.primitives = &primitives->second;
		return world;
	}
}

size_t uf::graph::worldDrawCount( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	return world.primitives ? world.primitives->size() : 0;
}

bool uf::graph::worldDrawBoxes( pod::Graph& graph, uf::stl::vector<pod::Vector3f>& lo, uf::stl::vector<pod::Vector3f>& hi ) {
	lo.clear(); hi.clear();
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	if ( !world.primitives ) return false;
	const auto model = uf::transform::model( world.node->transform );
	for ( auto& primitive : *world.primitives ) {
		const auto& bounds = primitive.instance.bounds;
		const bool valid = bounds.min.x <= bounds.max.x && bounds.min.y <= bounds.max.y && bounds.min.z <= bounds.max.z;
		const pod::Vector3f a = valid ? bounds.min : bounds.center, b = valid ? bounds.max : bounds.center;
		pod::Vector3f least = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() }, most = { -least.x, -least.y, -least.z };
		for ( int corner = 0; corner < 8; ++corner ) {
			const pod::Vector3f point = { corner & 1 ? b.x : a.x, corner & 2 ? b.y : a.y, corner & 4 ? b.z : a.z };
			const auto at = uf::matrix::multiply( model, point, 1.0f );
			least = uf::vector::min( least, at ); most = uf::vector::max( most, at );
		}
		lo.emplace_back( least ); hi.emplace_back( most );
	}
	return true;
}

bool uf::graph::setWorldDraws( pod::Graph& graph, const uf::stl::vector<int8_t>& levels ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	if ( !world.primitives ) return false;
	uf::stl::vector<int8_t> said( world.primitives->size(), -1 );
	for ( size_t draw = 0; draw < said.size() && draw < levels.size(); ++draw ) {
		int level = std::min<int>( levels[draw], 3 );
		if ( level < 0 ) continue;
		const auto& lod = (*world.primitives)[draw].lod;
		while ( level > 0 && lod.levels[level].indices == 0 ) --level;
		said[draw] = (int8_t) level;
	}
	if ( said == graph.settings.stream.draws ) return false;
	graph.settings.stream.draws = std::move( said );
	return true;
}

bool uf::graph::worldDrawsApplied( pod::Graph& graph ) {
	return graph.settings.stream.draws.empty() || uf::algo::fnv1a( graph.settings.stream.draws ) == graph.settings.stream.hash;
}

size_t uf::graph::worldDrawsResident( pod::Graph& graph ) {
	auto& storage = uf::graph::getStorage( graph );
	std::lock_guard<std::mutex> lock( *storage.mutex );
	auto world = worldMeshOf( graph, storage );
	size_t resident = 0;
	if ( world.primitives ) for ( auto& primitive : *world.primitives ) resident += primitive.drawCommand.indices > 0;
	return resident;
}
