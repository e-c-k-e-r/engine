#pragma once

// an entity's record (bytes: uf/engine/record/record.h): what the map doesn't say, where it is and how it moves, what its scripts and behaviors say
// `capture` says which of three kinds it is

#include <uf/engine/record/record.h>
#include <uf/engine/object/object.h>
#include <uf/utils/math/transform.h>
#include <uf/utils/memory/unordered_set.h>

namespace uf {
	namespace record {
		enum class Kind : uint8_t { PRISTINE, DIRTY, COMPLEX };

		struct Capture {
			Kind kind = Kind::COMPLEX;
			uf::stl::string why; // what makes it complex
			uf::stl::vector<uint8_t> bytes; // what is kept, when it is dirty
		};

		// what a behavior with state hands the pack/unpack hooks: sections by behavior metadata id
		struct Payload {
			Writer* writer = NULL;
			uf::stl::vector<std::pair<uint32_t, Reader>> sections;
			size_t written = 0;
			bool refused = false;

			template<typename F> void write( uint32_t id, F&& say ) {
				Writer inner; say( inner );
				if ( inner.size() == 0 ) return;
				writer->u32( id ); writer->varint( inner.size() ); writer->bytes( inner.data().data(), inner.size() );
				++written;
			}
			template<typename F> void read( uint32_t id, F&& take ) {
				for ( auto& [ found, reader ] : sections ) if ( found == id ) { Reader copy = reader; take( copy ); return; }
			}
		};

		inline TYPE_HASH_T hashOf( const TYPE_INDEX_T& type ) {
		#if UF_CTTI
			return type.hash();
		#else
			return type.hash_code();
		#endif
		}
		void UF_API allow( TYPE_HASH_T type );
		void UF_API disallow( TYPE_HASH_T type ); // (what allowed it undone: a test's)
		bool UF_API allowed( TYPE_HASH_T type );
		// What a section of a behavior is called by (the hash of its metadata's type, in 32 bits)
		uint32_t UF_API sectionOf( TYPE_HASH_T type );

		// what differs from `baseline` and rest; doesn't change the entity
		Capture UF_API capture( uf::Object& entity, const pod::Transform<>& baseline );
		// the properties a record of it keeps: what is not what it was made with
		uf::stl::vector<uf::stl::string> UF_API changedOf( uf::Object& entity );
		// a record of one the game took out (killed, broken): it is not made again
		uf::stl::vector<uint8_t> UF_API gone();
		bool UF_API isGone( const uf::stl::vector<uint8_t>& bytes );
		// the placed entities the game took out of a scene (killed, removed), by their IDs: kept by the scene (a graph's node's by its node, uf::graph::release),
		// what a save says of them. `taken`: as one goes (uf::Object::queueDeletion); `unmark`: one the editor took out (saved as its file says) or made again
		struct Gone { uf::stl::unordered_set<uf::stl::string> ids; };
		void UF_API taken( uf::Object& entity );
		void UF_API mark( uf::Entity& scene, const uf::stl::string& id );
		void UF_API unmark( uf::Entity& scene, const uf::stl::string& id );
		const uf::stl::unordered_set<uf::stl::string>& UF_API goneOf( uf::Entity& scene );
		bool UF_API apply( uf::Object& entity, const uf::stl::vector<uint8_t>& bytes );
		bool UF_API ready( uf::Object& entity );
		// what the scripts and behaviors are given back from the record, true when it had nothing for them or they have it now
		bool UF_API settle( uf::Object& entity, const uf::stl::vector<uint8_t>& bytes );
		// a record with a section more (none: a record of only it), what is kept for one that is not here (its mail)
		uf::stl::vector<uint8_t> UF_API withSection( const uf::stl::vector<uint8_t>& bytes, uint32_t id, const uf::stl::vector<uint8_t>& section );
	}
}

// what `pack` and `unpack` in a behavior's metadata bind in `initialize`
#define UF_BEHAVIOR_METADATA_BIND_RECORD_HOOKS( METADATA ) {\
	uf::record::allow( TYPE_HASH( decltype(METADATA) ) );\
	this->addHook( "record:Pack.%UID%", [&]( uf::record::Payload& payload ){ payload.write( uf::record::sectionOf( TYPE_HASH( decltype(METADATA) ) ), [&]( uf::record::Writer& writer ){ METADATA.pack( self, writer ); } ); });\
	this->addHook( "record:Unpack.%UID%", [&]( uf::record::Payload& payload ){ payload.read( uf::record::sectionOf( TYPE_HASH( decltype(METADATA) ) ), [&]( uf::record::Reader& reader ){ METADATA.unpack( self, reader ); } ); });\
}
