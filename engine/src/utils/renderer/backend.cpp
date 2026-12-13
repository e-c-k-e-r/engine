#include <uf/utils/renderer/backend.h>
#include <uf/utils/memory/vector.h>

namespace {
	uf::stl::vector<const uf::renderer::Backend*>& registered() {
		static uf::stl::vector<const uf::renderer::Backend*> backends;
		return backends;
	}
}

#if UF_ENV_DREAMCAST
uint32_t uf::renderer::settings::width = 640;
uint32_t uf::renderer::settings::height = 480;
#else
uint32_t uf::renderer::settings::width = 1280;
uint32_t uf::renderer::settings::height = 720;
#endif
uint8_t uf::renderer::settings::msaa = 1;
bool uf::renderer::settings::experimental::dedicatedThread = false;

bool uf::renderer::states::rebuild = false;
bool uf::renderer::states::resized = false;

const uf::renderer::Backend* uf::renderer::backend = NULL; // constant-initialized, so set before any backend registers
spec::uni::Window* uf::renderer::window = NULL;

bool uf::renderer::select( const uf::stl::string& name ) {
	for ( auto* table : registered() ) if ( name == table->name ) { uf::renderer::backend = table; return true; }
	return false;
}
bool uf::renderer::registerBackend( const Backend& table ) {
	registered().emplace_back( &table );
	if ( !uf::renderer::backend ) uf::renderer::backend = &table;
	return true;
}
