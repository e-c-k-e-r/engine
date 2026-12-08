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
	return out.map.size();
}
