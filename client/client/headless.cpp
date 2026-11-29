#include "headless.h"

#include <uf/utils/io/console.h>
#include <uf/utils/window/window.h>

void client::headless::configure() {
	if ( !active() ) return;
	uf::config["window"]["refresh rate"] = 60;
	uf::config["engine"]["audio"]["mute"] = true;
	uf::config["engine"]["debug"]["loader"]["assert"] = false;
	// no window to have focus, headless is always focused (player input ignores keys otherwise)
	uf::Window::focused = true;
}

void client::headless::tick() {
	if ( !ioActive() ) return;
	uf::console::pump();
}

void client::headless::terminate() {
	uf::console::terminate();
}