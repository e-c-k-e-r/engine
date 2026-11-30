// The virtual file system's directories (`test Vfs`)
#include <uf/utils/io/file.h>
#include <uf/utils/tests/tests.h>
#if UF_ENV_LINUX
#include <filesystem>

// (a path of a graph's exporter, `maps/<name>/`, has levels that are not there yet: it was made by the Windows build only, the one of Linux and Dreamcast was a stub that made nothing)
TEST(Vfs_MkdirMakesEveryLevelAndAcceptsOneThatIsThere, {
	const std::filesystem::path base = std::filesystem::path( "/tmp" ) / ( "uf_mkdir_test_" + std::to_string( (size_t) &base ) );
	std::filesystem::remove_all( base );
	const uf::stl::string nested = base.generic_string() + "/maps/level/";
	EXPECT_TRUE( uf::io::mkdir( nested ) );
	EXPECT_TRUE( std::filesystem::is_directory( base / "maps" / "level" ) );
	EXPECT_TRUE( uf::io::mkdir( nested ) ); // (already there)
	std::filesystem::remove_all( base );
})
#endif
