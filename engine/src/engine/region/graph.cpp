// The regions that a graph says it has, as a map and what is in each (see uf/engine/region/graph.h)
#include <uf/engine/region/graph.h>

#include <algorithm>

namespace {
	bool decodeBox( ext::json::Value& region, uf::region::Region& out ) {
		auto& box = region["bounds"];
		if ( ext::json::isArray( box ) && box.size() == 2 && ext::json::isArray( box[0] ) && ext::json::isArray( box[1] ) ) {
			out.bounds.lo = uf::vector::decode( box[0], pod::Vector3f{} );
			out.bounds.hi = uf::vector::decode( box[1], pod::Vector3f{} );
			for ( size_t i = 0; i < 3; ++i ) if ( out.bounds.lo[i] > out.bounds.hi[i] ) std::swap( out.bounds.lo[i], out.bounds.hi[i] );
			out.bounds.valid = true;
			out.anchor = out.center();
			return true;
		}
		if ( ext::json::isArray( region["anchor"] ) ) {
			out.anchor = uf::vector::decode( region["anchor"], pod::Vector3f{} );
			return true;
		}
		return false;
	}

	// the cells along x, y and z of the grid a graph is cut by (`grid.size`: the editor's; else its world's tag's), none: { 0, 0, 0 }
	pod::Vector3ui gridOf( pod::Graph& graph ) {
		const auto decode = []( ext::json::Value& size ) {
			if ( size.is<size_t>() ) { const uint32_t d = size.as<uint32_t>( 1 ); return pod::Vector3ui{ d, d, d }; }
			if ( ext::json::isArray( size ) ) return uf::vector::max( uf::vector::decode( size, pod::Vector3ui{ 1, 1, 1 } ), pod::Vector3ui{ 1, 1, 1 } );
			return pod::Vector3ui{ 0, 0, 0 };
		};
		auto divisions = ext::json::isObject( graph.metadata["grid"] ) ? decode( graph.metadata["grid"]["size"] ) : pod::Vector3ui{ 0, 0, 0 };
		const int32_t world = graph.settings.stream.world;
		if ( divisions.x == 0 && 0 <= world && world < (int32_t) graph.nodes.size() && ext::json::isObject( graph.metadata["tags"] ) && ext::json::isObject( graph.metadata["tags"][graph.nodes[world].name] ) ) {
			auto& tag = graph.metadata["tags"][graph.nodes[world].name];
			if ( ext::json::isObject( tag["grid"] ) ) divisions = decode( tag["grid"]["size"] );
		}
		return divisions;
	}

