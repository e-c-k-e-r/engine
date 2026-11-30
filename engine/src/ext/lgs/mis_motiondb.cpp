// the game's motion database (Data/motiondb.bin), see mis_internal.h; not a public header
#if UF_USE_LGS
#include "mis_internal.h"
#include <cctype>

namespace {
	struct MotionReader {
		const uint8_t* data; size_t size, at = 0; bool ok = true;
		template<typename T> T read() { T value{}; if ( at + sizeof(T) > size ) { ok = false; return value; } memcpy( &value, data + at, sizeof(T) ); at += sizeof(T); return value; }
		void skip( size_t bytes ) { if ( at + bytes > size ) ok = false; else at += bytes; }
		void names( uf::stl::vector<uf::stl::string>& out ) {
			read<int32_t>(); read<int32_t>();
			const int32_t count = read<int32_t>();
			for ( int32_t i = 0; ok && i < count && i < 100000; ++i ) {
				uf::stl::string name;
				if ( read<uint8_t>() == '+' ) {
					if ( at + 16 > size ) { ok = false; break; }
					name = uf::stl::string( (const char*) data + at, strnlen( (const char*) data + at, 16 ) );
					at += 16;
					std::transform( name.begin(), name.end(), name.begin(), ::tolower );
				}
				out.emplace_back( std::move( name ) );
			}
		}
	};
}

namespace impl {
	// cMotionDatabase::Load: motion names and a record of each, flags skipped
	bool MotionDatabase::load( const uf::stl::string& filename ) {
		if ( loaded ) return true;
		if ( failed ) return false;
		failed = true;

		uf::stl::vector<uint8_t> buffer;
		if ( !uf::io::exists( filename ) || !uf::io::readAsBuffer( buffer, filename ) || buffer.size() < 276 ) return false;
		uint32_t inventory; memcpy( &inventory, &buffer[0], 4 );
		if ( (size_t) inventory + 4 > buffer.size() ) return false;
		uint32_t count; memcpy( &count, &buffer[inventory], 4 );
		size_t start = 0, end = 0;
		for ( uint32_t i = 0; i < count; ++i ) {
			const size_t at = (size_t) inventory + 4 + 20 * i;
			if ( at + 20 > buffer.size() ) break;
			uf::stl::string name( (const char*) &buffer[at], strnlen( (const char*) &buffer[at], 12 ) );
			uint32_t offset, length; memcpy( &offset, &buffer[at + 12], 4 ); memcpy( &length, &buffer[at + 16], 4 );
			if ( name == "MotDBase" ) { start = (size_t) offset + 24; end = std::min( buffer.size(), start + length ); }
		}
		if ( start == 0 || end <= start ) return false;

		MotionReader c{ buffer.data() + start, end - start };
		c.names( motions );
		c.skip( 24 * (size_t) c.read<uint32_t>() ); // how each motion is played
		for ( uint32_t i = 0, n = c.read<uint32_t>(); c.ok && i < n && i < 100000; ++i ) {
			uint8_t record[112];
			if ( c.at + sizeof(record) > c.size ) { c.ok = false; break; }
			memcpy( record, c.data + c.at, sizeof(record) ); c.at += sizeof(record);
			int32_t components, flags; memcpy( &components, &record[96], 4 ); memcpy( &flags, &record[104], 4 );
			c.skip( 12 * (size_t) std::max( 0, components ) + 8 * (size_t) std::max( 0, flags ) );
		}
		uf::stl::vector<uf::stl::string> archetypes, tagNames;
		c.names( archetypes );
		c.names( tagNames );
		for ( size_t i = 0; i < tagNames.size(); ++i ) if ( !tagNames[i].empty() ) tags[tagNames[i]] = (uint32_t) i;
		c.read<uint32_t>(); // the number of actors
		for ( uint32_t i = 0, n = c.read<uint32_t>(); c.ok && i < n && i < 100000; ++i ) { const bool mandatory = c.read<uint32_t>() != 0; tagInfo.emplace_back( mandatory, c.read<float>() ); }

		auto node = [&]( auto&& self, int depth ) -> int32_t {
			const int32_t id = (int32_t) nodes.size();
			nodes.emplace_back();
			const int32_t data = c.read<int32_t>();
			for ( int32_t i = 0; c.ok && i < data && i < 100000; ++i ) { const int32_t schema = c.read<int32_t>(); nodes[id].data.emplace_back( schema, c.read<float>() ); }
			const int32_t branches = c.read<int32_t>();
			for ( int32_t i = 0; c.ok && i < branches && i < 100000 && depth < 256; ++i ) {
				Branch branch;
				branch.type = c.read<uint32_t>(); branch.min = c.read<int32_t>(); branch.max = c.read<int32_t>();
				branch.child = self( self, depth + 1 );
				nodes[id].branches.emplace_back( branch );
			}
			return id;
		};
		for ( int32_t i = 0, n = c.read<int32_t>(); c.ok && i < n && i < 64; ++i ) roots.emplace_back( node( node, 0 ) );
		for ( uint32_t i = 0, n = c.read<uint32_t>(); c.ok && i < n && i < 100000; ++i ) {
			c.skip( 20 );
			uf::stl::vector<uint32_t> list( std::min<uint32_t>( c.read<uint32_t>(), 4096 ) );
			for ( auto& motion : list ) motion = c.read<uint32_t>();
			schemas.emplace_back( std::move( list ) );
		}
		if ( !c.ok ) { UF_MSG_WARNING("The motion database is not what it was expected to be: {}", filename); return false; }
		loaded = true; failed = false;
		return true;
	}

