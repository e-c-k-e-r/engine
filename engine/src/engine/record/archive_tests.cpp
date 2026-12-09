// The file of records (`test Record`)
#include <uf/engine/record/archive.h>
#include <uf/utils/tests/tests.h>

namespace {
	uf::record::Entry entry( int32_t node, const char* name, size_t size, uint8_t seed ) {
		uf::record::Entry made;
		made.node = node; made.name = name;
		for ( size_t i = 0; i < size; ++i ) made.bytes.push_back( (uint8_t) ( seed + i * 31 ) );
		return made;
	}
	bool same( const uf::stl::vector<uf::record::Entry>& a, const uf::stl::vector<uf::record::Entry>& b ) {
		if ( a.size() != b.size() ) return false;
		for ( size_t i = 0; i < a.size(); ++i ) if ( a[i].node != b[i].node || a[i].name != b[i].name || a[i].bytes != b[i].bytes ) return false;
		return true;
	}
	uf::stl::vector<uf::record::Entry> some() {
		return { entry( 3, "Door", 12, 1 ), entry( 40, "", 0, 0 ), entry( 1000000, "Crate with a long name that is not short", 300, 7 ) };
	}
}

TEST(Record_AFileOfRecordsIsReadBackAsItWasMade, {
	const auto entries = some();
	const auto data = uf::record::archive( "game://Data/MEDSCI1.MIS", entries );
	uf::stl::vector<uf::record::Entry> back;
	uf::stl::string why;
	EXPECT_TRUE( uf::record::unarchive( data, "game://Data/MEDSCI1.MIS", back, &why ) );
	EXPECT_TRUE( same( entries, back ) );
	uf::stl::vector<uf::record::Entry> none = { entry( 1, "x", 1, 1 ) };
	EXPECT_TRUE( uf::record::unarchive( uf::record::archive( "a", {} ), "a", none, &why ) );
	EXPECT_TRUE( none.empty() );
})

TEST(Record_AFileOfAnotherGraphIsRefusedAndWhatWasThereIsLeft, {
	const auto data = uf::record::archive( "one", some() );
	uf::stl::vector<uf::record::Entry> back = { entry( 9, "kept", 2, 2 ) };
	uf::stl::string why;
	EXPECT_FALSE( uf::record::unarchive( data, "another", back, &why ) );
	EXPECT_FALSE( why.empty() );
	EXPECT_EQ( back.size(), size_t(1) );
	EXPECT_EQ( back[0].name, uf::stl::string( "kept" ) );
})

TEST(Record_AFileThatIsCutShortOrChangedIsRefusedWhereverItIs, {
	const auto data = uf::record::archive( "g", some() );
	uf::stl::vector<uf::record::Entry> back;
	for ( size_t length = 0; length < data.size(); ++length ) {
		uf::stl::vector<uint8_t> cut( data.begin(), data.begin() + length );
		EXPECT_FALSE( uf::record::unarchive( cut, "g", back ) );
	}
	for ( size_t at = 0; at < data.size(); ++at ) {
		auto changed = data;
		changed[at] ^= 0x10;
		EXPECT_FALSE( uf::record::unarchive( changed, "g", back ) );
	}
	EXPECT_TRUE( back.empty() );
	uf::stl::vector<uint8_t> noise( 200 );
	for ( size_t i = 0; i < noise.size(); ++i ) noise[i] = (uint8_t) ( i * 97 + 13 );
	EXPECT_FALSE( uf::record::unarchive( noise, "g", back ) );
	EXPECT_FALSE( uf::record::unarchive( {}, "g", back ) );
})

TEST(Record_AnArchiveThatSaysMoreEntriesThanItHasIsRefusedBeforeItIsGivenMemory, {
	// a whole file (the checksum is right) of a count of 2^40 and nothing after it
	uf::record::Writer writer;
	writer.u32( 0x31524655 ); writer.u8( 1 ); writer.string( "g" ); writer.varint( 1ull << 40 );
	const uint32_t hash = [&]{ uint32_t h = 2166136261u; for ( uint8_t b : writer.data() ) h = ( h ^ b ) * 16777619u; return h; }();
	writer.u32( hash );
	uf::stl::vector<uf::record::Entry> back;
	uf::stl::string why;
	EXPECT_FALSE( uf::record::unarchive( writer.data(), "g", back, &why ) );
	EXPECT_FALSE( why.empty() );
})