	// a graph cut by a grid with no regions of its own: the cells it has anything in, each with what is in it (a node at the top and all below it, by the
	// middle of what it draws, else where it is); its world is not in one, its draws are of the cells they overlap
	void gridRegions( pod::Graph& graph, uf::region::GraphRegions& out ) {
		const auto divisions = ::gridOf( graph );
		if ( divisions.x == 0 || divisions.x * divisions.y * divisions.z <= 1 ) return;
		auto& storage = uf::graph::getStorage( graph );
		const int32_t world = graph.settings.stream.world;
		struct Box { pod::Vector3f lo, hi; bool valid = false; void add( const pod::Vector3f& p ) { lo = valid ? uf::vector::min( lo, p ) : p; hi = valid ? uf::vector::max( hi, p ) : p; valid = true; } };
		const auto boxOf = [&]( const pod::Node& node ) {
			Box box;
			const auto model = uf::transform::model( node.transform );
			if ( 0 <= node.mesh && node.mesh < (int32_t) graph.primitives.size() ) {
				auto found = storage.primitives.map.find( graph.primitives[node.mesh] );
				if ( found != storage.primitives.map.end() ) for ( auto& primitive : found->second ) {
					const auto& bounds = primitive.instance.bounds;
					if ( bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z ) continue;
					for ( int corner = 0; corner < 8; ++corner ) box.add( uf::matrix::multiply( model, pod::Vector3f{ corner & 1 ? bounds.max.x : bounds.min.x, corner & 2 ? bounds.max.y : bounds.min.y, corner & 4 ? bounds.max.z : bounds.min.z }, 1.0f ) );
				}
			}
			if ( !box.valid ) box.add( uf::matrix::multiply( model, pod::Vector3f{}, 1.0f ) );
			return box;
		};
		Box whole;
		uf::stl::vector<Box> boxes( graph.nodes.size() );
		for ( size_t index = 0; index < graph.nodes.size(); ++index ) {
			boxes[index] = boxOf( graph.nodes[index] );
			whole.add( boxes[index].lo ); whole.add( boxes[index].hi );
		}
		if ( !whole.valid ) return;
		const pod::Vector3f span = uf::vector::max( whole.hi - whole.lo, pod::Vector3f{ 1.0e-4f, 1.0e-4f, 1.0e-4f } );
		const auto cellOf = [&]( const pod::Vector3f& at ) {
			uint32_t c[3];
			for ( int k = 0; k < 3; ++k ) c[k] = std::min<uint32_t>( divisions[k] - 1, (uint32_t) std::max( 0.0f, ( at[k] - whole.lo[k] ) / span[k] * divisions[k] ) );
			return pod::Vector3ui{ c[0], c[1], c[2] };
		};
		const auto regionAt = [&]( const pod::Vector3ui& c ) {
			const uint64_t key = c.x + (uint64_t) divisions.x * ( c.y + (uint64_t) divisions.y * c.z );
			if ( const auto id = out.map.find( key ); id != uf::region::NONE ) return id;
			uf::region::Region region;
			for ( int k = 0; k < 3; ++k ) { region.bounds.lo[k] = whole.lo[k] + span[k] * c[k] / divisions[k]; region.bounds.hi[k] = whole.lo[k] + span[k] * ( c[k] + 1 ) / divisions[k]; }
			region.bounds.valid = true;
			region.anchor = region.center();
			const auto id = out.map.ensure( key, region );
			out.node.push_back( -1 );
			out.members.emplace_back();
			return id;
		};
		// (the world's draws: its cells, those its draws overlap)
		if ( 0 <= world && world < (int32_t) graph.nodes.size() && 0 <= graph.nodes[world].mesh && graph.nodes[world].mesh < (int32_t) graph.primitives.size() ) {
			auto found = storage.primitives.map.find( graph.primitives[graph.nodes[world].mesh] );
			const auto model = uf::transform::model( graph.nodes[world].transform );
			if ( found != storage.primitives.map.end() ) for ( auto& primitive : found->second ) {
				const auto& bounds = primitive.instance.bounds;
				if ( bounds.min.x > bounds.max.x || bounds.min.y > bounds.max.y || bounds.min.z > bounds.max.z ) continue;
				regionAt( cellOf( uf::matrix::multiply( model, ( bounds.min + bounds.max ) * 0.5f, 1.0f ) ) );
			}
		}
		for ( size_t index = 0; index < graph.nodes.size(); ++index ) {
			const auto& node = graph.nodes[index];
			if ( node.parent >= 0 || (int32_t) index == world || out.regionOf[index] != uf::region::NONE ) continue;
			const auto id = regionAt( cellOf( ( boxes[index].lo + boxes[index].hi ) * 0.5f ) );
			uf::stl::vector<int32_t> stack{ (int32_t) index };
			while ( !stack.empty() ) {
				const int32_t at = stack.back(); stack.pop_back();
				if ( at < 0 || at >= (int32_t) graph.nodes.size() || out.regionOf[at] != uf::region::NONE ) continue;
				out.regionOf[at] = id;
				out.members[id].push_back( at );
				for ( int32_t child : graph.nodes[at].children ) stack.push_back( child );
			}
		}
		for ( auto& members : out.members ) std::sort( members.begin(), members.end() );
	}
}

