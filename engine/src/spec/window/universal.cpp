#include <uf/spec/window/window.h>
#include <uf/utils/hook/hook.h>
#include <uf/utils/io/iostream.h>

#include <uf/utils/serialize/serializer.h>
#include <sstream>

bool spec::uni::Window::focused = false;

void spec::uni::Window::dispatchEvents() {
	while ( !this->m_events.empty() ) {
		auto& event = this->m_events.front();
		uf::hooks.call( "window:Event", event.payload );
		uf::hooks.call( event.name, event.payload );
		this->m_events.pop();
	}
}
/*
void spec::uni::Window::pushEvent( const uf::ReadableHook::name_t& name, const uf::ReadableHook::argument_t& argument ) {
	if ( !uf::hooks.prefersReadable() ) return;
	if ( !uf::hooks.exists(name) ) return;
	this->m_events.readable.push({name, argument});
}
void spec::uni::Window::pushEvent( const uf::OptimalHook::name_t& name, const uf::OptimalHook::argument_t& argument ) {
	if ( uf::hooks.prefersReadable() ) {
		uf::userdata::destroy(argument);
		return;
	}
	if ( !uf::hooks.exists(name) ) {
		uf::userdata::destroy(argument);
		return;
	}
	this->m_events.optimal.push({name});
	this->m_events.optimal.back().argument = argument;
}
void spec::uni::Window::pushEvent( const uf::ReadableHook::argument_t& serialized ) {
	if ( !uf::hooks.prefersReadable() ) return;
	uf::Serializer json = serialized;
	if ( !uf::hooks.exists(json["type"].as<uf::stl::string>()) ) return;
	this->m_events.readable.push({json["type"].as<uf::stl::string>(), serialized});
}
void spec::uni::Window::pushEvent( const uf::OptimalHook::argument_t& userdata ) {
	if ( uf::hooks.prefersReadable() ) return;
	// Header userdata
	struct Header {
		uf::stl::string type;
	};
//	Header header = userdata.get<Header>();
	const Header& header = uf::userdata::get<Header>(userdata);
	this->m_events.optimal.push({header.type});
	if ( !uf::hooks.exists(header.type) ) {
		uf::userdata::destroy(userdata);
		return;
	}
	this->m_events.optimal.back().argument = userdata;
}
*/
/*
void spec::uni::Window::pushEvent( const uf::Hooks::name_t& name, const uf::stl::string& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload.create<ext::json::Value>( uf::Serializer(payload) );
}
void spec::uni::Window::pushEvent( const uf::Hooks::name_t& name, const ext::json::Value& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload.create<ext::json::Value>( uf::Serializer(payload) );
}
void spec::uni::Window::pushEvent( const uf::Hooks::name_t& name, const uf::Serializer& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload.create<ext::json::Value>( uf::Serializer(payload) );
}
*/
void spec::uni::Window::pushEvent( const uf::Hooks::name_t& name, const pod::Hook::userdata_t& payload ) {
	auto& event = this->m_events.emplace();
	event.name = name;
	event.payload = payload;
}
/*
void spec::uni::Window::pushEvent( const pod::Hook::userdata_t& payload ) {
	struct Header {
		uf::stl::string type;
	};
	const Header& header = payload.get<Header>();
	if ( !uf::hooks.exists(header.type) ) return;
	this->m_events.push({ header.type, std::move(payload) });
}
*/

#include <uf/engine/ext.h>

spec::uni::Window* spec::uni::Window::live = nullptr;

spec::uni::Window::Window() {
	live = this;
}
spec::uni::Window::~Window() {
	if ( live == this ) live = nullptr;
}

bool spec::uni::Window::isKeyPressed( const uf::stl::string& key ) {
	if ( live ) return live->isKeyPressed_v( key );
	return false;
}
pod::Vector2ui spec::uni::Window::getResolution() {
	// no window alive yet; the client only asks before creating one when the config has no size
	if ( live ) return live->getResolution_v();
	return { 0, 0 };
}

spec::uni::Window* spec::uni::Window::get() {
	return live;
}

spec::uni::Window* spec::uni::Window::create_instance( const vector_t& size, const title_t& title ) {
	if ( uf::headless ) return new spec::null::Window( size, title );
#if UF_ENV_LINUX
	return new spec::x11::Window( size, title );
#elif UF_ENV_WINDOWS
	return new spec::win32::Window( size, title ); // win32 audited against the current uni::Window interface; first MSYS2 compile is still pending
#elif UF_ENV_DREAMCAST
	// (its keyboard is read here: the null window had none; not run yet, there is no Dreamcast/Flycast harness)
	auto* window = new spec::dreamcast::Window();
	window->create( size, title );
	return window;
#else
	return new spec::null::Window( size, title ); // no OS backend here; null is all there is
#endif
}