	bool MotionDatabase::find( int32_t actor, const uf::stl::string& tagList, uf::stl::string& motion ) {
		if ( !load() || actor < 0 || actor >= (int32_t) roots.size() ) return false;

		struct Tag { uint32_t type; int32_t value; bool required; };
		uf::stl::vector<Tag> query;
		size_t from = 0;
		while ( from <= tagList.size() ) {
			size_t to = tagList.find( ',', from );
			if ( to == uf::stl::string::npos ) to = tagList.size();
			uf::stl::string item = tagList.substr( from, to - from );
			from = to + 1;
			while ( !item.empty() && std::isspace( (unsigned char) item.front() ) ) item.erase( item.begin() );
			while ( !item.empty() && std::isspace( (unsigned char) item.back() ) ) item.pop_back();
			if ( item.empty() ) continue;
			size_t split = 0;
			while ( split < item.size() && !std::isspace( (unsigned char) item[split] ) ) ++split;
			uf::stl::string name = item.substr( 0, split ), rest = item.substr( split );
			while ( !rest.empty() && std::isspace( (unsigned char) rest.front() ) ) rest.erase( rest.begin() );
			std::transform( name.begin(), name.end(), name.begin(), ::tolower );
			auto it = tags.find( name );
			if ( it == tags.end() ) continue;
			// a name alone is 0, a non number is an enumerated value this doesn't know
			if ( !rest.empty() && !std::isdigit( (unsigned char) rest.front() ) && rest.front() != '-' ) continue;
			query.push_back( { it->second, rest.empty() ? 0 : std::atoi( rest.c_str() ), it->second < tagInfo.size() && tagInfo[it->second].first } );
		}
		std::sort( query.begin(), query.end(), []( const Tag& a, const Tag& b ) { return a.type != b.type ? a.type < b.type : a.value < b.value; } );

		uf::stl::vector<std::pair<int32_t, float>> found;
		auto foundAllRequired = [&]( size_t index ) { for ( size_t i = index; i < query.size(); ++i ) if ( query[i].required ) return false; return true; };
		auto walk = [&]( auto&& self, int32_t nodeIndex, size_t index ) -> bool {
			const Node& n = nodes[nodeIndex];
			bool matched = false;
			if ( foundAllRequired( index ) && !n.data.empty() ) { for ( const auto& datum : n.data ) found.emplace_back( datum ); matched = true; }
			if ( index == query.size() ) return matched;
			size_t input = index, branch = 0;
			while ( input < query.size() && branch < n.branches.size() ) {
				const uint32_t type = n.branches[branch].type;
				if ( query[input].type < type ) {
					if ( query[input].required ) return matched;
					++input; continue;
				}
				if ( type < query[input].type ) { ++branch; continue; }
				while ( branch < n.branches.size() && n.branches[branch].type == query[input].type ) {
					if ( n.branches[branch].min <= query[input].value && query[input].value <= n.branches[branch].max ) matched |= self( self, n.branches[branch].child, input + 1 );
					++branch;
				}
			}
			return matched;
		};
		walk( walk, roots[actor], 0 );
		if ( found.empty() ) return false;

		size_t best = 0;
		for ( size_t i = 1; i < found.size(); ++i ) if ( found[i].second > found[best].second ) best = i;
		const int32_t schema = found[best].first;
		if ( schema < 0 || schema >= (int32_t) schemas.size() || schemas[schema].empty() || schemas[schema][0] >= motions.size() || motions[schemas[schema][0]].empty() ) return false;
		motion = motions[schemas[schema][0]];
		return true;
	}
}
#endif
