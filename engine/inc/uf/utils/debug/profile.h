#pragma once

#include <uf/config.h>
#include <uf/utils/memory/string.h>
#include <cstdint>

namespace uf {
	namespace profile {
		extern UF_API bool enabled;

		uint64_t UF_API now(); // ns, steady clock
		void UF_API record( const char* name, uint64_t start, uint64_t end );
		const char* UF_API intern( const uf::stl::string& );
		void UF_API behavior( const void* function, uint64_t ns );
		void UF_API behaviorName( const void* function, const char* name );
		const char* UF_API enter( const char* name );
		void UF_API leave( const char* previous );
		uint64_t UF_API allocations();
		void UF_API allocation( size_t bytes );
		void UF_API gpu( const char* name, double ms );
		void UF_API count( const char* name, int64_t amount = 1 );
		void UF_API frame();
		uf::stl::string UF_API command( const uf::stl::string& arguments );

		struct Zone {
			const char* name; uint64_t start; const char* parent = nullptr;
			explicit Zone( const char* name ) : name( name ), start( 0 ) { if ( enabled ) { parent = enter( name ); start = now(); } }
			~Zone() { if ( start ) { record( name, start, now() ); leave( parent ); } }
			Zone( const Zone& ) = delete; Zone& operator=( const Zone& ) = delete;
		};
	}
}

#define UF_PROFILE_CAT2(a, b) a##b
#define UF_PROFILE_CAT(a, b) UF_PROFILE_CAT2(a, b)
#define UF_PROFILE_ZONE(NAME) uf::profile::Zone UF_PROFILE_CAT(ufProfileZone, __LINE__)( NAME )