size_t uf::region::fromGraph( pod::Graph& graph, GraphRegions& out ) {
	out = GraphRegions{};
	out.regionOf.assign( graph.nodes.size(), NONE );

	// the nodes that are regions
	for ( size_t index = 0; index < graph.nodes.size(); ++index ) {
		auto& metadata = graph.nodes[index].metadata;
		if ( !ext::json::isObject( metadata["region"] ) ) continue;
		auto& json = metadata["region"];
		if ( !json["id"].is<int64_t>() ) continue;
		Region region;
		if ( !decodeBox( json, region ) ) continue;
		const uint64_t key = (uint64_t) json["id"].as<int64_t>();
		if ( out.map.find( key ) != NONE ) continue;
		const Id id = out.map.ensure( key, region );
		out.node.push_back( (int32_t) index );
		out.members.emplace_back();
		out.regionOf[index] = id;
	}

	// regions the graph lists on its own (a level not cut by them, a bsp's clusters), the nodes in them say so
	uf::stl::vector<std::pair<Id, ext::json::Value*>> listed;
	if ( ext::json::isArray( graph.metadata["regions"] ) ) ext::json::forEach( graph.metadata["regions"], [&]( ext::json::Value& json ) {
		if ( !ext::json::isObject( json ) || !json["id"].is<int64_t>() ) return;
		Region region;
		if ( !decodeBox( json, region ) ) return;
		const uint64_t key = (uint64_t) json["id"].as<int64_t>();
		if ( out.map.find( key ) != NONE ) return;
		const Id id = out.map.ensure( key, region );
		out.node.push_back( -1 );
		out.members.emplace_back();
		listed.emplace_back( id, &json );
	});
	// what each sees: runs of ids, [first, last]
	for ( auto& [id, json] : listed ) {
		auto& runs = (*json)["visible"];
		if ( !ext::json::isArray( runs ) ) continue;
		ext::json::forEach( runs, [&]( ext::json::Value& run ) {
			if ( !ext::json::isArray( run ) || run.size() < 1 ) return;
			const int64_t first = run[0].as<int64_t>(), last = run.size() > 1 ? run[1].as<int64_t>() : first;
			for ( int64_t key = first; key <= last; ++key ) out.map.see( id, out.map.find( (uint64_t) key ) );
		});
	}

	// nearest region above a node is the one it's in, a region node is below another's
	for ( Id id = 0; id < out.map.size(); ++id ) {
		if ( out.node[id] < 0 ) continue;
		uf::stl::vector<int32_t> stack( graph.nodes[out.node[id]].children.begin(), graph.nodes[out.node[id]].children.end() );
		while ( !stack.empty() ) {
			const int32_t child = stack.back(); stack.pop_back();
			if ( child < 0 || child >= (int32_t) graph.nodes.size() || out.regionOf[child] != NONE ) continue;
			out.regionOf[child] = id;
			out.members[id].push_back( child );
			for ( int32_t grandchild : graph.nodes[child].children ) stack.push_back( grandchild );
		}
		std::sort( out.members[id].begin(), out.members[id].end() );
	}

	for ( size_t index = 0; index < graph.nodes.size(); ++index ) {
		if ( out.regionOf[index] != NONE || !graph.nodes[index].metadata["region_in"].is<int64_t>() ) continue;
		const Id id = out.map.find( (uint64_t) graph.nodes[index].metadata["region_in"].as<int64_t>() );
		if ( id == NONE ) continue;
		uf::stl::vector<int32_t> stack{ (int32_t) index };
		while ( !stack.empty() ) {
			const int32_t node = stack.back(); stack.pop_back();
			if ( node < 0 || node >= (int32_t) graph.nodes.size() || out.regionOf[node] != NONE ) continue;
			out.regionOf[node] = id;
			out.members[id].push_back( node );
			for ( int32_t child : graph.nodes[node].children ) stack.push_back( child );
		}
	}
	for ( auto& members : out.members ) std::sort( members.begin(), members.end() );

	// the portals, once every region is there to be named
	uf::stl::vector<std::pair<Id, Id>> said;
	for ( Id id = 0; id < out.map.size(); ++id ) {
		if ( out.node[id] < 0 ) continue;
		auto& portals = graph.nodes[out.node[id]].metadata["region"]["portals"];
		if ( !ext::json::isArray( portals ) ) continue;
		ext::json::forEach( portals, [&]( ext::json::Value& portal ) {
			if ( !ext::json::isObject( portal ) || !portal["to"].is<int64_t>() ) return;
			const Id to = out.map.find( (uint64_t) portal["to"].as<int64_t>() );
			if ( to == NONE ) { ++out.unresolved; return; }
			said.emplace_back( id, to );
			if ( ext::json::isArray( portal["at"] ) ) out.map.link( id, to, uf::vector::decode( portal["at"], pod::Vector3f{} ), portal["radius"].is<float>() ? portal["radius"].as<float>() : -1.0f );
			else out.map.link( id, to );
		});
	}
	std::sort( said.begin(), said.end() );
	for ( auto& [from, to] : said ) if ( !std::binary_search( said.begin(), said.end(), std::make_pair( to, from ) ) ) ++out.oneSided;

	// none of its own: its grid's cells, when it is cut by one
	if ( out.map.size() == 0 ) ::gridRegions( graph, out );
	return out.map.size();
}
