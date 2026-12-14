#if UF_USE_PVR

#include <uf/ext/pvr/vram.h>
#include <uf/utils/memory/map.h>
#include <uf/utils/memory/vector.h>
#include <cstring>

#if UF_ENV_DREAMCAST
	#error "the Dreamcast's video memory comes with the Dreamcast device (.agents/PVR.md, step 5)"
#else
// the PC's: first fit over 8 MB, neighbours merged when let go
namespace {
	uf::stl::vector<uint8_t> arena;
	uf::stl::map<uint32_t, uint32_t> holes; // offset: size
	uf::stl::map<uint32_t, uint32_t> taken;
}

void ext::pvr::vram::initialize() {
	::arena.assign( SIZE, 0 );
	::holes.clear(); ::taken.clear();
	::holes[0] = (uint32_t) SIZE;
}
void ext::pvr::vram::destroy() {
	::arena.clear(); ::arena.shrink_to_fit();
	::holes.clear(); ::taken.clear();
}
uint32_t ext::pvr::vram::allocate( size_t bytes ) {
	if ( bytes == 0 ) bytes = 32;
	const uint32_t size = (uint32_t) ( ( bytes + 31 ) & ~(size_t) 31 );
	for ( auto it = ::holes.begin(); it != ::holes.end(); ++it ) {
		if ( it->second < size ) continue;
		const uint32_t offset = it->first, left = it->second - size;
		::holes.erase( it );
		if ( left ) ::holes[offset + size] = left;
		::taken[offset] = size;
		return offset;
	}
	return NONE;
}
void ext::pvr::vram::release( uint32_t offset ) {
	auto it = ::taken.find( offset );
	if ( it == ::taken.end() ) return;
	uint32_t start = offset, size = it->second;
	::taken.erase( it );
	auto next = ::holes.lower_bound( start );
	if ( next != ::holes.end() && next->first == start + size ) { size += next->second; next = ::holes.erase( next ); }
	if ( next != ::holes.begin() ) {
		auto previous = std::prev( next );
		if ( previous->first + previous->second == start ) { start = previous->first; size += previous->second; ::holes.erase( previous ); }
	}
	::holes[start] = size;
}
void ext::pvr::vram::write( uint32_t offset, const void* data, size_t bytes ) {
	if ( offset == NONE || (size_t) offset + bytes > ::arena.size() ) return;
	memcpy( ::arena.data() + offset, data, bytes );
}
const uint8_t* ext::pvr::vram::memory() { return ::arena.empty() ? NULL : ::arena.data(); }
size_t ext::pvr::vram::available() {
	size_t total = 0;
	for ( auto& [ offset, size ] : ::holes ) total += size;
	return total;
}
#endif

#endif
