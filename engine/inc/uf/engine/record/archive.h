#pragma once

// a graph's entity records in a file, what a save is made of; checksummed so another map's or a cut file is refused

#include <uf/engine/record/record.h>

namespace uf {
	namespace record {
		struct Entry {
			uf::stl::string id; // its node's ID in its graph (uf::graph::idOf); none: an older file's, by its node's place and name
			int32_t node = -1;
			uf::stl::string name;
			uf::stl::vector<uint8_t> bytes; // what `capture` kept
		};

		// `graph`: what its entries' IDs are in (the URI it is placed by); an older file's is its graph's name (`formerly`)
		uf::stl::vector<uint8_t> UF_API archive( const uf::stl::string& graph, const uf::stl::vector<Entry>& entries );
		bool UF_API unarchive( const uf::stl::vector<uint8_t>& data, const uf::stl::string& graph, uf::stl::vector<Entry>& out, uf::stl::string* why = NULL, const uf::stl::string& formerly = "" );
	}
}
