#include <uf/config.h>
#include <uf/ext/ext.h>

// perform unit tests
#include <uf/utils/tests/tests.h>

void EXT_API ext::initialize() {
	// the tests run on demand (`test [filter]` over the console); this is for scripts: UF_UNIT_TESTS=1 runs them all at startup
	if ( const char* run = std::getenv( "UF_UNIT_TESTS" ) ) if ( run[0] && run[0] != '0' ) uf::unitTests::execute();
}
void EXT_API ext::tick() {
	
}
void EXT_API ext::render() {
	
}
void EXT_API ext::terminate() {
	
}