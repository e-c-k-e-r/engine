#pragma once

// a graph's entity records in a file, what a save is made of; checksummed so another map's or a cut file is refused

#include <uf/engine/record/record.h>

namespace uf {
	namespace record {
		struct Entry {
			int32_t node = -1;
			uf::stl::string name;
			uf::stl::vector<uint8_t> bytes; // what `capture` kept
		};

		uf::stl::vector<uint8_t> UF_API archive( const uf::stl::string& graph, const uf::stl::vector<Entry>& entries );
		bool UF_API unarchive( const uf::stl::vector<uint8_t>& data, const uf::stl::string& graph, uf::stl::vector<Entry>& out, uf::stl::string* why = NULL );
	}
}
